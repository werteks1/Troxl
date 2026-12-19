#pragma once

#include <cstdint>

namespace engine::hardware {

struct TransferMetrics {
    bool measured = false;
    double h2d_gbps = 0.0;
    double d2h_gbps = 0.0;
    double p2p_gbps = 0.0;
    double activation_latency_us = 0.0;
    double activation_batch512_us = 0.0;
};

class HardwareProfiler {
public:
    // Измерение реальной пропускной способности PCIe (H2D/D2H/P2P) и микросекундной задержки активаций через CUDA Events.
    TransferMetrics measure_transfers(int gpu_index) const;
};

} // namespace engine::hardware
