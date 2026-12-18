#include "engine/monitor/SystemMonitor.hpp"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <set>
#include <sstream>

#if defined(ENGINE_HAS_CUDA) && ENGINE_HAS_CUDA
#include <nvml.h>
#endif

namespace engine::monitor {

namespace {

double round1(double v) {
    return std::round(v * 10.0) / 10.0;
}

bool read_proc_stat(CpuTicks& total_out, std::map<int, CpuTicks>& cores_out) {
    std::ifstream in("/proc/stat");
    if (!in.is_open()) {
        return false;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("cpu", 0) != 0) {
            continue;
        }
        std::istringstream iss(line);
        std::string label;
        iss >> label;
        std::uint64_t user = 0, nice = 0, sys = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
        iss >> user >> nice >> sys >> idle >> iowait >> irq >> softirq >> steal;
        CpuTicks t;
        t.idle = idle + iowait;
        t.total = user + nice + sys + idle + iowait + irq + softirq + steal;

        if (label == "cpu") {
            total_out = t;
        } else if (label.size() > 3) {
            try {
                const int id = std::stoi(label.substr(3));
                cores_out[id] = t;
            } catch (...) {
            }
        }
    }
    return true;
}

void read_proc_meminfo(SystemSnapshot& snap) {
    std::ifstream in("/proc/meminfo");
    if (!in.is_open()) {
        return;
    }
    std::uint64_t mem_total_kb = 0;
    std::uint64_t mem_avail_kb = 0;
    std::uint64_t mem_free_kb = 0;
    std::uint64_t buffers_kb = 0;
    std::uint64_t cached_kb = 0;
    std::uint64_t sreclaimable_kb = 0;
    std::uint64_t swap_total_kb = 0;
    std::uint64_t swap_free_kb = 0;
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream iss(line);
        std::string key;
        std::uint64_t val = 0;
        if (!(iss >> key >> val)) {
            continue;
        }
        if (key == "MemTotal:") mem_total_kb = val;
        else if (key == "MemAvailable:") mem_avail_kb = val;
        else if (key == "MemFree:") mem_free_kb = val;
        else if (key == "Buffers:") buffers_kb = val;
        else if (key == "Cached:") cached_kb = val;
        else if (key == "SReclaimable:") sreclaimable_kb = val;
        else if (key == "SwapTotal:") swap_total_kb = val;
        else if (key == "SwapFree:") swap_free_kb = val;
    }
    snap.ram_total_mib = mem_total_kb / 1024ULL;
    snap.ram_available_mib = mem_avail_kb / 1024ULL;
    snap.ram_free_mib = mem_free_kb / 1024ULL;
    snap.ram_cached_mib = (buffers_kb + cached_kb + sreclaimable_kb) / 1024ULL;
    snap.ram_used_mib = (mem_total_kb > mem_avail_kb) ? ((mem_total_kb - mem_avail_kb) / 1024ULL) : 0;
    snap.swap_total_mib = swap_total_kb / 1024ULL;
    snap.swap_used_mib = (swap_total_kb > swap_free_kb) ? ((swap_total_kb - swap_free_kb) / 1024ULL) : 0;
}

} // namespace

