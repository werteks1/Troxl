#include "engine/optimizer/AutoTuner.hpp"

#include <spdlog/spdlog.h>

namespace engine::optimizer {

scheduler::PlacementConfig AutoTuner::tune(const std::string& model_path, const std::string& profile_name) const {
    spdlog::debug("AutoTuner::tune({}, {}) is not implemented yet (planned for v0.4).", model_path, profile_name);
    return scheduler::PlacementConfig{};
}

} // namespace engine::optimizer
