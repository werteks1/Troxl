#pragma once

#include <string>
#include <vector>

namespace engine::runner {

struct BenchRow {
    std::string test_name;
    int n_prompt = 0;
    int n_gen = 0;
    double avg_ts = 0.0;
    double stddev_ts = 0.0;
};

struct BenchResult {
    int exit_code = -1;
    std::string command;
    std::string saved_json_path;
    std::vector<BenchRow> rows;
    std::string raw_output;
    std::string error;

    bool ok() const { return exit_code == 0 && !rows.empty(); }
};

class BenchRunner {
public:
    static BenchResult run(const std::string& model_path,
                           const std::string& llama_bench_path,
                           const std::string& extra_args,
                           const std::string& results_dir = "results");
};

} // namespace engine::runner
