#include "engine/api/MonitorServer.hpp"
#include "engine/hardware/CPUDiscovery.hpp"
#include "engine/hardware/GPUDiscovery.hpp"
#include "engine/hardware/HardwareProfiler.hpp"
#include "engine/memory/MemoryManager.hpp"
#include "engine/model/ModelInspector.hpp"
#include "engine/optimizer/AutoTuner.hpp"
#include "engine/runner/BenchRunner.hpp"
#include "engine/scheduler/PlacementPlanner.hpp"

#include <CLI/CLI.hpp>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>

namespace {

std::string format_gib(std::uint64_t bytes) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2)
        << (static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0)) << " GiB";
    return oss.str();
}

std::string format_mib(std::uint64_t bytes) {
    std::ostringstream oss;
    oss << (bytes / (1024ULL * 1024ULL)) << " MiB";
    return oss.str();
}

std::string shell_quote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += "'";
    return out;
}

std::string join_args(const std::vector<std::string>& args) {
    std::ostringstream oss;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (i > 0) oss << " ";
        oss << args[i];
    }
    return oss.str();
}

int cmd_detect(bool measure_pcie) {
    const auto cpu = engine::hardware::CPUDiscovery::discover();
    std::cout << "=== CPU & RAM ===\n";
    if (!cpu.available) {
        std::cout << "Status: " << cpu.note << "\n";
        std::cout << "Logical threads (std::thread): " << cpu.logical_threads << "\n";
    } else {
        std::cout << "Model:          " << cpu.model_name << "\n";
        std::cout << "Cores/Threads:  " << cpu.physical_cores << " / " << cpu.logical_threads << "\n";
        if (!cpu.physical_cpu_range.empty()) {
            std::cout << "Physical CPUs:  " << cpu.physical_cpu_range;
            if (!cpu.smt_cpu_ids.empty()) {
                std::cout << " (SMT siblings: "
                          << engine::hardware::CPUDiscovery::format_cpu_list(cpu.smt_cpu_ids) << ")";
            }
            std::cout << "\n";
        }
        std::cout << "SIMD:           AVX2=" << (cpu.has_avx2 ? "yes" : "no")
                  << ", AVX-512F=" << (cpu.has_avx512f ? "yes" : "no") << "\n";
        std::cout << "RAM Total:      " << format_gib(cpu.mem_total_bytes) << "\n";
        std::cout << "RAM Available:  " << format_gib(cpu.mem_available_bytes) << "\n";
    }

    std::cout << "\n=== GPUs ===\n";
    const auto gpus = engine::hardware::GPUDiscovery::discover();
    if (gpus.empty()) {
        std::cout << "No CUDA GPUs detected.\n";
    } else {
        engine::hardware::HardwareProfiler profiler;
        for (const auto& g : gpus) {
            std::cout << "[GPU " << g.index << "] " << g.name << "\n"
                      << "  UUID:         " << g.uuid << "\n"
                      << "  VRAM:         " << format_gib(g.free_vram_bytes) << " free / "
                      << format_gib(g.total_vram_bytes) << " total\n"
                      << "  Compute Cap:  SM " << g.sm_major << "." << g.sm_minor
                      << " (Tensor Cores: " << (g.has_tensor_cores ? "yes" : "no") << ")\n"
                      << "  PCIe Link:    Gen" << g.pcie_gen << " x" << g.pcie_width << "\n";
            if (measure_pcie) {
                const auto tm = profiler.measure_transfers(g.index);
                if (tm.measured) {
                    std::cout << std::fixed << std::setprecision(2)
                              << "  PCIe Bench:   H2D=" << tm.h2d_gbps << " GB/s, "
                              << "D2H=" << tm.d2h_gbps << " GB/s";
                    if (tm.p2p_gbps > 0.0) {
                        std::cout << ", P2P=" << tm.p2p_gbps << " GB/s";
                    }
                    std::cout << "\n"
                              << std::fixed << std::setprecision(1)
                              << "  Act Latency:  b=1 " << tm.activation_latency_us << " us, "
                              << "b=512 " << tm.activation_batch512_us << " us\n";
                }
            }
        }
    }
    return 0;
}

