#pragma once

#include <string>
#include <vector>

namespace engine::scheduler {

struct PlacementConfig {
    int n_gpu_layers = 99;
    int n_cpu_moe = 0;
    std::string split_mode = "layer";
    std::string tensor_split;
    std::vector<std::string> override_tensors;
    std::string cache_type_k = "q8_0";
    std::string cache_type_v = "q8_0";
    bool flash_attn = true;
    int threads = 6;
};

class PlacementPlanner {
public:
    // TODO (v0.3): генерация допустимых конфигураций с учётом бюджетов памяти и стоимости PCIe-передач.
    std::vector<PlacementConfig> generate_candidates() const;
};

} // namespace engine::scheduler
