#include "engine/scheduler/PlacementPlanner.hpp"

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace engine::scheduler {

namespace {

constexpr std::uint64_t kMiB = 1024ULL * 1024ULL;

std::string format_share(double share) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2) << share;
    return oss.str();
}

void apply_cpu_affinity(PlacementConfig& cfg, const hardware::CpuInfo& cpu, bool leave_host_core) {
    const int phys = cpu.physical_cores > 0 ? cpu.physical_cores : std::max(1, cpu.logical_threads / 2);
    cfg.threads_batch = phys;
    if (leave_host_core && phys > 1) {
        cfg.threads = phys - 1;
        if (cpu.physical_cpu_ids.size() >= static_cast<std::size_t>(phys)) {
            std::vector<int> workers(cpu.physical_cpu_ids.begin() + 1, cpu.physical_cpu_ids.end());
            cfg.cpu_range = hardware::CPUDiscovery::format_cpu_list(workers);
            cfg.cpu_strict = true;
        }
    } else {
        cfg.threads = phys;
        if (!cpu.physical_cpu_range.empty()) {
            cfg.cpu_range = cpu.physical_cpu_range;
            cfg.cpu_strict = true;
        }
    }
}

} // namespace

std::vector<std::string> PlacementConfig::to_llama_server_args() const {
    std::vector<std::string> args;
    args.push_back("-ngl");
    args.push_back(std::to_string(n_gpu_layers));

    if (strategy == "moe_cache") {
        if (cpu_moe_all) {
            args.push_back("-cmoe");
        }
        if (moe_cache_mib < 0) {
            args.push_back("--moe-cache-fit");
            if (fit_target_mib > 0) {
                args.push_back("--fit-target");
                args.push_back(std::to_string(fit_target_mib));
            }
        } else if (moe_cache_mib > 0) {
            args.push_back("--moe-cache-mib");
            args.push_back(std::to_string(moe_cache_mib));
        }
        if (moe_cache_mib != 0 && moe_cache_cpu_share > 0.0) {
            args.push_back("--moe-cache-cpu-share");
            args.push_back(format_share(moe_cache_cpu_share));
        }
    } else if (strategy == "static_ncmoe" && n_cpu_moe > 0) {
        args.push_back("--n-cpu-moe");
        args.push_back(std::to_string(n_cpu_moe));
    }

    if (!load_mode.empty() && load_mode != "auto") {
        args.push_back("-lm");
        args.push_back(load_mode);
    }

    args.push_back("-ctk");
    args.push_back(cache_type_k);
    args.push_back("-ctv");
    args.push_back(cache_type_v);
    args.push_back("-fa");
    args.push_back(flash_attn ? "on" : "off");
    args.push_back("-c");
    args.push_back(std::to_string(context_size));
    args.push_back("-ub");
    args.push_back(std::to_string(ubatch_size));
    args.push_back("-b");
    args.push_back(std::to_string(batch_size));
    args.push_back("-np");
    args.push_back(std::to_string(parallel));
    args.push_back("-t");
    args.push_back(std::to_string(threads));
    args.push_back("-tb");
    args.push_back(std::to_string(threads_batch));

    if (!cpu_range.empty()) {
        args.push_back("--cpu-range");
        args.push_back(cpu_range);
        if (cpu_strict) {
            args.push_back("--cpu-strict");
            args.push_back("1");
        }
    }

    if (!spec_type.empty()) {
        args.push_back("--spec-type");
        args.push_back(spec_type);
        if (spec_type.find("draft") != std::string::npos && spec_draft_n_max > 0) {
            args.push_back("--spec-draft-n-max");
            args.push_back(std::to_string(spec_draft_n_max));
        }
    }

    if (!tensor_split.empty()) {
        args.push_back("--split-mode");
        args.push_back(split_mode);
        args.push_back("--tensor-split");
        args.push_back(tensor_split);
    }
    for (const auto& ot : override_tensors) {
        args.push_back("-ot");
        args.push_back(ot);
    }

    return args;
}