nlohmann::json SystemSnapshot::to_json() const {
    nlohmann::json cores_j = nlohmann::json::array();
    for (const auto& c : cores) {
        cores_j.push_back({
            {"id", c.cpu_id},
            {"physical", c.is_physical},
            {"usage_pct", round1(c.usage_pct)},
        });
    }

    nlohmann::json gpus_j = nlohmann::json::array();
    for (const auto& g : gpus) {
        gpus_j.push_back({
            {"index", g.index},
            {"name", g.name},
            {"uuid", g.uuid},
            {"temp_c", g.temp_c},
            {"power_w", round1(g.power_w)},
            {"power_limit_w", round1(g.power_limit_w)},
            {"gpu_util_pct", g.gpu_util_pct},
            {"mem_util_pct", g.mem_util_pct},
            {"vram_used_mib", g.vram_used_mib},
            {"vram_total_mib", g.vram_total_mib},
            {"pcie_gen", g.pcie_gen},
            {"pcie_width", g.pcie_width},
            {"pcie_rx_mbs", round1(g.pcie_rx_mbs)},
            {"pcie_tx_mbs", round1(g.pcie_tx_mbs)},
            {"sm_clock_mhz", g.sm_clock_mhz},
            {"mem_clock_mhz", g.mem_clock_mhz},
        });
    }

    return nlohmann::json{
        {"timestamp_ms", timestamp_ms},
        {"cpu", {
            {"available", cpu_available},
            {"model", cpu_model},
            {"total_pct", round1(cpu_total_pct)},
            {"cores", cores_j},
        }},
        {"memory", {
            {"ram_used_mib", ram_used_mib},
            {"ram_available_mib", ram_available_mib},
            {"ram_free_mib", ram_free_mib},
            {"ram_cached_mib", ram_cached_mib},
            {"ram_total_mib", ram_total_mib},
            {"swap_used_mib", swap_used_mib},
            {"swap_total_mib", swap_total_mib},
        }},
        {"gpus", gpus_j},
    };
}

double SystemMonitor::compute_usage_pct(const CpuTicks& prev, const CpuTicks& curr) {
    if (curr.total <= prev.total) {
        return 0.0;
    }
    const std::uint64_t d_total = curr.total - prev.total;
    const std::uint64_t d_idle = (curr.idle >= prev.idle) ? (curr.idle - prev.idle) : 0;
    const double busy = static_cast<double>(d_total > d_idle ? (d_total - d_idle) : 0);
    return std::clamp(100.0 * busy / static_cast<double>(d_total), 0.0, 100.0);
}

SystemMonitor::SystemMonitor() {
    cpu_info_ = hardware::CPUDiscovery::discover();
#if defined(ENGINE_HAS_CUDA) && ENGINE_HAS_CUDA
    if (nvmlInit_v2() == NVML_SUCCESS) {
        nvml_ready_ = true;
    } else {
        spdlog::warn("SystemMonitor: NVML init failed; GPU telemetry will be empty.");
    }
#endif
}

SystemMonitor::~SystemMonitor() {
#if defined(ENGINE_HAS_CUDA) && ENGINE_HAS_CUDA
    if (nvml_ready_) {
        nvmlShutdown();
    }
#endif
}

