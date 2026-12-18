#include "engine/hardware/CPUDiscovery.hpp"
#include "engine/hardware/GPUDiscovery.hpp"
#include "engine/model/ModelInspector.hpp"
#include "engine/runner/BenchRunner.hpp"

#include <CLI/CLI.hpp>
#include <spdlog/spdlog.h>

#include <iomanip>
#include <iostream>
#include <string>

namespace {

std::string format_gib(std::uint64_t bytes) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2)
        << (static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0)) << " GiB";
    return oss.str();
}

int cmd_detect() {
    const auto cpu = engine::hardware::CPUDiscovery::discover();
    std::cout << "=== CPU & RAM ===\n";
    if (!cpu.available) {
        std::cout << "Status: " << cpu.note << "\n";
        std::cout << "Logical threads (std::thread): " << cpu.logical_threads << "\n";
    } else {
        std::cout << "Model:          " << cpu.model_name << "\n";
        std::cout << "Cores/Threads:  " << cpu.physical_cores << " / " << cpu.logical_threads << "\n";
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
        for (const auto& g : gpus) {
            std::cout << "[GPU " << g.index << "] " << g.name << "\n"
                      << "  UUID:         " << g.uuid << "\n"
                      << "  VRAM:         " << format_gib(g.free_vram_bytes) << " free / "
                      << format_gib(g.total_vram_bytes) << " total\n"
                      << "  Compute Cap:  SM " << g.sm_major << "." << g.sm_minor
                      << " (Tensor Cores: " << (g.has_tensor_cores ? "yes" : "no") << ")\n"
                      << "  PCIe Link:    Gen" << g.pcie_gen << " x" << g.pcie_width << "\n";
        }
    }
    return 0;
}

int cmd_inspect(const std::string& model_path, bool list_tensors) {
    try {
        const auto meta = engine::model::ModelInspector::inspect(model_path);
        std::cout << "=== GGUF Metadata ===\n";
        std::cout << "GGUF Version:   " << meta.gguf_version << "\n";
        std::cout << "Name:           " << (meta.name.empty() ? "(n/a)" : meta.name) << "\n";
        std::cout << "Architecture:   " << (meta.architecture.empty() ? "(n/a)" : meta.architecture) << "\n";
        std::cout << "Blocks:         " << meta.block_count << "\n";
        std::cout << "Context Length: " << meta.context_length << "\n";
        std::cout << "Embedding Len:  " << meta.embedding_length << "\n";
        std::cout << "Attn Heads:     " << meta.attention_head_count
                  << " (KV: " << meta.attention_head_count_kv << ")\n";
        std::cout << "MoE Experts:    " << meta.expert_count
                  << " (used: " << meta.expert_used_count << ")\n";

        if (!meta.extra_keys.empty()) {
            std::cout << "\n=== Hybrid / Attention / SSM Keys ===\n";
            for (const auto& [k, v] : meta.extra_keys) {
                std::cout << "  " << k << " = " << v << "\n";
            }
        }

        std::cout << "\n=== Tensors Summary ===\n";
        std::cout << "Total Tensors:  " << meta.tensor_count
                  << " (" << format_gib(meta.total_tensor_bytes) << ")\n";
        std::cout << "Expert Tensors (*_exps*): " << meta.expert_tensor_count
                  << " (" << format_gib(meta.expert_tensor_bytes) << ")\n";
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

} // namespace

int main(int argc, char** argv) {
    CLI::App app{"inference-engine CLI (v0.1)"};
    app.require_subcommand(1);

    auto* detect_sub = app.add_subcommand("detect", "Detect GPUs (CUDA/NVML), CPU, and RAM");

    std::string inspect_model;
    bool list_tensors = false;
    auto* inspect_sub = app.add_subcommand("inspect", "Inspect GGUF metadata and tensor layout");
    inspect_sub->add_option("model", inspect_model, "Path to GGUF model")->required();
    inspect_sub->add_flag("--tensors", list_tensors, "Print all tensors");

    std::string bench_model;
    std::string llama_bench_path = "external/llama.cpp/build/bin/llama-bench";
    std::string bench_args;
    auto* bench_sub = app.add_subcommand("bench", "Run llama-bench and parse JSON output");
    bench_sub->add_option("model", bench_model, "Path to GGUF model")->required();
    bench_sub->add_option("--llama-bench", llama_bench_path, "Path to llama-bench binary");
    bench_sub->add_option("--args", bench_args, "Extra arguments passed to llama-bench");

    CLI11_PARSE(app, argc, argv);

    if (*detect_sub) {
        return cmd_detect();
    }
    if (*inspect_sub) {
        return cmd_inspect(inspect_model, list_tensors);
    }
    if (*bench_sub) {
        return cmd_bench(bench_model, llama_bench_path, bench_args);
    }
    return 0;
}