int cmd_inspect(const std::string& model_path, bool list_tensors) {
    try {
        const auto meta = engine::model::ModelInspector::inspect(model_path);
        std::cout << "=== GGUF Metadata ===\n";
        std::cout << "GGUF Version:   " << meta.gguf_version << " (shards: " << meta.shard_count << ")\n";
        std::cout << "Name:           " << (meta.name.empty() ? "(n/a)" : meta.name) << "\n";
        std::cout << "Architecture:   " << (meta.architecture.empty() ? "(n/a)" : meta.architecture) << "\n";
        std::cout << "Blocks:         " << meta.block_count
                  << " (full_attn=" << meta.full_attention_layers
                  << ", ssm=" << meta.ssm_layers
                  << ", mtp=" << meta.mtp_layers << ")\n";
        std::cout << "Context Length: " << meta.context_length << "\n";
        std::cout << "Embedding Len:  " << meta.embedding_length << "\n";
        std::cout << "Attn Heads:     " << meta.attention_head_count
                  << " (KV: " << meta.attention_head_count_kv
                  << ", D_k=" << meta.head_dim_k
                  << ", D_v=" << meta.head_dim_v << ")\n";
        std::cout << "MoE Experts:    " << meta.expert_count
                  << " (used: " << meta.expert_used_count << ")\n";
        std::cout << "Built-in MTP:   " << (meta.has_mtp ? "yes" : "no") << "\n";

        if (!meta.extra_keys.empty()) {
            std::cout << "\n=== Hybrid / Attention / SSM / MTP Keys ===\n";
            for (const auto& [k, v] : meta.extra_keys) {
                std::cout << "  " << k << " = " << v << "\n";
            }
        }

        std::cout << "\n=== Tensors Summary ===\n";
        std::cout << "Total Tensors:  " << meta.tensor_count
                  << " (" << format_gib(meta.total_tensor_bytes) << ")\n";
        std::cout << "  Trunk/Dense:  " << format_gib(meta.trunk_tensor_bytes) << "\n";
        std::cout << "  MoE Experts:  " << format_gib(meta.expert_tensor_bytes)
                  << " (" << meta.expert_tensor_count << " tensors)\n";
        std::cout << "  PLE (CPU):    " << format_gib(meta.ple_tensor_bytes) << "\n";
        std::cout << "By GGML Type:\n";
        for (const auto& [tname, bytes] : meta.bytes_by_type) {
            std::cout << "  " << std::left << std::setw(10) << tname << format_gib(bytes) << "\n";
        }

        if (list_tensors) {
            std::cout << "\n=== Tensor List ===\n";
            for (const auto& t : meta.tensors) {
                std::cout << "  " << std::left << std::setw(42) << t.name
                          << std::setw(10) << t.type_name
                          << format_gib(t.size_bytes) << "\n";
            }
        }
        return 0;
    } catch (const std::exception& e) {
        spdlog::error("Inspect failed: {}", e.what());
        return 1;
    }
}

int cmd_bench(const std::string& model_path,
              const std::string& llama_bench_path,
              const std::string& extra_args) {
    const auto res = engine::runner::BenchRunner::run(model_path, llama_bench_path, extra_args);
    std::cout << "Exit code: " << res.exit_code << "\n";
    std::cout << "Saved to:  " << res.saved_json_path << "\n";
    if (!res.rows.empty()) {
        std::cout << "\n" << std::left << std::setw(14) << "Test"
                  << std::right << std::setw(12) << "avg t/s"
                  << std::setw(12) << "stddev\n";
        std::cout << std::string(38, '-') << "\n";
        for (const auto& r : res.rows) {
            std::cout << std::left << std::setw(14) << r.test_name
                      << std::right << std::fixed << std::setprecision(2)
                      << std::setw(12) << r.avg_ts
                      << std::setw(12) << r.stddev_ts << "\n";
        }
    }
    return res.exit_code == 0 ? 0 : 1;
}