nlohmann::json PlacementConfig::to_json() const {
    return nlohmann::json{
        {"name", name},
        {"strategy", strategy},
        {"n_gpu_layers", n_gpu_layers},
        {"n_cpu_moe", n_cpu_moe},
        {"cpu_moe_all", cpu_moe_all},
        {"moe_cache_mib", moe_cache_mib},
        {"fit_target_mib", fit_target_mib},
        {"moe_cache_cpu_share", moe_cache_cpu_share},
        {"load_mode", load_mode},
        {"context_size", context_size},
        {"ubatch_size", ubatch_size},
        {"batch_size", batch_size},
        {"parallel", parallel},
        {"cache_type_k", cache_type_k},
        {"cache_type_v", cache_type_v},
        {"flash_attn", flash_attn},
        {"threads", threads},
        {"threads_batch", threads_batch},
        {"cpu_range", cpu_range},
        {"cpu_strict", cpu_strict},
        {"spec_type", spec_type},
        {"spec_draft_n_max", spec_draft_n_max},
        {"split_mode", split_mode},
        {"tensor_split", tensor_split},
        {"override_tensors", override_tensors},
    };
}

std::string PlacementConfig::canonical_signature() const {
    nlohmann::json j = to_json();
    j.erase("name");
    // nlohmann::json stores object keys sorted deterministically.
    return j.dump();
}

PlacementConfig PlacementConfig::from_json(const nlohmann::json& j) {
    PlacementConfig c;
    c.name = j.value("name", "");
    c.strategy = j.value("strategy", "moe_cache");
    c.n_gpu_layers = j.value("n_gpu_layers", 99);
    c.n_cpu_moe = j.value("n_cpu_moe", 0);
    c.cpu_moe_all = j.value("cpu_moe_all", false);
    c.moe_cache_mib = j.value("moe_cache_mib", 0);
    c.fit_target_mib = j.value("fit_target_mib", 512);
    c.moe_cache_cpu_share = j.value("moe_cache_cpu_share", 0.0);
    c.load_mode = j.value("load_mode", "auto");
    c.context_size = j.value("context_size", 16384ULL);
    c.ubatch_size = j.value("ubatch_size", 512U);
    c.batch_size = j.value("batch_size", 4096U);
    c.parallel = j.value("parallel", 1);
    c.cache_type_k = j.value("cache_type_k", "q8_0");
    c.cache_type_v = j.value("cache_type_v", "q8_0");
    c.flash_attn = j.value("flash_attn", true);
    c.threads = j.value("threads", 5);
    c.threads_batch = j.value("threads_batch", 6);
    c.cpu_range = j.value("cpu_range", "");
    c.cpu_strict = j.value("cpu_strict", false);
    c.spec_type = j.value("spec_type", "");
    c.spec_draft_n_max = j.value("spec_draft_n_max", 2);
    c.split_mode = j.value("split_mode", "layer");
    c.tensor_split = j.value("tensor_split", "");
    if (j.contains("override_tensors") && j["override_tensors"].is_array()) {
        c.override_tensors = j["override_tensors"].get<std::vector<std::string>>();
    }
    return c;
}

