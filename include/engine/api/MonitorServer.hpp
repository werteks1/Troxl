#pragma once

#include "engine/monitor/SystemMonitor.hpp"

#include <atomic>
#include <mutex>
#include <string>

namespace engine::api {

struct ServeOptions {
    std::string host = "0.0.0.0";
    int port = 8090;
    int llama_port = 8081;
    std::string server_bin = "external/llama.cpp/build/bin/llama-server";
    std::string profiles_dir = "configs/profiles";
    std::string results_dir = "results";
    bool worker_only = false;
    std::string default_workspace_dir;
};

class MonitorServer {
public:
    explicit MonitorServer(ServeOptions opts);
    ~MonitorServer();

    int run();
    void stop_managed_server();

private:
    ServeOptions opts_;
    monitor::SystemMonitor monitor_;
    std::mutex proc_mu_;
    int managed_pid_ = -1;
    std::string active_profile_key_;
    std::string active_model_path_;
    std::string active_log_path_;
    std::atomic<bool> shutting_down_{false};

    std::mutex defaults_mu_;
    nlohmann::json api_defaults_ = nlohmann::json::object();
    bool apply_defaults_to_api_ = false;

    bool is_managed_running_locked();
    nlohmann::json managed_status_json();
    nlohmann::json list_profiles_json() const;
    std::string read_log_tail(std::size_t max_lines = 40) const;
    void load_api_defaults();
    void save_api_defaults_locked() const;
    std::string merge_api_defaults(const std::string& raw_body);
};

} // namespace engine::api
