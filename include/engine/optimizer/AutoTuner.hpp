#pragma once

#include "engine/hardware/CPUDiscovery.hpp"
#include "engine/hardware/GPUDiscovery.hpp"
#include "engine/model/ModelInspector.hpp"
#include "engine/scheduler/PlacementPlanner.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace engine::optimizer {

enum class ErrorCategory {
    None,
    Oom,
    Timeout,
    PortInUse,
    UnsupportedFlag,
    ModelError,
    Unknown,
};

std::string error_category_to_string(ErrorCategory cat);
ErrorCategory error_category_from_string(const std::string& s);

struct TuneMetrics {
    bool ok = false;
    ErrorCategory error_category = ErrorCategory::None;
    int exit_code = 0;
    double cold_decode_tok_s = 0.0;
    double warm_decode_tok_s = 0.0;
    double prompt_tok_s = 0.0;
    double ttft_ms = 0.0;
    bool has_ttft = false;
    double total_time_s = 0.0;
    bool has_total_time = false;
    std::uint64_t measured_input_tokens = 0;
    double ttft_ms_min = 0.0;
    double ttft_ms_max = 0.0;
    double decode_tok_s_min = 0.0;
    double decode_tok_s_max = 0.0;
    double total_time_s_min = 0.0;
    double total_time_s_max = 0.0;
    bool qa_checked = false;
    bool qa_passed = true;
    bool vram_within_budget = true;
    int vram_used_mib = 0;
    std::vector<int> peak_vram_by_gpu_mib;
    int peak_ram_mib = 0;
    std::string workload_id;
    std::string cache_type_k;
    std::string cache_type_v;
    std::string error;
};

struct TuneAttempt {
    int attempt_index = 0;
    std::string candidate_name;
    bool is_oom_fallback = false;
    std::string config_signature;
    scheduler::PlacementConfig config;
    TuneMetrics metrics;
    bool eligible = false;
    double score = 0.0;
    std::string reject_reason;
};

struct ProfileDeviceFingerprint {
    std::string uuid;
    std::string pci_bus_id;
    std::string name;
    int pcie_gen = 0;
    int pcie_width = 0;
};

struct SelectionResult {
    int winner_index = -1;
    int runner_up_index = -1;
    std::string rationale;
};

struct CompatibilityResult {
    bool compatible = false;
    std::vector<std::string> mismatches;
};

struct SavedProfile {
    int schema_version = 2;
    std::string profile_key;
    std::string model_path;
    std::string model_id;
    std::string model_arch;
    std::string gpu_uuid;
    std::vector<ProfileDeviceFingerprint> devices;
    std::string llama_commit;
    std::uint64_t context_size = 16384;
    std::string goal = "performance";
    std::string cache_type_k;
    std::string cache_type_v;
    std::string draft_cache_type_k;
    std::string draft_cache_type_v;
    std::string spec_type;
    int spec_draft_n_max = 0;
    std::string backend_patch_version;
    std::uint64_t measured_input_tokens = 0;
    std::string runner_up_name;
    std::string selection_reason;
    scheduler::PlacementConfig config;
    TuneMetrics metrics;
};

struct TuneReport {
    SavedProfile best;
    std::vector<TuneAttempt> attempts;
    std::string runner_up_name;
    std::string selection_reason;
    std::string attempt_log_path;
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
    std::string required_workload_id;
    int min_kv_quality = 0;
    int port = 8081;
    int max_candidates = 2;
    int max_oom_retries = 3;
    std::uint64_t vram_reserve_mib = 0; // 0 = adaptive auto reserve
    bool dry_run = false;
};

using CandidateRunnerFn = std::function<TuneMetrics(const std::string&,
                                                    const scheduler::PlacementConfig&,
                                                    const std::string&,
                                                    const TuneOptions&)>;

class AutoTuner {
public:
    static int kv_quality_rank(const std::string& type_k, const std::string& type_v);

    static std::string make_model_id(const std::string& model_path,
                                     const model::ModelMetadata& meta);

    static std::string make_profile_key(const std::string& model_path,
                                        const model::ModelMetadata& meta,
                                        const std::vector<hardware::GpuInfo>& gpus,
                                        std::uint64_t context_size,
                                        const std::string& goal,
                                        const std::string& llama_commit = "",
                                        const std::string& cache_type_k = "",
                                        const std::string& cache_type_v = "");

    static SelectionResult select_best(std::vector<TuneAttempt>& attempts,
                                       const std::string& goal,
                                       const std::string& required_workload_id = "",
                                       int min_kv_rank = 0,
                                       const SavedProfile* incumbent = nullptr);

    static CompatibilityResult check_profile_compatibility(
        const SavedProfile& profile,
        const std::string& model_path,
        const model::ModelMetadata& meta,
        const std::vector<hardware::GpuInfo>& current_gpus,
        const std::string& current_llama_commit,
        std::uint64_t context_size,
        const std::string& goal,
        const std::string& req_cache_k = "",
        const std::string& req_cache_v = "",
        const std::string& req_draft_k = "",
        const std::string& req_draft_v = "",
        const std::string& req_spec_type = "",
        const std::string& current_patch_version = "",
        std::uint64_t req_input_tokens = 0);

    static std::optional<SavedProfile> load_profile(const std::string& profiles_dir,
                                                    const std::string& profile_key);

    static std::string save_profile(const std::string& profiles_dir,
                                    const SavedProfile& profile);

    static TuneReport tune_with_runner(const std::string& model_path,
                                       const model::ModelMetadata& meta,
                                       const std::vector<hardware::GpuInfo>& gpus,
                                       const hardware::CpuInfo& cpu,
                                       const TuneOptions& opts,
                                       CandidateRunnerFn runner = nullptr);

    static SavedProfile tune(const std::string& model_path,
                             const model::ModelMetadata& meta,
                             const std::vector<hardware::GpuInfo>& gpus,
                             const hardware::CpuInfo& cpu,
                             const TuneOptions& opts);
};

} // namespace engine::optimizer
