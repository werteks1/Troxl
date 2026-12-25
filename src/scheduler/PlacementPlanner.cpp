#include "engine/scheduler/PlacementPlanner.hpp"

#include <algorithm>
#include <cmath>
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

std::string device_name_for(const hardware::GpuInfo& g) {
    if (!g.backend_device_name.empty()) {
        return g.backend_device_name;
    }
    return "CUDA" + std::to_string(std::max(0, g.index));
}

double nominal_pcie_gbps(int gen, int width) {
    if (width <= 0) {
        return 0.0;
    }
    double per_lane = 0.985; // PCIe Gen3 default
    if (gen <= 1) per_lane = 0.25;
    else if (gen == 2) per_lane = 0.50;
    else if (gen == 3) per_lane = 0.985;
    else if (gen == 4) per_lane = 1.969;
    else per_lane = 3.938;
    return per_lane * static_cast<double>(width);
}

double effective_bw_gbps(const hardware::GpuInfo& g, const hardware::HardwareProfile* hw_profile) {
    if (hw_profile != nullptr) {
        for (const auto& tm : hw_profile->gpu_transfers) {
            const bool match = (!g.uuid.empty() && tm.gpu_uuid == g.uuid) ||
                               (g.uuid.empty() && tm.gpu_index == g.index);
            if (match && tm.measured && tm.h2d_gbps > 0.0 && tm.d2h_gbps > 0.0) {
                return std::min(tm.h2d_gbps, tm.d2h_gbps);
            }
        }
    }
    return nominal_pcie_gbps(g.pcie_gen, g.pcie_width);
}

