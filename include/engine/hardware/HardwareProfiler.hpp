#pragma once

#include "engine/hardware/GPUDiscovery.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace engine::hardware {

struct TransferMetrics {
    int gpu_index = -1;
    std::string gpu_uuid;
    bool measured = false;
    double h2d_gbps = 0.0;
    double d2h_gbps = 0.0;
    double p2p_gbps = 0.0;
    bool p2p_supported = false;
    bool p2p_measured = false;
    double staged_gpu2gpu_gbps = 0.0;
    std::string p2p_note;
    double activation_latency_us = 0.0;
    double activation_batch512_us = 0.0;
};

struct PeerLinkMetrics {
    int src_index = -1;
    int dst_index = -1;
    std::string src_uuid;
    std::string dst_uuid;
    bool p2p_supported = false;
    bool measured = false;
    double bandwidth_gbps = 0.0;
    double activation_latency_us = 0.0;
    std::string note;
};

struct HardwareProfile {
    std::vector<TransferMetrics> gpu_transfers;
    std::vector<PeerLinkMetrics> peer_links;
};

class HardwareProfiler {
public:
    // Измерение реальной пропускной способности PCIe (H2D/D2H/P2P) и микросекундной задержки активаций через CUDA Events.
    TransferMetrics measure_transfers(int gpu_index) const;

    // Профилирование всех GPU и парных связей GPU<->GPU с корректной обработкой отсутствия P2P.
    HardwareProfile profile_all(const std::vector<GpuInfo>& gpus) const;
};

} // namespace engine::hardware
