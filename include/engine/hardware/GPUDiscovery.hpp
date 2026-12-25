#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace engine::hardware {

struct GpuInfo {
    int index = -1;
    std::string name;
    std::string uuid;
    std::string pci_bus_id;
    std::string backend_device_name;
    std::uint64_t total_vram_bytes = 0;
    std::uint64_t free_vram_bytes = 0;
    int sm_major = 0;
    int sm_minor = 0;
    int pcie_gen = 0;
    int pcie_width = 0;
    bool has_tensor_cores = false;
};

class GPUDiscovery {
public:
    static std::vector<GpuInfo> discover();
};

} // namespace engine::hardware
