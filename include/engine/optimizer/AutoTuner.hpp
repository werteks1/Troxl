#pragma once

#include "engine/scheduler/PlacementPlanner.hpp"
#include <string>

namespace engine::optimizer {

class AutoTuner {
public:
    // TODO (v0.4): отсев по памяти -> грубый поиск -> локальное уточнение, JSON-профили, сравнение с moe-cache-tune.py.
    scheduler::PlacementConfig tune(const std::string& model_path, const std::string& profile_name) const;
};

} // namespace engine::optimizer
