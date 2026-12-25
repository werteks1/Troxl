#pragma once

#include "engine/hardware/CPUDiscovery.hpp"
#include "engine/hardware/GPUDiscovery.hpp"
#include "engine/hardware/HardwareProfiler.hpp"
#include "engine/memory/MemoryManager.hpp"
#include "engine/model/ModelInspector.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace engine::scheduler {

struct PlacementConfig {
    std::string name;
    std::string strategy = "moe_cache"; // "moe_cache", "static_ncmoe", "full_gpu"
    int n_gpu_layers = 99;
    int n_cpu_moe = 0;
    bool cpu_moe_all = false;           // -cmoe
    int moe_cache_mib = 0;              // -1 = --moe-cache-fit, 0 = off, >0 = explicit MiB
    int fit_target_mib = 512;           // --fit-target MiB margin for --moe-cache-fit
    double moe_cache_cpu_share = 0.0;
    std::string load_mode = "auto";     // "dio" or "auto"
    std::uint64_t context_size = 16384;
    std::uint32_t ubatch_size = 512;
    std::uint32_t batch_size = 4096;
    int parallel = 1;
    std::string cache_type_k = "q8_0";
    std::string cache_type_v = "q8_0";
    std::string draft_cache_type_k; // empty = backend default (f16)
    std::string draft_cache_type_v;
    bool flash_attn = true;
    int threads = 5;
    int threads_batch = 6;
    std::string cpu_range;
    bool cpu_strict = false;
    std::string spec_type;              // e.g. "draft-mtp"
    int spec_draft_n_max = 2;

    // Multi-GPU selection and placement metadata
    std::string split_mode = "layer";
    std::string tensor_split;
    std::vector<std::string> selected_gpu_uuids;
    std::vector<std::string> selected_pci_bus_ids;
    std::vector<std::string> backend_devices; // e.g. {"CUDA0"} or {"CUDA1", "CUDA0"}
    int main_gpu = -1;                        // -mg index inside backend_devices
    bool is_multi_gpu = false;
    double estimated_transfer_overhead_ms = 0.0;
    std::string capacity_benefit_note;
    std::vector<std::string> override_tensors;

    memory::MemoryPlan estimated_memory;

    std::vector<std::string> to_llama_server_args() const;
    nlohmann::json to_json() const;
    std::string canonical_signature() const;
    static PlacementConfig from_json(const nlohmann::json& j);
};

struct PlannerOptions {
    std::uint64_t vram_reserve_mib = 0; // 0 = adaptive auto reserve
};

struct RejectedCandidate {
    std::string name;
    std::string reason;
    memory::MemoryPlan estimated_memory;
};

struct PlanResult {
    std::vector<PlacementConfig> candidates;
    std::vector<RejectedCandidate> rejected;
};

class PlacementPlanner {
public:
    static std::vector<hardware::GpuInfo> rank_gpus(
        const std::vector<hardware::GpuInfo>& gpus,
        const hardware::HardwareProfile* hw_profile = nullptr);

    static PlanResult plan(
        const model::ModelMetadata& meta,
        const std::vector<hardware::GpuInfo>& gpus,
        const hardware::CpuInfo& cpu,
        std::uint64_t context_size = 16384,
        const std::string& goal = "performance",
        const PlannerOptions& opts = {},
        const hardware::HardwareProfile* hw_profile = nullptr);

    static std::vector<PlacementConfig> generate_candidates(
        const model::ModelMetadata& meta,
        const std::vector<hardware::GpuInfo>& gpus,
        const hardware::CpuInfo& cpu,
        std::uint64_t context_size = 16384,
        const std::string& goal = "performance");

    static std::optional<PlacementConfig> oom_fallback(const PlacementConfig& failed_cfg);
};

} // namespace engine::scheduler
