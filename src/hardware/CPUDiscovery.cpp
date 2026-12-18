#include "engine/hardware/CPUDiscovery.hpp"

#include <algorithm>
#include <filesystem>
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

void discover_linux_topology(CpuInfo& info) {
    namespace fs = std::filesystem;
    const fs::path cpu_root("/sys/devices/system/cpu");
    if (!fs::exists(cpu_root)) {
        return;
    }

    std::set<std::vector<int>> sibling_groups;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(cpu_root, ec)) {
        const std::string name = entry.path().filename().string();
        if (name.rfind("cpu", 0) != 0 || name.size() <= 3) {
            continue;
        }
        bool all_digits = true;
        for (std::size_t i = 3; i < name.size(); ++i) {
            if (name[i] < '0' || name[i] > '9') {
                all_digits = false;
                break;
            }
        }
        if (!all_digits) {
            continue;
        }

        const fs::path siblings_path = entry.path() / "topology" / "thread_siblings_list";
        std::ifstream sib_file(siblings_path);
        if (!sib_file.is_open()) {
            continue;
        }
        std::string line;
        if (std::getline(sib_file, line)) {
            auto group = CPUDiscovery::parse_cpu_list(line);
            if (!group.empty()) {
                sibling_groups.insert(std::move(group));
            }
        }
    }

    if (sibling_groups.empty()) {
        return;
    }

    info.physical_cpu_ids.clear();
    info.smt_cpu_ids.clear();
    for (const auto& group : sibling_groups) {
        info.physical_cpu_ids.push_back(group.front());
        for (std::size_t i = 1; i < group.size(); ++i) {
            info.smt_cpu_ids.push_back(group[i]);
        }
    }
    std::sort(info.physical_cpu_ids.begin(), info.physical_cpu_ids.end());
    std::sort(info.smt_cpu_ids.begin(), info.smt_cpu_ids.end());
    info.physical_cores = static_cast<int>(info.physical_cpu_ids.size());
    info.physical_cpu_range = CPUDiscovery::format_cpu_list(info.physical_cpu_ids);
}

} // namespace

std::vector<int> CPUDiscovery::parse_cpu_list(const std::string& spec) {
    std::vector<int> ids;
    std::istringstream iss(trim(spec));
    std::string token;
    while (std::getline(iss, token, ',')) {
        token = trim(token);
        if (token.empty()) {
            continue;
        }
        const auto dash = token.find('-');
        try {
            if (dash == std::string::npos) {
                ids.push_back(std::stoi(token));
            } else {
                const int lo = std::stoi(token.substr(0, dash));
                const int hi = std::stoi(token.substr(dash + 1));
                for (int c = lo; c <= hi; ++c) {
                    ids.push_back(c);
                }
            }
        } catch (...) {
        }
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

std::string CPUDiscovery::format_cpu_list(const std::vector<int>& ids) {
    if (ids.empty()) {
        return {};
    }
    std::vector<int> sorted = ids;
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());

    std::ostringstream oss;
    std::size_t i = 0;
    while (i < sorted.size()) {
        if (i > 0) {
            oss << ",";
        }
        const int start = sorted[i];
        int end = start;
        while (i + 1 < sorted.size() && sorted[i + 1] == end + 1) {
            ++i;
            end = sorted[i];
        }
        if (end > start) {
            oss << start << "-" << end;
        } else {
            oss << start;
        }
        ++i;
    }
    return oss.str();
}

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

    discover_linux_topology(info);
    if (info.physical_cpu_ids.empty() && info.physical_cores > 0) {
        for (int c = 0; c < info.physical_cores; ++c) {
            info.physical_cpu_ids.push_back(c);
        }
        info.physical_cpu_range = format_cpu_list(info.physical_cpu_ids);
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
