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
#include <fstream>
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
        engine::hardware::HardwareProfile hw_profile;
        if (measure_pcie) {
            hw_profile = profiler.profile_all(gpus);
        }
        for (std::size_t idx = 0; idx < gpus.size(); ++idx) {
            const auto& g = gpus[idx];
            std::cout << "[GPU " << g.index << "] " << g.name << "\n"
                      << "  UUID:         " << g.uuid << "\n";
            if (!g.pci_bus_id.empty()) {
                std::cout << "  PCI Bus ID:   " << g.pci_bus_id << "\n";
            }
            std::cout << "  VRAM:         " << format_gib(g.free_vram_bytes) << " free / "
                      << format_gib(g.total_vram_bytes) << " total\n"
                      << "  Compute Cap:  SM " << g.sm_major << "." << g.sm_minor
                      << " (Tensor Cores: " << (g.has_tensor_cores ? "yes" : "no") << ")\n"
                      << "  PCIe Link:    Gen" << g.pcie_gen << " x" << g.pcie_width << "\n";
            if (measure_pcie && idx < hw_profile.gpu_transfers.size()) {
                const auto& tm = hw_profile.gpu_transfers[idx];
                if (tm.measured) {
                    std::cout << std::fixed << std::setprecision(2)
                              << "  PCIe Bench:   H2D=" << tm.h2d_gbps << " GB/s, "
                              << "D2H=" << tm.d2h_gbps << " GB/s";
                    if (tm.p2p_measured && tm.p2p_gbps > 0.0) {
                        std::cout << ", P2P=" << tm.p2p_gbps << " GB/s";
                    } else if (tm.staged_gpu2gpu_gbps > 0.0) {
                        std::cout << ", StagedGPU2GPU~" << tm.staged_gpu2gpu_gbps << " GB/s";
                    }
                    std::cout << "\n"
                              << std::fixed << std::setprecision(1)
                              << "  Act Latency:  b=1 " << tm.activation_latency_us << " us, "
                              << "b=512 " << tm.activation_batch512_us << " us\n";
                }
                if (!tm.p2p_note.empty()) {
                    std::cout << "  P2P Status:   " << tm.p2p_note << "\n";
                }
            }
        }
        if (measure_pcie && !hw_profile.peer_links.empty()) {
            std::cout << "\n=== GPU <-> GPU Peer Links ===\n";
            for (const auto& link : hw_profile.peer_links) {
                std::cout << "  GPU " << link.src_index << " -> GPU " << link.dst_index
                          << ": p2p=" << (link.p2p_supported ? "yes" : "no")
                          << ", bw=" << std::fixed << std::setprecision(2) << link.bandwidth_gbps << " GB/s"
                          << ", lat=" << std::setprecision(1) << link.activation_latency_us << " us"
                          << " (" << link.note << ")\n";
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
    if (!res.error.empty()) {
        std::cout << "Error:     " << res.error << "\n";
    }
    return res.ok() ? 0 : 1;
}

int cmd_plan(const std::string& model_path,
             std::uint64_t ctx,
             const std::string& profile_goal,
             std::uint64_t vram_reserve_mib,
             bool as_json) {
    try {
        const auto cpu = engine::hardware::CPUDiscovery::discover();
        const auto gpus = engine::hardware::GPUDiscovery::discover();
        const auto meta = engine::model::ModelInspector::inspect(model_path);
        engine::scheduler::PlannerOptions popts;
        popts.vram_reserve_mib = vram_reserve_mib;
        const auto plan_res =
            engine::scheduler::PlacementPlanner::plan(meta, gpus, cpu, ctx, profile_goal, popts);

        auto budget_to_json = [](const engine::memory::DeviceBudget& b) {
            return nlohmann::json{
                {"gpu_index", b.gpu_index},
                {"device_name", b.device_name},
                {"device_uuid", b.device_uuid},
                {"weights_mib", b.weights_bytes / (1024ULL * 1024ULL)},
                {"kv_mib", b.kv_cache_bytes / (1024ULL * 1024ULL)},
                {"indexer_mib", b.indexer_cache_bytes / (1024ULL * 1024ULL)},
                {"mtp_mib", b.mtp_cache_bytes / (1024ULL * 1024ULL)},
                {"ssm_mib", b.recurrent_state_bytes / (1024ULL * 1024ULL)},
                {"scratch_mib", b.scratch_bytes / (1024ULL * 1024ULL)},
                {"moe_cache_mib", b.moe_cache_bytes / (1024ULL * 1024ULL)},
                {"reserve_mib", b.reserve_bytes / (1024ULL * 1024ULL)},
                {"required_mib", (b.required_bytes() + (1024ULL * 1024ULL) - 1ULL) / (1024ULL * 1024ULL)},
                {"available_mib", b.available_bytes / (1024ULL * 1024ULL)},
                {"deficit_mib", (b.deficit_bytes() + (1024ULL * 1024ULL) - 1ULL) / (1024ULL * 1024ULL)},
                {"fits", b.fits()},
            };
        };

        if (as_json) {
            nlohmann::json cand_arr = nlohmann::json::array();
            for (const auto& c : plan_res.candidates) {
                nlohmann::json item = c.to_json();
                item["args"] = c.to_llama_server_args();
                item["est_kv_mib"] = c.estimated_memory.gpu_budget.kv_cache_bytes / (1024ULL * 1024ULL);
                item["est_ssm_mib"] = c.estimated_memory.gpu_budget.recurrent_state_bytes / (1024ULL * 1024ULL);
                item["est_scratch_mib"] = c.estimated_memory.gpu_budget.scratch_bytes / (1024ULL * 1024ULL);
                item["est_max_moe_cache_mib"] = c.estimated_memory.max_moe_cache_bytes / (1024ULL * 1024ULL);
                item["fits_vram"] = c.estimated_memory.fits_vram;
                item["fits_ram"] = c.estimated_memory.fits_ram;
                nlohmann::json gpus_j = nlohmann::json::array();
                for (const auto& b : c.estimated_memory.gpu_budgets) {
                    gpus_j.push_back(budget_to_json(b));
                }
                item["gpu_budgets"] = std::move(gpus_j);
                item["ram_budget"] = budget_to_json(c.estimated_memory.ram_budget);
                item["warnings"] = c.estimated_memory.warnings;
                cand_arr.push_back(std::move(item));
            }
            nlohmann::json rej_arr = nlohmann::json::array();
            for (const auto& r : plan_res.rejected) {
                nlohmann::json gpus_j = nlohmann::json::array();
                for (const auto& b : r.estimated_memory.gpu_budgets) {
                    gpus_j.push_back(budget_to_json(b));
                }
                rej_arr.push_back({
                    {"name", r.name},
                    {"reason", r.reason},
                    {"gpu_budgets", std::move(gpus_j)},
                    {"ram_budget", budget_to_json(r.estimated_memory.ram_budget)},
                });
            }
            nlohmann::json out = {
                {"context_size", ctx},
                {"goal", profile_goal},
                {"candidates", std::move(cand_arr)},
                {"rejected", std::move(rej_arr)},
            };
            std::cout << out.dump(2) << "\n";
            return plan_res.candidates.empty() ? 1 : 0;
        }

        std::cout << "=== Placement Plan (ctx=" << ctx << ", goal=" << profile_goal << ") ===\n";
        std::cout << "Model: " << meta.name << " (" << meta.architecture
                  << ", full_attn=" << meta.full_attention_layers
                  << ", ssm=" << meta.ssm_layers
                  << ", mtp=" << (meta.has_mtp ? "yes" : "no") << ")\n";
        for (std::size_t i = 0; i < plan_res.candidates.size(); ++i) {
            const auto& c = plan_res.candidates[i];
            const auto& mem = c.estimated_memory;
            std::cout << "\n[" << (i + 1) << "] " << c.name << " (" << c.strategy
                      << (c.is_multi_gpu ? ", multi-GPU" : "") << ")\n";
            if (!c.backend_devices.empty()) {
                std::cout << "  Devices:  " << join_args(c.backend_devices)
                          << (c.main_gpu >= 0 ? (" (main_gpu=" + std::to_string(c.main_gpu) + ")") : "") << "\n";
            }
            if (c.is_multi_gpu) {
                std::cout << "  Transfer: est. overhead " << std::fixed << std::setprecision(3)
                          << c.estimated_transfer_overhead_ms << " ms/token\n";
            }
            if (!c.capacity_benefit_note.empty()) {
                std::cout << "  Benefit:  " << c.capacity_benefit_note << "\n";
            }
            for (const auto& b : mem.gpu_budgets) {
                std::cout << "  " << b.format_breakdown() << "\n";
            }
            if (mem.gpu_budgets.empty()) {
                std::cout << "  " << mem.ram_budget.format_breakdown() << "\n";
            } else {
                std::cout << "  MaxMoECache=" << format_mib(mem.max_moe_cache_bytes)
                          << ", RAM weights=" << format_mib(mem.ram_budget.weights_bytes)
                          << ", fits_vram=" << (mem.fits_vram ? "yes" : "no")
                          << ", fits_ram=" << (mem.fits_ram ? "yes" : "no") << "\n";
            }
            for (const auto& w : mem.warnings) {
                std::cout << "  Warning:  " << w << "\n";
            }
            std::cout << "  Args:     " << join_args(c.to_llama_server_args()) << "\n";
        }
        if (!plan_res.rejected.empty()) {
            std::cout << "\n=== Rejected Candidates ===\n";
            for (const auto& r : plan_res.rejected) {
                std::cout << "  [X] " << r.name << ": " << r.reason << "\n";
                for (const auto& b : r.estimated_memory.gpu_budgets) {
                    std::cout << "      " << b.format_breakdown() << "\n";
                }
            }
        }
        if (plan_res.candidates.empty()) {
            spdlog::error("No feasible placement candidate for requested context {}", ctx);
            return 1;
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
        if (!report.runner_up_name.empty()) {
            std::cout << "Runner-up:   " << report.runner_up_name << "\n";
        }
        if (!report.selection_reason.empty()) {
            std::cout << "Rationale:   " << report.selection_reason << "\n";
        }
        if (opts.dry_run) {
            std::cout << "Dry-run:     yes (no benchmarks executed)\n";
        } else if (best.metrics.ok) {
            std::cout << (opts.prompt_file.empty() ? "Warm Decode: " : "Input Decode: ")
                      << std::fixed << std::setprecision(2)
                      << best.metrics.warm_decode_tok_s << " tok/s\n";
            if (opts.prompt_file.empty()) {
                std::cout << "Cold Decode: " << best.metrics.cold_decode_tok_s << " tok/s\n";
            }
            if (best.metrics.has_ttft) {
                std::cout << "TTFT:        " << std::setprecision(1) << best.metrics.ttft_ms << " ms\n";
            }
            if (best.metrics.has_total_time) {
                std::cout << "Total Time:  " << std::setprecision(3) << best.metrics.total_time_s << " s\n";
            }
            std::cout << std::setprecision(2) << "Prompt:      " << best.metrics.prompt_tok_s << " tok/s\n";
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
            std::uint64_t vram_reserve_mib,
            int port,
            bool dry_run) {
    try {
        const auto cpu = engine::hardware::CPUDiscovery::discover();
        const auto gpus = engine::hardware::GPUDiscovery::discover();
        const auto meta = engine::model::ModelInspector::inspect(model_path);

        std::string cur_commit;
        {
            std::ifstream cin("results/llama_commit.txt");
            if (cin.is_open() && std::getline(cin, cur_commit)) {
                while (!cur_commit.empty() && (cur_commit.back() == '\r' || cur_commit.back() == '\n' || cur_commit.back() == ' ')) {
                    cur_commit.pop_back();
                }
            }
        }
        const std::string key =
            engine::optimizer::AutoTuner::make_profile_key(model_path, meta, gpus, ctx, profile_goal, cur_commit);

        engine::scheduler::PlacementConfig cfg;
        bool has_plan = false;
        bool loaded_ok = false;
        if (auto saved = engine::optimizer::AutoTuner::load_profile(profiles_dir, key)) {
            const auto compat = engine::optimizer::AutoTuner::check_profile_compatibility(
                *saved, model_path, meta, gpus, cur_commit, ctx, profile_goal);
            if (compat.compatible) {
                std::cout << "Loaded saved profile: " << key
                          << " (warm=" << std::fixed << std::setprecision(2)
                          << saved->metrics.warm_decode_tok_s << " tok/s)\n";
                cfg = saved->config;
                loaded_ok = true;
            } else {
                spdlog::warn("Saved profile '{}' is incompatible and will be ignored:", key);
                for (const auto& mm : compat.mismatches) {
                    spdlog::warn("  - {}", mm);
                }
            }
        }
        if (!loaded_ok) {
            std::cout << "No compatible saved profile for key '" << key << "'; using PlacementPlanner top candidate.\n";
            engine::scheduler::PlannerOptions popts;
            popts.vram_reserve_mib = vram_reserve_mib;
            const auto plan_res =
                engine::scheduler::PlacementPlanner::plan(meta, gpus, cpu, ctx, profile_goal, popts);
            if (plan_res.candidates.empty()) {
                spdlog::error("PlacementPlanner produced no feasible candidates.");
                for (const auto& r : plan_res.rejected) {
                    spdlog::error("  Rejected {}: {}", r.name, r.reason);
                }
                return 1;
            }
            cfg = plan_res.candidates.front();
            has_plan = true;
        }

        if (!dry_run && !gpus.empty()) {
            const auto fresh_gpus = engine::hardware::GPUDiscovery::discover();
            engine::memory::MemoryPlan check_plan = cfg.estimated_memory;
            if (!has_plan) {
                engine::memory::MemoryRequest req;
                req.context_size = cfg.context_size;
                req.ubatch_size = cfg.ubatch_size;
                req.batch_size = cfg.batch_size;
                req.cache_type_k = cfg.cache_type_k;
                req.cache_type_v = cfg.cache_type_v;
                req.draft_cache_type_k = cfg.draft_cache_type_k.empty() ? "f16" : cfg.draft_cache_type_k;
                req.draft_cache_type_v = cfg.draft_cache_type_v.empty() ? "f16" : cfg.draft_cache_type_v;
                req.enable_mtp = !cfg.spec_type.empty();
                req.use_moe_cache = (cfg.strategy == "moe_cache");
                req.n_cpu_moe = cfg.n_cpu_moe;
                req.moe_cache_bytes = (cfg.moe_cache_mib > 0)
                                          ? static_cast<std::uint64_t>(cfg.moe_cache_mib) * 1024ULL * 1024ULL
                                          : 0ULL;
                req.vram_reserve_bytes = vram_reserve_mib > 0
                                             ? vram_reserve_mib * 1024ULL * 1024ULL
                                             : (cfg.fit_target_mib > 0
                                                    ? static_cast<std::uint64_t>(cfg.fit_target_mib) * 1024ULL * 1024ULL
                                                    : 0ULL);
                const auto ranked = engine::scheduler::PlacementPlanner::rank_gpus(fresh_gpus);
                check_plan = engine::memory::MemoryManager::plan_single_gpu(meta, ranked.front(), cpu, req);
            }
            const auto recheck = engine::memory::MemoryManager::recheck_before_launch(check_plan, fresh_gpus);
            if (!recheck.ok) {
                spdlog::error("Pre-launch memory check failed: {}", recheck.diagnostic);
                return 1;
            }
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
    std::uint64_t plan_vram_reserve_mib = 0;
    bool plan_json = false;
    auto* plan_sub = app.add_subcommand("plan", "Compute memory budgets and candidate llama-server configs");
    plan_sub->add_option("model", plan_model, "Path to GGUF model")->required();
    plan_sub->add_option("--ctx", plan_ctx, "Target context size (default: 16384)");
    plan_sub->add_option("--profile", plan_goal, "Goal: performance, long-context, balanced");
    plan_sub->add_option("--vram-reserve-mib", plan_vram_reserve_mib, "VRAM reserve margin in MiB (0 = adaptive auto)");
    plan_sub->add_flag("--json", plan_json, "Output as JSON");

    std::string tune_model;
    engine::optimizer::TuneOptions tune_opts;
    auto* tune_sub = app.add_subcommand("tune", "Benchmark candidate configs and save best JSON profile");
    tune_sub->add_option("model", tune_model, "Path to GGUF model")->required();
    tune_sub->add_option("--ctx", tune_opts.context_size, "Target context size (default: 16384)");
    tune_sub->add_option("--profile", tune_opts.goal, "Goal: performance, warm-decode, interactive, ttft, long-context, long-request, balanced");
    tune_sub->add_option("--min-kv-quality", tune_opts.min_kv_quality, "Minimum KV cache quality rank (0=any, 1=q4, 2=q8/q4, 3=q8, 4=f16)");
    tune_sub->add_option("--server-bin", tune_opts.server_bin, "Path to llama-server binary");
    tune_sub->add_option("--port", tune_opts.port, "Benchmark port (default: 8081)");
    auto* tune_prompt = tune_sub->add_option("--prompt-file", tune_opts.prompt_file, "Benchmark using this UTF-8 prompt file")
                            ->check(CLI::ExistingFile);
    tune_sub->add_option("--min-prompt-tokens", tune_opts.min_prompt_tokens, "Reject runs with fewer measured input tokens")
        ->needs(tune_prompt);
    tune_sub->add_option("--max-candidates", tune_opts.max_candidates, "Max candidates to benchmark (default: 2)");
    tune_sub->add_option("--vram-reserve-mib", tune_opts.vram_reserve_mib, "VRAM reserve margin in MiB (0 = adaptive auto)");
    tune_sub->add_flag("--dry-run", tune_opts.dry_run, "Print best candidate without running benchmarks");

    std::string run_model;
    std::uint64_t run_ctx = 16384;
    std::string run_goal = "performance";
    std::string run_server_bin = "external/llama.cpp/build/bin/llama-server";
    std::string run_profiles_dir = "configs/profiles";
    std::uint64_t run_vram_reserve_mib = 0;
    int run_port = 8081;
    bool run_dry = false;
    auto* run_sub = app.add_subcommand("run", "Launch llama-server using saved profile or planner");
    run_sub->add_option("model", run_model, "Path to GGUF model")->required();
    run_sub->add_option("--ctx", run_ctx, "Target context size (default: 16384)");
    run_sub->add_option("--profile", run_goal, "Goal: performance, long-context, balanced");
    run_sub->add_option("--server-bin", run_server_bin, "Path to llama-server binary");
    run_sub->add_option("--vram-reserve-mib", run_vram_reserve_mib, "VRAM reserve margin in MiB (0 = adaptive auto)");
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
    if (*plan_sub) return cmd_plan(plan_model, plan_ctx, plan_goal, plan_vram_reserve_mib, plan_json);
    if (*tune_sub) return cmd_tune(tune_model, tune_opts);
    if (*run_sub) return cmd_run(run_model, run_ctx, run_goal, run_server_bin, run_profiles_dir, run_vram_reserve_mib, run_port, run_dry);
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
