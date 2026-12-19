#include "engine/api/MonitorServer.hpp"
#include "engine/api/DashboardHtml.hpp"
#include "engine/api/ToolExecutor.hpp"
#include "engine/optimizer/AutoTuner.hpp"

#include <httplib.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace engine::api {

namespace {

int parse_moe_cache_mib_from_log(const std::string& log_path) {
    if (log_path.empty()) return 0;
    std::ifstream in(log_path);
    if (!in.is_open()) return 0;
    std::string line;
    int scanned = 0;
    while (std::getline(in, line) && scanned++ < 120) {
        const auto pos = line.find("--moe-cache-mib ");
        if (pos != std::string::npos) {
            try {
                return std::stoi(line.substr(pos + 16));
            } catch (...) {
            }
        }
    }
    return 0;
}

void set_cors_headers(httplib::Response& res) {
    res.set_header("Access-Control-Allow-Origin", "*");
    res.set_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
    res.set_header("Access-Control-Allow-Headers", "Content-Type, Authorization");
    res.set_header("Access-Control-Allow-Private-Network", "true");
}

} // namespace

MonitorServer::MonitorServer(ServeOptions opts) : opts_(std::move(opts)) {
    load_api_defaults();
}

MonitorServer::~MonitorServer() {
    shutting_down_.store(true);
    stop_managed_server();
}

bool MonitorServer::is_managed_running_locked() {
#ifndef _WIN32
    if (managed_pid_ <= 0) {
        return false;
    }
    int status = 0;
    const pid_t r = waitpid(managed_pid_, &status, WNOHANG);
    if (r == 0) {
        return true;
    }
    managed_pid_ = -1;
    return false;
#else
    return false;
#endif
}

