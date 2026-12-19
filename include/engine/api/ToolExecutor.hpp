#pragma once

#include "engine/monitor/SystemMonitor.hpp"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <optional>
#include <string>

namespace engine::api {

class ToolExecutor {
public:
    static std::optional<std::filesystem::path> resolve_workspace_path(
        const std::string& workspace_dir,
        const std::string& rel_or_abs,
        std::string& err_out);

    static nlohmann::json tool_schemas_json(bool has_workspace);

    static nlohmann::json execute(
        const std::string& tool_name,
        const nlohmann::json& args,
        const std::string& workspace_dir,
        monitor::SystemMonitor* monitor = nullptr);
};

} // namespace engine::api
