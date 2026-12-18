#include "engine/hardware/HardwareProfiler.hpp"

#include <spdlog/spdlog.h>

namespace engine::hardware {

TransferMetrics HardwareProfiler::measure_transfers(int gpu_index) const {
    spdlog::debug("HardwareProfiler::measure_transfers({}) is not implemented yet (planned for v0.2).", gpu_index);
    return TransferMetrics{};
}

} // namespace engine::hardware
