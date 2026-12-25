#include "engine/runner/BenchRunner.hpp"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <array>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace engine::runner {

namespace {

std::string shell_quote(const std::string& s) {
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') {
            out += "'\\''";
        } else {
            out += c;
        }
    }
    out += "'";
    return out;
}

std::string current_timestamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &t);
#else
    localtime_r(&t, &tm_buf);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tm_buf, "%Y%m%d_%H%M%S");
    return oss.str();
}

} // namespace

BenchResult BenchRunner::run(const std::string& model_path,
                             const std::string& llama_bench_path,
                             const std::string& extra_args,
                             const std::string& results_dir) {
    BenchResult result;

    std::ostringstream cmd;
    cmd << shell_quote(llama_bench_path)
        << " -m " << shell_quote(model_path)
        << " -o json";
    if (!extra_args.empty()) {
        cmd << " " << extra_args;
    }
    result.command = cmd.str();

    spdlog::info("Running: {}", result.command);

#ifdef _WIN32
    FILE* pipe = _popen(result.command.c_str(), "r");
#else
    FILE* pipe = popen(result.command.c_str(), "r");
#endif
    if (!pipe) {
        spdlog::error("Failed to launch llama-bench via popen.");
        result.exit_code = -1;
        result.error = "Failed to launch llama-bench via popen";
        return result;
    }

    std::array<char, 4096> buffer{};
    while (std::fgets(buffer.data(), static_cast<int>(buffer.size()), pipe) != nullptr) {
        result.raw_output += buffer.data();
    }

#ifdef _WIN32
    result.exit_code = _pclose(pipe);
#else
    const int status = pclose(pipe);
    result.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : status;
#endif

    std::filesystem::create_directories(results_dir);
    const std::string out_path = (std::filesystem::path(results_dir) / (current_timestamp() + ".json")).string();
    result.saved_json_path = out_path;

    try {
        const auto parsed = nlohmann::json::parse(result.raw_output);
        std::ofstream out(out_path);
        if (out.is_open()) {
            out << parsed.dump(2) << "\n";
        }

        const auto handle_item = [&](const nlohmann::json& item) {
            if (!item.is_object()) return;
            BenchRow row;
            row.n_prompt = item.value("n_prompt", 0);
            row.n_gen = item.value("n_gen", 0);
            row.avg_ts = item.value("avg_ts", 0.0);
            row.stddev_ts = item.value("stddev_ts", 0.0);
            if (row.n_prompt > 0 && row.n_gen == 0) {
                row.test_name = "pp" + std::to_string(row.n_prompt);
            } else if (row.n_gen > 0 && row.n_prompt == 0) {
                row.test_name = "tg" + std::to_string(row.n_gen);
            } else {
                row.test_name = "pp" + std::to_string(row.n_prompt) + "+tg" + std::to_string(row.n_gen);
            }
            result.rows.push_back(std::move(row));
        };

        if (parsed.is_array()) {
            for (const auto& item : parsed) {
                handle_item(item);
            }
        } else if (parsed.is_object()) {
            handle_item(parsed);
        }
    } catch (const std::exception& e) {
        spdlog::warn("Failed to parse llama-bench JSON output: {}", e.what());
        result.error = std::string("Failed to parse llama-bench JSON output: ") + e.what();
        std::ofstream out(out_path);
        if (out.is_open()) {
            out << result.raw_output;
        }
    }

    if (result.exit_code != 0 && result.error.empty()) {
        result.error = "llama-bench exited with code " + std::to_string(result.exit_code);
    } else if (result.rows.empty() && result.error.empty()) {
        result.error = "llama-bench returned no benchmark rows";
    }

    return result;
}

} // namespace engine::runner
