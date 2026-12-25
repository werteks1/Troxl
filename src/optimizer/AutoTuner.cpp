#include "engine/optimizer/AutoTuner.hpp"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unordered_set>

#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace engine::optimizer {

std::string error_category_to_string(ErrorCategory cat) {
    switch (cat) {
        case ErrorCategory::None: return "none";
        case ErrorCategory::Oom: return "oom";
        case ErrorCategory::Timeout: return "timeout";
        case ErrorCategory::PortInUse: return "port_in_use";
        case ErrorCategory::UnsupportedFlag: return "unsupported_flag";
        case ErrorCategory::ModelError: return "model_error";
        case ErrorCategory::Unknown: return "unknown";
    }
    return "unknown";
}

ErrorCategory error_category_from_string(const std::string& s) {
    std::string low;
    low.reserve(s.size());
    for (char c : s) {
        low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (low.empty() || low == "none" || low == "ok") return ErrorCategory::None;
    if (low == "oom") return ErrorCategory::Oom;
    if (low == "timeout") return ErrorCategory::Timeout;
    if (low == "port_in_use") return ErrorCategory::PortInUse;
    if (low == "unsupported_flag") return ErrorCategory::UnsupportedFlag;
    if (low == "model_error") return ErrorCategory::ModelError;
    return ErrorCategory::Unknown;
}

namespace {

int decode_system_exit_code(int raw_rc) {
    if (raw_rc < 0) {
        return raw_rc;
    }
#ifndef _WIN32
    if (WIFEXITED(raw_rc)) {
        return WEXITSTATUS(raw_rc);
    }
    if (WIFSIGNALED(raw_rc)) {
        return 128 + WTERMSIG(raw_rc);
    }
#endif
    return raw_rc;
}

std::string sanitize_id(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        } else {
            out.push_back('_');
        }
    }
    return out;
}

std::string shell_quote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') {
            out += "'\\''";
        } else {
            out += c;
        }
    }
    out += "'";
    return out;
}

std::string read_llama_commit(const std::string& results_dir) {
    const auto p = std::filesystem::path(results_dir) / "llama_commit.txt";
    std::ifstream in(p);
    std::string commit;
    if (in.is_open() && std::getline(in, commit)) {
        while (!commit.empty() && (commit.back() == '\r' || commit.back() == '\n' || commit.back() == ' ')) {
            commit.pop_back();
        }
    }
    return commit;
}

TuneMetrics run_e2e_candidate(const std::string& model_path,
                              const scheduler::PlacementConfig& cfg,
                              const std::string& tag,
                              const TuneOptions& opts) {
    TuneMetrics m;
    m.cache_type_k = cfg.cache_type_k;
    m.cache_type_v = cfg.cache_type_v;

    std::ostringstream cmd;
    cmd << "python3 " << shell_quote(opts.bench_script)
        << " --mode quick"
        << " --tag " << shell_quote(tag)
        << " --model " << shell_quote(model_path)
        << " --server-bin " << shell_quote(opts.server_bin)
        << " --port " << opts.port
        << " --results-dir " << shell_quote(opts.results_dir);
    if (!opts.prompt_file.empty()) {
        cmd << " --prompt-file " << shell_quote(opts.prompt_file)
            << " --min-prompt-tokens " << opts.min_prompt_tokens;
    }
    cmd << " --";
    for (const auto& a : cfg.to_llama_server_args()) {
        cmd << " " << shell_quote(a);
    }

    spdlog::info("Benchmarking candidate '{}': {}", cfg.name, cmd.str());
    const int raw_rc = std::system(cmd.str().c_str());
    const int exit_code = decode_system_exit_code(raw_rc);
    m.exit_code = exit_code;

    const auto json_path = std::filesystem::path(opts.results_dir) / ("e2e_" + tag + ".json");
    std::ifstream in(json_path);
    if (!in.is_open()) {
        m.ok = false;
        m.error_category = ErrorCategory::Unknown;
        m.error = "Missing E2E result JSON: " + json_path.string() +
                  " (exit_code=" + std::to_string(exit_code) + ")";
        return m;
    }

    try {
        const auto j = nlohmann::json::parse(in);
        m.workload_id = j.value("workload_id", j.value("mode", ""));
        if (j.contains("exit_code") && j["exit_code"].is_number_integer()) {
            m.exit_code = j["exit_code"].get<int>();
        }
        if (j.contains("vram_peak_by_gpu_mib") && j["vram_peak_by_gpu_mib"].is_array()) {
            for (const auto& v : j["vram_peak_by_gpu_mib"]) {
                if (v.is_number_integer()) {
                    m.peak_vram_by_gpu_mib.push_back(v.get<int>());
                }
            }
        }
        if (j.contains("peak_ram_mib") && j["peak_ram_mib"].is_number_integer()) {
            m.peak_ram_mib = j["peak_ram_mib"].get<int>();
        }
        if (j.contains("vram_after_load") && j["vram_after_load"].is_object()) {
            m.vram_used_mib = j["vram_after_load"].value("used_mib", 0);
        }

        const std::string status = j.value("status", "error");
        if (exit_code != 0 || status != "ok") {
            m.ok = false;
            const std::string cat_str = j.value("error_category", "unknown");
            m.error_category = error_category_from_string(cat_str);
            if (m.error_category == ErrorCategory::None) {
                m.error_category = ErrorCategory::Unknown;
            }
            m.error = j.value("error", "E2E benchmark failed (exit_code=" + std::to_string(m.exit_code) + ")");
            return m;
        }

        if (j.contains("summary") && j["summary"].is_object()) {
            const auto& s = j["summary"];
            if (s.contains("decode_tok_s_median") && s["decode_tok_s_median"].is_number()) {
                m.warm_decode_tok_s = s["decode_tok_s_median"].get<double>();
            }
            if (s.contains("decode_tok_s_min") && s["decode_tok_s_min"].is_number()) {
                m.decode_tok_s_min = s["decode_tok_s_min"].get<double>();
            }
            if (s.contains("decode_tok_s_max") && s["decode_tok_s_max"].is_number()) {
                m.decode_tok_s_max = s["decode_tok_s_max"].get<double>();
            }
            if (s.contains("prefill_tok_s_median") && s["prefill_tok_s_median"].is_number()) {
                m.prompt_tok_s = s["prefill_tok_s_median"].get<double>();
            }
            if (s.contains("ttft_ms_median") && s["ttft_ms_median"].is_number()) {
                m.ttft_ms = s["ttft_ms_median"].get<double>();
                m.has_ttft = true;
            }
            if (s.contains("ttft_ms_min") && s["ttft_ms_min"].is_number()) {
                m.ttft_ms_min = s["ttft_ms_min"].get<double>();
            }
            if (s.contains("ttft_ms_max") && s["ttft_ms_max"].is_number()) {
                m.ttft_ms_max = s["ttft_ms_max"].get<double>();
            }
            if (s.contains("total_time_s_median") && s["total_time_s_median"].is_number()) {
                m.total_time_s = s["total_time_s_median"].get<double>();
                m.has_total_time = true;
            }
            if (s.contains("total_time_s_min") && s["total_time_s_min"].is_number()) {
                m.total_time_s_min = s["total_time_s_min"].get<double>();
            }
            if (s.contains("total_time_s_max") && s["total_time_s_max"].is_number()) {
                m.total_time_s_max = s["total_time_s_max"].get<double>();
            }
        }
        if (j.contains("qa_summary") && j["qa_summary"].is_object()) {
            const auto& qs = j["qa_summary"];
            const int total = qs.value("total", 0);
            const int passed = qs.value("passed", 0);
            if (total > 0) {
                m.qa_checked = true;
                m.qa_passed = (passed == total);
            }
        }

        if (j.contains("runs") && j["runs"].is_array()) {
            for (const auto& r : j["runs"]) {
                const std::string rname = r.value("name", "");
                double tg = 0.0;
                if (r.contains("server_decode_tok_s") && r["server_decode_tok_s"].is_number()) {
                    tg = r["server_decode_tok_s"].get<double>();
                } else if (r.contains("decode_tok_s_client") && r["decode_tok_s_client"].is_number()) {
                    tg = r["decode_tok_s_client"].get<double>();
                }
                double pp = 0.0;
                if (r.contains("server_prompt_tok_s") && r["server_prompt_tok_s"].is_number()) {
                    pp = r["server_prompt_tok_s"].get<double>();
                }
                if (r.contains("prompt_tokens") && r["prompt_tokens"].is_number_unsigned()) {
                    m.measured_input_tokens = std::max(m.measured_input_tokens, r["prompt_tokens"].get<std::uint64_t>());
                }
                if (rname.find("run1") != std::string::npos || rname.find("warmup_1") != std::string::npos) {
                    m.cold_decode_tok_s = tg;
                    if (m.prompt_tok_s == 0.0) {
                        m.prompt_tok_s = pp;
                    }
                } else if (rname.find("run2") != std::string::npos) {
                    if (m.warm_decode_tok_s == 0.0) {
                        m.warm_decode_tok_s = tg;
                    }
                    if (!m.has_ttft && r.contains("ttft_ms") && r["ttft_ms"].is_number()) {
                        m.ttft_ms = r["ttft_ms"].get<double>();
                        m.has_ttft = true;
                    }
                    if (!m.has_total_time && r.contains("total_time_s") && r["total_time_s"].is_number()) {
                        m.total_time_s = r["total_time_s"].get<double>();
                        m.has_total_time = true;
                    }
                } else if (rname == "long_prompt") {
                    m.warm_decode_tok_s = tg;
                    m.prompt_tok_s = pp;
                    if (r.contains("ttft_ms") && r["ttft_ms"].is_number()) {
                        m.ttft_ms = r["ttft_ms"].get<double>();
                        m.has_ttft = true;
                    }
                    if (r.contains("total_time_s") && r["total_time_s"].is_number()) {
                        m.total_time_s = r["total_time_s"].get<double>();
                        m.has_total_time = true;
                    }
                }
            }
            if (m.warm_decode_tok_s == 0.0) {
                m.warm_decode_tok_s = m.cold_decode_tok_s;
            }
        }
        m.ok = (m.warm_decode_tok_s > 0.0);
        if (!m.ok) {
            m.error_category = ErrorCategory::Unknown;
            m.error = "Benchmark completed without positive decode throughput";
        } else {
            m.error_category = ErrorCategory::None;
        }
    } catch (const std::exception& e) {
        m.ok = false;
        m.error_category = ErrorCategory::Unknown;
        m.error = std::string("Failed to parse E2E JSON: ") + e.what();
    }

    return m;
}

