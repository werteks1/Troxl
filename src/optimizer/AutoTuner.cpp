#include "engine/optimizer/AutoTuner.hpp"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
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
            if (s.contains("prefill_tok_s_median") && s["prefill_tok_s_median"].is_number()) {
                m.prompt_tok_s = s["prefill_tok_s_median"].get<double>();
            }
            if (s.contains("ttft_ms_median") && s["ttft_ms_median"].is_number()) {
                m.ttft_ms = s["ttft_ms_median"].get<double>();
                m.has_ttft = true;
            }
            if (s.contains("total_time_s_median") && s["total_time_s_median"].is_number()) {
                m.total_time_s = s["total_time_s_median"].get<double>();
                m.has_total_time = true;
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
            {"total_time_s", a.metrics.has_total_time ? nlohmann::json(a.metrics.total_time_s) : nlohmann::json(nullptr)},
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

} // namespace

std::string AutoTuner::make_profile_key(const std::string& model_path,
                                        const model::ModelMetadata& meta,
                                        const std::vector<hardware::GpuInfo>& gpus,
                                        std::uint64_t context_size,
                                        const std::string& goal) {
    const std::string stem = std::filesystem::path(model_path).stem().string();
    const std::string arch = meta.architecture.empty() ? "unknown" : meta.architecture;
    std::string gpu_tag = "cpu";
    if (!gpus.empty()) {
        if (!gpus.front().uuid.empty()) {
            const auto& u = gpus.front().uuid;
            gpu_tag = u.size() > 12 ? u.substr(0, 12) : u;
        } else {
            gpu_tag = gpus.front().name;
        }
    }
    const std::string ctx_tag = std::to_string(context_size / 1024) + "k";
    return sanitize_id(arch + "_" + stem.substr(0, 28) + "_" + gpu_tag + "_" + ctx_tag + "_" + goal);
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
        p.profile_key = j.value("profile_key", profile_key);
        p.model_path = j.value("model_path", "");
        p.model_arch = j.value("model_arch", "");
        p.gpu_uuid = j.value("gpu_uuid", "");
        p.llama_commit = j.value("llama_commit", "");
        p.context_size = j.value("context_size", 16384ULL);
        p.goal = j.value("goal", "performance");
        if (j.contains("config")) {
            p.config = scheduler::PlacementConfig::from_json(j["config"]);
        }
        if (j.contains("metrics") && j["metrics"].is_object()) {
            const auto& mj = j["metrics"];
            p.metrics.ok = mj.value("ok", false);
            p.metrics.cold_decode_tok_s = mj.value("cold_decode_tok_s", 0.0);
            p.metrics.warm_decode_tok_s = mj.value("warm_decode_tok_s", 0.0);
            p.metrics.prompt_tok_s = mj.value("prompt_tok_s", 0.0);
            p.metrics.vram_used_mib = mj.value("vram_used_mib", 0);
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

    nlohmann::json j = {
        {"schema_version", 1},
        {"profile_key", profile.profile_key},
        {"model_path", profile.model_path},
        {"model_arch", profile.model_arch},
        {"gpu_uuid", profile.gpu_uuid},
        {"llama_commit", profile.llama_commit},
        {"context_size", profile.context_size},
        {"goal", profile.goal},
        {"config", profile.config.to_json()},
        {"metrics", {
            {"ok", profile.metrics.ok},
            {"cold_decode_tok_s", profile.metrics.cold_decode_tok_s},
            {"warm_decode_tok_s", profile.metrics.warm_decode_tok_s},
            {"prompt_tok_s", profile.metrics.prompt_tok_s},
            {"vram_used_mib", profile.metrics.vram_used_mib},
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

    TuneReport report;
    SavedProfile& best = report.best;
    best.profile_key = make_profile_key(model_path, meta, gpus, opts.context_size, opts.goal);
    best.model_path = model_path;
    best.model_arch = meta.architecture;
    best.gpu_uuid = gpus.empty() ? "cpu" : gpus.front().uuid;
    best.llama_commit = read_llama_commit(opts.results_dir);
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
    if (opts.dry_run) {
        return report;
    }

    const int limit = std::min<int>(std::max(0, opts.max_candidates), static_cast<int>(candidates.size()));
    std::unordered_set<std::string> tried_signatures;
    int attempt_counter = 0;
    double best_score = -1.0;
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
        if (m.ok && m.warm_decode_tok_s > 0.0) {
            att.eligible = true;
            att.score = m.warm_decode_tok_s;
            if (att.score > best_score) {
                best_score = att.score;
                best.config = cfg;
                best.metrics = m;
            }
        } else {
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

    if (!best.metrics.ok) {
        best.metrics.error_category = saw_failure ? last_failure.error_category : ErrorCategory::Unknown;
        best.metrics.exit_code = saw_failure ? last_failure.exit_code : 1;
        best.metrics.error = "All " + std::to_string(report.attempts.size()) + " attempt(s) failed; last=[" +
                             error_category_to_string(best.metrics.error_category) + "] " +
                             (saw_failure ? last_failure.error : "no candidate executed");
        report.attempt_log_path = write_attempt_journal(report, opts);
        return report;
    }

    report.attempt_log_path = write_attempt_journal(report, opts);
    const auto saved_path = save_profile(opts.profiles_dir, best);
    spdlog::info("Saved winning profile to {}", saved_path);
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
