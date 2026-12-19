#pragma once

#include "engine/hardware/CPUDiscovery.hpp"
#include "engine/hardware/GPUDiscovery.hpp"
#include "engine/model/ModelInspector.hpp"
#include "engine/scheduler/PlacementPlanner.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace engine::optimizer {

struct TuneMetrics {
    bool ok = false;
    double cold_decode_tok_s = 0.0;
    double warm_decode_tok_s = 0.0;
    double prompt_tok_s = 0.0;
    int vram_used_mib = 0;
    std::string error;
};

struct SavedProfile {
    std::string profile_key;
    std::string model_path;
    std::string model_arch;
    std::string gpu_uuid;
    std::string llama_commit;
    std::uint64_t context_size = 16384;
    std::string goal = "performance";
    scheduler::PlacementConfig config;
    TuneMetrics metrics;
};

struct TuneOptions {
    std::uint64_t context_size = 16384;
    std::string goal = "performance";
    std::string server_bin = "external/llama.cpp/build/bin/llama-server";
    std::string bench_script = "scripts/bench_server_e2e.py";
    std::string prompt_file;
    std::uint64_t min_prompt_tokens = 0;
    std::string profiles_dir = "configs/profiles";
    std::string results_dir = "results";
    int port = 8081;
    int max_candidates = 2;
    bool dry_run = false;
};

class AutoTuner {
public:
    static std::string make_profile_key(const std::string& model_path,
                                        const model::ModelMetadata& meta,
                                        const std::vector<hardware::GpuInfo>& gpus,
                                        std::uint64_t context_size,
                                        const std::string& goal);

    static std::optional<SavedProfile> load_profile(const std::string& profiles_dir,
                                                    const std::string& profile_key);

    static std::string save_profile(const std::string& profiles_dir,
                                    const SavedProfile& profile);

    static SavedProfile tune(const std::string& model_path,
                             const model::ModelMetadata& meta,
                             const std::vector<hardware::GpuInfo>& gpus,
                             const hardware::CpuInfo& cpu,
                             const TuneOptions& opts);
};

} // namespace engine::optimizer