int cmd_plan(const std::string& model_path,
             std::uint64_t ctx,
             const std::string& profile_goal,
             bool as_json) {
    try {
        const auto cpu = engine::hardware::CPUDiscovery::discover();
        const auto gpus = engine::hardware::GPUDiscovery::discover();
        const auto meta = engine::model::ModelInspector::inspect(model_path);
        const auto candidates =
            engine::scheduler::PlacementPlanner::generate_candidates(meta, gpus, cpu, ctx, profile_goal);

        if (as_json) {
            nlohmann::json out = nlohmann::json::array();
            for (const auto& c : candidates) {
                nlohmann::json item = c.to_json();
                item["args"] = c.to_llama_server_args();
                item["est_kv_mib"] = c.estimated_memory.gpu_budget.kv_cache_bytes / (1024ULL * 1024ULL);
                item["est_ssm_mib"] = c.estimated_memory.gpu_budget.recurrent_state_bytes / (1024ULL * 1024ULL);
                item["est_scratch_mib"] = c.estimated_memory.gpu_budget.scratch_bytes / (1024ULL * 1024ULL);
                item["est_max_moe_cache_mib"] = c.estimated_memory.max_moe_cache_bytes / (1024ULL * 1024ULL);
                item["fits_vram"] = c.estimated_memory.fits_vram;
                out.push_back(std::move(item));
            }
            std::cout << out.dump(2) << "\n";
            return 0;
        }

        std::cout << "=== Placement Plan (ctx=" << ctx << ", goal=" << profile_goal << ") ===\n";
        std::cout << "Model: " << meta.name << " (" << meta.architecture
                  << ", full_attn=" << meta.full_attention_layers
                  << ", ssm=" << meta.ssm_layers
                  << ", mtp=" << (meta.has_mtp ? "yes" : "no") << ")\n";
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            const auto& c = candidates[i];
            const auto& mem = c.estimated_memory;
            std::cout << "\n[" << (i + 1) << "] " << c.name << " (" << c.strategy << ")\n"
                      << "  Est VRAM: KV=" << format_mib(mem.gpu_budget.kv_cache_bytes)
                      << ", SSM=" << format_mib(mem.gpu_budget.recurrent_state_bytes)
                      << ", Scratch=" << format_mib(mem.gpu_budget.scratch_bytes)
                      << ", MaxMoECache=" << format_mib(mem.max_moe_cache_bytes)
                      << ", fits=" << (mem.fits_vram ? "yes" : "no") << "\n"
                      << "  Args:     " << join_args(c.to_llama_server_args()) << "\n";
        }
        return 0;
    } catch (const std::exception& e) {
        spdlog::error("Plan failed: {}", e.what());
        return 1;
    }
}

int cmd_tune(const std::string& model_path, const engine::optimizer::TuneOptions& opts) {
    try {
        const auto cpu = engine::hardware::CPUDiscovery::discover();
        const auto gpus = engine::hardware::GPUDiscovery::discover();
        const auto meta = engine::model::ModelInspector::inspect(model_path);

        const auto report = engine::optimizer::AutoTuner::tune_with_runner(model_path, meta, gpus, cpu, opts);
        const auto& best = report.best;
        std::cout << "=== AutoTuner Result ===\n";
        std::cout << "Profile Key: " << best.profile_key << "\n";
        std::cout << "Winner:      " << (best.metrics.ok || opts.dry_run ? best.config.name : "(none)")
                  << " (" << best.config.strategy << ")\n";
        if (opts.dry_run) {
            std::cout << "Dry-run:     yes (no benchmarks executed)\n";
        } else if (best.metrics.ok) {
            std::cout << (opts.prompt_file.empty() ? "Warm Decode: " : "Input Decode: ")
                      << std::fixed << std::setprecision(2)
                      << best.metrics.warm_decode_tok_s << " tok/s\n";
            if (opts.prompt_file.empty()) {
                std::cout << "Cold Decode: " << best.metrics.cold_decode_tok_s << " tok/s\n";
            }
            std::cout << "Prompt:      " << best.metrics.prompt_tok_s << " tok/s\n";
            std::cout << "VRAM Used:   " << best.metrics.vram_used_mib << " MiB\n";
        } else {
            std::cout << "Status:      FAILED ["
                      << engine::optimizer::error_category_to_string(best.metrics.error_category)
                      << ", exit=" << best.metrics.exit_code << "] "
                      << best.metrics.error << "\n";
        }
        if (!report.attempt_log_path.empty()) {
            std::cout << "Attempt Log: " << report.attempt_log_path << "\n";
        }
        std::cout << "Args:        " << join_args(best.config.to_llama_server_args()) << "\n";
        return (opts.dry_run || best.metrics.ok) ? 0 : 1;
    } catch (const std::exception& e) {
        spdlog::error("Tune failed: {}", e.what());
        return 1;
    }
}