std::string write_attempt_journal(const TuneReport& report, const TuneOptions& opts) {
    if (opts.dry_run || opts.results_dir.empty()) {
        return "";
    }
    std::filesystem::create_directories(opts.results_dir);
    const auto path =
        std::filesystem::path(opts.results_dir) / ("tune_attempts_" + report.best.profile_key + ".json");

    nlohmann::json attempts_json = nlohmann::json::array();
    for (const auto& a : report.attempts) {
        attempts_json.push_back({
            {"attempt_index", a.attempt_index},
            {"candidate_name", a.candidate_name},
            {"is_oom_fallback", a.is_oom_fallback},
            {"config_signature", a.config_signature},
            {"ok", a.metrics.ok},
            {"error_category", error_category_to_string(a.metrics.error_category)},
            {"exit_code", a.metrics.exit_code},
            {"error", a.metrics.error},
            {"warm_decode_tok_s", a.metrics.warm_decode_tok_s},
            {"cold_decode_tok_s", a.metrics.cold_decode_tok_s},
            {"prompt_tok_s", a.metrics.prompt_tok_s},
            {"ttft_ms", a.metrics.has_ttft ? nlohmann::json(a.metrics.ttft_ms) : nlohmann::json(nullptr)},
            {"ttft_ms_min", a.metrics.ttft_ms_max > 0.0 ? nlohmann::json(a.metrics.ttft_ms_min) : nlohmann::json(nullptr)},
            {"ttft_ms_max", a.metrics.ttft_ms_max > 0.0 ? nlohmann::json(a.metrics.ttft_ms_max) : nlohmann::json(nullptr)},
            {"total_time_s", a.metrics.has_total_time ? nlohmann::json(a.metrics.total_time_s) : nlohmann::json(nullptr)},
            {"total_time_s_min", a.metrics.total_time_s_max > 0.0 ? nlohmann::json(a.metrics.total_time_s_min) : nlohmann::json(nullptr)},
            {"total_time_s_max", a.metrics.total_time_s_max > 0.0 ? nlohmann::json(a.metrics.total_time_s_max) : nlohmann::json(nullptr)},
            {"decode_tok_s_min", a.metrics.decode_tok_s_max > 0.0 ? nlohmann::json(a.metrics.decode_tok_s_min) : nlohmann::json(nullptr)},
            {"decode_tok_s_max", a.metrics.decode_tok_s_max > 0.0 ? nlohmann::json(a.metrics.decode_tok_s_max) : nlohmann::json(nullptr)},
            {"measured_input_tokens", a.metrics.measured_input_tokens},
            {"qa_checked", a.metrics.qa_checked},
            {"qa_passed", a.metrics.qa_passed},
            {"vram_within_budget", a.metrics.vram_within_budget},
            {"vram_used_mib", a.metrics.vram_used_mib},
            {"peak_vram_by_gpu_mib", a.metrics.peak_vram_by_gpu_mib},
            {"peak_ram_mib", a.metrics.peak_ram_mib},
            {"eligible", a.eligible},
            {"score", a.score},
            {"reject_reason", a.reject_reason},
            {"config", a.config.to_json()},
        });
    }

    nlohmann::json doc = {
        {"profile_key", report.best.profile_key},
        {"model_path", report.best.model_path},
        {"context_size", report.best.context_size},
        {"goal", report.best.goal},
        {"status", report.best.metrics.ok ? "ok" : "error"},
        {"error_category", error_category_to_string(report.best.metrics.error_category)},
        {"exit_code", report.best.metrics.exit_code},
        {"error", report.best.metrics.error},
        {"winner", report.best.metrics.ok ? report.best.config.name : ""},
        {"runner_up_name", report.runner_up_name},
        {"selection_reason", report.selection_reason},
        {"attempts", attempts_json},
    };

    std::ofstream out(path);
    if (out.is_open()) {
        out << doc.dump(2) << "\n";
        return path.string();
    }
    return "";
}

