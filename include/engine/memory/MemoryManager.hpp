#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace engine::memory {

struct DeviceBudget {
    std::string device_name;
    std::uint64_t available_bytes = 0;
    std::uint64_t reserve_bytes = 0;
    std::uint64_t weights_bytes = 0;
    std::uint64_t kv_cache_bytes = 0;
    std::uint64_t recurrent_state_bytes = 0;
    std::uint64_t scratch_bytes = 0;

    bool fits() const;
};

class MemoryManager {
public:
    // TODO (v0.3): расчёт бюджетов памяти по каждой GPU и RAM с учётом контекста и OOM fallback.
    std::vector<DeviceBudget> compute_budgets() const;
};

} // namespace engine::memory
