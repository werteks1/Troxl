#pragma once

#include "engine/hardware/CPUDiscovery.hpp"
#include "engine/hardware/GPUDiscovery.hpp"
#include "engine/model/ModelInspector.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace engine::memory {

struct DeviceBudget {
    std::string device_name;
    std::uint64_t available_bytes = 0;
    std::uint64_t reserve_bytes = 0;
    std::uint64_t weights_bytes = 0;
    std::uint64_t kv_cache_bytes = 0;
    std::uint64_t recurrent_state_bytes = 0;
    std::uint64_t scratch_bytes = 0;

    std::uint64_t required_bytes() const;
    bool fits() const;
};

struct MemoryRequest {
    std::uint64_t context_size = 16384;
    std::uint32_t ubatch_size = 512;
    std::uint32_t batch_size = 2048;
    std::string cache_type_k = "q8_0";
    std::string cache_type_v = "q8_0";
    bool enable_mtp = false;
    bool use_moe_cache = true;
    int n_cpu_moe = 0;
    std::uint64_t moe_cache_bytes = 0; // 0 = auto-fit remaining VRAM
    std::uint64_t vram_reserve_bytes = 1024ULL * 1024ULL * 1024ULL; // 1024 MiB default margin
};

struct MemoryPlan {
    DeviceBudget gpu_budget;
    DeviceBudget ram_budget;
    std::uint64_t max_moe_cache_bytes = 0;
    int min_static_n_cpu_moe = 0;
    bool fits_vram = false;
    bool fits_ram = false;
    bool can_pin_dio = false;
};

class MemoryManager {
public:
    static double bytes_per_kv_element(const std::string& kv_type);
    static std::uint64_t estimate_kv_cache_bytes(const model::ModelMetadata& meta,
                                                 std::uint64_t context_size,
                                                 const std::string& type_k,
                                                 const std::string& type_v);
    static std::uint64_t estimate_recurrent_state_bytes(const model::ModelMetadata& meta);
    static std::uint64_t estimate_compute_scratch_bytes(const model::ModelMetadata& meta,
                                                        std::uint32_t ubatch_size,
                                                        std::uint64_t context_size,
                                                        bool enable_mtp);

    static MemoryPlan plan_single_gpu(const model::ModelMetadata& meta,
                                      const hardware::GpuInfo& gpu,
                                      const hardware::CpuInfo& cpu,
                                      const MemoryRequest& req);
};

} // namespace engine::memory
