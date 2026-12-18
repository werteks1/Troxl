#include "engine/hardware/CPUDiscovery.hpp"

#include <fstream>
#include <set>
#include <sstream>
#include <thread>
#include <utility>

namespace engine::hardware {

namespace {

std::string trim(const std::string& s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        return {};
    }
    const auto last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

bool has_token(const std::string& flags_line, const std::string& token) {
    std::istringstream iss(flags_line);
    std::string word;
    while (iss >> word) {
        if (word == token) {
            return true;
        }
    }
    return false;
}

} // namespace

CpuInfo CPUDiscovery::discover() {
    CpuInfo info;
    info.logical_threads = static_cast<int>(std::thread::hardware_concurrency());

    std::ifstream cpuinfo("/proc/cpuinfo");
    if (!cpuinfo.is_open()) {
        info.available = false;
        info.note = "/proc/cpuinfo недоступен на этой ОС (ожидается Linux)";
        return info;
    }

    info.available = true;
    int processor_count = 0;
    int current_physical_id = 0;
    int current_core_id = -1;
    std::set<std::pair<int, int>> unique_cores;

    std::string line;
    while (std::getline(cpuinfo, line)) {
        if (line.empty()) {
            if (current_core_id >= 0) {
                unique_cores.emplace(current_physical_id, current_core_id);
            }
            current_physical_id = 0;
            current_core_id = -1;
            continue;
        }

        const auto colon = line.find(':');
        if (colon == std::string::npos) {
            continue;
        }

        const std::string key = trim(line.substr(0, colon));
        const std::string val = trim(line.substr(colon + 1));

        if (key == "processor") {
            ++processor_count;
        } else if (key == "model name" && info.model_name.empty()) {
            info.model_name = val;
        } else if (key == "physical id") {
            try {
                current_physical_id = std::stoi(val);
            } catch (...) {
            }
        } else if (key == "core id") {
            try {
                current_core_id = std::stoi(val);
            } catch (...) {
            }
        } else if (key == "flags") {
            if (has_token(val, "avx2")) {
                info.has_avx2 = true;
            }
            if (has_token(val, "avx512f")) {
                info.has_avx512f = true;
            }
        }
    }

    if (current_core_id >= 0) {
        unique_cores.emplace(current_physical_id, current_core_id);
    }

    if (processor_count > 0) {
        info.logical_threads = processor_count;
    }
    if (!unique_cores.empty()) {
        info.physical_cores = static_cast<int>(unique_cores.size());
    } else {
        info.physical_cores = info.logical_threads;
    }

    std::ifstream meminfo("/proc/meminfo");
    if (meminfo.is_open()) {
        while (std::getline(meminfo, line)) {
            if (line.rfind("MemTotal:", 0) == 0) {
                std::istringstream iss(line.substr(9));
                std::uint64_t kb = 0;
                if (iss >> kb) {
                    info.mem_total_bytes = kb * 1024ULL;
                }
            } else if (line.rfind("MemAvailable:", 0) == 0) {
                std::istringstream iss(line.substr(13));
                std::uint64_t kb = 0;
                if (iss >> kb) {
                    info.mem_available_bytes = kb * 1024ULL;
                }
            }
        }
    }

    return info;
}

} // namespace engine::hardware
