#include "engine/hardware/CPUDiscovery.hpp"
#include "engine/memory/MemoryManager.hpp"
#include "engine/optimizer/AutoTuner.hpp"
#include "engine/scheduler/PlacementPlanner.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr std::uint64_t kMiB = 1024ULL * 1024ULL;
constexpr std::uint64_t kGiB = 1024ULL * 1024ULL * 1024ULL;

#define EXPECT_TRUE(cond)                                                              \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            std::cerr << "FAIL at line " << __LINE__ << ": " << #cond << "\n";         \
            return 1;                                                                  \
        }                                                                              \
    } while (0)

#define EXPECT_EQ(actual, expected)                                                    \
    do {                                                                               \
        if ((actual) != (expected)) {                                                  \
            std::cerr << "FAIL at line " << __LINE__ << ": expected " << (expected)    \
                      << ", got " << (actual) << "\n";                                 \
            return 1;                                                                  \
        }                                                                              \
    } while (0)

bool has_arg(const std::vector<std::string>& args, const std::string& needle) {
    return std::find(args.begin(), args.end(), needle) != args.end();
}

} // namespace

int main() {
    // 1. CPU list formatting / parsing
    EXPECT_EQ(engine::hardware::CPUDiscovery::format_cpu_list({1, 2, 3, 4, 5}), "1-5");
    EXPECT_EQ(engine::hardware::CPUDiscovery::format_cpu_list({0, 2, 4}), "0,2,4");
    const auto parsed = engine::hardware::CPUDiscovery::parse_cpu_list("0,6");
    EXPECT_EQ(parsed.size(), 2U);
    EXPECT_EQ(parsed[0], 0);
    EXPECT_EQ(parsed[1], 6);

    // 2. Synthetic Qwen4-35B-A3B + RTX 2060 SUPER (7.61 GiB) + Ryzen 5 7500F (6c/12t, 30 GiB RAM)
    engine::model::ModelMetadata meta;
    meta.architecture = "qwen4exp";
    meta.name = "Qwen4-35B-A3B";
    meta.block_count = 41;
    meta.full_attention_layers = 10;
    meta.ssm_layers = 30;
    meta.has_mtp = true;
    meta.mtp_layers = 1;
    meta.attention_head_count = 16;
    meta.attention_head_count_kv = 2;
    meta.head_dim_k = 384;
    meta.head_dim_v = 384;
    meta.expert_count = 256;
    meta.expert_used_count = 8;
    meta.trunk_tensor_bytes = 2362ULL * kMiB;
    meta.expert_tensor_bytes = 20400ULL * kMiB;
    meta.ple_tensor_bytes = 10730ULL * kMiB;
    meta.total_tensor_bytes = meta.trunk_tensor_bytes + meta.expert_tensor_bytes + meta.ple_tensor_bytes;

    engine::hardware::GpuInfo gpu;
    gpu.index = 0;
    gpu.name = "NVIDIA GeForce RTX 2060 SUPER";
    gpu.uuid = "GPU-af5e17e1-874d-8791-4460-c100728b4490";
    gpu.total_vram_bytes = 7796ULL * kMiB;
    gpu.free_vram_bytes = 7613ULL * kMiB;
    gpu.sm_major = 7;
    gpu.sm_minor = 5;
    gpu.has_tensor_cores = true;

    engine::hardware::CpuInfo cpu;
    cpu.available = true;
    cpu.physical_cores = 6;
    cpu.logical_threads = 12;
    cpu.physical_cpu_ids = {0, 1, 2, 3, 4, 5};
    cpu.smt_cpu_ids = {6, 7, 8, 9, 10, 11};
    cpu.physical_cpu_range = "0-5";
    cpu.mem_total_bytes = 31ULL * kGiB;
    cpu.mem_available_bytes = 29ULL * kGiB;

    // 3. Plan at 16K context
    const auto cands_16k =
        engine::scheduler::PlacementPlanner::generate_candidates(meta, {gpu}, cpu, 16384, "performance");
    EXPECT_TRUE(!cands_16k.empty());
    const auto& best_16k = cands_16k.front();
    EXPECT_EQ(best_16k.strategy, "moe_cache");
    EXPECT_EQ(best_16k.load_mode, "dio");
    EXPECT_EQ(best_16k.spec_type, "draft-mtp");
    EXPECT_EQ(best_16k.cpu_range, "1-5");
    EXPECT_EQ(best_16k.threads, 5);
    EXPECT_TRUE(best_16k.estimated_memory.fits_vram);
    EXPECT_TRUE(best_16k.estimated_memory.max_moe_cache_bytes >= 2500ULL * kMiB);

    const auto args = best_16k.to_llama_server_args();
    EXPECT_TRUE(has_arg(args, "-cmoe"));
    EXPECT_TRUE(has_arg(args, "--moe-cache-fit"));
    EXPECT_TRUE(has_arg(args, "--fit-target"));
    EXPECT_TRUE(has_arg(args, "512"));
    EXPECT_TRUE(has_arg(args, "--moe-cache-cpu-share"));
    EXPECT_TRUE(has_arg(args, "draft-mtp"));
    EXPECT_TRUE(has_arg(args, "1-5"));

    // At 256K, compare mixed and fully quantized KV before the q8 baseline.
    const auto cands_256k =
        engine::scheduler::PlacementPlanner::generate_candidates(meta, {gpu}, cpu, 262144, "long-context");
    EXPECT_TRUE(!cands_256k.empty());
    EXPECT_TRUE(cands_256k.size() >= 3);
    EXPECT_EQ(cands_256k.front().cache_type_v, "q4_0");
    EXPECT_EQ(cands_256k[0].cache_type_k, "q8_0");
    EXPECT_EQ(cands_256k[1].cache_type_k, "q4_0");
    EXPECT_EQ(cands_256k[1].cache_type_v, "q4_0");
    EXPECT_EQ(cands_256k[1].spec_type, "draft-mtp");
    EXPECT_TRUE(cands_256k[1].estimated_memory.max_moe_cache_bytes >
                cands_256k[0].estimated_memory.max_moe_cache_bytes);
    EXPECT_EQ(cands_256k[2].cache_type_k, "q8_0");
    EXPECT_EQ(cands_256k[2].cache_type_v, "q8_0");

    // 5. JSON round-trip & profile persistence
    const auto j = best_16k.to_json();
    const auto restored = engine::scheduler::PlacementConfig::from_json(j);
    EXPECT_EQ(restored.name, best_16k.name);
    EXPECT_EQ(restored.fit_target_mib, 512);
    EXPECT_EQ(restored.batch_size, 4096U);
    EXPECT_EQ(restored.cpu_range, best_16k.cpu_range);
    EXPECT_EQ(restored.spec_type, best_16k.spec_type);

    const auto tmp_dir = (std::filesystem::temp_directory_path() / "troxl_test_profiles").string();
    engine::optimizer::SavedProfile sp;
    sp.profile_key = engine::optimizer::AutoTuner::make_profile_key(
        "/models/Qwen4-35B-A3B.gguf", meta, {gpu}, 16384, "performance");
    sp.config = best_16k;
    sp.metrics.ok = true;
    sp.metrics.warm_decode_tok_s = 53.58;
    engine::optimizer::AutoTuner::save_profile(tmp_dir, sp);
    const auto loaded = engine::optimizer::AutoTuner::load_profile(tmp_dir, sp.profile_key);
    std::filesystem::remove_all(tmp_dir);
    EXPECT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->config.spec_type, "draft-mtp");

    std::cout << "test_planner PASSED\n";
    return 0;
}
