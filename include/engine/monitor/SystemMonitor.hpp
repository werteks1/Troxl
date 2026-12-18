#pragma once

#include "engine/hardware/CPUDiscovery.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace engine::monitor {

struct CpuTicks {
    std::uint64_t idle = 0;
    std::uint64_t total = 0;
};

struct CoreLoad {
    int cpu_id = 0;
    bool is_physical = true;
    double usage_pct = 0.0;
};

struct GpuLiveMetrics {
    int index = 0;
    std::string name;
    std::string uuid;
    int temp_c = 0;
    double power_w = 0.0;
    double power_limit_w = 0.0;
    int gpu_util_pct = 0;
    int mem_util_pct = 0;
    std::uint64_t vram_used_mib = 0;
    std::uint64_t vram_total_mib = 0;
    int pcie_gen = 0;
    int pcie_width = 0;
    double pcie_rx_mbs = 0.0;
    double pcie_tx_mbs = 0.0;
    int sm_clock_mhz = 0;
    int mem_clock_mhz = 0;
};

struct SystemSnapshot {
    std::int64_t timestamp_ms = 0;
    bool cpu_available = false;
    std::string cpu_model;
    double cpu_total_pct = 0.0;
    std::vector<CoreLoad> cores;
    std::uint64_t ram_used_mib = 0;
    std::uint64_t ram_available_mib = 0;
    std::uint64_t ram_free_mib = 0;
    std::uint64_t ram_cached_mib = 0;
    std::uint64_t ram_total_mib = 0;
    std::uint64_t swap_used_mib = 0;
    std::uint64_t swap_total_mib = 0;
    std::vector<GpuLiveMetrics> gpus;

    nlohmann::json to_json() const;
};

class SystemMonitor {
public:
    SystemMonitor();
    ~SystemMonitor();

    SystemMonitor(const SystemMonitor&) = delete;
    SystemMonitor& operator=(const SystemMonitor&) = delete;

    // Собирает свежий срез метрик по требованию (ноль фоновых потоков в простое).
    SystemSnapshot sample();

    // Чистый хелпер для юнит-тестов
    static double compute_usage_pct(const CpuTicks& prev, const CpuTicks& curr);

private:
    hardware::CpuInfo cpu_info_;
    std::mutex mu_;
#if defined(ENGINE_HAS_CUDA) && ENGINE_HAS_CUDA
    bool nvml_ready_ = false;
#endif
    std::map<int, CpuTicks> prev_core_ticks_;
    CpuTicks prev_total_ticks_;
    bool has_prev_ticks_ = false;
};

} // namespace engine::monitor
