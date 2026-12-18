#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace engine::hardware {

struct CpuInfo {
    bool available = false;
    std::string model_name;
    int physical_cores = 0;
    int logical_threads = 0;
    std::vector<int> physical_cpu_ids;
    std::vector<int> smt_cpu_ids;
    std::string physical_cpu_range;
    bool has_avx2 = false;
    bool has_avx512f = false;
    std::uint64_t mem_total_bytes = 0;
    std::uint64_t mem_available_bytes = 0;
    std::string note;
};

class CPUDiscovery {
public:
    static CpuInfo discover();
    static std::string format_cpu_list(const std::vector<int>& ids);
    static std::vector<int> parse_cpu_list(const std::string& spec);
};

} // namespace engine::hardware
