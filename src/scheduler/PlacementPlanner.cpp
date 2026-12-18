#include "engine/scheduler/PlacementPlanner.hpp"

#include <spdlog/spdlog.h>

namespace engine::scheduler {

std::vector<PlacementConfig> PlacementPlanner::generate_candidates() const {
    spdlog::debug("PlacementPlanner::generate_candidates() is not implemented yet (planned for v0.3).");
    return {};
}

} // namespace engine::scheduler