std::vector<PlacementConfig> PlacementPlanner::generate_candidates(
    const model::ModelMetadata& meta,
    const std::vector<hardware::GpuInfo>& gpus,
    const hardware::CpuInfo& cpu,
    std::uint64_t context_size,
    const std::string& goal) {
    std::vector<PlacementConfig> candidates;

    hardware::GpuInfo primary_gpu;
    if (!gpus.empty()) {
        primary_gpu = gpus.front();
    } else {
        primary_gpu.name = "No CUDA GPU";
    }

    const bool is_moe = (meta.expert_count > 0 && meta.expert_tensor_bytes > 0);
    const std::uint64_t reserve_mib = 512ULL;

    // Проверяем, помещается ли вся модель целиком в VRAM
    {
        memory::MemoryRequest full_req;
        full_req.context_size = context_size;
        full_req.ubatch_size = 512;
        full_req.enable_mtp = meta.has_mtp;
        full_req.use_moe_cache = false;
        full_req.n_cpu_moe = 0;
        full_req.vram_reserve_bytes = reserve_mib * kMiB;

        const auto full_plan = memory::MemoryManager::plan_single_gpu(meta, primary_gpu, cpu, full_req);
        if (full_plan.fits_vram && !gpus.empty()) {
            PlacementConfig cfg;
            cfg.name = "full_gpu";
            cfg.strategy = "full_gpu";
            cfg.n_gpu_layers = 99;
            cfg.context_size = context_size;
            cfg.ubatch_size = 512;
            cfg.batch_size = 2048;
            cfg.cache_type_k = "q8_0";
            cfg.cache_type_v = "q8_0";
            cfg.flash_attn = true;
            if (meta.has_mtp) {
                cfg.spec_type = "draft-mtp";
                cfg.spec_draft_n_max = 2;
            }
            apply_cpu_affinity(cfg, cpu, /*leave_host_core=*/false);
            cfg.estimated_memory = full_plan;
            candidates.push_back(std::move(cfg));
            return candidates;
        }
    }

    if (is_moe && !gpus.empty()) {
        auto make_moe_cache_candidate = [&](const std::string& name,
                                            const std::string& tk,
                                            const std::string& tv,
                                            double cpu_share,
                                            bool use_fit_flag,
                                            bool enable_mtp) {
            memory::MemoryRequest req;
            req.context_size = context_size;
            req.ubatch_size = 512;
            req.batch_size = 4096;
            req.cache_type_k = tk;
            req.cache_type_v = tv;
            req.enable_mtp = enable_mtp;
            req.use_moe_cache = true;
            req.vram_reserve_bytes = reserve_mib * kMiB;

            const auto plan = memory::MemoryManager::plan_single_gpu(meta, primary_gpu, cpu, req);
            PlacementConfig cfg;
            cfg.name = name;
            cfg.strategy = "moe_cache";
            cfg.n_gpu_layers = 99;
            cfg.cpu_moe_all = true;
            cfg.context_size = context_size;
            cfg.ubatch_size = 512;
            cfg.batch_size = 4096;
            cfg.cache_type_k = tk;
            cfg.cache_type_v = tv;
            cfg.flash_attn = true;
            cfg.load_mode = plan.can_pin_dio ? "dio" : "auto";
            cfg.moe_cache_cpu_share = cpu_share;
            cfg.fit_target_mib = static_cast<int>(reserve_mib);
            if (use_fit_flag) {
                cfg.moe_cache_mib = -1; // --moe-cache-fit
            } else {
                cfg.moe_cache_mib = static_cast<int>(plan.max_moe_cache_bytes / kMiB);
            }
            if (enable_mtp && meta.has_mtp) {
                cfg.spec_type = "draft-mtp";
                cfg.spec_draft_n_max = 2;
            }
            apply_cpu_affinity(cfg, cpu, /*leave_host_core=*/true);
            cfg.estimated_memory = plan;
            return cfg;
        };

        // Кандидат 1: динамический MoE-кэш (--moe-cache-fit) + cpu-share 0.95 + MTP (победитель Stage 1: 53.6 tok/s)
        auto c1 = make_moe_cache_candidate(
            "moe_cache_fit_share95", "q8_0", "q8_0", 0.95, /*use_fit_flag=*/true, /*enable_mtp=*/meta.has_mtp);
        candidates.push_back(c1);

        // Кандидат 2: альтернативный cpu-share 0.85 (или explicit cache size для сравнения)
        auto c2 = make_moe_cache_candidate(
            "moe_cache_fit_share85", "q8_0", "q8_0", 0.85, /*use_fit_flag=*/true, /*enable_mtp=*/meta.has_mtp);
        candidates.push_back(c2);

        // Если при длинном контексте (>= 128K) q8_0/q8_0 сжимает кэш ниже 1024 MiB, добавляем вариант q8_0/q4_0
        if (context_size >= 131072 && c1.estimated_memory.max_moe_cache_bytes < 1024ULL * kMiB) {
            auto c_q4v = make_moe_cache_candidate(
                "moe_cache_kv_q8_q4", "q8_0", "q4_0", 0.95, /*use_fit_flag=*/true, /*enable_mtp=*/meta.has_mtp);
            if (goal == "long-context") {
                candidates.insert(candidates.begin(), std::move(c_q4v));
                if (context_size >= 262144) {
                    auto c_q4kv = make_moe_cache_candidate(
                        "moe_cache_kv_q4_q4", "q4_0", "q4_0", 0.95, /*use_fit_flag=*/true, meta.has_mtp);
                    c_q4kv.ubatch_size = 128; // saves ~80-100 MiB compute mask VRAM for MoE cache at 256K
                    candidates.insert(candidates.begin() + 1, std::move(c_q4kv));
                }
            } else {
                candidates.push_back(std::move(c_q4v));
            }
        }

        // Кандидат 3: статический --n-cpu-moe N как надёжный запасной вариант
        memory::MemoryRequest st_req;
        st_req.context_size = context_size;
        st_req.ubatch_size = 512;
        st_req.cache_type_k = "q8_0";
        st_req.cache_type_v = "q8_0";
        st_req.enable_mtp = meta.has_mtp;
        st_req.use_moe_cache = false;
        st_req.vram_reserve_bytes = reserve_mib * kMiB;
        const auto probe_plan = memory::MemoryManager::plan_single_gpu(meta, primary_gpu, cpu, st_req);
        st_req.n_cpu_moe = probe_plan.min_static_n_cpu_moe;
        const auto st_plan = memory::MemoryManager::plan_single_gpu(meta, primary_gpu, cpu, st_req);

        PlacementConfig c_static;
        c_static.name = "static_ncmoe_" + std::to_string(st_req.n_cpu_moe);
        c_static.strategy = "static_ncmoe";
        c_static.n_gpu_layers = 99;
        c_static.n_cpu_moe = st_req.n_cpu_moe;
        c_static.context_size = context_size;
        c_static.ubatch_size = 512;
        c_static.batch_size = 2048;
        c_static.cache_type_k = "q8_0";
        c_static.cache_type_v = "q8_0";
        c_static.flash_attn = true;
        if (meta.has_mtp) {
            c_static.spec_type = "draft-mtp";
            c_static.spec_draft_n_max = 2;
        }
        apply_cpu_affinity(c_static, cpu, /*leave_host_core=*/false);
        c_static.estimated_memory = st_plan;
        candidates.push_back(std::move(c_static));
    } else {
        // Fallback (нет CUDA GPU или плотная модель больше VRAM): CPU-only / partial offload
        PlacementConfig cfg;
        cfg.name = gpus.empty() ? "cpu_only" : "partial_gpu_offload";
        cfg.strategy = "static_ncmoe";
        cfg.n_gpu_layers = gpus.empty() ? 0 : 20;
        cfg.context_size = context_size;
        cfg.ubatch_size = 512;
        cfg.batch_size = 2048;
        apply_cpu_affinity(cfg, cpu, /*leave_host_core=*/false);
        candidates.push_back(std::move(cfg));
    }

    return candidates;
}