int cmd_run(const std::string& model_path,
            std::uint64_t ctx,
            const std::string& profile_goal,
            const std::string& server_bin,
            const std::string& profiles_dir,
            int port,
            bool dry_run) {
    try {
        const auto cpu = engine::hardware::CPUDiscovery::discover();
        const auto gpus = engine::hardware::GPUDiscovery::discover();
        const auto meta = engine::model::ModelInspector::inspect(model_path);

        const std::string key =
            engine::optimizer::AutoTuner::make_profile_key(model_path, meta, gpus, ctx, profile_goal);

        engine::scheduler::PlacementConfig cfg;
        if (auto saved = engine::optimizer::AutoTuner::load_profile(profiles_dir, key)) {
            std::cout << "Loaded saved profile: " << key
                      << " (warm=" << std::fixed << std::setprecision(2)
                      << saved->metrics.warm_decode_tok_s << " tok/s)\n";
            cfg = saved->config;
        } else {
            std::cout << "No saved profile for key '" << key << "'; using PlacementPlanner top candidate.\n";
            const auto cands =
                engine::scheduler::PlacementPlanner::generate_candidates(meta, gpus, cpu, ctx, profile_goal);
            if (cands.empty()) {
                spdlog::error("PlacementPlanner produced no candidates.");
                return 1;
            }
            cfg = cands.front();
        }

        std::ostringstream cmd;
        cmd << shell_quote(server_bin)
            << " --host 0.0.0.0 --port " << port
            << " -m " << shell_quote(model_path);
        for (const auto& a : cfg.to_llama_server_args()) {
            cmd << " " << shell_quote(a);
        }

        std::cout << "Command: " << cmd.str() << "\n";
        if (dry_run) {
            return 0;
        }
        return std::system(cmd.str().c_str()) == 0 ? 0 : 1;
    } catch (const std::exception& e) {
        spdlog::error("Run failed: {}", e.what());
        return 1;
    }
}

} // namespace