void MonitorServer::stop_managed_server() {
#ifndef _WIN32
    std::lock_guard<std::mutex> lock(proc_mu_);
    if (!is_managed_running_locked()) {
        return;
    }
    const pid_t pid = managed_pid_;
    spdlog::info("Stopping managed llama-server (pid={})...", pid);
    kill(pid, SIGINT);
    for (int i = 0; i < 30; ++i) {
        int status = 0;
        if (waitpid(pid, &status, WNOHANG) != 0) {
            managed_pid_ = -1;
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    kill(pid, SIGKILL);
    int status = 0;
    waitpid(pid, &status, 0);
    managed_pid_ = -1;
#endif
}

nlohmann::json MonitorServer::managed_status_json() {
    std::lock_guard<std::mutex> lock(proc_mu_);
    const bool running = is_managed_running_locked();
    const int moe_mib = running ? parse_moe_cache_mib_from_log(active_log_path_) : 0;
    std::error_code ec;
    bool expert_prof_ready = false;
    if (std::filesystem::exists(opts_.profiles_dir, ec)) {
        for (const auto& e : std::filesystem::directory_iterator(opts_.profiles_dir, ec)) {
            if (e.path().extension() == ".bin") {
                expert_prof_ready = true;
                break;
            }
        }
    }
    return nlohmann::json{
        {"running", running},
        {"pid", running ? managed_pid_ : 0},
        {"port", opts_.llama_port},
        {"profile_key", active_profile_key_},
        {"model_path", active_model_path_},
        {"moe_cache_mib", moe_mib},
        {"expert_profile_ready", expert_prof_ready},
    };
}

nlohmann::json MonitorServer::list_profiles_json() const {
    namespace fs = std::filesystem;
    std::vector<optimizer::SavedProfile> profiles;
    std::error_code ec;
    if (fs::exists(opts_.profiles_dir, ec)) {
        for (const auto& entry : fs::directory_iterator(opts_.profiles_dir, ec)) {
            if (entry.path().extension() != ".json") {
                continue;
            }
            const std::string key = entry.path().stem().string();
            if (key == "chat_defaults") {
                continue;
            }
            if (auto p = optimizer::AutoTuner::load_profile(opts_.profiles_dir, key)) {
                if (!p->model_path.empty() && !p->profile_key.empty()) {
                    profiles.push_back(std::move(*p));
                }
            }
        }
    }
    std::sort(profiles.begin(), profiles.end(), [](const auto& a, const auto& b) {
        if (a.context_size != b.context_size) {
            return a.context_size < b.context_size;
        }
        return a.profile_key < b.profile_key;
    });

    nlohmann::json arr = nlohmann::json::array();
    for (const auto& p : profiles) {
        arr.push_back({
            {"profile_key", p.profile_key},
            {"model_arch", p.model_arch},
            {"context_size", p.context_size},
            {"goal", p.goal},
            {"cache_type_k", p.config.cache_type_k},
            {"cache_type_v", p.config.cache_type_v},
            {"warm_decode_tok_s", p.metrics.warm_decode_tok_s},
            {"vram_used_mib", p.metrics.vram_used_mib},
        });
    }
    return arr;
}

std::string MonitorServer::read_log_tail(std::size_t max_lines) const {
    const std::string path =
        active_log_path_.empty()
            ? (std::filesystem::path(opts_.results_dir) / "serve_llama.log").string()
            : active_log_path_;
    std::ifstream in(path);
    if (!in.is_open()) {
        return {};
    }
    std::deque<std::string> lines;
    std::string line;
    while (std::getline(in, line)) {
        lines.push_back(std::move(line));
        if (lines.size() > max_lines) {
            lines.pop_front();
        }
    }
    std::string out;
    for (const auto& l : lines) {
        out += l;
        out += "\n";
    }
    return out;
}

void MonitorServer::load_api_defaults() {
    std::lock_guard<std::mutex> lock(defaults_mu_);
    const auto path = std::filesystem::path(opts_.profiles_dir) / "chat_defaults.json";
    std::ifstream in(path);
    if (!in.is_open()) {
        return;
    }
    try {
        auto j = nlohmann::json::parse(in);
        apply_defaults_to_api_ = j.value("apply_to_api_clients", false);
        if (j.contains("defaults") && j["defaults"].is_object()) {
            api_defaults_ = j["defaults"];
        }
    } catch (...) {
    }
}

void MonitorServer::save_api_defaults_locked() const {
    std::error_code ec;
    std::filesystem::create_directories(opts_.profiles_dir, ec);
    const auto path = std::filesystem::path(opts_.profiles_dir) / "chat_defaults.json";
    std::ofstream out(path);
    if (!out.is_open()) {
        return;
    }
    nlohmann::json j = {
        {"apply_to_api_clients", apply_defaults_to_api_},
        {"defaults", api_defaults_},
    };
    out << j.dump(2);
}

std::string MonitorServer::merge_api_defaults(const std::string& raw_body) {
    std::lock_guard<std::mutex> lock(defaults_mu_);
    if (!apply_defaults_to_api_ || !api_defaults_.is_object() || api_defaults_.empty()) {
        return raw_body;
    }
    try {
        auto req = nlohmann::json::parse(raw_body);
        if (!req.is_object()) {
            return raw_body;
        }
        static const char* kMergeKeys[] = {
            "temperature", "top_p", "top_k", "max_tokens", "seed",
            "reasoning_effort", "reasoning_budget_tokens"
        };
        for (const char* k : kMergeKeys) {
            if (!req.contains(k) && api_defaults_.contains(k) && !api_defaults_[k].is_null()) {
                req[k] = api_defaults_[k];
            }
        }
        if (api_defaults_.contains("chat_template_kwargs") && api_defaults_["chat_template_kwargs"].is_object()) {
            if (!req.contains("chat_template_kwargs") || !req["chat_template_kwargs"].is_object()) {
                req["chat_template_kwargs"] = api_defaults_["chat_template_kwargs"];
            } else {
                for (auto& [k, v] : api_defaults_["chat_template_kwargs"].items()) {
                    if (!req["chat_template_kwargs"].contains(k)) {
                        req["chat_template_kwargs"][k] = v;
                    }
                }
            }
        }
        return req.dump();
    } catch (...) {
        return raw_body;
    }
}

int MonitorServer::run() {
    httplib::Server svr;

    svr.set_post_routing_handler([](const httplib::Request&, httplib::Response& res) {
        set_cors_headers(res);
    });

    svr.Options(R"(.*)", [](const httplib::Request&, httplib::Response& res) {
        res.status = 204;
    });

    svr.Get("/health", [this](const httplib::Request&, httplib::Response& res) {
        res.set_content(nlohmann::json{
            {"ok", true},
            {"mode", opts_.worker_only ? "worker" : "server"},
            {"default_workspace", opts_.default_workspace_dir},
        }.dump(), "application/json");
    });

    svr.Get("/api/tools", [this](const httplib::Request&, httplib::Response& res) {
        res.set_content(nlohmann::json{
            {"ok", true},
            {"default_workspace", opts_.default_workspace_dir},
            {"tools", ToolExecutor::tool_schemas_json(true)},
        }.dump(), "application/json");
    });

    svr.Post("/api/tools/execute", [this](const httplib::Request& req, httplib::Response& res) {
        try {
            const auto body = nlohmann::json::parse(req.body);
            const std::string tool = body.value("tool", "");
            const auto args = body.contains("arguments") && body["arguments"].is_object()
                                  ? body["arguments"]
                                  : nlohmann::json::object();
            std::string ws = body.value("workspace_dir", "");
            if (ws.empty()) {
                ws = opts_.default_workspace_dir;
            }
            res.set_content(ToolExecutor::execute(tool, args, ws, &monitor_).dump(), "application/json");
        } catch (...) {
            res.status = 400;
            res.set_content(R"({"ok":false,"output":"Invalid JSON body"})", "application/json");
        }
    });

    svr.Post("/api/tools/check_code", [this](const httplib::Request& req, httplib::Response& res) {
        try {
            const auto body = nlohmann::json::parse(req.body);
            res.set_content(ToolExecutor::execute("check_code", body, "", &monitor_).dump(), "application/json");
        } catch (...) {
            res.status = 400;
            res.set_content(R"({"ok":false,"output":"Invalid JSON body"})", "application/json");
        }
    });

    svr.Get("/api/metrics", [this](const httplib::Request&, httplib::Response& res) {
        auto j = monitor_.sample().to_json();
        j["server"] = managed_status_json();
        res.set_content(j.dump(), "application/json");
    });

    if (opts_.worker_only) {
        spdlog::info("Troxl local tool worker listening on http://{}:{} (workspace={})",
                     opts_.host, opts_.port, opts_.default_workspace_dir.empty() ? "(from client)" : opts_.default_workspace_dir);
        if (!svr.listen(opts_.host, opts_.port)) {
            spdlog::error("Failed to bind {}:{}", opts_.host, opts_.port);
            return 1;
        }
        return 0;
    }

    svr.Get("/", [](const httplib::Request&, httplib::Response& res) {
        static const std::string kHtml = build_dashboard_html();
        res.set_content(kHtml, "text/html; charset=utf-8");
    });

    svr.Get("/api/stream", [this](const httplib::Request&, httplib::Response& res) {
        res.set_header("Cache-Control", "no-cache");
        res.set_header("Connection", "keep-alive");
        res.set_chunked_content_provider(
            "text/event-stream",
            [this](std::size_t /*offset*/, httplib::DataSink& sink) {
                if (shutting_down_.load() || !sink.is_writable()) {
                    return false;
                }
                auto j = monitor_.sample().to_json();
                j["server"] = managed_status_json();
                const std::string msg = "data: " + j.dump() + "\n\n";
                if (!sink.write(msg.data(), msg.size())) {
                    return false;
                }
                std::this_thread::sleep_for(std::chrono::seconds(1));
                return true;
            });
    });

    svr.Get("/api/profiles", [this](const httplib::Request&, httplib::Response& res) {
        res.set_content(list_profiles_json().dump(), "application/json");
    });

    svr.Get("/api/chat/defaults", [this](const httplib::Request&, httplib::Response& res) {
        std::lock_guard<std::mutex> lock(defaults_mu_);
        res.set_content(nlohmann::json{
            {"apply_to_api_clients", apply_defaults_to_api_},
            {"defaults", api_defaults_},
        }.dump(), "application/json");
    });

    svr.Post("/api/chat/defaults", [this](const httplib::Request& req, httplib::Response& res) {
        try {
            const auto body = nlohmann::json::parse(req.body);
            std::lock_guard<std::mutex> lock(defaults_mu_);
            if (body.contains("apply_to_api_clients") && body["apply_to_api_clients"].is_boolean()) {
                apply_defaults_to_api_ = body["apply_to_api_clients"].get<bool>();
            }
            if (body.contains("defaults") && body["defaults"].is_object()) {
                api_defaults_ = body["defaults"];
            }
            save_api_defaults_locked();
            res.set_content(nlohmann::json{
                {"ok", true},
                {"apply_to_api_clients", apply_defaults_to_api_},
                {"defaults", api_defaults_},
            }.dump(), "application/json");
        } catch (...) {
            res.status = 400;
            res.set_content(R"({"ok":false,"error":"Invalid JSON"})", "application/json");
        }
    });

    svr.Get("/v1/models", [this](const httplib::Request&, httplib::Response& res) {
        httplib::Client cli("127.0.0.1", opts_.llama_port);
        cli.set_connection_timeout(2, 0);
        cli.set_read_timeout(5, 0);
        if (auto r = cli.Get("/v1/models")) {
            res.status = r->status;
            res.set_content(r->body, "application/json");
        } else {
            res.status = 503;
            res.set_content(R"({"error":"llama-server unavailable"})", "application/json");
        }
    });

    svr.Post("/v1/chat/completions", [this](const httplib::Request& req, httplib::Response& res) {
        const std::string merged_body = merge_api_defaults(req.body);
        const int llama_port = opts_.llama_port;
        bool is_stream = false;
        try {
            const auto parsed = nlohmann::json::parse(merged_body);
            is_stream = parsed.value("stream", false);
        } catch (...) {
        }

        if (is_stream) {
            res.set_header("Cache-Control", "no-cache");
            res.set_chunked_content_provider(
                "text/event-stream",
                [merged_body, llama_port](std::size_t /*offset*/, httplib::DataSink& sink) {
                    httplib::Client cli("127.0.0.1", llama_port);
                    cli.set_connection_timeout(5, 0);
                    cli.set_read_timeout(1800, 0);
                    httplib::Request up_req;
                    up_req.method = "POST";
                    up_req.path = "/v1/chat/completions";
                    up_req.body = merged_body;
                    up_req.set_header("Content-Type", "application/json");
                    up_req.content_receiver = [&sink](const char* data, std::size_t len, std::uint64_t, std::uint64_t) {
                        return sink.is_writable() && sink.write(data, len);
                    };
                    cli.send(up_req);
                    sink.done();
                    return false;
                });
        } else {
            httplib::Client cli("127.0.0.1", llama_port);
            cli.set_connection_timeout(5, 0);
            cli.set_read_timeout(1800, 0);
            if (auto r = cli.Post("/v1/chat/completions", merged_body, "application/json")) {
                res.status = r->status;
                res.set_content(r->body, "application/json");
            } else {
                res.status = 503;
                res.set_content(R"({"error":"llama-server unavailable"})", "application/json");
            }
        }
    });

    svr.Get("/api/server/health", [this](const httplib::Request&, httplib::Response& res) {
        httplib::Client cli("127.0.0.1", opts_.llama_port);
        cli.set_connection_timeout(1, 0);
        cli.set_read_timeout(2, 0);
        if (auto r = cli.Get("/health")) {
            res.status = r->status;
            res.set_content(r->body, "application/json");
        } else {
            res.status = 503;
            res.set_content(R"({"status":"unavailable"})", "application/json");
        }
    });

    svr.Post("/api/chat", [this](const httplib::Request& req, httplib::Response& res) {
        const std::string req_body = req.body;
        const int llama_port = opts_.llama_port;

        {
            httplib::Client probe("127.0.0.1", llama_port);
            probe.set_connection_timeout(1, 0);
            probe.set_read_timeout(2, 0);
            auto hr = probe.Get("/health");
            if (!hr || hr->status != 200) {
                res.status = 503;
                res.set_content("llama-server не готов (запустите профиль и дождитесь статуса Idle)", "text/plain; charset=utf-8");
                return;
            }
        }

        res.set_header("Cache-Control", "no-cache");
        res.set_chunked_content_provider(
            "text/event-stream",
            [req_body, llama_port](std::size_t /*offset*/, httplib::DataSink& sink) {
                httplib::Client cli("127.0.0.1", llama_port);
                cli.set_connection_timeout(5, 0);
                cli.set_read_timeout(1800, 0);

                int upstream_status = 200;
                std::string upstream_err_body;

                httplib::Request up_req;
                up_req.method = "POST";
                up_req.path = "/v1/chat/completions";
                up_req.body = req_body;
                up_req.set_header("Content-Type", "application/json");
                up_req.response_handler = [&upstream_status](const httplib::Response& up_res) {
                    upstream_status = up_res.status;
                    return true;
                };
                up_req.content_receiver = [&sink, &upstream_status, &upstream_err_body](
                                              const char* data, std::size_t len, std::uint64_t, std::uint64_t) {
                    if (upstream_status >= 400) {
                        if (upstream_err_body.size() < 8192) {
                            upstream_err_body.append(data, std::min<std::size_t>(len, 8192 - upstream_err_body.size()));
                        }
                        return true;
                    }
                    if (!sink.is_writable()) {
                        return false;
                    }
                    return sink.write(data, len);
                };

                auto send_res = cli.send(up_req);
                if (!send_res) {
                    const std::string err_ev =
                        "data: {\"error\":{\"message\":\"Не удалось подключиться к llama-server\"}}\n\n";
                    sink.write(err_ev.data(), err_ev.size());
                } else if (upstream_status >= 400) {
                    std::string err_json;
                    try {
                        auto parsed = nlohmann::json::parse(upstream_err_body);
                        if (parsed.is_object() && parsed.contains("error")) {
                            err_json = parsed.dump();
                        } else {
                            err_json = nlohmann::json{{"error", {{"code", upstream_status}, {"message", upstream_err_body}}}}.dump();
                        }
                    } catch (...) {
                        err_json = nlohmann::json{{"error", {{"code", upstream_status}, {"message", upstream_err_body}}}}.dump();
                    }
                    const std::string err_ev = "data: " + err_json + "\n\n";
                    sink.write(err_ev.data(), err_ev.size());
                }
                sink.done();
                return false;
            });
    });

    svr.Get("/api/server/logs", [this](const httplib::Request&, httplib::Response& res) {
        nlohmann::json j = {{"logs", read_log_tail(60)}};
        res.set_content(j.dump(), "application/json");
    });

    svr.Post("/api/server/stop", [this](const httplib::Request&, httplib::Response& res) {
        stop_managed_server();
        res.set_content(managed_status_json().dump(), "application/json");
    });

    svr.Post("/api/server/start", [this](const httplib::Request& req, httplib::Response& res) {
#ifdef _WIN32
        res.status = 501;
        res.set_content(R"({"error":"Process launch not implemented on Windows"})", "application/json");
        return;
#else
        std::string profile_key;
        try {
            const auto body = nlohmann::json::parse(req.body);
            profile_key = body.value("profile_key", "");
        } catch (...) {
            res.status = 400;
            res.set_content(R"({"error":"Invalid JSON body"})", "application/json");
            return;
        }

        auto saved = optimizer::AutoTuner::load_profile(opts_.profiles_dir, profile_key);
        if (!saved) {
            res.status = 404;
            res.set_content(R"({"error":"Profile not found"})", "application/json");
            return;
        }

        std::lock_guard<std::mutex> lock(proc_mu_);
        if (is_managed_running_locked()) {
            res.status = 409;
            res.set_content(R"({"error":"llama-server is already running"})", "application/json");
            return;
        }

        std::filesystem::create_directories(opts_.results_dir);
        const std::string log_path = (std::filesystem::path(opts_.results_dir) / "serve_llama.log").string();
        const std::string expert_prof_name =
            (saved->model_arch.empty() ? std::string("default") : saved->model_arch) + "_experts.bin";
        const std::string expert_prof_path =
            (std::filesystem::path(opts_.profiles_dir) / expert_prof_name).string();

        std::vector<std::string> argv_str;
        argv_str.push_back(opts_.server_bin);
        argv_str.push_back("--host");
        argv_str.push_back("0.0.0.0");
        argv_str.push_back("--port");
        argv_str.push_back(std::to_string(opts_.llama_port));
        argv_str.push_back("-m");
        argv_str.push_back(saved->model_path);
        for (const auto& a : saved->config.to_llama_server_args()) {
            argv_str.push_back(a);
        }

        std::vector<char*> argv_ptr;
        argv_ptr.reserve(argv_str.size() + 1);
        for (auto& s : argv_str) {
            argv_ptr.push_back(s.data());
        }
        argv_ptr.push_back(nullptr);

        const pid_t pid = fork();
        if (pid < 0) {
            res.status = 500;
            res.set_content(R"({"error":"fork() failed"})", "application/json");
            return;
        }
        if (pid == 0) {
            setenv("LLAMA_MOE_CACHE_PROFILE", expert_prof_path.c_str(), 1);
            const int fd = open(log_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (fd >= 0) {
                dup2(fd, STDOUT_FILENO);
                dup2(fd, STDERR_FILENO);
                close(fd);
            }
            execvp(argv_ptr[0], argv_ptr.data());
            _exit(127);
        }

        managed_pid_ = pid;
        active_profile_key_ = saved->profile_key;
        active_model_path_ = saved->model_path;
        active_log_path_ = log_path;
        spdlog::info("Started llama-server pid={} for profile {}", pid, active_profile_key_);

        res.set_content(nlohmann::json{
            {"running", true},
            {"pid", pid},
            {"port", opts_.llama_port},
            {"profile_key", active_profile_key_},
        }.dump(), "application/json");
#endif
    });

    spdlog::info("Troxl monitor server listening on http://{}:{}", opts_.host, opts_.port);
    if (!svr.listen(opts_.host, opts_.port)) {
        spdlog::error("Failed to bind {}:{}", opts_.host, opts_.port);
        return 1;
    }
    return 0;
}

} // namespace engine::api