SystemSnapshot SystemMonitor::sample() {
    std::lock_guard<std::mutex> lock(mu_);
    SystemSnapshot snap;
    snap.timestamp_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
    snap.cpu_available = cpu_info_.available;
    snap.cpu_model = cpu_info_.model_name;

    std::set<int> phys_set(cpu_info_.physical_cpu_ids.begin(), cpu_info_.physical_cpu_ids.end());

    CpuTicks curr_total;
    std::map<int, CpuTicks> curr_cores;
    if (read_proc_stat(curr_total, curr_cores)) {
        snap.cpu_available = true;
        if (has_prev_ticks_) {
            snap.cpu_total_pct = compute_usage_pct(prev_total_ticks_, curr_total);
        }
        for (const auto& [cid, ticks] : curr_cores) {
            CoreLoad cl;
            cl.cpu_id = cid;
            cl.is_physical = phys_set.empty() ? true : (phys_set.count(cid) > 0);
            if (has_prev_ticks_) {
                if (auto it = prev_core_ticks_.find(cid); it != prev_core_ticks_.end()) {
                    cl.usage_pct = compute_usage_pct(it->second, ticks);
                }
            }
            snap.cores.push_back(cl);
        }
        prev_total_ticks_ = curr_total;
        prev_core_ticks_ = std::move(curr_cores);
        has_prev_ticks_ = true;
    }

    read_proc_meminfo(snap);

#if defined(ENGINE_HAS_CUDA) && ENGINE_HAS_CUDA
    if (nvml_ready_) {
        unsigned int count = 0;
        if (nvmlDeviceGetCount_v2(&count) == NVML_SUCCESS) {
            for (unsigned int i = 0; i < count; ++i) {
                nvmlDevice_t dev{};
                if (nvmlDeviceGetHandleByIndex_v2(i, &dev) != NVML_SUCCESS) {
                    continue;
                }
                GpuLiveMetrics gm;
                gm.index = static_cast<int>(i);

                char name_buf[96]{};
                if (nvmlDeviceGetName(dev, name_buf, sizeof(name_buf)) == NVML_SUCCESS) {
                    gm.name = name_buf;
                }
                char uuid_buf[96]{};
                if (nvmlDeviceGetUUID(dev, uuid_buf, sizeof(uuid_buf)) == NVML_SUCCESS) {
                    gm.uuid = uuid_buf;
                }
                unsigned int temp = 0;
                if (nvmlDeviceGetTemperature(dev, NVML_TEMPERATURE_GPU, &temp) == NVML_SUCCESS) {
                    gm.temp_c = static_cast<int>(temp);
                }
                unsigned int pwr_mw = 0;
                if (nvmlDeviceGetPowerUsage(dev, &pwr_mw) == NVML_SUCCESS) {
                    gm.power_w = static_cast<double>(pwr_mw) / 1000.0;
                }
                unsigned int pwr_lim_mw = 0;
                if (nvmlDeviceGetEnforcedPowerLimit(dev, &pwr_lim_mw) == NVML_SUCCESS) {
                    gm.power_limit_w = static_cast<double>(pwr_lim_mw) / 1000.0;
                }
                nvmlUtilization_t util{};
                if (nvmlDeviceGetUtilizationRates(dev, &util) == NVML_SUCCESS) {
                    gm.gpu_util_pct = static_cast<int>(util.gpu);
                    gm.mem_util_pct = static_cast<int>(util.memory);
                }
                nvmlMemory_t mem{};
                if (nvmlDeviceGetMemoryInfo(dev, &mem) == NVML_SUCCESS) {
                    gm.vram_used_mib = mem.used / (1024ULL * 1024ULL);
                    gm.vram_total_mib = mem.total / (1024ULL * 1024ULL);
                }
                unsigned int gen = 0, width = 0;
                if (nvmlDeviceGetCurrPcieLinkGeneration(dev, &gen) == NVML_SUCCESS) {
                    gm.pcie_gen = static_cast<int>(gen);
                }
                if (nvmlDeviceGetCurrPcieLinkWidth(dev, &width) == NVML_SUCCESS) {
                    gm.pcie_width = static_cast<int>(width);
                }
                unsigned int rx_kbs = 0, tx_kbs = 0;
                if (nvmlDeviceGetPcieThroughput(dev, NVML_PCIE_UTIL_RX_BYTES, &rx_kbs) == NVML_SUCCESS) {
                    gm.pcie_rx_mbs = static_cast<double>(rx_kbs) / 1024.0;
                }
                if (nvmlDeviceGetPcieThroughput(dev, NVML_PCIE_UTIL_TX_BYTES, &tx_kbs) == NVML_SUCCESS) {
                    gm.pcie_tx_mbs = static_cast<double>(tx_kbs) / 1024.0;
                }
                unsigned int sm_clk = 0, mem_clk = 0;
                if (nvmlDeviceGetClockInfo(dev, NVML_CLOCK_SM, &sm_clk) == NVML_SUCCESS) {
                    gm.sm_clock_mhz = static_cast<int>(sm_clk);
                }
                if (nvmlDeviceGetClockInfo(dev, NVML_CLOCK_MEM, &mem_clk) == NVML_SUCCESS) {
                    gm.mem_clock_mhz = static_cast<int>(mem_clk);
                }

                snap.gpus.push_back(std::move(gm));
            }
        }
    }
#endif

    return snap;
}

} // namespace engine::monitor