double estimate_pair_transfer_overhead_ms(const hardware::GpuInfo& primary,
                                          const hardware::GpuInfo& secondary,
                                          const hardware::HardwareProfile* hw_profile) {
    if (hw_profile != nullptr) {
        for (const auto& link : hw_profile->peer_links) {
            const bool match = (!primary.uuid.empty() && !secondary.uuid.empty() &&
                                link.src_uuid == primary.uuid && link.dst_uuid == secondary.uuid) ||
                               (link.src_index == primary.index && link.dst_index == secondary.index);
            if (match && link.activation_latency_us > 0.0) {
                const double bw = std::max(0.2, link.bandwidth_gbps);
                const double extra_us = 16.0 / bw;
                return (link.activation_latency_us * 2.0 + extra_us) / 1000.0;
            }
        }
    }
    const double bw_p = effective_bw_gbps(primary, hw_profile);
    const double bw_s = effective_bw_gbps(secondary, hw_profile);
    double bottleneck = 0.85;
    if (bw_p > 0.0 && bw_s > 0.0) {
        bottleneck = std::min(bw_p, bw_s);
    } else if (bw_s > 0.0) {
        bottleneck = bw_s;
    } else if (bw_p > 0.0) {
        bottleneck = bw_p;
    }
    // Hidden-state activation round-trip across layer split boundary + PCIe serialization cost.
    const double lat_us = 18.0 + (16.0 / std::max(0.2, bottleneck));
    return (lat_us * 2.0) / 1000.0;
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
    if (!draft_cache_type_k.empty()) {
        args.push_back("-ctkd");
        args.push_back(draft_cache_type_k);
    }
    if (!draft_cache_type_v.empty()) {
        args.push_back("-ctvd");
        args.push_back(draft_cache_type_v);
    }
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

    if (!backend_devices.empty()) {
        std::string devs;
        for (std::size_t i = 0; i < backend_devices.size(); ++i) {
            if (i > 0) devs += ",";
            devs += backend_devices[i];
        }
        args.push_back("-dev");
        args.push_back(devs);
    }
    if (main_gpu >= 0) {
        args.push_back("-mg");
        args.push_back(std::to_string(main_gpu));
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
        {"draft_cache_type_k", draft_cache_type_k},
        {"draft_cache_type_v", draft_cache_type_v},
        {"flash_attn", flash_attn},
        {"threads", threads},
        {"threads_batch", threads_batch},
        {"cpu_range", cpu_range},
        {"cpu_strict", cpu_strict},
        {"spec_type", spec_type},
        {"spec_draft_n_max", spec_draft_n_max},
        {"split_mode", split_mode},
        {"tensor_split", tensor_split},
        {"selected_gpu_uuids", selected_gpu_uuids},
        {"selected_pci_bus_ids", selected_pci_bus_ids},
        {"backend_devices", backend_devices},
        {"main_gpu", main_gpu},
        {"is_multi_gpu", is_multi_gpu},
        {"estimated_transfer_overhead_ms", estimated_transfer_overhead_ms},
        {"capacity_benefit_note", capacity_benefit_note},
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
    c.draft_cache_type_k = j.value("draft_cache_type_k", "");
    c.draft_cache_type_v = j.value("draft_cache_type_v", "");
    c.flash_attn = j.value("flash_attn", true);
    c.threads = j.value("threads", 5);
    c.threads_batch = j.value("threads_batch", 6);
    c.cpu_range = j.value("cpu_range", "");
    c.cpu_strict = j.value("cpu_strict", false);
    c.spec_type = j.value("spec_type", "");
    c.spec_draft_n_max = j.value("spec_draft_n_max", 2);
    c.split_mode = j.value("split_mode", "layer");
    c.tensor_split = j.value("tensor_split", "");
    if (j.contains("selected_gpu_uuids") && j["selected_gpu_uuids"].is_array()) {
        c.selected_gpu_uuids = j["selected_gpu_uuids"].get<std::vector<std::string>>();
    }
    if (j.contains("selected_pci_bus_ids") && j["selected_pci_bus_ids"].is_array()) {
        c.selected_pci_bus_ids = j["selected_pci_bus_ids"].get<std::vector<std::string>>();
    }
    if (j.contains("backend_devices") && j["backend_devices"].is_array()) {
        c.backend_devices = j["backend_devices"].get<std::vector<std::string>>();
    }
    c.main_gpu = j.value("main_gpu", -1);
    c.is_multi_gpu = j.value("is_multi_gpu", false);
    c.estimated_transfer_overhead_ms = j.value("estimated_transfer_overhead_ms", 0.0);
    c.capacity_benefit_note = j.value("capacity_benefit_note", "");
    if (j.contains("override_tensors") && j["override_tensors"].is_array()) {
        c.override_tensors = j["override_tensors"].get<std::vector<std::string>>();
    }
    return c;
}

std::vector<hardware::GpuInfo> PlacementPlanner::rank_gpus(
    const std::vector<hardware::GpuInfo>& gpus,
    const hardware::HardwareProfile* hw_profile) {
    std::vector<hardware::GpuInfo> ranked = gpus;
    std::sort(ranked.begin(), ranked.end(), [&](const auto& a, const auto& b) {
        const bool a_has_free = a.free_vram_bytes > 0;
        const bool b_has_free = b.free_vram_bytes > 0;
        if (a_has_free != b_has_free) return a_has_free > b_has_free;
        if (a.has_tensor_cores != b.has_tensor_cores) return a.has_tensor_cores > b.has_tensor_cores;
        const double a_bw = effective_bw_gbps(a, hw_profile);
        const double b_bw = effective_bw_gbps(b, hw_profile);
        if (a_bw != b_bw) return a_bw > b_bw;
        if (a.free_vram_bytes != b.free_vram_bytes) return a.free_vram_bytes > b.free_vram_bytes;
        if (a.total_vram_bytes != b.total_vram_bytes) return a.total_vram_bytes > b.total_vram_bytes;
        const int a_sm = a.sm_major * 10 + a.sm_minor;
        const int b_sm = b.sm_major * 10 + b.sm_minor;
        if (a_sm != b_sm) return a_sm > b_sm;
        // Deterministic tie-breaker independent of discovery index.
        if (a.uuid != b.uuid) return a.uuid < b.uuid;
        return a.pci_bus_id < b.pci_bus_id;
    });
    return ranked;
}

PlanResult PlacementPlanner::plan(
    const model::ModelMetadata& meta,
    const std::vector<hardware::GpuInfo>& gpus,
    const hardware::CpuInfo& cpu,
    std::uint64_t context_size,
    const std::string& goal,
    const PlannerOptions& opts,
    const hardware::HardwareProfile* hw_profile) {
    PlanResult result;

    // Never silently shrink the requested context.
    if (meta.context_length > 0 && context_size > meta.context_length) {
        RejectedCandidate rej;
        rej.name = "context_limit";
        rej.reason = "Requested context " + std::to_string(context_size) +
                     " exceeds model max context " + std::to_string(meta.context_length);
        result.rejected.push_back(std::move(rej));
        return result;
    }

    const std::uint64_t explicit_reserve_bytes = opts.vram_reserve_mib * kMiB;
    const auto ranked = rank_gpus(gpus, hw_profile);

    auto tag_single_gpu = [&](PlacementConfig& cfg, const hardware::GpuInfo& primary) {
        cfg.selected_gpu_uuids = {primary.uuid};
        cfg.selected_pci_bus_ids = {primary.pci_bus_id};
        cfg.is_multi_gpu = false;
        cfg.estimated_transfer_overhead_ms = 0.0;
        if (ranked.size() > 1) {
            cfg.backend_devices = {device_name_for(primary)};
            cfg.main_gpu = 0;
        }
    };

    auto accept_or_reject_gpu = [&](PlacementConfig cfg) {
        if (cfg.estimated_memory.fits_vram) {
            result.candidates.push_back(std::move(cfg));
        } else {
            RejectedCandidate rej;
            rej.name = cfg.name;
            rej.reason = cfg.estimated_memory.rejection_reason.empty()
                             ? "Insufficient VRAM"
                             : cfg.estimated_memory.rejection_reason;
            rej.estimated_memory = std::move(cfg.estimated_memory);
            result.rejected.push_back(std::move(rej));
        }
    };

    hardware::GpuInfo primary_gpu;
    if (!ranked.empty()) {
        primary_gpu = ranked.front();
    } else {
        primary_gpu.name = "No CUDA GPU";
    }

    const bool is_moe = (meta.expert_count > 0 && meta.expert_tensor_bytes > 0);
    const bool has_usable_secondary = (ranked.size() >= 2 && ranked[1].free_vram_bytes > 0);

    // Проверяем, помещается ли вся модель целиком в VRAM основной карты
    if (!ranked.empty()) {
        memory::MemoryRequest full_req;
        full_req.context_size = context_size;
        full_req.ubatch_size = 512;
        full_req.enable_mtp = meta.has_mtp;
        full_req.use_moe_cache = false;
        full_req.n_cpu_moe = 0;
        full_req.vram_reserve_bytes = explicit_reserve_bytes;

        const auto full_plan = memory::MemoryManager::plan_single_gpu(meta, primary_gpu, cpu, full_req);
        if (full_plan.fits_vram) {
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
            tag_single_gpu(cfg, primary_gpu);
            cfg.estimated_memory = full_plan;
            result.candidates.push_back(std::move(cfg));
            return result;
        }
    }

    auto make_two_gpu_candidate = [&](const std::string& name,
                                      const std::string& tk,
                                      const std::string& tv,
                                      std::uint32_t ubatch_size,
                                      int w0_pct,
                                      int w1_pct,
                                      bool single_gpu_q8_rejected,
                                      std::uint64_t single_gpu_q8_cache) {
        const auto& g0 = ranked[0];
        const auto& g1 = ranked[1];
        memory::MemoryRequest req;
        req.context_size = context_size;
        req.ubatch_size = ubatch_size;
        req.batch_size = 4096;
        req.cache_type_k = tk;
        req.cache_type_v = tv;
        req.enable_mtp = meta.has_mtp;
        req.use_moe_cache = is_moe;
        req.vram_reserve_bytes = explicit_reserve_bytes;

        const auto mg_plan = memory::MemoryManager::plan_multi_gpu(
            meta, {g0, g1}, {static_cast<double>(w0_pct), static_cast<double>(w1_pct)}, cpu, req);

        PlacementConfig cfg;
        cfg.name = name;
        cfg.strategy = is_moe ? "moe_cache" : "static_ncmoe";
        cfg.n_gpu_layers = 99;
        cfg.cpu_moe_all = is_moe;
        cfg.context_size = context_size;
        cfg.ubatch_size = ubatch_size;
        cfg.batch_size = 4096;
        cfg.cache_type_k = tk;
        cfg.cache_type_v = tv;
        cfg.flash_attn = true;
        cfg.load_mode = (is_moe && mg_plan.can_pin_dio) ? "dio" : "auto";
        cfg.moe_cache_cpu_share = is_moe ? 0.95 : 0.0;
        cfg.fit_target_mib = static_cast<int>(mg_plan.gpu_budget.reserve_bytes / kMiB);
        cfg.moe_cache_mib = is_moe ? -1 : 0;
        if (meta.has_mtp) {
            cfg.spec_type = "draft-mtp";
            cfg.spec_draft_n_max = 2;
        }
        apply_cpu_affinity(cfg, cpu, /*leave_host_core=*/is_moe);

        cfg.split_mode = "layer";
        cfg.tensor_split = std::to_string(w0_pct) + "," + std::to_string(w1_pct);
        cfg.selected_gpu_uuids = {g0.uuid, g1.uuid};
        cfg.selected_pci_bus_ids = {g0.pci_bus_id, g1.pci_bus_id};
        cfg.backend_devices = {device_name_for(g0), device_name_for(g1)};
        cfg.main_gpu = 0;
        cfg.is_multi_gpu = true;
        cfg.estimated_transfer_overhead_ms = estimate_pair_transfer_overhead_ms(g0, g1, hw_profile);
        cfg.estimated_memory = mg_plan;

        if (mg_plan.fits_vram) {
            if (single_gpu_q8_rejected && tk == "q8_0" && tv == "q8_0") {
                cfg.capacity_benefit_note =
                    "2-GPU unlocks " + tk + "/" + tv + " at ctx=" + std::to_string(context_size) +
                    " (rejected on single GPU) with " +
                    std::to_string(mg_plan.max_moe_cache_bytes / kMiB) + " MiB combined MoE cache";
            } else if (is_moe && mg_plan.max_moe_cache_bytes > single_gpu_q8_cache + 512ULL * kMiB &&
                       tk == "q8_0" && tv == "q8_0") {
                cfg.capacity_benefit_note =
                    "2-GPU adds +" +
                    std::to_string((mg_plan.max_moe_cache_bytes - single_gpu_q8_cache) / kMiB) +
                    " MiB combined MoE cache vs single GPU";
            }
        }
        return cfg;
    };

    if (is_moe && !ranked.empty()) {
        auto make_moe_cache_candidate = [&](const std::string& name,
                                            const std::string& tk,
                                            const std::string& tv,
                                            double cpu_share,
                                            std::uint32_t ubatch_size,
                                            bool use_fit_flag,
                                            bool enable_mtp,
                                            std::uint32_t batch_size = 4096,
                                            const std::string& dtk = "",
                                            const std::string& dtv = "") {
            memory::MemoryRequest req;
            req.context_size = context_size;
            req.ubatch_size = ubatch_size;
            req.batch_size = batch_size;
            req.cache_type_k = tk;
            req.cache_type_v = tv;
            req.draft_cache_type_k = dtk;
            req.draft_cache_type_v = dtv;
            req.enable_mtp = enable_mtp;
            req.use_moe_cache = true;
            req.vram_reserve_bytes = explicit_reserve_bytes;

            const auto plan = memory::MemoryManager::plan_single_gpu(meta, primary_gpu, cpu, req);
            PlacementConfig cfg;
            cfg.name = name;
            cfg.strategy = "moe_cache";
            cfg.n_gpu_layers = 99;
            cfg.cpu_moe_all = true;
            cfg.context_size = context_size;
            cfg.ubatch_size = ubatch_size;
            cfg.batch_size = batch_size;
            cfg.cache_type_k = tk;
            cfg.cache_type_v = tv;
            cfg.flash_attn = true;
            cfg.load_mode = plan.can_pin_dio ? "dio" : "auto";
            cfg.moe_cache_cpu_share = cpu_share;
            cfg.fit_target_mib = static_cast<int>(plan.gpu_budget.reserve_bytes / kMiB);
            if (use_fit_flag) {
                cfg.moe_cache_mib = -1; // --moe-cache-fit
            } else {
                cfg.moe_cache_mib = static_cast<int>(plan.max_moe_cache_bytes / kMiB);
            }
            if (enable_mtp && meta.has_mtp) {
                cfg.spec_type = "draft-mtp";
                cfg.spec_draft_n_max = 2;
                cfg.draft_cache_type_k = dtk;
                cfg.draft_cache_type_v = dtv;
            }
            apply_cpu_affinity(cfg, cpu, /*leave_host_core=*/true);
            tag_single_gpu(cfg, primary_gpu);
            cfg.estimated_memory = plan;
            return cfg;
        };

        auto c1 = make_moe_cache_candidate(
            "moe_cache_fit_share95", "q8_0", "q8_0", 0.95, 512, /*use_fit_flag=*/true, /*enable_mtp=*/meta.has_mtp);
        auto c2 = make_moe_cache_candidate(
            "moe_cache_fit_share85", "q8_0", "q8_0", 0.85, 512, /*use_fit_flag=*/true, /*enable_mtp=*/meta.has_mtp);

        const bool single_q8_rejected = !c1.estimated_memory.fits_vram;
        const std::uint64_t single_q8_cache = c1.estimated_memory.max_moe_cache_bytes;

        std::vector<PlacementConfig> ordered;
        const bool need_kv_quant =
            (context_size >= 131072) &&
            (single_q8_rejected || single_q8_cache < 1024ULL * kMiB);

        if (need_kv_quant) {
            const bool is_256k = (context_size >= 262144);
            const std::string q4_dtk = (is_256k && meta.has_mtp) ? "q4_0" : "";
            const std::string q4_dtv = (is_256k && meta.has_mtp) ? "q4_0" : "";
            auto c_q4v = make_moe_cache_candidate(
                "moe_cache_kv_q8_q4", "q8_0", "q4_0", 0.95, 512, /*use_fit_flag=*/true, /*enable_mtp=*/meta.has_mtp);
            auto c_q4kv = make_moe_cache_candidate(
                "moe_cache_kv_q4_q4", "q4_0", "q4_0", 0.95, 512U,
                /*use_fit_flag=*/true, /*enable_mtp=*/meta.has_mtp,
                /*batch_size=*/is_256k ? 1024U : 4096U, q4_dtk, q4_dtv);
            if (goal == "long-context") {
                if (is_256k) {
                    auto c_q4kv_2048 = make_moe_cache_candidate(
                        "moe_cache_kv_q4_q4_ub2048", "q4_0", "q4_0", 0.95, 2048U,
                        /*use_fit_flag=*/true, /*enable_mtp=*/meta.has_mtp,
                        /*batch_size=*/2048U, q4_dtk, q4_dtv);
                    if (c_q4kv_2048.estimated_memory.fits_vram &&
                        c_q4kv_2048.estimated_memory.max_moe_cache_bytes >= 512ULL * kMiB) {
                        ordered.push_back(std::move(c_q4kv_2048));
                    } else {
                        RejectedCandidate rej;
                        rej.name = c_q4kv_2048.name;
                        rej.reason = c_q4kv_2048.estimated_memory.rejection_reason.empty()
                                         ? "Insufficient MoE cache headroom (< 512 MiB) for ub=2048 at 256K"
                                         : c_q4kv_2048.estimated_memory.rejection_reason;
                        rej.estimated_memory = std::move(c_q4kv_2048.estimated_memory);
                        result.rejected.push_back(std::move(rej));
                    }
                    ordered.push_back(std::move(c_q4kv));
                    ordered.push_back(std::move(c_q4v));
                } else {
                    ordered.push_back(std::move(c_q4v));
                }
                ordered.push_back(std::move(c1));
                ordered.push_back(std::move(c2));
            } else {
                ordered.push_back(std::move(c1));
                ordered.push_back(std::move(c2));
                ordered.push_back(std::move(c_q4v));
                if (is_256k) {
                    ordered.push_back(std::move(c_q4kv));
                }
            }
        } else {
            ordered.push_back(std::move(c1));
            ordered.push_back(std::move(c2));
        }

        for (auto& c : ordered) {
            accept_or_reject_gpu(std::move(c));
        }

        // Статический --n-cpu-moe N как надёжный запасной вариант
        memory::MemoryRequest st_req;
        st_req.context_size = context_size;
        st_req.ubatch_size = 512;
        st_req.cache_type_k = "q8_0";
        st_req.cache_type_v = "q8_0";
        st_req.enable_mtp = meta.has_mtp;
        st_req.use_moe_cache = false;
        st_req.vram_reserve_bytes = explicit_reserve_bytes;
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
        tag_single_gpu(c_static, primary_gpu);
        c_static.estimated_memory = st_plan;
        accept_or_reject_gpu(std::move(c_static));

        // 2-GPU layer-split candidates (VRAM-proportional and primary-heavy asymmetric)
        if (has_usable_secondary) {
            const double f0 = static_cast<double>(ranked[0].free_vram_bytes);
            const double f1 = static_cast<double>(ranked[1].free_vram_bytes);
            int prop0 = static_cast<int>(std::round((f0 / (f0 + f1)) * 100.0));
            prop0 = std::clamp(prop0, 50, 90);
            int prop1 = 100 - prop0;

            accept_or_reject_gpu(make_two_gpu_candidate(
                "multi_gpu_prop_" + std::to_string(prop0) + "_" + std::to_string(prop1),
                "q8_0", "q8_0", 512, prop0, prop1, single_q8_rejected, single_q8_cache));
            accept_or_reject_gpu(make_two_gpu_candidate(
                "multi_gpu_asym_75_25",
                "q8_0", "q8_0", 512, 75, 25, single_q8_rejected, single_q8_cache));
        }
    } else if (ranked.empty()) {
        memory::MemoryRequest cpu_req;
        cpu_req.context_size = context_size;
        cpu_req.ubatch_size = 512;
        cpu_req.batch_size = 2048;
        cpu_req.cache_type_k = "q8_0";
        cpu_req.cache_type_v = "q8_0";
        cpu_req.use_moe_cache = false;
        const auto cpu_plan = memory::MemoryManager::plan_cpu_only(meta, cpu, cpu_req);

        PlacementConfig cfg;
        cfg.name = "cpu_only";
        cfg.strategy = "static_ncmoe";
        cfg.n_gpu_layers = 0;
        cfg.context_size = context_size;
        cfg.ubatch_size = 512;
        cfg.batch_size = 2048;
        cfg.cache_type_k = "q8_0";
        cfg.cache_type_v = "q8_0";
        apply_cpu_affinity(cfg, cpu, /*leave_host_core=*/false);
        cfg.estimated_memory = cpu_plan;

        if (cpu.available && !cpu_plan.fits_ram) {
            RejectedCandidate rej;
            rej.name = cfg.name;
            rej.reason = cpu_plan.rejection_reason;
            rej.estimated_memory = cpu_plan;
            result.rejected.push_back(std::move(rej));
        } else {
            result.candidates.push_back(std::move(cfg));
        }
    } else {
        // Dense model larger than a single GPU: partial offload with explicit VRAM check
        memory::MemoryRequest part_req;
        part_req.context_size = context_size;
        part_req.ubatch_size = 512;
        part_req.batch_size = 2048;
        part_req.use_moe_cache = false;
        part_req.vram_reserve_bytes = explicit_reserve_bytes;
        const auto part_plan = memory::MemoryManager::plan_single_gpu(meta, primary_gpu, cpu, part_req);

        PlacementConfig cfg;
        cfg.name = "partial_gpu_offload";
        cfg.strategy = "static_ncmoe";
        cfg.n_gpu_layers = 20;
        cfg.context_size = context_size;
        cfg.ubatch_size = 512;
        cfg.batch_size = 2048;
        apply_cpu_affinity(cfg, cpu, /*leave_host_core=*/false);
        tag_single_gpu(cfg, primary_gpu);
        cfg.estimated_memory = part_plan;
        if (primary_gpu.free_vram_bytes == 0) {
            RejectedCandidate rej;
            rej.name = cfg.name;
            rej.reason = part_plan.rejection_reason;
            rej.estimated_memory = part_plan;
            result.rejected.push_back(std::move(rej));
        } else {
            result.candidates.push_back(std::move(cfg));
        }

        if (has_usable_secondary) {
            const double f0 = static_cast<double>(ranked[0].free_vram_bytes);
            const double f1 = static_cast<double>(ranked[1].free_vram_bytes);
            int prop0 = std::clamp(static_cast<int>(std::round((f0 / (f0 + f1)) * 100.0)), 50, 90);
            int prop1 = 100 - prop0;
            accept_or_reject_gpu(make_two_gpu_candidate(
                "multi_gpu_dense_" + std::to_string(prop0) + "_" + std::to_string(prop1),
                "q8_0", "q8_0", 512, prop0, prop1, /*single_gpu_q8_rejected=*/true, 0));
        }
    }

    return result;
}

std::vector<PlacementConfig> PlacementPlanner::generate_candidates(
    const model::ModelMetadata& meta,
    const std::vector<hardware::GpuInfo>& gpus,
    const hardware::CpuInfo& cpu,
    std::uint64_t context_size,
    const std::string& goal) {
    return plan(meta, gpus, cpu, context_size, goal, {}).candidates;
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