std::optional<PlacementConfig> PlacementPlanner::oom_fallback(const PlacementConfig& failed_cfg) {
    PlacementConfig next = failed_cfg;
    if (next.strategy == "moe_cache" && next.moe_cache_mib < 0 && next.fit_target_mib > 0 && next.fit_target_mib < 1024) {
        next.fit_target_mib = 1024;
        next.name += "_margin1024";
        return next;
    }
    if (next.strategy == "moe_cache" && next.moe_cache_mib > 512) {
        next.moe_cache_mib = std::max(0, next.moe_cache_mib - 512);
        next.name += "_shrink_cache";
        return next;
    }
    if (next.cache_type_v == "q8_0") {
        next.cache_type_v = "q4_0";
        next.name += "_kv_q4v";
        return next;
    }
    if (next.strategy == "moe_cache" && next.moe_cache_mib != 0) {
        next.moe_cache_mib = 0;
        next.moe_cache_cpu_share = 0.0;
        next.name += "_no_cache";
        return next;
    }
    if (!next.spec_type.empty()) {
        next.spec_type.clear();
        next.name += "_no_spec";
        return next;
    }
    if (next.load_mode == "dio") {
        next.load_mode = "auto";
        next.name += "_mmap";
        return next;
    }
    return std::nullopt;
}

} // namespace engine::scheduler
