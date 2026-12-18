#include "engine/memory/MemoryManager.hpp"

#include <spdlog/spdlog.h>

namespace engine::memory {

bool DeviceBudget::fits() const {
    const std::uint64_t required = weights_bytes + kv_cache_bytes + recurrent_state_bytes + scratch_bytes + reserve_bytes;
    return required <= available_bytes;
}

std::vector<DeviceBudget> MemoryManager::compute_budgets() const {
    spdlog::debug("MemoryManager::compute_budgets() is not implemented yet (planned for v0.3).");
    return {};
}

} // namespace engine::memory