int main(int argc, char** argv) {
    CLI::App app{"Troxl inference-engine CLI (v0.5)"};
    app.require_subcommand(1);

    bool detect_pcie = false;
    auto* detect_sub = app.add_subcommand("detect", "Detect GPUs (CUDA/NVML), CPU topology, and RAM");
    detect_sub->add_flag("--pcie", detect_pcie, "Measure PCIe H2D/D2H/P2P bandwidth and activation latency (CUDA Events)");

    std::string inspect_model;
    bool list_tensors = false;
    auto* inspect_sub = app.add_subcommand("inspect", "Inspect GGUF metadata, hybrid layers, MTP, and tensors");
    inspect_sub->add_option("model", inspect_model, "Path to GGUF model")->required();
    inspect_sub->add_flag("--tensors", list_tensors, "Print all tensors");

    std::string bench_model;
    std::string llama_bench_path = "external/llama.cpp/build/bin/llama-bench";
    std::string bench_args;
    auto* bench_sub = app.add_subcommand("bench", "Run llama-bench and parse JSON output");
    bench_sub->add_option("model", bench_model, "Path to GGUF model")->required();
    bench_sub->add_option("--llama-bench", llama_bench_path, "Path to llama-bench binary");
    bench_sub->add_option("--args", bench_args, "Extra arguments passed to llama-bench");

    std::string plan_model;
    std::uint64_t plan_ctx = 16384;
    std::string plan_goal = "performance";
    bool plan_json = false;
    auto* plan_sub = app.add_subcommand("plan", "Compute memory budgets and candidate llama-server configs");
    plan_sub->add_option("model", plan_model, "Path to GGUF model")->required();
    plan_sub->add_option("--ctx", plan_ctx, "Target context size (default: 16384)");
    plan_sub->add_option("--profile", plan_goal, "Goal: performance, long-context, balanced");
    plan_sub->add_flag("--json", plan_json, "Output as JSON");

    std::string tune_model;
    engine::optimizer::TuneOptions tune_opts;
    auto* tune_sub = app.add_subcommand("tune", "Benchmark candidate configs and save best JSON profile");
    tune_sub->add_option("model", tune_model, "Path to GGUF model")->required();
    tune_sub->add_option("--ctx", tune_opts.context_size, "Target context size (default: 16384)");
    tune_sub->add_option("--profile", tune_opts.goal, "Goal: performance, long-context, balanced");
    tune_sub->add_option("--server-bin", tune_opts.server_bin, "Path to llama-server binary");
    tune_sub->add_option("--port", tune_opts.port, "Benchmark port (default: 8081)");
    auto* tune_prompt = tune_sub->add_option("--prompt-file", tune_opts.prompt_file, "Benchmark using this UTF-8 prompt file")
                            ->check(CLI::ExistingFile);
    tune_sub->add_option("--min-prompt-tokens", tune_opts.min_prompt_tokens, "Reject runs with fewer measured input tokens")
        ->needs(tune_prompt);
    tune_sub->add_option("--max-candidates", tune_opts.max_candidates, "Max candidates to benchmark (default: 2)");
    tune_sub->add_flag("--dry-run", tune_opts.dry_run, "Print best candidate without running benchmarks");

    std::string run_model;
    std::uint64_t run_ctx = 16384;
    std::string run_goal = "performance";
    std::string run_server_bin = "external/llama.cpp/build/bin/llama-server";
    std::string run_profiles_dir = "configs/profiles";
    int run_port = 8081;
    bool run_dry = false;
    auto* run_sub = app.add_subcommand("run", "Launch llama-server using saved profile or planner");
    run_sub->add_option("model", run_model, "Path to GGUF model")->required();
    run_sub->add_option("--ctx", run_ctx, "Target context size (default: 16384)");
    run_sub->add_option("--profile", run_goal, "Goal: performance, long-context, balanced");
    run_sub->add_option("--server-bin", run_server_bin, "Path to llama-server binary");
    run_sub->add_option("--port", run_port, "Server port (default: 8081)");
    run_sub->add_flag("--dry-run", run_dry, "Print command without launching llama-server");

    engine::api::ServeOptions serve_opts;
    auto* serve_sub = app.add_subcommand("serve", "Start lightweight web monitor (SSE + NVML + /proc) and server control");
    serve_sub->add_option("--host", serve_opts.host, "Bind address (default: 0.0.0.0)");
    serve_sub->add_option("--port", serve_opts.port, "Monitor HTTP port (default: 8090)");
    serve_sub->add_option("--llama-port", serve_opts.llama_port, "Managed llama-server port (default: 8081)");
    serve_sub->add_option("--server-bin", serve_opts.server_bin, "Path to llama-server binary");
    serve_sub->add_option("--profiles-dir", serve_opts.profiles_dir, "Profiles directory (default: configs/profiles)");
    serve_sub->add_option("--workspace", serve_opts.default_workspace_dir, "Default workspace directory for agent tools");

    engine::api::ServeOptions worker_opts;
    worker_opts.host = "127.0.0.1";
    worker_opts.port = 8091;
    worker_opts.worker_only = true;
    auto* worker_sub = app.add_subcommand("worker", "Start local tool worker so a remote Troxl UI can safely access a workspace folder on this PC");
    worker_sub->add_option("--host", worker_opts.host, "Bind address (default: 127.0.0.1)");
    worker_sub->add_option("--port", worker_opts.port, "Worker HTTP port (default: 8091)");
    worker_sub->add_option("--workspace", worker_opts.default_workspace_dir, "Default workspace directory on this machine");

    CLI11_PARSE(app, argc, argv);

    if (*detect_sub) return cmd_detect(detect_pcie);
    if (*inspect_sub) return cmd_inspect(inspect_model, list_tensors);
    if (*bench_sub) return cmd_bench(bench_model, llama_bench_path, bench_args);
    if (*plan_sub) return cmd_plan(plan_model, plan_ctx, plan_goal, plan_json);
    if (*tune_sub) return cmd_tune(tune_model, tune_opts);
    if (*run_sub) return cmd_run(run_model, run_ctx, run_goal, run_server_bin, run_profiles_dir, run_port, run_dry);
    if (*serve_sub) {
        engine::api::MonitorServer server(serve_opts);
        return server.run();
    }
    if (*worker_sub) {
        engine::api::MonitorServer worker(worker_opts);
        return worker.run();
    }
    return 0;
}
