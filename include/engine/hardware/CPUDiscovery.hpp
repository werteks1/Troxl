#pragma once

#include <cstdint>
#include <string>

namespace engine::hardware {

struct CpuInfo {
    bool available = false;
    std::string model_name;
    int physical_cores = 0;
    int logical_threads = 0;
    bool has_avx2 = false;
    bool has_avx512f = false;
    std::uint64_t mem_total_bytes = 0;
    std::uint64_t mem_available_bytes = 0;
    std::string note;
};

class CPUDiscovery {
public:
    static CpuInfo discover();
};

} // namespace engine::hardware
