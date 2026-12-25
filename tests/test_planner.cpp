#include "engine/hardware/CPUDiscovery.hpp"
#include "engine/memory/MemoryManager.hpp"
#include "engine/optimizer/AutoTuner.hpp"
#include "engine/scheduler/PlacementPlanner.hpp"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

constexpr std::uint64_t kMiB = 1024ULL * 1024ULL;
constexpr std::uint64_t kGiB = 1024ULL * 1024ULL * 1024ULL;

#define EXPECT_TRUE(cond)                                                              \
    do {                                                                               \
        if (!(cond)) {                                                                 \
            std::cerr << "FAIL at line " << __LINE__ << ": " << #cond << "\n";         \
            return 1;                                                                  \
        }                                                                              \
    } while (0)

#define EXPECT_EQ(actual, expected)                                                    \
    do {                                                                               \
        if ((actual) != (expected)) {                                                  \
            std::cerr << "FAIL at line " << __LINE__ << ": expected " << (expected)    \
                      << ", got " << (actual) << "\n";                                 \
            return 1;                                                                  \
        }                                                                              \
    } while (0)

bool has_arg(const std::vector<std::string>& args, const std::string& needle) {
    return std::find(args.begin(), args.end(), needle) != args.end();
}

} // namespace

int main() {
    // 1. CPU list formatting / parsing
    EXPECT_EQ(engine::hardware::CPUDiscovery::format_cpu_list({1, 2, 3, 4, 5}), "1-5");
    EXPECT_EQ(engine::hardware::CPUDiscovery::format_cpu_list({0, 2, 4}), "0,2,4");
    const auto parsed = engine::hardware::CPUDiscovery::parse_cpu_list("0,6");
    EXPECT_EQ(parsed.size(), 2U);
    EXPECT_EQ(parsed[0], 0);
    EXPECT_EQ(parsed[1], 6);

    // 2. Synthetic Qwen4-35B-A3B + RTX 2060 SUPER (7.61 GiB) + Ryzen 5 7500F (6c/12t, 30 GiB RAM)
    engine::model::ModelMetadata meta;
    meta.architecture = "qwen4exp";
    meta.name = "Qwen4-35B-A3B";
    meta.block_count = 41;
    meta.context_length = 1048576;
    meta.full_attention_layers = 10;
    meta.ssm_layers = 30;
    meta.has_mtp = true;
    meta.mtp_layers = 1;
    meta.attention_head_count = 16;
    meta.attention_head_count_kv = 2;
    meta.head_dim_k = 384;
    meta.head_dim_v = 384;
    meta.expert_count = 256;
    meta.expert_used_count = 8;
    meta.trunk_tensor_bytes = 2362ULL * kMiB;
    meta.expert_tensor_bytes = 20400ULL * kMiB;
    meta.ple_tensor_bytes = 10730ULL * kMiB;
    meta.total_tensor_bytes = meta.trunk_tensor_bytes + meta.expert_tensor_bytes + meta.ple_tensor_bytes;

    engine::hardware::GpuInfo gpu;
    gpu.index = 0;
    gpu.name = "NVIDIA GeForce RTX 2060 SUPER";
    gpu.uuid = "GPU-af5e17e1-874d-8791-4460-c100728b4490";
    gpu.total_vram_bytes = 7796ULL * kMiB;
    gpu.free_vram_bytes = 7613ULL * kMiB;
    gpu.sm_major = 7;
    gpu.sm_minor = 5;
    gpu.has_tensor_cores = true;

    engine::hardware::CpuInfo cpu;
    cpu.available = true;
    cpu.physical_cores = 6;
    cpu.logical_threads = 12;
    cpu.physical_cpu_ids = {0, 1, 2, 3, 4, 5};
    cpu.smt_cpu_ids = {6, 7, 8, 9, 10, 11};
    cpu.physical_cpu_range = "0-5";
    cpu.mem_total_bytes = 31ULL * kGiB;
    cpu.mem_available_bytes = 29ULL * kGiB;

    // 3. Plan at 16K context
    const auto cands_16k =
        engine::scheduler::PlacementPlanner::generate_candidates(meta, {gpu}, cpu, 16384, "performance");
    EXPECT_TRUE(!cands_16k.empty());
    const auto& best_16k = cands_16k.front();
    EXPECT_EQ(best_16k.strategy, "moe_cache");
    EXPECT_EQ(best_16k.load_mode, "dio");
    EXPECT_EQ(best_16k.spec_type, "draft-mtp");
    EXPECT_EQ(best_16k.cpu_range, "1-5");
    EXPECT_EQ(best_16k.threads, 5);
    EXPECT_TRUE(best_16k.estimated_memory.fits_vram);
    EXPECT_TRUE(best_16k.estimated_memory.max_moe_cache_bytes >= 2500ULL * kMiB);

    const auto args = best_16k.to_llama_server_args();
    EXPECT_TRUE(has_arg(args, "-cmoe"));
    EXPECT_TRUE(has_arg(args, "--moe-cache-fit"));
    EXPECT_TRUE(has_arg(args, "--fit-target"));
    EXPECT_TRUE(has_arg(args, "512"));
    EXPECT_TRUE(has_arg(args, "--moe-cache-cpu-share"));
    EXPECT_TRUE(has_arg(args, "draft-mtp"));
    EXPECT_TRUE(has_arg(args, "1-5"));

    // At 256K with head_dim=384 and f16 MTP draft KV, both q8_0/q8_0 and q8_0/q4_0 (ub=512)
    // exceed 7613 MiB and must be rejected explicitly, while q4_0/q4_0 (ub=512, b=1024, draft q4_0) fits.
    const auto plan_256k =
        engine::scheduler::PlacementPlanner::plan(meta, {gpu}, cpu, 262144, "long-context");
    const auto& cands_256k = plan_256k.candidates;
    EXPECT_TRUE(cands_256k.size() >= 1);
    EXPECT_EQ(cands_256k[0].cache_type_k, "q4_0");
    EXPECT_EQ(cands_256k[0].cache_type_v, "q4_0");
    EXPECT_EQ(cands_256k[0].draft_cache_type_k, "q4_0");
    EXPECT_EQ(cands_256k[0].draft_cache_type_v, "q4_0");
    EXPECT_EQ(cands_256k[0].ubatch_size, 512U);
    EXPECT_EQ(cands_256k[0].batch_size, 1024U);
    EXPECT_EQ(cands_256k[0].spec_type, "draft-mtp");
    const auto args_256k = cands_256k[0].to_llama_server_args();
    EXPECT_TRUE(has_arg(args_256k, "-ctkd"));
    EXPECT_TRUE(has_arg(args_256k, "-ctvd"));
    EXPECT_TRUE(cands_256k[0].estimated_memory.max_moe_cache_bytes > 512ULL * kMiB);
    EXPECT_TRUE(!plan_256k.rejected.empty());
    bool q8_rejected = false;
    bool q8q4_rejected = false;
    for (const auto& r : plan_256k.rejected) {
        if (r.name == "moe_cache_fit_share95" && r.reason.find("deficit") != std::string::npos &&
            r.reason.find("GPU 0") != std::string::npos) {
            q8_rejected = true;
        }
        if (r.name == "moe_cache_kv_q8_q4" && r.reason.find("deficit") != std::string::npos &&
            r.reason.find("GPU 0") != std::string::npos) {
            q8q4_rejected = true;
        }
    }
    EXPECT_TRUE(q8_rejected);
    EXPECT_TRUE(q8q4_rejected);

    // 5. JSON round-trip & profile persistence
    const auto j = best_16k.to_json();
    const auto restored = engine::scheduler::PlacementConfig::from_json(j);
    EXPECT_EQ(restored.name, best_16k.name);
    EXPECT_EQ(restored.fit_target_mib, 512);
    EXPECT_EQ(restored.batch_size, 4096U);
    EXPECT_EQ(restored.cpu_range, best_16k.cpu_range);
    EXPECT_EQ(restored.spec_type, best_16k.spec_type);

    const auto tmp_dir = (std::filesystem::temp_directory_path() / "troxl_test_profiles").string();
    engine::optimizer::SavedProfile sp;
    sp.profile_key = engine::optimizer::AutoTuner::make_profile_key(
        "/models/Qwen4-35B-A3B.gguf", meta, {gpu}, 16384, "performance");
    sp.config = best_16k;
    sp.metrics.ok = true;
    sp.metrics.warm_decode_tok_s = 53.58;
    engine::optimizer::AutoTuner::save_profile(tmp_dir, sp);
    const auto loaded = engine::optimizer::AutoTuner::load_profile(tmp_dir, sp.profile_key);
    std::filesystem::remove_all(tmp_dir);
    EXPECT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->config.spec_type, "draft-mtp");

    // 6. Step 2: AutoTuner error classification, OOM-only retries, attempt log, and no overwrite on failure
    {
        const auto p_root = std::filesystem::temp_directory_path() / "troxl_test_autotuner_retries";
        std::filesystem::remove_all(p_root);
        const std::string prof_dir = (p_root / "profiles").string();
        const std::string res_dir = (p_root / "results").string();

        engine::optimizer::TuneOptions opts;
        opts.context_size = 16384;
        opts.goal = "performance";
        opts.profiles_dir = prof_dir;
        opts.results_dir = res_dir;
        opts.max_candidates = 2;
        opts.max_oom_retries = 3;

        // 6a. OOM triggers memory fallback and succeeds on retry
        int oom_calls = 0;
        std::vector<int> seen_fit_targets;
        auto oom_report = engine::optimizer::AutoTuner::tune_with_runner(
            "/models/Qwen4-35B-A3B.gguf", meta, {gpu}, cpu, opts,
            [&](const std::string&, const engine::scheduler::PlacementConfig& cfg,
                const std::string&, const engine::optimizer::TuneOptions&) {
                ++oom_calls;
                seen_fit_targets.push_back(cfg.fit_target_mib);
                engine::optimizer::TuneMetrics m;
                if (oom_calls == 1) {
                    m.ok = false;
                    m.error_category = engine::optimizer::ErrorCategory::Oom;
                    m.exit_code = 1;
                    m.error = "CUDA out of memory";
                } else {
                    m.ok = true;
                    m.warm_decode_tok_s = (oom_calls == 2) ? 49.5 : 48.0;
                    m.vram_used_mib = 7100;
                }
                return m;
            });
        EXPECT_TRUE(oom_report.best.metrics.ok);
        EXPECT_EQ(oom_calls, 3); // cand1 OOM -> cand1_oom_fb1 OK (1024) -> cand2 OK
        EXPECT_EQ(seen_fit_targets[0], 512);
        EXPECT_EQ(seen_fit_targets[1], 1024);
        EXPECT_TRUE(oom_report.attempts[1].is_oom_fallback);
        EXPECT_EQ(oom_report.best.config.fit_target_mib, 1024);
        EXPECT_TRUE(!oom_report.attempt_log_path.empty());
        EXPECT_TRUE(std::filesystem::exists(oom_report.attempt_log_path));
        const auto saved_after_oom =
            engine::optimizer::AutoTuner::load_profile(prof_dir, oom_report.best.profile_key);
        EXPECT_TRUE(saved_after_oom.has_value());
        EXPECT_EQ(saved_after_oom->metrics.warm_decode_tok_s, 49.5);

        // 6b. PortInUse stops immediately, never runs OOM fallback, and does not overwrite existing profile
        int port_calls = 0;
        auto port_report = engine::optimizer::AutoTuner::tune_with_runner(
            "/models/Qwen4-35B-A3B.gguf", meta, {gpu}, cpu, opts,
            [&](const std::string&, const engine::scheduler::PlacementConfig&,
                const std::string&, const engine::optimizer::TuneOptions&) {
                ++port_calls;
                engine::optimizer::TuneMetrics m;
                m.ok = false;
                m.error_category = engine::optimizer::ErrorCategory::PortInUse;
                m.exit_code = 98;
                m.error = "Port 8081 is busy";
                return m;
            });
        EXPECT_TRUE(!port_report.best.metrics.ok);
        EXPECT_TRUE(port_report.best.metrics.error_category == engine::optimizer::ErrorCategory::PortInUse);
        EXPECT_EQ(port_calls, 1);
        EXPECT_EQ(port_report.attempts.size(), 1U);
        EXPECT_TRUE(!port_report.attempts[0].is_oom_fallback);
        const auto preserved =
            engine::optimizer::AutoTuner::load_profile(prof_dir, port_report.best.profile_key);
        EXPECT_TRUE(preserved.has_value());
        EXPECT_EQ(preserved->metrics.warm_decode_tok_s, 49.5);

        // 6c. Unknown/Timeout/UnsupportedFlag never trigger OOM fallback and create no new profile when all fail
        const std::string fresh_prof_dir = (p_root / "fresh_profiles").string();
        opts.profiles_dir = fresh_prof_dir;
        int non_oom_calls = 0;
        bool all_fit_512 = true;
        auto non_oom_report = engine::optimizer::AutoTuner::tune_with_runner(
            "/models/Qwen4-35B-A3B.gguf", meta, {gpu}, cpu, opts,
            [&](const std::string&, const engine::scheduler::PlacementConfig& cfg,
                const std::string&, const engine::optimizer::TuneOptions&) {
                ++non_oom_calls;
                if (cfg.fit_target_mib != 512) {
                    all_fit_512 = false;
                }
                engine::optimizer::TuneMetrics m;
                m.ok = false;
                m.error_category = (non_oom_calls == 1)
                                       ? engine::optimizer::ErrorCategory::Unknown
                                       : engine::optimizer::ErrorCategory::Timeout;
                m.exit_code = 1;
                m.error = "non-oom failure";
                return m;
            });
        EXPECT_TRUE(all_fit_512);
        EXPECT_TRUE(!non_oom_report.best.metrics.ok);
        EXPECT_EQ(non_oom_calls, 2); // Only the 2 base candidates, zero fallbacks
        EXPECT_TRUE(!engine::optimizer::AutoTuner::load_profile(
            fresh_prof_dir, non_oom_report.best.profile_key).has_value());

        // 6d. Deduplication + max_oom_retries cap are enforced
        opts.max_candidates = 2;
        opts.max_oom_retries = 2;
        int cap_calls = 0;
        auto cap_report = engine::optimizer::AutoTuner::tune_with_runner(
            "/models/Qwen4-35B-A3B.gguf", meta, {gpu}, cpu, opts,
            [&](const std::string&, const engine::scheduler::PlacementConfig&,
                const std::string&, const engine::optimizer::TuneOptions&) {
                ++cap_calls;
                engine::optimizer::TuneMetrics m;
                m.ok = false;
                m.error_category = engine::optimizer::ErrorCategory::Oom;
                m.exit_code = 1;
                m.error = "persistent OOM";
                return m;
            });
        EXPECT_TRUE(!cap_report.best.metrics.ok);
        EXPECT_EQ(cap_calls, 6); // 2 base candidates * (1 initial + 2 retries)
        // Verify all executed attempt signatures are strictly unique.
        std::vector<std::string> sigs;
        for (const auto& att : cap_report.attempts) {
            sigs.push_back(att.config_signature);
        }
        std::sort(sigs.begin(), sigs.end());
        EXPECT_TRUE(std::adjacent_find(sigs.begin(), sigs.end()) == sigs.end());
        std::filesystem::remove_all(p_root);
    }

    // 7. Step 3: Per-GPU memory budget, zero free VRAM, boundary, no double-count, CPU-only, reserve & recheck
    {
        // 7a. No double-counting of MoE experts
        engine::memory::MemoryRequest mc_req;
        mc_req.context_size = 16384;
        mc_req.ubatch_size = 512;
        mc_req.cache_type_k = "q8_0";
        mc_req.cache_type_v = "q8_0";
        mc_req.enable_mtp = true;
        mc_req.use_moe_cache = true;
        mc_req.vram_reserve_bytes = 512ULL * kMiB;
        const auto mc_plan = engine::memory::MemoryManager::plan_single_gpu(meta, gpu, cpu, mc_req);
        EXPECT_TRUE(mc_plan.fits_vram);
        EXPECT_EQ(mc_plan.gpu_budget.weights_bytes, meta.trunk_tensor_bytes);
        EXPECT_EQ(mc_plan.gpu_budget.moe_cache_bytes, mc_plan.max_moe_cache_bytes);
        EXPECT_EQ(mc_plan.gpu_budgets.size(), 1U);

        engine::memory::MemoryRequest st_req = mc_req;
        st_req.use_moe_cache = false;
        st_req.n_cpu_moe = mc_plan.min_static_n_cpu_moe;
        const auto st_plan = engine::memory::MemoryManager::plan_single_gpu(meta, gpu, cpu, st_req);
        EXPECT_TRUE(st_plan.fits_vram);
        EXPECT_EQ(st_plan.gpu_budget.moe_cache_bytes, 0ULL);
        EXPECT_TRUE(st_plan.gpu_budget.weights_bytes >= meta.trunk_tensor_bytes);

        // 7b. Boundary budget (available == required fits; required - 1 MiB fails with 1 MiB deficit; < reserve safe)
        const std::uint64_t exact_req = mc_plan.gpu_budget.required_bytes();
        engine::hardware::GpuInfo exact_gpu = gpu;
        exact_gpu.free_vram_bytes = exact_req;
        mc_req.moe_cache_bytes = mc_plan.gpu_budget.moe_cache_bytes;
        const auto exact_plan = engine::memory::MemoryManager::plan_single_gpu(meta, exact_gpu, cpu, mc_req);
        EXPECT_TRUE(exact_plan.fits_vram);
        EXPECT_EQ(exact_plan.gpu_budget.deficit_bytes(), 0ULL);

        exact_gpu.free_vram_bytes = exact_req - kMiB;
        const auto short_plan = engine::memory::MemoryManager::plan_single_gpu(meta, exact_gpu, cpu, mc_req);
        EXPECT_TRUE(!short_plan.fits_vram);
        EXPECT_EQ(short_plan.gpu_budget.deficit_bytes(), kMiB);
        EXPECT_TRUE(short_plan.rejection_reason.find("GPU 0") != std::string::npos);

        exact_gpu.free_vram_bytes = 128ULL * kMiB; // less than reserve, must not underflow
        const auto tiny_plan = engine::memory::MemoryManager::plan_single_gpu(meta, exact_gpu, cpu, mc_req);
        EXPECT_TRUE(!tiny_plan.fits_vram);
        EXPECT_TRUE(tiny_plan.gpu_budget.deficit_bytes() > 0ULL);

        // 7c. Zero free VRAM must reject all GPU candidates without falling back to total_vram_bytes or shrinking ctx
        engine::hardware::GpuInfo zero_gpu = gpu;
        zero_gpu.free_vram_bytes = 0;
        const auto zero_plan =
            engine::scheduler::PlacementPlanner::plan(meta, {zero_gpu}, cpu, 16384, "performance");
        EXPECT_TRUE(zero_plan.candidates.empty());
        EXPECT_TRUE(!zero_plan.rejected.empty());
        EXPECT_TRUE(zero_plan.rejected.front().reason.find("GPU 0") != std::string::npos);
        EXPECT_TRUE(zero_plan.rejected.front().reason.find("deficit") != std::string::npos);

        // 7d. Context exceeding model limit is rejected without silent shrinking
        const auto huge_ctx_plan =
            engine::scheduler::PlacementPlanner::plan(meta, {gpu}, cpu, 2000000, "performance");
        EXPECT_TRUE(huge_ctx_plan.candidates.empty());
        EXPECT_TRUE(!huge_ctx_plan.rejected.empty());
        EXPECT_TRUE(huge_ctx_plan.rejected.front().reason.find("2000000") != std::string::npos);

        // 7e. No GPU: small model fits RAM; huge model rejected with Host RAM deficit
        engine::model::ModelMetadata small_meta = meta;
        small_meta.trunk_tensor_bytes = 1ULL * kGiB;
        small_meta.expert_tensor_bytes = 2ULL * kGiB;
        small_meta.total_tensor_bytes = 3ULL * kGiB;
        const auto cpu_ok =
            engine::scheduler::PlacementPlanner::plan(small_meta, {}, cpu, 16384, "performance");
        EXPECT_EQ(cpu_ok.candidates.size(), 1U);
        EXPECT_EQ(cpu_ok.candidates.front().name, "cpu_only");
        EXPECT_TRUE(cpu_ok.candidates.front().estimated_memory.fits_ram);

        engine::hardware::CpuInfo small_ram = cpu;
        small_ram.mem_available_bytes = 4ULL * kGiB;
        const auto cpu_fail =
            engine::scheduler::PlacementPlanner::plan(meta, {}, small_ram, 16384, "performance");
        EXPECT_TRUE(cpu_fail.candidates.empty());
        EXPECT_TRUE(!cpu_fail.rejected.empty());
        EXPECT_TRUE(cpu_fail.rejected.front().reason.find("Host RAM") != std::string::npos);

        // 7f. Configurable reserve vs adaptive background-load reserve
        EXPECT_EQ(engine::memory::MemoryManager::compute_vram_reserve_bytes(gpu, 1024ULL * kMiB),
                  1024ULL * kMiB);
        engine::hardware::GpuInfo busy_gpu = gpu;
        busy_gpu.free_vram_bytes = 6500ULL * kMiB; // ~1296 MiB background usage
        const auto auto_res_idle = engine::memory::MemoryManager::compute_vram_reserve_bytes(gpu, 0);
        const auto auto_res_busy = engine::memory::MemoryManager::compute_vram_reserve_bytes(busy_gpu, 0);
        EXPECT_TRUE(auto_res_busy > auto_res_idle);

        // 7g. Pre-launch free VRAM recheck catches sudden drop
        EXPECT_TRUE(engine::memory::MemoryManager::recheck_before_launch(mc_plan, {gpu}).ok);
        engine::hardware::GpuInfo drained_gpu = gpu;
        drained_gpu.free_vram_bytes = 3000ULL * kMiB;
        const auto recheck_fail = engine::memory::MemoryManager::recheck_before_launch(mc_plan, {drained_gpu});
        EXPECT_TRUE(!recheck_fail.ok);
        EXPECT_TRUE(recheck_fail.diagnostic.find("GPU 0") != std::string::npos);

        // 7h. 16K & 256K Q8/Q8, Q8/Q4, Q4/Q4 KV size ordering
        const std::uint64_t kv_16k_q8q8 =
            engine::memory::MemoryManager::estimate_kv_cache_bytes(meta, 16384, "q8_0", "q8_0");
        const std::uint64_t kv_256k_q8q8 =
            engine::memory::MemoryManager::estimate_kv_cache_bytes(meta, 262144, "q8_0", "q8_0");
        const std::uint64_t kv_256k_q8q4 =
            engine::memory::MemoryManager::estimate_kv_cache_bytes(meta, 262144, "q8_0", "q4_0");
        const std::uint64_t kv_256k_q4q4 =
            engine::memory::MemoryManager::estimate_kv_cache_bytes(meta, 262144, "q4_0", "q4_0");
        EXPECT_TRUE(kv_256k_q8q8 > kv_16k_q8q8);
        EXPECT_TRUE(kv_256k_q8q8 > kv_256k_q8q4);
        EXPECT_TRUE(kv_256k_q8q4 > kv_256k_q4q4);
    }

    // 8. Step 4: Selection objectives, missing metric rejection, KV/workload filtering, and profile compatibility
    {
        engine::optimizer::TuneAttempt a;
        a.attempt_index = 1;
        a.candidate_name = "fast_decode";
        a.config.cache_type_k = "q8_0";
        a.config.cache_type_v = "q8_0";
        a.metrics.ok = true;
        a.metrics.workload_id = "protocol:16k_short";
        a.metrics.warm_decode_tok_s = 60.0;
        a.metrics.ttft_ms = 450.0;
        a.metrics.has_ttft = true;
        a.metrics.total_time_s = 40.0;
        a.metrics.has_total_time = true;

        engine::optimizer::TuneAttempt b;
        b.attempt_index = 2;
        b.candidate_name = "low_ttft";
        b.config.cache_type_k = "q4_0";
        b.config.cache_type_v = "q4_0";
        b.metrics.ok = true;
        b.metrics.workload_id = "protocol:16k_short";
        b.metrics.warm_decode_tok_s = 45.0;
        b.metrics.ttft_ms = 180.0;
        b.metrics.has_ttft = true;
        b.metrics.total_time_s = 22.0;
        b.metrics.has_total_time = true;

        engine::optimizer::TuneAttempt c_missing;
        c_missing.attempt_index = 3;
        c_missing.candidate_name = "missing_latency";
        c_missing.config.cache_type_k = "q8_0";
        c_missing.config.cache_type_v = "q8_0";
        c_missing.metrics.ok = true;
        c_missing.metrics.workload_id = "protocol:16k_short";
        c_missing.metrics.warm_decode_tok_s = 50.0;
        c_missing.metrics.has_ttft = false;
        c_missing.metrics.ttft_ms = 0.0;
        c_missing.metrics.has_total_time = false;
        c_missing.metrics.total_time_s = 0.0;

        engine::optimizer::TuneAttempt d_wrong_wl = b;
        d_wrong_wl.attempt_index = 4;
        d_wrong_wl.candidate_name = "wrong_workload";
        d_wrong_wl.metrics.workload_id = "protocol:256k_short";
        d_wrong_wl.metrics.ttft_ms = 50.0;

        std::vector<engine::optimizer::TuneAttempt> atts = {a, b, c_missing, d_wrong_wl};

        const auto perf_sel = engine::optimizer::AutoTuner::select_best(atts, "performance", "protocol:16k_short");
        EXPECT_EQ(perf_sel.winner_index, 0);
        EXPECT_EQ(perf_sel.runner_up_index, 2);
        EXPECT_TRUE(perf_sel.rationale.find("fast_decode") != std::string::npos);

        // Missing TTFT must NOT be treated as 0 ms; wrong workload must be excluded
        const auto ttft_sel = engine::optimizer::AutoTuner::select_best(atts, "interactive", "protocol:16k_short");
        EXPECT_EQ(ttft_sel.winner_index, 1);
        EXPECT_EQ(ttft_sel.runner_up_index, 0);
        EXPECT_TRUE(!atts[2].eligible);
        EXPECT_TRUE(!atts[3].eligible);
        EXPECT_TRUE(ttft_sel.rationale.find("low_ttft") != std::string::npos);

        // Long-request total time picks b (22s vs 40s) and rejects missing total_time_s
        const auto long_sel = engine::optimizer::AutoTuner::select_best(atts, "long-request", "protocol:16k_short");
        EXPECT_EQ(long_sel.winner_index, 1);
        EXPECT_TRUE(!atts[2].eligible);

        // Minimum KV quality filter rejects q4_0/q4_0 when q8_0/q8_0 (rank 3) is required
        const auto kv_sel = engine::optimizer::AutoTuner::select_best(atts, "interactive", "protocol:16k_short", 3);
        EXPECT_EQ(kv_sel.winner_index, 0);

        // Profile compatibility: 2-GPU profile fails when 2nd GPU is removed, PCIe link changes, or commit changes
        engine::hardware::GpuInfo gpu2;
        gpu2.index = 1;
        gpu2.name = "NVIDIA GeForce GTX 1660 Ti";
        gpu2.uuid = "GPU-1660ti-test-uuid";
        gpu2.total_vram_bytes = 6144ULL * kMiB;
        gpu2.free_vram_bytes = 5900ULL * kMiB;
        gpu2.pcie_gen = 3;
        gpu2.pcie_width = 1;

        engine::hardware::GpuInfo gpu1_link = gpu;
        gpu1_link.pcie_gen = 3;
        gpu1_link.pcie_width = 16;

        engine::optimizer::SavedProfile two_gpu_prof;
        two_gpu_prof.schema_version = 2;
        two_gpu_prof.model_path = "/models/Qwen4-35B-A3B.gguf";
        two_gpu_prof.model_id = engine::optimizer::AutoTuner::make_model_id(two_gpu_prof.model_path, meta);
        two_gpu_prof.model_arch = meta.architecture;
        two_gpu_prof.llama_commit = "5dc06f60";
        two_gpu_prof.context_size = 16384;
        two_gpu_prof.goal = "performance";
        two_gpu_prof.cache_type_k = "q8_0";
        two_gpu_prof.cache_type_v = "q8_0";
        two_gpu_prof.devices = {
            {gpu1_link.uuid, "", gpu1_link.name, 3, 16},
            {gpu2.uuid, "", gpu2.name, 3, 1},
        };
        two_gpu_prof.profile_key = engine::optimizer::AutoTuner::make_profile_key(
            two_gpu_prof.model_path, meta, {gpu1_link, gpu2}, 16384, "performance", "5dc06f60", "q8_0", "q8_0");

        EXPECT_TRUE(engine::optimizer::AutoTuner::check_profile_compatibility(
            two_gpu_prof, two_gpu_prof.model_path, meta, {gpu1_link, gpu2}, "5dc06f60", 16384, "performance", "q8_0", "q8_0").compatible);

        const auto removed_gpu2 = engine::optimizer::AutoTuner::check_profile_compatibility(
            two_gpu_prof, two_gpu_prof.model_path, meta, {gpu1_link}, "5dc06f60", 16384, "performance");
        EXPECT_TRUE(!removed_gpu2.compatible);
        EXPECT_TRUE(!removed_gpu2.mismatches.empty());

        engine::hardware::GpuInfo degraded_link = gpu1_link;
        degraded_link.pcie_width = 1;
        EXPECT_TRUE(!engine::optimizer::AutoTuner::check_profile_compatibility(
            two_gpu_prof, two_gpu_prof.model_path, meta, {degraded_link, gpu2}, "5dc06f60", 16384, "performance").compatible);

        EXPECT_TRUE(!engine::optimizer::AutoTuner::check_profile_compatibility(
            two_gpu_prof, two_gpu_prof.model_path, meta, {gpu1_link, gpu2}, "deadbeef", 16384, "performance").compatible);

        // Save/load schema_version 2 and backward-load schema_version 1 JSON
        const auto compat_dir = std::filesystem::temp_directory_path() / "troxl_test_compat_v1v2";
        std::filesystem::remove_all(compat_dir);
        engine::optimizer::AutoTuner::save_profile(compat_dir.string(), two_gpu_prof);
        const auto loaded_v2 = engine::optimizer::AutoTuner::load_profile(compat_dir.string(), two_gpu_prof.profile_key);
        EXPECT_TRUE(loaded_v2.has_value());
        EXPECT_EQ(loaded_v2->schema_version, 2);
        EXPECT_EQ(loaded_v2->devices.size(), 2U);

        {
            std::ofstream v1_out(compat_dir / "legacy_v1.json");
            v1_out << R"({"schema_version":1,"profile_key":"legacy_v1","model_path":"/models/Qwen4-35B-A3B.gguf","model_arch":"qwen4exp","gpu_uuid":"GPU-af5e17e1-874d-8791-4460-c100728b4490","llama_commit":"5dc06f60","context_size":16384,"goal":"performance","config":{"cache_type_k":"q8_0","cache_type_v":"q8_0"},"metrics":{"ok":true,"warm_decode_tok_s":52.0}})";
        }
        const auto loaded_v1 = engine::optimizer::AutoTuner::load_profile(compat_dir.string(), "legacy_v1");
        EXPECT_TRUE(loaded_v1.has_value());
        EXPECT_EQ(loaded_v1->schema_version, 1);
        EXPECT_EQ(loaded_v1->devices.size(), 1U);
        EXPECT_EQ(loaded_v1->cache_type_k, "q8_0");
        std::filesystem::remove_all(compat_dir);
    }

    // 9. Step 5: Order-independent GPU ranking, permutation test, capacity benefit, and single-GPU winner
    {
        engine::hardware::GpuInfo rtx;
        rtx.name = "NVIDIA GeForce RTX 2060 SUPER";
        rtx.uuid = "GPU-rtx2060s";
        rtx.pci_bus_id = "0000:01:00.0";
        rtx.total_vram_bytes = 8192ULL * kMiB;
        rtx.free_vram_bytes = 7613ULL * kMiB;
        rtx.sm_major = 7;
        rtx.sm_minor = 5;
        rtx.pcie_gen = 3;
        rtx.pcie_width = 16;
        rtx.has_tensor_cores = true;

        engine::hardware::GpuInfo gtx;
        gtx.name = "NVIDIA GeForce GTX 1660 Ti";
        gtx.uuid = "GPU-gtx1660ti";
        gtx.pci_bus_id = "0000:04:00.0";
        gtx.total_vram_bytes = 6144ULL * kMiB;
        gtx.free_vram_bytes = 5900ULL * kMiB;
        gtx.sm_major = 7;
        gtx.sm_minor = 5;
        gtx.pcie_gen = 3;
        gtx.pcie_width = 1;
        gtx.has_tensor_cores = false;

        // Permutation A: [RTX (0), GTX (1)]
        auto rtx_a = rtx; rtx_a.index = 0; rtx_a.backend_device_name = "CUDA0";
        auto gtx_a = gtx; gtx_a.index = 1; gtx_a.backend_device_name = "CUDA1";
        // Permutation B: [GTX (0), RTX (1)]
        auto gtx_b = gtx; gtx_b.index = 0; gtx_b.backend_device_name = "CUDA0";
        auto rtx_b = rtx; rtx_b.index = 1; rtx_b.backend_device_name = "CUDA1";

        const auto rank_a = engine::scheduler::PlacementPlanner::rank_gpus({rtx_a, gtx_a});
        const auto rank_b = engine::scheduler::PlacementPlanner::rank_gpus({gtx_b, rtx_b});
        EXPECT_EQ(rank_a.size(), 2U);
        EXPECT_EQ(rank_b.size(), 2U);
        EXPECT_EQ(rank_a[0].uuid, "GPU-rtx2060s");
        EXPECT_EQ(rank_b[0].uuid, "GPU-rtx2060s");

        const auto plan_a = engine::scheduler::PlacementPlanner::plan(meta, {rtx_a, gtx_a}, cpu, 16384, "performance");
        const auto plan_b = engine::scheduler::PlacementPlanner::plan(meta, {gtx_b, rtx_b}, cpu, 16384, "performance");
        EXPECT_TRUE(!plan_a.candidates.empty() && !plan_b.candidates.empty());

        // Single-GPU candidates always target RTX 2060 Super and emit exact backend -dev flag
        EXPECT_TRUE(!plan_a.candidates[0].is_multi_gpu);
        EXPECT_TRUE(!plan_b.candidates[0].is_multi_gpu);
        EXPECT_EQ(plan_a.candidates[0].selected_gpu_uuids[0], "GPU-rtx2060s");
        EXPECT_EQ(plan_b.candidates[0].selected_gpu_uuids[0], "GPU-rtx2060s");
        EXPECT_EQ(plan_a.candidates[0].backend_devices[0], "CUDA0");
        EXPECT_EQ(plan_b.candidates[0].backend_devices[0], "CUDA1");
        EXPECT_TRUE(has_arg(plan_a.candidates[0].to_llama_server_args(), "-dev"));
        EXPECT_TRUE(has_arg(plan_a.candidates[0].to_llama_server_args(), "CUDA0"));
        EXPECT_TRUE(has_arg(plan_b.candidates[0].to_llama_server_args(), "CUDA1"));

        // 2-GPU candidates always order [RTX, GTX], weight RTX higher, and report x1 transfer overhead
        const engine::scheduler::PlacementConfig* mg_a = nullptr;
        const engine::scheduler::PlacementConfig* mg_b = nullptr;
        for (const auto& c : plan_a.candidates) {
            if (c.is_multi_gpu) { mg_a = &c; break; }
        }
        for (const auto& c : plan_b.candidates) {
            if (c.is_multi_gpu) { mg_b = &c; break; }
        }
        EXPECT_TRUE(mg_a != nullptr && mg_b != nullptr);
        EXPECT_EQ(mg_a->selected_gpu_uuids[0], "GPU-rtx2060s");
        EXPECT_EQ(mg_a->selected_gpu_uuids[1], "GPU-gtx1660ti");
        EXPECT_EQ(mg_b->selected_gpu_uuids[0], "GPU-rtx2060s");
        EXPECT_EQ(mg_b->selected_gpu_uuids[1], "GPU-gtx1660ti");
        EXPECT_TRUE(has_arg(mg_a->to_llama_server_args(), "CUDA0,CUDA1"));
        EXPECT_TRUE(has_arg(mg_b->to_llama_server_args(), "CUDA1,CUDA0"));
        EXPECT_TRUE(mg_a->estimated_transfer_overhead_ms > 0.0);
        EXPECT_EQ(mg_a->tensor_split, mg_b->tensor_split);
        const auto comma = mg_a->tensor_split.find(',');
        EXPECT_TRUE(comma != std::string::npos);
        const int w0 = std::stoi(mg_a->tensor_split.substr(0, comma));
        const int w1 = std::stoi(mg_a->tensor_split.substr(comma + 1));
        EXPECT_TRUE(w0 > w1);

        // 256K q8_0/q8_0 rejected on single RTX 2060S, unlocked on 2-GPU with capacity_benefit_note
        const auto plan_256k_mg =
            engine::scheduler::PlacementPlanner::plan(meta, {gtx_b, rtx_b}, cpu, 262144, "long-context");
        bool found_cap_benefit = false;
        for (const auto& c : plan_256k_mg.candidates) {
            if (c.is_multi_gpu && c.cache_type_k == "q8_0" && c.cache_type_v == "q8_0" &&
                !c.capacity_benefit_note.empty()) {
                found_cap_benefit = true;
            }
        }
        EXPECT_TRUE(found_cap_benefit);

        // Single-GPU winner test: when 1-GPU+CPU beats 2-GPU on speed, saved profile is 1-GPU only
        const auto mg_dir = std::filesystem::temp_directory_path() / "troxl_test_single_winner";
        std::filesystem::remove_all(mg_dir);
        engine::optimizer::TuneOptions t_opts;
        t_opts.context_size = 16384;
        t_opts.goal = "performance";
        t_opts.max_candidates = 6;
        t_opts.profiles_dir = (mg_dir / "profiles").string();
        t_opts.results_dir = (mg_dir / "results").string();

        auto win_report = engine::optimizer::AutoTuner::tune_with_runner(
            "/models/Qwen4-35B-A3B.gguf", meta, {gtx_b, rtx_b}, cpu, t_opts,
            [&](const std::string&, const engine::scheduler::PlacementConfig& cfg,
                const std::string&, const engine::optimizer::TuneOptions&) {
                engine::optimizer::TuneMetrics m;
                m.ok = true;
                m.warm_decode_tok_s = cfg.is_multi_gpu ? 39.0 : 54.0;
                m.vram_used_mib = cfg.is_multi_gpu ? 11000 : 7300;
                return m;
            });
        EXPECT_TRUE(win_report.best.metrics.ok);
        EXPECT_TRUE(!win_report.best.config.is_multi_gpu);
        EXPECT_EQ(win_report.best.devices.size(), 1U);
        EXPECT_EQ(win_report.best.devices[0].uuid, "GPU-rtx2060s");
        std::filesystem::remove_all(mg_dir);
    }

    // 10. P2 Step 2: Exact qwen4exp hybrid-idx + MTP + SSM + compute regression tests against PC probes
    {
        engine::model::ModelMetadata q4;
        q4.architecture = "qwen4exp";
        q4.name = "Qwen4-35B-A3B";
        q4.block_count = 41;
        q4.context_length = 1048576;
        q4.full_attention_layers = 10;
        q4.ssm_layers = 30;
        q4.has_mtp = true;
        q4.mtp_layers = 1;
        q4.embedding_length = 2048;
        q4.attention_head_count = 16;
        q4.attention_head_count_kv = 2;
        q4.head_dim_k = 256;
        q4.head_dim_v = 256;
        q4.expert_count = 256;
        q4.expert_used_count = 8;
        q4.ssm_conv_kernel = 4;
        q4.ssm_inner_size = 4096;
        q4.ssm_state_size = 128;
        q4.ssm_group_count = 16;
        q4.ssm_time_step_rank = 32;
        q4.indexer_head_count = 4;
        q4.indexer_key_length = 128;
        q4.indexer_top_k = 2048;
        q4.indexer_kpool_ratio = 4;
        q4.indexer_layers = 10;
        q4.trunk_tensor_bytes = 2635ULL * kMiB;
        q4.token_embd_bytes = 273ULL * kMiB;
        q4.expert_tensor_bytes = 20928ULL * kMiB;
        q4.ple_tensor_bytes = 10987ULL * kMiB;
        q4.total_tensor_bytes = q4.trunk_tensor_bytes + q4.expert_tensor_bytes + q4.ple_tensor_bytes;

        engine::hardware::GpuInfo rtx_p2 = gpu;
        rtx_p2.free_vram_bytes = 7559ULL * kMiB;

        auto abs_diff = [](std::uint64_t a, std::uint64_t b) {
            return (a > b) ? (a - b) : (b - a);
        };

        struct ProbePoint {
            std::uint64_t ctx;
            std::uint32_t ub;
            const char* tk;
            const char* tv;
            const char* dtk;
            const char* dtv;
            bool mtp;
            std::uint64_t actual_context_mib;
            std::uint64_t actual_compute_mib;
            std::uint64_t actual_moe_cache_mib;
        };

        // Includes training points (16K, 64K, 256K) and hold-out points (32K, 128K) from PC probes.
        const ProbePoint probes[] = {
            {16384,  128, "q4_0", "q4_0", "f16",  "f16",  true,  225,  228, 4158},
            {32768,  128, "q4_0", "q4_0", "f16",  "f16",  true,  378,  398, 3835}, // hold-out
            {65536,  128, "q4_0", "q4_0", "f16",  "f16",  true,  683,  400, 3528},
            {131072, 128, "q4_0", "q4_0", "f16",  "f16",  true,  1293, 453, 2866}, // hold-out
            {262144, 128, "q4_0", "q4_0", "f16",  "f16",  true,  2513, 719, 1380},
            {16384,  512, "q4_0", "q4_0", "f16",  "f16",  true,  225,  284, 4102},
            {16384,  512, "q8_0", "q8_0", "f16",  "f16",  true,  325,  284, 4002},
            {262144, 128, "q4_0", "q4_0", "f16",  "f16",  false, 1868, 719, 2063},
            {262144, 128, "q4_0", "q4_0", "q4_0", "q4_0", true,  2053, 719, 1839},
            // P2.6 256K ubatch sweep points (ub=64..2048, draft q4_0)
            {262144, 64,   "q4_0", "q4_0", "q4_0", "q4_0", true, 2053, 705, 1853},
            {262144, 256,  "q4_0", "q4_0", "q4_0", "q4_0", true, 2053, 746, 1812},
            {262144, 512,  "q4_0", "q4_0", "q4_0", "q4_0", true, 2053, 802, 1756},
            {262144, 768,  "q4_0", "q4_0", "q4_0", "q4_0", true, 2053, 859, 1672},
            {262144, 1024, "q4_0", "q4_0", "q4_0", "q4_0", true, 2053, 917, 1615},
            {262144, 1536, "q4_0", "q4_0", "q4_0", "q4_0", true, 2053, 1031, 1506},
            {262144, 2048, "q4_0", "q4_0", "q4_0", "q4_0", true, 2053, 1146, 1391},
        };

        for (const auto& pp : probes) {
            engine::memory::MemoryRequest req;
            req.context_size = pp.ctx;
            req.ubatch_size = pp.ub;
            req.batch_size = 4096;
            req.cache_type_k = pp.tk;
            req.cache_type_v = pp.tv;
            req.draft_cache_type_k = pp.dtk;
            req.draft_cache_type_v = pp.dtv;
            req.enable_mtp = pp.mtp;
            req.use_moe_cache = true;
            req.vram_reserve_bytes = 512ULL * kMiB;

            const auto plan = engine::memory::MemoryManager::plan_single_gpu(q4, rtx_p2, cpu, req);
            const auto& gb = plan.gpu_budget;
            const std::uint64_t pred_ctx_mib =
                (gb.kv_cache_bytes + gb.indexer_cache_bytes + gb.mtp_cache_bytes + gb.recurrent_state_bytes) / kMiB;
            const std::uint64_t pred_compute_mib = gb.scratch_bytes / kMiB;
            const std::uint64_t pred_weights_mib = gb.weights_bytes / kMiB;

            EXPECT_EQ(pred_weights_mib, 2362ULL); // token_embd excluded from GPU trunk
            EXPECT_TRUE(abs_diff(pred_ctx_mib, pp.actual_context_mib) <= 2ULL);
            EXPECT_TRUE(abs_diff(pred_compute_mib, pp.actual_compute_mib) <= 15ULL);
            EXPECT_TRUE(plan.warnings.empty());

            // Verify reserve is counted exactly once in required_bytes().
            const std::uint64_t manual_sum =
                gb.weights_bytes + gb.kv_cache_bytes + gb.indexer_cache_bytes +
                gb.mtp_cache_bytes + gb.recurrent_state_bytes + gb.scratch_bytes +
                gb.moe_cache_bytes + gb.reserve_bytes;
            EXPECT_EQ(gb.required_bytes(), manual_sum);
            EXPECT_EQ(gb.reserve_bytes, 512ULL * kMiB);
        }

        // Real qwen4exp on RTX 2060S at 256K long-context selects ub=2048, b=2048, draft q4_0 first.
        const auto q4_plan_256k =
            engine::scheduler::PlacementPlanner::plan(q4, {rtx_p2}, cpu, 262144, "long-context");
        EXPECT_TRUE(!q4_plan_256k.candidates.empty());
        EXPECT_EQ(q4_plan_256k.candidates[0].name, "moe_cache_kv_q4_q4_ub2048");
        EXPECT_EQ(q4_plan_256k.candidates[0].ubatch_size, 2048U);
        EXPECT_EQ(q4_plan_256k.candidates[0].batch_size, 2048U);
        EXPECT_EQ(q4_plan_256k.candidates[0].draft_cache_type_k, "q4_0");
        EXPECT_EQ(q4_plan_256k.candidates[0].draft_cache_type_v, "q4_0");

        // Missing SSM dims must emit explicit fallback warning
        engine::model::ModelMetadata partial_hybrid = q4;
        partial_hybrid.ssm_inner_size = 0;
        partial_hybrid.ssm_state_size = 0;
        engine::memory::MemoryRequest warn_req;
        warn_req.context_size = 16384;
        warn_req.ubatch_size = 128;
        warn_req.vram_reserve_bytes = 512ULL * kMiB;
        const auto warn_plan = engine::memory::MemoryManager::plan_single_gpu(partial_hybrid, rtx_p2, cpu, warn_req);
        EXPECT_TRUE(!warn_plan.warnings.empty());
    }

    // 11. P2.10: AutoTuner hardening — QA regression, VRAM excess, overlapping-range incumbent guard,
    //     extended compatibility checks, and all 4 goals on real P2 measured candidate metrics.
    {
        auto make_p2_att = [&](int idx, const std::string& name, std::uint32_t ub, std::uint32_t b,
                               const std::string& spec, const std::string& dtk,
                               double ttft, double ttft_lo, double ttft_hi,
                               double dec, double dec_lo, double dec_hi,
                               double tot, double tot_lo, double tot_hi,
                               std::uint64_t in_tok = 12054, bool qa_checked = true,
                               bool qa_ok = true, bool vram_ok = true) {
            engine::optimizer::TuneAttempt a;
            a.attempt_index = idx;
            a.candidate_name = name;
            a.config.name = name;
            a.config.ubatch_size = ub;
            a.config.batch_size = b;
            a.config.cache_type_k = "q4_0";
            a.config.cache_type_v = "q4_0";
            a.config.draft_cache_type_k = dtk;
            a.config.draft_cache_type_v = dtk;
            a.config.spec_type = spec;
            a.config.spec_draft_n_max = spec.empty() ? 0 : 2;
            a.metrics.ok = true;
            a.metrics.workload_id = "protocol:16k_long";
            a.metrics.measured_input_tokens = in_tok;
            a.metrics.ttft_ms = ttft;
            a.metrics.has_ttft = ttft > 0.0;
            a.metrics.ttft_ms_min = ttft_lo;
            a.metrics.ttft_ms_max = ttft_hi;
            a.metrics.warm_decode_tok_s = dec;
            a.metrics.decode_tok_s_min = dec_lo;
            a.metrics.decode_tok_s_max = dec_hi;
            a.metrics.total_time_s = tot;
            a.metrics.has_total_time = tot > 0.0;
            a.metrics.total_time_s_min = tot_lo;
            a.metrics.total_time_s_max = tot_hi;
            a.metrics.qa_checked = qa_checked;
            a.metrics.qa_passed = qa_ok;
            a.metrics.vram_within_budget = vram_ok;
            return a;
        };

        // 11a. All 4 goals on real P2 measured 12K/short numbers
        std::vector<engine::optimizer::TuneAttempt> p2_pool = {
            make_p2_att(1, "ub512_b1024", 512, 1024, "draft-mtp", "q4_0",
                        34455.1, 34308.2, 34752.9, 48.84, 44.65, 52.36, 39.623, 39.530, 40.167),
            make_p2_att(2, "ub1024_b2048", 1024, 2048, "draft-mtp", "q4_0",
                        22395.3, 22341.6, 22508.2, 47.86, 47.22, 49.50, 27.742, 27.547, 27.837),
            make_p2_att(3, "ub2048_b2048", 2048, 2048, "draft-mtp", "q4_0",
                        15849.7, 15844.5, 15858.5, 47.13, 46.20, 47.52, 21.255, 21.225, 21.370),
            make_p2_att(4, "mtp_off_ub2048", 2048, 2048, "", "",
                        2117.3, 2106.9, 2176.2, 39.36, 38.38, 39.90, 28.351, 28.224, 28.480),
        };
        // Exclude mtp_off_ub2048 (short input) by using consistent pool for interactive/long/balanced/warm-decode
        std::vector<engine::optimizer::TuneAttempt> p2_12k = {p2_pool[0], p2_pool[1], p2_pool[2]};
        const auto s_int = engine::optimizer::AutoTuner::select_best(p2_12k, "interactive");
        EXPECT_EQ(p2_12k[static_cast<std::size_t>(s_int.winner_index)].candidate_name, "ub2048_b2048");
        const auto s_long = engine::optimizer::AutoTuner::select_best(p2_12k, "long-context");
        EXPECT_EQ(p2_12k[static_cast<std::size_t>(s_long.winner_index)].candidate_name, "ub2048_b2048");
        const auto s_warm = engine::optimizer::AutoTuner::select_best(p2_12k, "warm-decode");
        EXPECT_EQ(p2_12k[static_cast<std::size_t>(s_warm.winner_index)].candidate_name, "ub512_b1024");
        const auto s_bal = engine::optimizer::AutoTuner::select_best(p2_12k, "balanced");
        EXPECT_EQ(p2_12k[static_cast<std::size_t>(s_bal.winner_index)].candidate_name, "ub2048_b2048");

        // 11b. Overlapping range preserves working incumbent (warm-decode: ub2048 [46.20-47.52] vs ub512 [44.65-52.36])
        engine::optimizer::SavedProfile inc;
        inc.config = p2_12k[2].config;
        inc.metrics = p2_12k[2].metrics;
        const auto s_overlap =
            engine::optimizer::AutoTuner::select_best(p2_12k, "warm-decode", "", 0, &inc);
        EXPECT_EQ(p2_12k[static_cast<std::size_t>(s_overlap.winner_index)].candidate_name, "ub2048_b2048");
        EXPECT_TRUE(s_overlap.rationale.find("overlapping") != std::string::npos);

        // Non-overlapping clear improvement selects challenger (long-context: ub2048 [21.22-21.37] beats ub512 [39.53-40.17])
        engine::optimizer::SavedProfile inc_slow;
        inc_slow.config = p2_12k[0].config;
        inc_slow.metrics = p2_12k[0].metrics;
        const auto s_clear =
            engine::optimizer::AutoTuner::select_best(p2_12k, "long-context", "", 0, &inc_slow);
        EXPECT_EQ(p2_12k[static_cast<std::size_t>(s_clear.winner_index)].candidate_name, "ub2048_b2048");

        // 11c. QA regression and VRAM excess reject even faster candidates; missing metrics rejected
        std::vector<engine::optimizer::TuneAttempt> guarded = {
            make_p2_att(1, "qa_fail_fast", 2048, 2048, "draft-mtp", "q4_0",
                        1000.0, 990.0, 1010.0, 90.0, 88.0, 92.0, 10.0, 9.8, 10.2, 12054, true, false, true),
            make_p2_att(2, "vram_over_fast", 2048, 2048, "draft-mtp", "q8_0",
                        1100.0, 1090.0, 1110.0, 85.0, 84.0, 86.0, 11.0, 10.8, 11.2, 12054, true, true, false),
            make_p2_att(3, "missing_tot", 2048, 2048, "draft-mtp", "q4_0",
                        1200.0, 1190.0, 1210.0, 80.0, 79.0, 81.0, 0.0, 0.0, 0.0, 12054, true, true, true),
            p2_12k[2],
        };
        const auto s_guard = engine::optimizer::AutoTuner::select_best(guarded, "long-context");
        EXPECT_EQ(guarded[static_cast<std::size_t>(s_guard.winner_index)].candidate_name, "ub2048_b2048");
        EXPECT_EQ(guarded[0].reject_reason, "QA regression");
        EXPECT_EQ(guarded[1].reject_reason, "VRAM budget exceeded");
        EXPECT_TRUE(guarded[2].reject_reason.find("total_time_s") != std::string::npos);

        // 11d. Extended compatibility checks: draft KV, spec_type, patch version, measured input length
        engine::optimizer::SavedProfile sp2;
        sp2.schema_version = 2;
        sp2.profile_key = "test_p210_compat";
        sp2.model_path = "/models/Qwen4-35B-A3B.gguf";
        sp2.model_id = engine::optimizer::AutoTuner::make_model_id(sp2.model_path, meta);
        sp2.model_arch = meta.architecture;
        sp2.llama_commit = "5dc06f60e";
        sp2.backend_patch_version = "0001+0002";
        sp2.context_size = 262144;
        sp2.goal = "long-context";
        sp2.cache_type_k = "q4_0";
        sp2.cache_type_v = "q4_0";
        sp2.draft_cache_type_k = "q4_0";
        sp2.draft_cache_type_v = "q4_0";
        sp2.spec_type = "draft-mtp";
        sp2.spec_draft_n_max = 2;
        sp2.measured_input_tokens = 12054;
        sp2.devices = {{gpu.uuid, gpu.pci_bus_id, gpu.name, gpu.pcie_gen, gpu.pcie_width}};
        sp2.config = p2_12k[2].config;
        sp2.metrics = p2_12k[2].metrics;

        const auto c_ok = engine::optimizer::AutoTuner::check_profile_compatibility(
            sp2, sp2.model_path, meta, {gpu}, "5dc06f60e", 262144, "long-context",
            "q4_0", "q4_0", "q4_0", "q4_0", "draft-mtp", "0001+0002", 12000);
        EXPECT_TRUE(c_ok.compatible);

        const auto c_bad = engine::optimizer::AutoTuner::check_profile_compatibility(
            sp2, sp2.model_path, meta, {gpu}, "5dc06f60e", 262144, "long-context",
            "q4_0", "q4_0", "f16", "f16", "off", "0001", 247560);
        EXPECT_TRUE(!c_bad.compatible);
        EXPECT_TRUE(c_bad.mismatches.size() >= 4U);

        // Save/load round-trip preserves new fields
        const auto p210_dir = std::filesystem::temp_directory_path() / "troxl_test_p210";
        std::filesystem::remove_all(p210_dir);
        engine::optimizer::AutoTuner::save_profile(p210_dir.string(), sp2);
        const auto sp2_loaded = engine::optimizer::AutoTuner::load_profile(p210_dir.string(), sp2.profile_key);
        std::filesystem::remove_all(p210_dir);
        EXPECT_TRUE(sp2_loaded.has_value());
        EXPECT_EQ(sp2_loaded->draft_cache_type_k, "q4_0");
        EXPECT_EQ(sp2_loaded->spec_type, "draft-mtp");
        EXPECT_EQ(sp2_loaded->backend_patch_version, "0001+0002");
        EXPECT_EQ(sp2_loaded->measured_input_tokens, 12054ULL);
        EXPECT_EQ(sp2_loaded->metrics.total_time_s_min, 21.225);
        EXPECT_TRUE(sp2_loaded->metrics.qa_checked && sp2_loaded->metrics.qa_passed);
    }

    std::cout << "test_planner PASSED\n";
    return 0;
}
