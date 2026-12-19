#include "engine/optimizer/AutoTuner.hpp"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace engine::optimizer {

namespace {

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
    const int rc = std::system(cmd.str().c_str());

    const auto json_path = std::filesystem::path(opts.results_dir) / ("e2e_" + tag + ".json");
    if (rc != 0) {
        m.error = "E2E benchmark failed (process status " + std::to_string(rc) + "); see " + json_path.string();
        return m;
    }
    std::ifstream in(json_path);
    if (!in.is_open()) {
        m.error = "Missing E2E result JSON: " + json_path.string();
        return m;
    }

    try {
        const auto j = nlohmann::json::parse(in);
        if (j.value("status", "error") != "ok") {
            m.error = j.value("error", "benchmark failed");
            return m;
        }
        if (j.contains("vram_after_load") && j["vram_after_load"].is_object()) {
            m.vram_used_mib = j["vram_after_load"].value("used_mib", 0);
        }
        if (j.contains("runs") && j["runs"].is_array()) {
            for (const auto& r : j["runs"]) {
                const std::string rname = r.value("name", "");
                const double tg = r.value("server_decode_tok_s", r.value("decode_tok_s_client", 0.0));
                const double pp = r.value("server_prompt_tok_s", 0.0);
                if (rname.find("run1") != std::string::npos) {
                    m.cold_decode_tok_s = tg;
                    m.prompt_tok_s = pp;
                } else if (rname.find("run2") != std::string::npos) {
                    m.warm_decode_tok_s = tg;
                } else if (rname == "long_prompt") {
                    m.warm_decode_tok_s = tg;
                    m.prompt_tok_s = pp;
                }
            }
            if (m.warm_decode_tok_s == 0.0) {
                m.warm_decode_tok_s = m.cold_decode_tok_s;
            }
        }
        m.ok = (m.warm_decode_tok_s > 0.0);
    } catch (const std::exception& e) {
        m.error = std::string("Failed to parse E2E JSON: ") + e.what();
    }

    return m;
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

SavedProfile AutoTuner::tune(const std::string& model_path,
                             const model::ModelMetadata& meta,
                             const std::vector<hardware::GpuInfo>& gpus,
                             const hardware::CpuInfo& cpu,
                             const TuneOptions& opts) {
    const auto candidates =
        scheduler::PlacementPlanner::generate_candidates(meta, gpus, cpu, opts.context_size, opts.goal);

    SavedProfile best;
    best.profile_key = make_profile_key(model_path, meta, gpus, opts.context_size, opts.goal);
    best.model_path = model_path;
    best.model_arch = meta.architecture;
    best.gpu_uuid = gpus.empty() ? "cpu" : gpus.front().uuid;
    best.llama_commit = read_llama_commit(opts.results_dir);
    best.context_size = opts.context_size;
    best.goal = opts.goal;

    if (candidates.empty()) {
        best.metrics.error = "No valid placement candidates generated";
        return best;
    }

    best.config = candidates.front();
    if (opts.dry_run) {
        return best;
    }

    const int limit = std::min<int>(opts.max_candidates, static_cast<int>(candidates.size()));
    double best_score = -1.0;

    for (int i = 0; i < limit; ++i) {
        auto cfg = candidates[static_cast<std::size_t>(i)];
        const std::string tag = "tune_" + std::to_string(i + 1) + "_" + sanitize_id(cfg.name);
        auto m = run_e2e_candidate(model_path, cfg, tag, opts);

        if (!m.ok) {
            spdlog::warn("Candidate '{}' failed ({}); trying OOM fallback...", cfg.name, m.error);
            if (auto fb = scheduler::PlacementPlanner::oom_fallback(cfg)) {
                cfg = *fb;
                m = run_e2e_candidate(model_path, cfg, tag + "_fb", opts);
            }
        }

        if (m.ok) {
            const double score = m.warm_decode_tok_s;
            if (score > best_score) {
                best_score = score;
                best.config = cfg;
                best.metrics = m;
            }
        }
    }

    if (best.metrics.ok) {
        const auto saved_path = save_profile(opts.profiles_dir, best);
        spdlog::info("Saved winning profile to {}", saved_path);
    }
    return best;
}

} // namespace engine::optimizer