std::string fnv1a_hex12(const std::string& data) {
    std::uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : data) {
        hash ^= static_cast<std::uint64_t>(c);
        hash *= 1099511628211ULL;
    }
    std::ostringstream oss;
    oss << std::hex << std::setw(12) << std::setfill('0') << (hash & 0xFFFFFFFFFFFFULL);
    return oss.str();
}

int single_kv_rank(const std::string& t) {
    std::string low;
    low.reserve(t.size());
    for (char c : t) {
        low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (low == "f32") return 5;
    if (low == "f16" || low == "bf16") return 4;
    if (low == "q8_0") return 3;
    if (low == "q5_0" || low == "q5_1") return 2;
    if (low == "q4_0" || low == "q4_1") return 1;
    return 0;
}

std::string normalize_goal(const std::string& goal) {
    std::string low;
    low.reserve(goal.size());
    for (char c : goal) {
        low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (low == "warm-decode" || low == "decode") return "performance";
    if (low == "ttft") return "interactive";
    if (low == "long-request") return "long-context";
    return low;
}

std::string fmt_metric(double v, int prec = 2) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(prec) << v;
    return oss.str();
}

bool valid_range(double lo, double hi) {
    return hi > 0.0 && lo >= 0.0 && hi >= lo;
}

bool ranges_overlap(double a_lo, double a_hi, double b_lo, double b_hi) {
    if (!valid_range(a_lo, a_hi) || !valid_range(b_lo, b_hi)) {
        return false;
    }
    return a_lo <= b_hi && b_lo <= a_hi;
}

std::string normalize_spec(const std::string& s) {
    std::string low;
    low.reserve(s.size());
    for (char c : s) {
        low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (low == "none" || low == "off") return "";
    return low;
}

std::vector<ProfileDeviceFingerprint> build_canonical_fingerprints(
    const std::vector<hardware::GpuInfo>& gpus) {
    std::vector<ProfileDeviceFingerprint> fps;
    fps.reserve(gpus.size());
    for (const auto& g : gpus) {
        ProfileDeviceFingerprint fp;
        fp.uuid = g.uuid;
        fp.pci_bus_id = g.pci_bus_id;
        fp.name = g.name;
        fp.pcie_gen = g.pcie_gen;
        fp.pcie_width = g.pcie_width;
        fps.push_back(std::move(fp));
    }
    std::sort(fps.begin(), fps.end(), [](const auto& a, const auto& b) {
        if (a.uuid != b.uuid) return a.uuid < b.uuid;
        if (a.pci_bus_id != b.pci_bus_id) return a.pci_bus_id < b.pci_bus_id;
        return a.name < b.name;
    });
    return fps;
}

} // namespace

int AutoTuner::kv_quality_rank(const std::string& type_k, const std::string& type_v) {
    const int rk = single_kv_rank(type_k);
    const int rv = single_kv_rank(type_v);
    if (rk == 0 || rv == 0) return 0;
    if (rk == 5 && rv == 5) return 5;
    if (rk >= 4 && rv >= 4) return 4;
    if (rk >= 3 && rv >= 3) return 3;
    if ((rk >= 2 && rv >= 2) || (std::max(rk, rv) >= 3 && std::min(rk, rv) >= 1)) return 2;
    if (rk >= 1 && rv >= 1) return 1;
    return 0;
}

std::string AutoTuner::make_model_id(const std::string& model_path,
                                     const model::ModelMetadata& meta) {
    const std::string fname = std::filesystem::path(model_path).filename().string();
    return fname + "|" + std::to_string(meta.total_tensor_bytes) + "|" + std::to_string(meta.block_count);
}

std::string AutoTuner::make_profile_key(const std::string& model_path,
                                        const model::ModelMetadata& meta,
                                        const std::vector<hardware::GpuInfo>& gpus,
                                        std::uint64_t context_size,
                                        const std::string& goal,
                                        const std::string& llama_commit,
                                        const std::string& cache_type_k,
                                        const std::string& cache_type_v) {
    const std::string stem = std::filesystem::path(model_path).stem().string();
    const std::string arch = meta.architecture.empty() ? "unknown" : meta.architecture;
    const auto fps = build_canonical_fingerprints(gpus);

    std::string gpu_tag = "cpu";
    if (!fps.empty()) {
        if (!fps.front().uuid.empty()) {
            gpu_tag = fps.front().uuid.size() > 12 ? fps.front().uuid.substr(0, 12) : fps.front().uuid;
        } else {
            gpu_tag = fps.front().name;
        }
        if (fps.size() > 1) {
            gpu_tag += "_" + std::to_string(fps.size()) + "gpu";
        }
    }

    std::ostringstream fp_str;
    fp_str << make_model_id(model_path, meta) << "|" << arch << "|" << llama_commit << "|";
    for (const auto& fp : fps) {
        fp_str << fp.uuid << "@" << fp.pci_bus_id << ":" << fp.pcie_gen << "x" << fp.pcie_width << ";";
    }
    fp_str << "|" << context_size << "|" << normalize_goal(goal)
           << "|" << cache_type_k << "/" << cache_type_v;

    const std::string ctx_tag = std::to_string(context_size / 1024) + "k";
    return sanitize_id(arch + "_" + stem.substr(0, 24) + "_" + gpu_tag + "_" + ctx_tag + "_" +
                       normalize_goal(goal) + "_" + fnv1a_hex12(fp_str.str()));
}

SelectionResult AutoTuner::select_best(std::vector<TuneAttempt>& attempts,
                                       const std::string& goal,
                                       const std::string& required_workload_id,
                                       int min_kv_rank,
                                       const SavedProfile* incumbent) {
    SelectionResult sel;
    const std::string norm_goal = normalize_goal(goal);

    std::vector<int> eligible_indices;
    double max_warm = 0.0;
    double min_ttft = 0.0;

    for (std::size_t i = 0; i < attempts.size(); ++i) {
        auto& att = attempts[i];
        att.eligible = false;
        att.score = 0.0;

        if (!att.metrics.ok) {
            if (att.reject_reason.empty()) {
                att.reject_reason = att.metrics.error.empty()
                                        ? error_category_to_string(att.metrics.error_category)
                                        : att.metrics.error;
            }
            continue;
        }
        if (att.metrics.qa_checked && !att.metrics.qa_passed) {
            att.reject_reason = "QA regression";
            continue;
        }
        if (!att.metrics.vram_within_budget) {
            att.reject_reason = "VRAM budget exceeded";
            continue;
        }
        if (!required_workload_id.empty() && !att.metrics.workload_id.empty() &&
            att.metrics.workload_id != required_workload_id) {
            att.reject_reason = "workload mismatch (" + att.metrics.workload_id + " != " +
                                required_workload_id + ")";
            continue;
        }
        if (min_kv_rank > 0) {
            const std::string tk =
                !att.metrics.cache_type_k.empty() ? att.metrics.cache_type_k : att.config.cache_type_k;
            const std::string tv =
                !att.metrics.cache_type_v.empty() ? att.metrics.cache_type_v : att.config.cache_type_v;
            if (kv_quality_rank(tk, tv) < min_kv_rank) {
                att.reject_reason = "KV cache quality below minimum (" + tk + "/" + tv + ")";
                continue;
            }
        }

        if (norm_goal == "performance") {
            if (att.metrics.warm_decode_tok_s <= 0.0) {
                att.reject_reason = "missing warm_decode_tok_s";
                continue;
            }
        } else if (norm_goal == "interactive") {
            if (!att.metrics.has_ttft || att.metrics.ttft_ms <= 0.0) {
                att.reject_reason = "missing TTFT metric";
                continue;
            }
        } else if (norm_goal == "long-context") {
            if (!att.metrics.has_total_time || att.metrics.total_time_s <= 0.0) {
                att.reject_reason = "missing total_time_s metric";
                continue;
            }
        } else if (norm_goal == "balanced") {
            if (att.metrics.warm_decode_tok_s <= 0.0 || !att.metrics.has_ttft || att.metrics.ttft_ms <= 0.0) {
                att.reject_reason = "missing warm_decode_tok_s or TTFT for balanced objective";
                continue;
            }
            max_warm = std::max(max_warm, att.metrics.warm_decode_tok_s);
            if (min_ttft == 0.0 || att.metrics.ttft_ms < min_ttft) {
                min_ttft = att.metrics.ttft_ms;
            }
        } else {
            if (att.metrics.warm_decode_tok_s <= 0.0) {
                att.reject_reason = "missing warm_decode_tok_s";
                continue;
            }
        }

        att.eligible = true;
        att.reject_reason.clear();
        eligible_indices.push_back(static_cast<int>(i));
    }

    if (eligible_indices.empty()) {
        sel.rationale = "no eligible successful candidates for goal '" + goal + "'";
        return sel;
    }

    for (int idx : eligible_indices) {
        auto& att = attempts[static_cast<std::size_t>(idx)];
        if (norm_goal == "interactive") {
            att.score = (1000000.0 / att.metrics.ttft_ms) + att.metrics.warm_decode_tok_s * 1e-6;
        } else if (norm_goal == "long-context") {
            att.score = (1000000.0 / att.metrics.total_time_s) + att.metrics.warm_decode_tok_s * 1e-6;
        } else if (norm_goal == "balanced") {
            const double w_norm = max_warm > 0.0 ? (att.metrics.warm_decode_tok_s / max_warm) : 0.0;
            const double t_norm = att.metrics.ttft_ms > 0.0 ? (min_ttft / att.metrics.ttft_ms) : 0.0;
            att.score = 0.5 * w_norm + 0.5 * t_norm;
        } else {
            att.score = att.metrics.warm_decode_tok_s;
        }
    }

    std::sort(eligible_indices.begin(), eligible_indices.end(), [&](int a, int b) {
        const auto& aa = attempts[static_cast<std::size_t>(a)];
        const auto& bb = attempts[static_cast<std::size_t>(b)];
        if (aa.score != bb.score) return aa.score > bb.score;
        return aa.attempt_index < bb.attempt_index;
    });

    sel.winner_index = eligible_indices[0];
    if (eligible_indices.size() >= 2) {
        sel.runner_up_index = eligible_indices[1];
    }

    if (incumbent != nullptr && incumbent->metrics.ok) {
        const std::string inc_sig = incumbent->config.canonical_signature();
        const auto& top = attempts[static_cast<std::size_t>(sel.winner_index)];
        if (top.config.canonical_signature() != inc_sig) {
            bool overlaps = false;
            if (norm_goal == "interactive") {
                overlaps = ranges_overlap(top.metrics.ttft_ms_min, top.metrics.ttft_ms_max,
                                          incumbent->metrics.ttft_ms_min, incumbent->metrics.ttft_ms_max);
            } else if (norm_goal == "long-context") {
                overlaps = ranges_overlap(top.metrics.total_time_s_min, top.metrics.total_time_s_max,
                                          incumbent->metrics.total_time_s_min, incumbent->metrics.total_time_s_max);
            } else if (norm_goal == "balanced") {
                overlaps = ranges_overlap(top.metrics.decode_tok_s_min, top.metrics.decode_tok_s_max,
                                          incumbent->metrics.decode_tok_s_min, incumbent->metrics.decode_tok_s_max) &&
                           ranges_overlap(top.metrics.ttft_ms_min, top.metrics.ttft_ms_max,
                                          incumbent->metrics.ttft_ms_min, incumbent->metrics.ttft_ms_max);
            } else {
                overlaps = ranges_overlap(top.metrics.decode_tok_s_min, top.metrics.decode_tok_s_max,
                                          incumbent->metrics.decode_tok_s_min, incumbent->metrics.decode_tok_s_max);
            }
            if (overlaps) {
                int inc_idx = -1;
                for (int idx : eligible_indices) {
                    if (attempts[static_cast<std::size_t>(idx)].config.canonical_signature() == inc_sig) {
                        inc_idx = idx;
                        break;
                    }
                }
                const std::string chal_name = top.candidate_name;
                sel.runner_up_index = sel.winner_index;
                sel.winner_index = inc_idx;
                sel.rationale = "preserved working incumbent '" + incumbent->config.name +
                                "' due to overlapping metric range with challenger '" + chal_name + "'";
                return sel;
            }
        }
    }

    const auto& w = attempts[static_cast<std::size_t>(sel.winner_index)];
    std::ostringstream rat;
    if (norm_goal == "interactive") {
        rat << w.candidate_name << " won on interactive TTFT (" << fmt_metric(w.metrics.ttft_ms, 1) << " ms)";
        if (sel.runner_up_index >= 0) {
            const auto& r = attempts[static_cast<std::size_t>(sel.runner_up_index)];
            rat << " vs " << r.candidate_name << " (" << fmt_metric(r.metrics.ttft_ms, 1) << " ms)";
        }
    } else if (norm_goal == "long-context") {
        rat << w.candidate_name << " won on total scenario time (" << fmt_metric(w.metrics.total_time_s, 3) << " s)";
        if (sel.runner_up_index >= 0) {
            const auto& r = attempts[static_cast<std::size_t>(sel.runner_up_index)];
            rat << " vs " << r.candidate_name << " (" << fmt_metric(r.metrics.total_time_s, 3) << " s)";
        }
    } else if (norm_goal == "balanced") {
        rat << w.candidate_name << " won on balanced score (" << fmt_metric(w.score, 3)
            << ": " << fmt_metric(w.metrics.warm_decode_tok_s, 2) << " tok/s, "
            << fmt_metric(w.metrics.ttft_ms, 1) << " ms TTFT)";
        if (sel.runner_up_index >= 0) {
            const auto& r = attempts[static_cast<std::size_t>(sel.runner_up_index)];
            rat << " vs " << r.candidate_name << " (" << fmt_metric(r.score, 3) << ")";
        }
    } else {
        rat << w.candidate_name << " won on warm decode (" << fmt_metric(w.metrics.warm_decode_tok_s, 2) << " tok/s)";
        if (sel.runner_up_index >= 0) {
            const auto& r = attempts[static_cast<std::size_t>(sel.runner_up_index)];
            rat << " vs " << r.candidate_name << " (" << fmt_metric(r.metrics.warm_decode_tok_s, 2) << " tok/s)";
        }
    }
    sel.rationale = rat.str();
    return sel;
}

CompatibilityResult AutoTuner::check_profile_compatibility(
    const SavedProfile& profile,
    const std::string& model_path,
    const model::ModelMetadata& meta,
    const std::vector<hardware::GpuInfo>& current_gpus,
    const std::string& current_llama_commit,
    std::uint64_t context_size,
    const std::string& goal,
    const std::string& req_cache_k,
    const std::string& req_cache_v,
    const std::string& req_draft_k,
    const std::string& req_draft_v,
    const std::string& req_spec_type,
    const std::string& current_patch_version,
    std::uint64_t req_input_tokens) {
    CompatibilityResult res;

    if (!profile.model_arch.empty() && !meta.architecture.empty() &&
        profile.model_arch != meta.architecture) {
        res.mismatches.push_back("model architecture mismatch: saved=" + profile.model_arch +
                                 ", current=" + meta.architecture);
    }
    const std::string cur_model_id = make_model_id(model_path, meta);
    if (!profile.model_id.empty() && profile.model_id != cur_model_id) {
        res.mismatches.push_back("model identity mismatch: saved=" + profile.model_id +
                                 ", current=" + cur_model_id);
    } else if (profile.model_id.empty() && !profile.model_path.empty() && !model_path.empty()) {
        const auto saved_fn = std::filesystem::path(profile.model_path).filename().string();
        const auto cur_fn = std::filesystem::path(model_path).filename().string();
        if (saved_fn != cur_fn) {
            res.mismatches.push_back("model file mismatch: saved=" + saved_fn + ", current=" + cur_fn);
        }
    }

    if (!profile.llama_commit.empty() && !current_llama_commit.empty() &&
        profile.llama_commit != current_llama_commit) {
        res.mismatches.push_back("backend llama.cpp commit mismatch: saved=" + profile.llama_commit +
                                 ", current=" + current_llama_commit);
    }

    if (profile.context_size != context_size) {
        res.mismatches.push_back("context_size mismatch: saved=" + std::to_string(profile.context_size) +
                                 ", requested=" + std::to_string(context_size));
    }

    if (normalize_goal(profile.goal) != normalize_goal(goal)) {
        res.mismatches.push_back("goal mismatch: saved=" + profile.goal + ", requested=" + goal);
    }

    const std::string saved_k = !profile.cache_type_k.empty() ? profile.cache_type_k : profile.config.cache_type_k;
    const std::string saved_v = !profile.cache_type_v.empty() ? profile.cache_type_v : profile.config.cache_type_v;
    if (!req_cache_k.empty() && saved_k != req_cache_k) {
        res.mismatches.push_back("cache_type_k mismatch: saved=" + saved_k + ", requested=" + req_cache_k);
    }
    if (!req_cache_v.empty() && saved_v != req_cache_v) {
        res.mismatches.push_back("cache_type_v mismatch: saved=" + saved_v + ", requested=" + req_cache_v);
    }

    const std::string saved_dk =
        !profile.draft_cache_type_k.empty() ? profile.draft_cache_type_k : profile.config.draft_cache_type_k;
    const std::string saved_dv =
        !profile.draft_cache_type_v.empty() ? profile.draft_cache_type_v : profile.config.draft_cache_type_v;
    if (!req_draft_k.empty() && !saved_dk.empty() && saved_dk != req_draft_k) {
        res.mismatches.push_back("draft_cache_type_k mismatch: saved=" + saved_dk + ", requested=" + req_draft_k);
    }
    if (!req_draft_v.empty() && !saved_dv.empty() && saved_dv != req_draft_v) {
        res.mismatches.push_back("draft_cache_type_v mismatch: saved=" + saved_dv + ", requested=" + req_draft_v);
    }

    if (!req_spec_type.empty()) {
        const std::string saved_spec =
            normalize_spec(!profile.spec_type.empty() ? profile.spec_type : profile.config.spec_type);
        const std::string wanted_spec = normalize_spec(req_spec_type);
        if (saved_spec != wanted_spec) {
            res.mismatches.push_back("spec_type mismatch: saved=" + (saved_spec.empty() ? "off" : saved_spec) +
                                     ", requested=" + (wanted_spec.empty() ? "off" : wanted_spec));
        }
    }

    if (!profile.backend_patch_version.empty() && !current_patch_version.empty() &&
        profile.backend_patch_version != current_patch_version) {
        res.mismatches.push_back("backend patch version mismatch: saved=" + profile.backend_patch_version +
                                 ", current=" + current_patch_version);
    }

    const std::uint64_t saved_in_tok =
        profile.measured_input_tokens > 0 ? profile.measured_input_tokens : profile.metrics.measured_input_tokens;
    if (saved_in_tok > 0 && req_input_tokens > 0) {
        if (req_input_tokens > saved_in_tok * 2 || saved_in_tok > req_input_tokens * 2) {
            res.mismatches.push_back("input length mismatch: saved=" + std::to_string(saved_in_tok) +
                                     " tok, requested=" + std::to_string(req_input_tokens) + " tok");
        }
    }

    // Verify all devices recorded in the profile are still present and have compatible PCIe links.
    std::vector<ProfileDeviceFingerprint> required_devs = profile.devices;
    if (required_devs.empty() && !profile.gpu_uuid.empty() && profile.gpu_uuid != "cpu") {
        ProfileDeviceFingerprint fp;
        fp.uuid = profile.gpu_uuid;
        required_devs.push_back(std::move(fp));
    }

    for (const auto& req_dev : required_devs) {
        const hardware::GpuInfo* match = nullptr;
        for (const auto& g : current_gpus) {
            if (!req_dev.uuid.empty() && g.uuid == req_dev.uuid) {
                match = &g;
                break;
            }
            if (!req_dev.pci_bus_id.empty() && g.pci_bus_id == req_dev.pci_bus_id) {
                match = &g;
                break;
            }
            if (req_dev.uuid.empty() && req_dev.pci_bus_id.empty() &&
                !req_dev.name.empty() && g.name == req_dev.name) {
                match = &g;
                break;
            }
        }
        if (!match) {
            res.mismatches.push_back("required GPU missing: " +
                                     (!req_dev.uuid.empty() ? req_dev.uuid : req_dev.name));
            continue;
        }
        if (req_dev.pcie_gen > 0 && match->pcie_gen > 0 && req_dev.pcie_gen != match->pcie_gen) {
            res.mismatches.push_back("GPU " + req_dev.uuid + " PCIe gen changed: saved=Gen" +
                                     std::to_string(req_dev.pcie_gen) + ", current=Gen" +
                                     std::to_string(match->pcie_gen));
        }
        if (req_dev.pcie_width > 0 && match->pcie_width > 0 && req_dev.pcie_width != match->pcie_width) {
            res.mismatches.push_back("GPU " + req_dev.uuid + " PCIe width changed: saved=x" +
                                     std::to_string(req_dev.pcie_width) + ", current=x" +
                                     std::to_string(match->pcie_width));
        }
    }

    if (required_devs.empty() && !current_gpus.empty()) {
        // CPU-only profile should not silently mask newly installed GPU hardware.
        res.mismatches.push_back("saved profile targets CPU-only, but CUDA GPU(s) are now present");
    }

    res.compatible = res.mismatches.empty();
    return res;
}

std::optional<SavedProfile> AutoTuner::load_profile(const std::string& profiles_dir,
                                                    const std::string& profile_key) {
    const auto path = std::filesystem::path(profiles_dir) / (profile_key + ".json");
    std::ifstream in(path);
    if (!in.is_open()) {
        return std::nullopt;
    }
    try {
        const auto j = nlohmann::json::parse(in);
        SavedProfile p;
        p.schema_version = j.value("schema_version", 1);
        p.profile_key = j.value("profile_key", profile_key);
        p.model_path = j.value("model_path", "");
        p.model_id = j.value("model_id", "");
        p.model_arch = j.value("model_arch", "");
        p.gpu_uuid = j.value("gpu_uuid", "");
        p.llama_commit = j.value("llama_commit", "");
        p.context_size = j.value("context_size", 16384ULL);
        p.goal = j.value("goal", "performance");
        p.cache_type_k = j.value("cache_type_k", "");
        p.cache_type_v = j.value("cache_type_v", "");
        p.draft_cache_type_k = j.value("draft_cache_type_k", "");
        p.draft_cache_type_v = j.value("draft_cache_type_v", "");
        p.spec_type = j.value("spec_type", "");
        p.spec_draft_n_max = j.value("spec_draft_n_max", 0);
        p.backend_patch_version = j.value("backend_patch_version", "");
        p.measured_input_tokens = j.value("measured_input_tokens", 0ULL);
        p.runner_up_name = j.value("runner_up_name", "");
        p.selection_reason = j.value("selection_reason", "");

        if (j.contains("devices") && j["devices"].is_array()) {
            for (const auto& dj : j["devices"]) {
                if (!dj.is_object()) continue;
                ProfileDeviceFingerprint fp;
                fp.uuid = dj.value("uuid", "");
                fp.pci_bus_id = dj.value("pci_bus_id", "");
                fp.name = dj.value("name", "");
                fp.pcie_gen = dj.value("pcie_gen", 0);
                fp.pcie_width = dj.value("pcie_width", 0);
                p.devices.push_back(std::move(fp));
            }
        } else if (!p.gpu_uuid.empty() && p.gpu_uuid != "cpu") {
            ProfileDeviceFingerprint fp;
            fp.uuid = p.gpu_uuid;
            p.devices.push_back(std::move(fp));
        }

        if (j.contains("config")) {
            p.config = scheduler::PlacementConfig::from_json(j["config"]);
        }
        if (p.cache_type_k.empty()) p.cache_type_k = p.config.cache_type_k;
        if (p.cache_type_v.empty()) p.cache_type_v = p.config.cache_type_v;
        if (p.draft_cache_type_k.empty()) p.draft_cache_type_k = p.config.draft_cache_type_k;
        if (p.draft_cache_type_v.empty()) p.draft_cache_type_v = p.config.draft_cache_type_v;
        if (p.spec_type.empty()) p.spec_type = p.config.spec_type;
        if (p.spec_draft_n_max == 0) p.spec_draft_n_max = p.config.spec_draft_n_max;

        if (j.contains("metrics") && j["metrics"].is_object()) {
            const auto& mj = j["metrics"];
            p.metrics.ok = mj.value("ok", false);
            p.metrics.cold_decode_tok_s = mj.value("cold_decode_tok_s", 0.0);
            p.metrics.warm_decode_tok_s = mj.value("warm_decode_tok_s", 0.0);
            p.metrics.prompt_tok_s = mj.value("prompt_tok_s", 0.0);
            if (mj.contains("ttft_ms") && mj["ttft_ms"].is_number()) {
                p.metrics.ttft_ms = mj["ttft_ms"].get<double>();
                p.metrics.has_ttft = true;
            }
            if (mj.contains("ttft_ms_min") && mj["ttft_ms_min"].is_number()) {
                p.metrics.ttft_ms_min = mj["ttft_ms_min"].get<double>();
            }
            if (mj.contains("ttft_ms_max") && mj["ttft_ms_max"].is_number()) {
                p.metrics.ttft_ms_max = mj["ttft_ms_max"].get<double>();
            }
            if (mj.contains("total_time_s") && mj["total_time_s"].is_number()) {
                p.metrics.total_time_s = mj["total_time_s"].get<double>();
                p.metrics.has_total_time = true;
            }
            if (mj.contains("total_time_s_min") && mj["total_time_s_min"].is_number()) {
                p.metrics.total_time_s_min = mj["total_time_s_min"].get<double>();
            }
            if (mj.contains("total_time_s_max") && mj["total_time_s_max"].is_number()) {
                p.metrics.total_time_s_max = mj["total_time_s_max"].get<double>();
            }
            if (mj.contains("decode_tok_s_min") && mj["decode_tok_s_min"].is_number()) {
                p.metrics.decode_tok_s_min = mj["decode_tok_s_min"].get<double>();
            }
            if (mj.contains("decode_tok_s_max") && mj["decode_tok_s_max"].is_number()) {
                p.metrics.decode_tok_s_max = mj["decode_tok_s_max"].get<double>();
            }
            p.metrics.measured_input_tokens = mj.value("measured_input_tokens", 0ULL);
            p.metrics.qa_checked = mj.value("qa_checked", false);
            p.metrics.qa_passed = mj.value("qa_passed", true);
            p.metrics.vram_within_budget = mj.value("vram_within_budget", true);
            p.metrics.vram_used_mib = mj.value("vram_used_mib", 0);
            p.metrics.peak_ram_mib = mj.value("peak_ram_mib", 0);
            if (mj.contains("peak_vram_by_gpu_mib") && mj["peak_vram_by_gpu_mib"].is_array()) {
                for (const auto& v : mj["peak_vram_by_gpu_mib"]) {
                    if (v.is_number_integer()) {
                        p.metrics.peak_vram_by_gpu_mib.push_back(v.get<int>());
                    }
                }
            }
        }
        return p;
    } catch (const std::exception& e) {
        spdlog::warn("Failed to parse saved profile {}: {}", path.string(), e.what());
        return std::nullopt;
    }
}

std::string AutoTuner::save_profile(const std::string& profiles_dir,
                                    const SavedProfile& profile) {
    std::filesystem::create_directories(profiles_dir);
    const auto path = std::filesystem::path(profiles_dir) / (profile.profile_key + ".json");

    nlohmann::json devs_json = nlohmann::json::array();
    for (const auto& fp : profile.devices) {
        devs_json.push_back({
            {"uuid", fp.uuid},
            {"pci_bus_id", fp.pci_bus_id},
            {"name", fp.name},
            {"pcie_gen", fp.pcie_gen},
            {"pcie_width", fp.pcie_width},
        });
    }

    nlohmann::json j = {
        {"schema_version", 2},
        {"profile_key", profile.profile_key},
        {"model_path", profile.model_path},
        {"model_id", profile.model_id},
        {"model_arch", profile.model_arch},
        {"gpu_uuid", profile.gpu_uuid},
        {"devices", devs_json},
        {"llama_commit", profile.llama_commit},
        {"context_size", profile.context_size},
        {"goal", profile.goal},
        {"cache_type_k", profile.cache_type_k.empty() ? profile.config.cache_type_k : profile.cache_type_k},
        {"cache_type_v", profile.cache_type_v.empty() ? profile.config.cache_type_v : profile.cache_type_v},
        {"draft_cache_type_k", profile.draft_cache_type_k.empty() ? profile.config.draft_cache_type_k : profile.draft_cache_type_k},
        {"draft_cache_type_v", profile.draft_cache_type_v.empty() ? profile.config.draft_cache_type_v : profile.draft_cache_type_v},
        {"spec_type", profile.spec_type.empty() ? profile.config.spec_type : profile.spec_type},
        {"spec_draft_n_max", profile.spec_draft_n_max > 0 ? profile.spec_draft_n_max : profile.config.spec_draft_n_max},
        {"backend_patch_version", profile.backend_patch_version},
        {"measured_input_tokens", profile.measured_input_tokens > 0 ? profile.measured_input_tokens : profile.metrics.measured_input_tokens},
        {"runner_up_name", profile.runner_up_name},
        {"selection_reason", profile.selection_reason},
        {"config", profile.config.to_json()},
        {"metrics", {
            {"ok", profile.metrics.ok},
            {"cold_decode_tok_s", profile.metrics.cold_decode_tok_s},
            {"warm_decode_tok_s", profile.metrics.warm_decode_tok_s},
            {"prompt_tok_s", profile.metrics.prompt_tok_s},
            {"ttft_ms", profile.metrics.has_ttft ? nlohmann::json(profile.metrics.ttft_ms) : nlohmann::json(nullptr)},
            {"ttft_ms_min", profile.metrics.ttft_ms_max > 0.0 ? nlohmann::json(profile.metrics.ttft_ms_min) : nlohmann::json(nullptr)},
            {"ttft_ms_max", profile.metrics.ttft_ms_max > 0.0 ? nlohmann::json(profile.metrics.ttft_ms_max) : nlohmann::json(nullptr)},
            {"total_time_s", profile.metrics.has_total_time ? nlohmann::json(profile.metrics.total_time_s) : nlohmann::json(nullptr)},
            {"total_time_s_min", profile.metrics.total_time_s_max > 0.0 ? nlohmann::json(profile.metrics.total_time_s_min) : nlohmann::json(nullptr)},
            {"total_time_s_max", profile.metrics.total_time_s_max > 0.0 ? nlohmann::json(profile.metrics.total_time_s_max) : nlohmann::json(nullptr)},
            {"decode_tok_s_min", profile.metrics.decode_tok_s_max > 0.0 ? nlohmann::json(profile.metrics.decode_tok_s_min) : nlohmann::json(nullptr)},
            {"decode_tok_s_max", profile.metrics.decode_tok_s_max > 0.0 ? nlohmann::json(profile.metrics.decode_tok_s_max) : nlohmann::json(nullptr)},
            {"measured_input_tokens", profile.metrics.measured_input_tokens},
            {"qa_checked", profile.metrics.qa_checked},
            {"qa_passed", profile.metrics.qa_passed},
            {"vram_within_budget", profile.metrics.vram_within_budget},
            {"vram_used_mib", profile.metrics.vram_used_mib},
            {"peak_vram_by_gpu_mib", profile.metrics.peak_vram_by_gpu_mib},
            {"peak_ram_mib", profile.metrics.peak_ram_mib},
        }},
    };

    std::ofstream out(path);
    if (out.is_open()) {
        out << j.dump(2) << "\n";
    }
    return path.string();
}

TuneReport AutoTuner::tune_with_runner(const std::string& model_path,
                                       const model::ModelMetadata& meta,
                                       const std::vector<hardware::GpuInfo>& gpus,
                                       const hardware::CpuInfo& cpu,
                                       const TuneOptions& opts,
                                       CandidateRunnerFn runner) {
    if (!runner) {
        runner = run_e2e_candidate;
    }

    scheduler::PlannerOptions popts;
    popts.vram_reserve_mib = opts.vram_reserve_mib;
    const auto plan_res =
        scheduler::PlacementPlanner::plan(meta, gpus, cpu, opts.context_size, opts.goal, popts);
    const auto& candidates = plan_res.candidates;
    const std::string llama_commit = read_llama_commit(opts.results_dir);

    TuneReport report;
    SavedProfile& best = report.best;
    best.schema_version = 2;
    best.profile_key = make_profile_key(model_path, meta, gpus, opts.context_size, opts.goal, llama_commit);
    best.model_path = model_path;
    best.model_id = make_model_id(model_path, meta);
    best.model_arch = meta.architecture;
    best.gpu_uuid = gpus.empty() ? "cpu" : gpus.front().uuid;
    best.devices = build_canonical_fingerprints(gpus);
    best.llama_commit = llama_commit;
    best.context_size = opts.context_size;
    best.goal = opts.goal;

    if (candidates.empty()) {
        best.metrics.error_category = ErrorCategory::Oom;
        if (!plan_res.rejected.empty()) {
            best.metrics.error = "No valid placement candidates: " + plan_res.rejected.front().reason;
        } else {
            best.metrics.error = "No valid placement candidates generated";
        }
        report.attempt_log_path = write_attempt_journal(report, opts);
        return report;
    }

    best.config = candidates.front();
    best.cache_type_k = best.config.cache_type_k;
    best.cache_type_v = best.config.cache_type_v;
    if (opts.dry_run) {
        return report;
    }

    const int limit = std::min<int>(std::max(0, opts.max_candidates), static_cast<int>(candidates.size()));
    std::unordered_set<std::string> tried_signatures;
    int attempt_counter = 0;
    TuneMetrics last_failure;
    bool saw_failure = false;

    auto record_attempt = [&](const scheduler::PlacementConfig& cfg,
                              const TuneMetrics& m,
                              bool is_fallback) {
        TuneAttempt att;
        att.attempt_index = ++attempt_counter;
        att.candidate_name = cfg.name;
        att.is_oom_fallback = is_fallback;
        att.config_signature = cfg.canonical_signature();
        att.config = cfg;
        att.metrics = m;
        if (att.metrics.cache_type_k.empty()) att.metrics.cache_type_k = cfg.cache_type_k;
        if (att.metrics.cache_type_v.empty()) att.metrics.cache_type_v = cfg.cache_type_v;
        if (!m.ok) {
            att.eligible = false;
            att.reject_reason = m.error.empty() ? error_category_to_string(m.error_category) : m.error;
            last_failure = m;
            saw_failure = true;
        }
        report.attempts.push_back(std::move(att));
    };

    for (int i = 0; i < limit; ++i) {
        auto cfg = candidates[static_cast<std::size_t>(i)];
        const std::string sig = cfg.canonical_signature();
        if (!tried_signatures.insert(sig).second) {
            spdlog::info("Skipping duplicate candidate '{}'", cfg.name);
            continue;
        }

        const std::string tag = "tune_" + std::to_string(i + 1) + "_" + sanitize_id(cfg.name);
        auto m = runner(model_path, cfg, tag, opts);
        record_attempt(cfg, m, /*is_fallback=*/false);

        if (!m.ok && m.error_category == ErrorCategory::Oom) {
            scheduler::PlacementConfig cur_cfg = cfg;
            for (int retry = 0; retry < std::max(0, opts.max_oom_retries); ++retry) {
                auto fb = scheduler::PlacementPlanner::oom_fallback(cur_cfg);
                if (!fb) {
                    spdlog::warn("No further OOM fallback available after '{}'", cur_cfg.name);
                    break;
                }
                cur_cfg = *fb;
                const std::string fb_sig = cur_cfg.canonical_signature();
                if (!tried_signatures.insert(fb_sig).second) {
                    spdlog::info("Skipping duplicate OOM fallback '{}'", cur_cfg.name);
                    continue;
                }
                spdlog::warn("Confirmed OOM on candidate '{}'; trying fallback '{}' (retry {}/{})",
                             cfg.name, cur_cfg.name, retry + 1, opts.max_oom_retries);
                m = runner(model_path, cur_cfg, tag + "_oom_fb" + std::to_string(retry + 1), opts);
                record_attempt(cur_cfg, m, /*is_fallback=*/true);
                if (m.ok || m.error_category != ErrorCategory::Oom) {
                    break;
                }
            }
        } else if (!m.ok) {
            spdlog::warn("Candidate '{}' failed with category '{}' (not OOM); skipping memory fallback.",
                         cfg.name, error_category_to_string(m.error_category));
        }

        if (!m.ok && (m.error_category == ErrorCategory::PortInUse ||
                      m.error_category == ErrorCategory::ModelError)) {
            spdlog::error("Stopping tuning due to blocking error '{}': {}",
                          error_category_to_string(m.error_category), m.error);
            break;
        }
    }

    const auto sel = select_best(report.attempts, opts.goal, opts.required_workload_id, opts.min_kv_quality);
    report.selection_reason = sel.rationale;
    if (sel.runner_up_index >= 0) {
        report.runner_up_name = report.attempts[static_cast<std::size_t>(sel.runner_up_index)].candidate_name;
    }

    if (sel.winner_index < 0) {
        best.metrics.ok = false;
        best.metrics.error_category = saw_failure ? last_failure.error_category : ErrorCategory::Unknown;
        best.metrics.exit_code = saw_failure ? last_failure.exit_code : 1;
        best.metrics.error = "All " + std::to_string(report.attempts.size()) + " attempt(s) failed or ineligible (" +
                             sel.rationale + "); last=[" +
                             error_category_to_string(best.metrics.error_category) + "] " +
                             (saw_failure ? last_failure.error : "no candidate executed");
        report.attempt_log_path = write_attempt_journal(report, opts);
        return report;
    }

    const auto& winner = report.attempts[static_cast<std::size_t>(sel.winner_index)];
    best.config = winner.config;
    best.metrics = winner.metrics;
    best.cache_type_k = winner.config.cache_type_k;
    best.cache_type_v = winner.config.cache_type_v;
    best.draft_cache_type_k = winner.config.draft_cache_type_k;
    best.draft_cache_type_v = winner.config.draft_cache_type_v;
    best.spec_type = winner.config.spec_type;
    best.spec_draft_n_max = winner.config.spec_draft_n_max;
    best.measured_input_tokens = winner.metrics.measured_input_tokens;
    best.runner_up_name = report.runner_up_name;
    best.selection_reason = report.selection_reason;
    if (!winner.config.selected_gpu_uuids.empty()) {
        std::vector<hardware::GpuInfo> used_gpus;
        for (const auto& u : winner.config.selected_gpu_uuids) {
            for (const auto& g : gpus) {
                if (!u.empty() && g.uuid == u) {
                    used_gpus.push_back(g);
                    break;
                }
            }
        }
        if (!used_gpus.empty()) {
            best.devices = build_canonical_fingerprints(used_gpus);
            best.gpu_uuid = used_gpus.front().uuid;
        }
    }

    report.attempt_log_path = write_attempt_journal(report, opts);
    const auto saved_path = save_profile(opts.profiles_dir, best);
    spdlog::info("Saved winning profile to {} ({})", saved_path, report.selection_reason);
    return report;
}

SavedProfile AutoTuner::tune(const std::string& model_path,
                             const model::ModelMetadata& meta,
                             const std::vector<hardware::GpuInfo>& gpus,
                             const hardware::CpuInfo& cpu,
                             const TuneOptions& opts) {
    return tune_with_runner(model_path, meta, gpus, cpu, opts, nullptr).best;
}

} // namespace engine::optimizer
