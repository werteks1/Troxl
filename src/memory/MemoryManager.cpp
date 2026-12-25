#include "engine/memory/MemoryManager.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <sstream>

namespace engine::memory {

namespace {

constexpr std::uint64_t kMiB = 1024ULL * 1024ULL;
constexpr std::uint64_t kGiB = 1024ULL * 1024ULL * 1024ULL;

std::uint64_t sat_add(std::uint64_t a, std::uint64_t b) {
    if (a > std::numeric_limits<std::uint64_t>::max() - b) {
        return std::numeric_limits<std::uint64_t>::max();
    }
    return a + b;
}

std::uint64_t sat_sub(std::uint64_t a, std::uint64_t b) {
    return (a > b) ? (a - b) : 0ULL;
}

std::uint64_t mib_ceil(std::uint64_t bytes) {
    return (bytes + kMiB - 1ULL) / kMiB;
}

std::uint64_t resolve_trunk_bytes(const model::ModelMetadata& meta) {
    if (meta.trunk_tensor_bytes > 0) {
        // token_embd.weight stays on host CPU in llama.cpp.
        return sat_sub(meta.trunk_tensor_bytes, meta.token_embd_bytes);
    }
    return sat_sub(
        sat_sub(sat_sub(meta.total_tensor_bytes, meta.expert_tensor_bytes), meta.ple_tensor_bytes),
        meta.token_embd_bytes);
}

std::string format_device_label(const DeviceBudget& b) {
    std::ostringstream oss;
    if (b.gpu_index >= 0) {
        oss << "GPU " << b.gpu_index << " (" << (b.device_name.empty() ? "CUDA" : b.device_name) << ")";
    } else {
        oss << (b.device_name.empty() ? "Device" : b.device_name);
    }
    return oss.str();
}

} // namespace

std::uint64_t DeviceBudget::required_bytes() const {
    std::uint64_t total = weights_bytes;
    total = sat_add(total, kv_cache_bytes);
    total = sat_add(total, indexer_cache_bytes);
    total = sat_add(total, mtp_cache_bytes);
    total = sat_add(total, recurrent_state_bytes);
    total = sat_add(total, scratch_bytes);
    total = sat_add(total, moe_cache_bytes);
    total = sat_add(total, reserve_bytes);
    return total;
}

std::uint64_t DeviceBudget::deficit_bytes() const {
    return sat_sub(required_bytes(), available_bytes);
}

bool DeviceBudget::fits() const {
    return (available_bytes > 0) && (required_bytes() <= available_bytes);
}

std::string DeviceBudget::format_breakdown() const {
    std::ostringstream oss;
    oss << format_device_label(*this)
        << ": weights=" << (weights_bytes / kMiB) << " MiB"
        << ", kv=" << (kv_cache_bytes / kMiB) << " MiB";
    if (indexer_cache_bytes > 0) {
        oss << ", idx=" << (indexer_cache_bytes / kMiB) << " MiB";
    }
    if (mtp_cache_bytes > 0) {
        oss << ", mtp=" << (mtp_cache_bytes / kMiB) << " MiB";
    }
    oss << ", ssm=" << (recurrent_state_bytes / kMiB) << " MiB"
        << ", scratch=" << (scratch_bytes / kMiB) << " MiB"
        << ", moe_cache=" << (moe_cache_bytes / kMiB) << " MiB"
        << ", reserve=" << (reserve_bytes / kMiB) << " MiB"
        << ", required=" << mib_ceil(required_bytes()) << " MiB"
        << ", available=" << (available_bytes / kMiB) << " MiB";
    const std::uint64_t def = deficit_bytes();
    if (def > 0) {
        oss << ", deficit=" << mib_ceil(def) << " MiB";
    } else if (available_bytes == 0) {
        oss << ", deficit=" << mib_ceil(required_bytes()) << " MiB (0 MiB free)";
    }
    return oss.str();
}

double MemoryManager::bytes_per_kv_element(const std::string& kv_type) {
    if (kv_type == "f32") return 4.0;
    if (kv_type == "f16" || kv_type == "bf16") return 2.0;
    if (kv_type == "q8_0") return 34.0 / 32.0;
    if (kv_type == "q4_0") return 18.0 / 32.0;
    if (kv_type == "q4_1") return 20.0 / 32.0;
    if (kv_type == "q5_0") return 22.0 / 32.0;
    if (kv_type == "q5_1") return 24.0 / 32.0;
    return 2.0;
}

std::uint64_t MemoryManager::compute_vram_reserve_bytes(const hardware::GpuInfo& gpu,
                                                        std::uint64_t explicit_reserve_bytes) {
    if (explicit_reserve_bytes > 0) {
        return explicit_reserve_bytes;
    }
    constexpr std::uint64_t kMinReserve = 512ULL * kMiB;
    constexpr std::uint64_t kMaxReserve = 1536ULL * kMiB;
    const std::uint64_t pct_base = static_cast<std::uint64_t>(static_cast<double>(gpu.total_vram_bytes) * 0.06);
    const std::uint64_t base = std::max(kMinReserve, pct_base);
    const std::uint64_t used = sat_sub(gpu.total_vram_bytes, gpu.free_vram_bytes);
    const std::uint64_t bg_jitter =
        (used > 256ULL * kMiB) ? std::min<std::uint64_t>(256ULL * kMiB, sat_sub(used, 256ULL * kMiB) / 2ULL) : 0ULL;
    return std::clamp(sat_add(base, bg_jitter), kMinReserve, kMaxReserve);
}

std::uint64_t MemoryManager::estimate_kv_cache_bytes(const model::ModelMetadata& meta,
                                                     std::uint64_t context_size,
                                                     const std::string& type_k,
                                                     const std::string& type_v) {
    const std::uint64_t l_attn =
        meta.full_attention_layers > 0 ? meta.full_attention_layers : meta.block_count;
    const std::uint64_t h_kv =
        meta.attention_head_count_kv > 0 ? meta.attention_head_count_kv : meta.attention_head_count;
    const std::uint64_t d_k =
        meta.head_dim_k > 0
            ? meta.head_dim_k
            : (meta.attention_head_count > 0 ? meta.embedding_length / meta.attention_head_count : 128);
    const std::uint64_t d_v = meta.head_dim_v > 0 ? meta.head_dim_v : d_k;

    const double bpe_k = bytes_per_kv_element(type_k);
    const double bpe_v = bytes_per_kv_element(type_v);
    const double raw = static_cast<double>(l_attn) * static_cast<double>(h_kv) *
                       static_cast<double>(context_size) *
                       (static_cast<double>(d_k) * bpe_k + static_cast<double>(d_v) * bpe_v);
    if (meta.indexer_key_length > 0) {
        // Exact hybrid-idx accounting adds mem_idx + MTP separately; add only target context metadata pad (~5 MiB).
        return sat_add(static_cast<std::uint64_t>(std::llround(raw)), 5ULL * kMiB);
    }
    // ~4% на выравнивание блоков GGML и метаданные для классических моделей без метаданных индексатора
    return static_cast<std::uint64_t>(raw * 1.04);
}

std::uint64_t MemoryManager::estimate_indexer_cache_bytes(const model::ModelMetadata& meta,
                                                          std::uint64_t context_size,
                                                          const std::string& type_k) {
    if (meta.indexer_key_length == 0) {
        return 0;
    }
    const std::uint64_t layers =
        meta.indexer_layers > 0
            ? meta.indexer_layers
            : (meta.full_attention_layers > 0 ? meta.full_attention_layers : meta.block_count);
    const std::uint64_t kpool_row = (meta.indexer_kpool_ratio > 0) ? 2ULL : 1ULL;
    const double bpe_k = bytes_per_kv_element(type_k);
    const double raw = static_cast<double>(layers) * static_cast<double>(context_size) *
                       static_cast<double>(meta.indexer_key_length * kpool_row) * bpe_k;
    return static_cast<std::uint64_t>(std::llround(raw));
}

std::uint64_t MemoryManager::estimate_mtp_context_bytes(const model::ModelMetadata& meta,
                                                        std::uint64_t context_size,
                                                        const std::string& draft_type_k,
                                                        const std::string& draft_type_v) {
    if (!meta.has_mtp || meta.mtp_layers == 0) {
        return 0;
    }
    const std::uint64_t h_kv =
        meta.attention_head_count_kv > 0 ? meta.attention_head_count_kv : meta.attention_head_count;
    const std::uint64_t d_k =
        meta.head_dim_k > 0
            ? meta.head_dim_k
            : (meta.attention_head_count > 0 ? meta.embedding_length / meta.attention_head_count : 128);
    const std::uint64_t d_v = meta.head_dim_v > 0 ? meta.head_dim_v : d_k;
    const double bpe_dk = bytes_per_kv_element(draft_type_k.empty() ? "f16" : draft_type_k);
    const double bpe_dv = bytes_per_kv_element(draft_type_v.empty() ? "f16" : draft_type_v);

    double raw = static_cast<double>(meta.mtp_layers) * static_cast<double>(h_kv) *
                 static_cast<double>(context_size) *
                 (static_cast<double>(d_k) * bpe_dk + static_cast<double>(d_v) * bpe_dv);
    if (meta.indexer_key_length > 0) {
        const std::uint64_t kpool_row = (meta.indexer_kpool_ratio > 0) ? 2ULL : 1ULL;
        raw += static_cast<double>(meta.mtp_layers) * static_cast<double>(context_size) *
               static_cast<double>(meta.indexer_key_length * kpool_row) * bpe_dk;
    }
    return sat_add(static_cast<std::uint64_t>(std::llround(raw)), 5ULL * kMiB);
}

std::uint64_t MemoryManager::estimate_recurrent_state_bytes(const model::ModelMetadata& meta) {
    if (meta.ssm_layers == 0) {
        return 0;
    }
    if (meta.ssm_inner_size > 0 && meta.ssm_state_size > 0) {
        const std::uint64_t conv_k = (meta.ssm_conv_kernel > 1) ? (meta.ssm_conv_kernel - 1) : 3ULL;
        const std::uint64_t conv_ch = meta.ssm_inner_size + 2ULL * meta.ssm_group_count * meta.ssm_state_size;
        const std::uint64_t conv_elems = conv_k * conv_ch;
        const std::uint64_t state_elems = meta.ssm_inner_size * meta.ssm_state_size;
        return meta.ssm_layers * sat_add(conv_elems, state_elems) * sizeof(float);
    }
    // Фолбэк для старых GGUF без точных SSM-размерностей
    return static_cast<std::uint64_t>(static_cast<double>(meta.ssm_layers) * 5.5 * static_cast<double>(kMiB));
}

std::uint64_t MemoryManager::estimate_compute_scratch_bytes(const model::ModelMetadata& meta,
                                                            std::uint32_t ubatch_size,
                                                            std::uint64_t context_size,
                                                            bool enable_mtp) {
    if (meta.indexer_key_length > 0 && meta.indexer_head_count > 0) {
        // First-principles QSA indexer scoring buffer: ubatch * indexer_n_head * sizeof(float) * ctx
        // Calibrated base from 16K ub=128 (228 MiB) & ub=512 (284 MiB); extra ctx-dependent ub slope
        // calibrated across 256K ub=64..2048 (705..1146 MiB, +0.2224 MiB/ub vs +0.1458 MiB/ub at 16K).
        const double extra_ub_slope =
            (context_size > 16384 && meta.indexer_kpool_ratio > 0)
                ? (0.0766 * std::clamp(static_cast<double>(context_size - 16384ULL) / 245760.0, 0.0, 1.0))
                : 0.0;
        const double ub_slope = (56.0 / 384.0) + extra_ub_slope;
        const double base_ub_mib =
            (ubatch_size >= 128 || extra_ub_slope > 0.0)
                ? (196.0 + (static_cast<double>(ubatch_size) - 128.0) * ub_slope)
                : (98.0 + 98.0 * (static_cast<double>(ubatch_size) / 128.0));
        const double idx_eff_ub = 128.0;
        const double idx_score_mib =
            (idx_eff_ub * static_cast<double>(meta.indexer_head_count) *
             4.0 * static_cast<double>(context_size)) /
            static_cast<double>(kMiB);
        const double qsa_floor_mib =
            (context_size > 16384 && meta.indexer_kpool_ratio > 0) ? 398.0 : 0.0;
        return static_cast<std::uint64_t>(std::llround(std::max(qsa_floor_mib, base_ub_mib + idx_score_mib) * static_cast<double>(kMiB)));
    }

    // Калибровка для плотных / гибридных моделей без QSA-индексатора:
    const double ub_scale = static_cast<double>(ubatch_size) / 512.0;
    const double base_ub_mib = (ubatch_size <= 512)
                                   ? (240.0 * ub_scale)
                                   : (240.0 + 600.0 * (ub_scale - 1.0));
    const double ctx_mib = 18.0 * std::sqrt(static_cast<double>(context_size) / 1024.0);
    const double mtp_mib = (enable_mtp && meta.has_mtp) ? 64.0 : 0.0;
    return static_cast<std::uint64_t>((base_ub_mib + ctx_mib + mtp_mib) * static_cast<double>(kMiB));
}

MemoryPlan MemoryManager::plan_cpu_only(const model::ModelMetadata& meta,
                                        const hardware::CpuInfo& cpu,
                                        const MemoryRequest& req) {
    MemoryPlan plan;
    const std::uint64_t ram_avail =
        cpu.mem_available_bytes > 0 ? cpu.mem_available_bytes : cpu.mem_total_bytes;
    const std::uint64_t trunk_bytes = resolve_trunk_bytes(meta);
    const std::uint64_t expert_bytes = (meta.expert_count > 0) ? meta.expert_tensor_bytes : 0ULL;

    plan.ram_budget.gpu_index = -1;
    plan.ram_budget.device_name = "Host RAM";
    plan.ram_budget.available_bytes = ram_avail;
    plan.ram_budget.reserve_bytes = 2ULL * kGiB;
    plan.ram_budget.weights_bytes = sat_add(sat_add(trunk_bytes, meta.token_embd_bytes), expert_bytes);
    plan.ram_budget.kv_cache_bytes =
        estimate_kv_cache_bytes(meta, req.context_size, req.cache_type_k, req.cache_type_v);
    plan.ram_budget.indexer_cache_bytes =
        estimate_indexer_cache_bytes(meta, req.context_size, req.cache_type_k);
    plan.ram_budget.mtp_cache_bytes =
        req.enable_mtp ? estimate_mtp_context_bytes(meta, req.context_size, req.draft_cache_type_k, req.draft_cache_type_v) : 0ULL;
    plan.ram_budget.recurrent_state_bytes = estimate_recurrent_state_bytes(meta);
    plan.ram_budget.scratch_bytes = 1ULL * kGiB;
    plan.ram_budget.moe_cache_bytes = 0;

    plan.fits_vram = false;
    plan.fits_ram = plan.ram_budget.fits();
    plan.can_pin_dio = false;
    if (!plan.fits_ram && ram_avail > 0) {
        plan.rejection_reason = "Host RAM: deficit " + std::to_string(mib_ceil(plan.ram_budget.deficit_bytes())) +
                                " MiB (required " + std::to_string(mib_ceil(plan.ram_budget.required_bytes())) +
                                " MiB, available " + std::to_string(ram_avail / kMiB) + " MiB)";
    } else if (ram_avail == 0) {
        plan.rejection_reason = "Host RAM: unavailable (0 MiB reported)";
    }
    return plan;
}

MemoryPlan MemoryManager::plan_single_gpu(const model::ModelMetadata& meta,
                                          const hardware::GpuInfo& gpu,
                                          const hardware::CpuInfo& cpu,
                                          const MemoryRequest& req) {
    MemoryPlan plan;
    // Never fall back to total_vram_bytes when free_vram_bytes is 0.
    const std::uint64_t gpu_avail = gpu.free_vram_bytes;
    const std::uint64_t ram_avail =
        cpu.mem_available_bytes > 0 ? cpu.mem_available_bytes : cpu.mem_total_bytes;

    if (meta.ssm_layers > 0 && (meta.ssm_inner_size == 0 || meta.ssm_state_size == 0)) {
        plan.warnings.push_back("Missing GGUF SSM dimensions; using fallback 5.5 MiB/layer heuristic");
    }
    if (meta.architecture == "qwen4exp" && meta.indexer_key_length == 0) {
        plan.warnings.push_back("Missing GGUF indexer metadata for qwen4exp; context/compute estimate may under-predict");
    }

    DeviceBudget& gb = plan.gpu_budget;
    gb.gpu_index = gpu.index;
    gb.device_name = gpu.name.empty() ? "CUDA0" : gpu.name;
    gb.device_uuid = gpu.uuid;
    gb.pci_bus_id = gpu.pci_bus_id;
    gb.available_bytes = gpu_avail;
    gb.reserve_bytes = compute_vram_reserve_bytes(gpu, req.vram_reserve_bytes);
    gb.kv_cache_bytes =
        estimate_kv_cache_bytes(meta, req.context_size, req.cache_type_k, req.cache_type_v);
    gb.indexer_cache_bytes =
        estimate_indexer_cache_bytes(meta, req.context_size, req.cache_type_k);
    gb.mtp_cache_bytes =
        req.enable_mtp ? estimate_mtp_context_bytes(meta, req.context_size, req.draft_cache_type_k, req.draft_cache_type_v) : 0ULL;
    gb.recurrent_state_bytes = estimate_recurrent_state_bytes(meta);
    gb.scratch_bytes =
        estimate_compute_scratch_bytes(meta, req.ubatch_size, req.context_size, req.enable_mtp);

    // Неэкспертные веса (trunk без token_embd) стремятся на GPU; PLE и token_embd остаются на CPU.
    const std::uint64_t trunk_bytes = resolve_trunk_bytes(meta);

    std::uint64_t fixed_gpu_need = trunk_bytes;
    fixed_gpu_need = sat_add(fixed_gpu_need, gb.kv_cache_bytes);
    fixed_gpu_need = sat_add(fixed_gpu_need, gb.indexer_cache_bytes);
    fixed_gpu_need = sat_add(fixed_gpu_need, gb.mtp_cache_bytes);
    fixed_gpu_need = sat_add(fixed_gpu_need, gb.recurrent_state_bytes);
    fixed_gpu_need = sat_add(fixed_gpu_need, gb.scratch_bytes);
    fixed_gpu_need = sat_add(fixed_gpu_need, gb.reserve_bytes);

    const std::uint64_t headroom_for_experts = sat_sub(gpu_avail, fixed_gpu_need);

    // Расчёт минимального статического --n-cpu-moe N
    const std::uint64_t total_blocks = meta.block_count > 0 ? meta.block_count : 1;
    if (meta.expert_count > 0 && meta.expert_tensor_bytes > 0) {
        const std::uint64_t bytes_per_moe_layer = meta.expert_tensor_bytes / total_blocks;
        const std::uint64_t gpu_moe_layers =
            bytes_per_moe_layer > 0 ? std::min(total_blocks, headroom_for_experts / bytes_per_moe_layer) : 0;
        plan.min_static_n_cpu_moe = static_cast<int>(total_blocks - gpu_moe_layers);
    } else {
        plan.min_static_n_cpu_moe = 0;
    }

    // Максимальный размер динамического MoE-кэша в VRAM (выравниваем до 64 MiB вниз)
    if (meta.expert_count > 0 && meta.expert_tensor_bytes > 0) {
        const std::uint64_t cap = std::min(headroom_for_experts, meta.expert_tensor_bytes);
        plan.max_moe_cache_bytes = (cap / (64ULL * kMiB)) * (64ULL * kMiB);
    }

    // Раздельный учёт без двойного счёта:
    // - в режиме moe_cache: weights_bytes = trunk, moe_cache_bytes = размер кэша в VRAM,
    //   а все эксперты (host_expert_bytes) лежат в RAM.
    // - в режиме static_ncmoe: weights_bytes = trunk + статические GPU-эксперты, moe_cache_bytes = 0.
    std::uint64_t static_gpu_expert_bytes = 0;
    std::uint64_t gpu_moe_cache_bytes = 0;
    std::uint64_t host_expert_bytes = 0;
    if (meta.expert_count > 0 && meta.expert_tensor_bytes > 0) {
        if (req.use_moe_cache) {
            gpu_moe_cache_bytes = req.moe_cache_bytes > 0
                                      ? std::min(req.moe_cache_bytes, meta.expert_tensor_bytes)
                                      : plan.max_moe_cache_bytes;
            host_expert_bytes = meta.expert_tensor_bytes;
        } else {
            const int clamped_ncm = std::clamp(req.n_cpu_moe, 0, static_cast<int>(total_blocks));
            const double cpu_frac = static_cast<double>(clamped_ncm) / static_cast<double>(total_blocks);
            host_expert_bytes = static_cast<std::uint64_t>(static_cast<double>(meta.expert_tensor_bytes) * cpu_frac);
            static_gpu_expert_bytes = sat_sub(meta.expert_tensor_bytes, host_expert_bytes);
        }
    }

    gb.weights_bytes = sat_add(trunk_bytes, static_gpu_expert_bytes);
    gb.moe_cache_bytes = gpu_moe_cache_bytes;
    plan.gpu_budgets = {gb};
    plan.fits_vram = gb.fits();
    if (!plan.fits_vram) {
        plan.rejection_reason = format_device_label(gb) + ": VRAM deficit " +
                                std::to_string(mib_ceil(gb.deficit_bytes())) + " MiB (required " +
                                std::to_string(mib_ceil(gb.required_bytes())) + " MiB, available " +
                                std::to_string(gb.available_bytes / kMiB) + " MiB)";
    }

    plan.ram_budget.gpu_index = -1;
    plan.ram_budget.device_name = "Host RAM";
    plan.ram_budget.available_bytes = ram_avail;
    plan.ram_budget.reserve_bytes = 2ULL * kGiB;
    plan.ram_budget.weights_bytes = host_expert_bytes;
    plan.ram_budget.scratch_bytes = 1ULL * kGiB;
    plan.fits_ram = plan.ram_budget.fits();

    // -lm dio пинит host_expert_bytes в RAM; требуем запас >= 4 GiB поверх экспертов
    plan.can_pin_dio = (host_expert_bytes > 0) && (ram_avail >= sat_add(host_expert_bytes, 4ULL * kGiB));

    return plan;
}

MemoryPlan MemoryManager::plan_multi_gpu(const model::ModelMetadata& meta,
                                         const std::vector<hardware::GpuInfo>& ordered_gpus,
                                         const std::vector<double>& splits,
                                         const hardware::CpuInfo& cpu,
                                         const MemoryRequest& req) {
    if (ordered_gpus.empty()) {
        return plan_cpu_only(meta, cpu, req);
    }
    if (ordered_gpus.size() == 1) {
        return plan_single_gpu(meta, ordered_gpus.front(), cpu, req);
    }

    const std::size_t n = ordered_gpus.size();
    std::vector<double> norm_splits(n, 0.0);
    double sum = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const double w = (i < splits.size() && splits[i] > 0.0)
                             ? splits[i]
                             : static_cast<double>(ordered_gpus[i].free_vram_bytes);
        norm_splits[i] = std::max(0.0, w);
        sum += norm_splits[i];
    }
    if (sum <= 0.0) {
        for (std::size_t i = 0; i < n; ++i) {
            norm_splits[i] = 1.0 / static_cast<double>(n);
        }
    } else {
        for (std::size_t i = 0; i < n; ++i) {
            norm_splits[i] /= sum;
        }
    }

    const std::uint64_t trunk_bytes = resolve_trunk_bytes(meta);
    const std::uint64_t total_kv =
        estimate_kv_cache_bytes(meta, req.context_size, req.cache_type_k, req.cache_type_v);
    const std::uint64_t total_idx =
        estimate_indexer_cache_bytes(meta, req.context_size, req.cache_type_k);
    const std::uint64_t total_mtp =
        req.enable_mtp ? estimate_mtp_context_bytes(meta, req.context_size, req.draft_cache_type_k, req.draft_cache_type_v) : 0ULL;
    const std::uint64_t total_ssm = estimate_recurrent_state_bytes(meta);
    const std::uint64_t per_gpu_scratch =
        estimate_compute_scratch_bytes(meta, req.ubatch_size, req.context_size, req.enable_mtp);

    const std::uint64_t total_blocks = meta.block_count > 0 ? meta.block_count : 1;
    std::uint64_t total_static_gpu_experts = 0;
    std::uint64_t host_expert_bytes = 0;
    if (meta.expert_count > 0 && meta.expert_tensor_bytes > 0) {
        if (req.use_moe_cache) {
            host_expert_bytes = meta.expert_tensor_bytes;
        } else {
            const int clamped_ncm = std::clamp(req.n_cpu_moe, 0, static_cast<int>(total_blocks));
            const double cpu_frac = static_cast<double>(clamped_ncm) / static_cast<double>(total_blocks);
            host_expert_bytes = static_cast<std::uint64_t>(static_cast<double>(meta.expert_tensor_bytes) * cpu_frac);
            total_static_gpu_experts = sat_sub(meta.expert_tensor_bytes, host_expert_bytes);
        }
    }

    MemoryPlan plan;
    plan.fits_vram = true;
    plan.max_moe_cache_bytes = 0;
    std::ostringstream rej;

    for (std::size_t i = 0; i < n; ++i) {
        const auto& g = ordered_gpus[i];
        const double frac = norm_splits[i];
        DeviceBudget db;
        db.gpu_index = g.index;
        db.device_name = g.name.empty() ? ("CUDA" + std::to_string(g.index)) : g.name;
        db.device_uuid = g.uuid;
        db.pci_bus_id = g.pci_bus_id;
        db.available_bytes = g.free_vram_bytes;
        db.reserve_bytes = compute_vram_reserve_bytes(g, req.vram_reserve_bytes);
        db.kv_cache_bytes = static_cast<std::uint64_t>(static_cast<double>(total_kv) * frac);
        db.indexer_cache_bytes = static_cast<std::uint64_t>(static_cast<double>(total_idx) * frac);
        db.mtp_cache_bytes = (i == 0) ? total_mtp : 0ULL;
        db.recurrent_state_bytes = static_cast<std::uint64_t>(static_cast<double>(total_ssm) * frac);
        db.scratch_bytes = per_gpu_scratch;
        const std::uint64_t gpu_trunk = static_cast<std::uint64_t>(static_cast<double>(trunk_bytes) * frac);
        const std::uint64_t gpu_static_exp =
            static_cast<std::uint64_t>(static_cast<double>(total_static_gpu_experts) * frac);
        db.weights_bytes = sat_add(gpu_trunk, gpu_static_exp);

        if (meta.expert_count > 0 && meta.expert_tensor_bytes > 0 && req.use_moe_cache) {
            const std::uint64_t fixed = sat_add(
                sat_add(db.weights_bytes, sat_add(db.kv_cache_bytes, sat_add(db.indexer_cache_bytes, db.mtp_cache_bytes))),
                sat_add(db.recurrent_state_bytes, sat_add(db.scratch_bytes, db.reserve_bytes)));
            const std::uint64_t headroom = sat_sub(db.available_bytes, fixed);
            const std::uint64_t expert_share =
                static_cast<std::uint64_t>(static_cast<double>(meta.expert_tensor_bytes) * frac);
            const std::uint64_t cap = std::min(headroom, expert_share);
            const std::uint64_t aligned = (cap / (64ULL * kMiB)) * (64ULL * kMiB);
            db.moe_cache_bytes = (req.moe_cache_bytes > 0)
                                     ? std::min(static_cast<std::uint64_t>(static_cast<double>(req.moe_cache_bytes) * frac),
                                                expert_share)
                                     : aligned;
            plan.max_moe_cache_bytes = sat_add(plan.max_moe_cache_bytes, aligned);
        }

        if (!db.fits()) {
            plan.fits_vram = false;
            if (rej.tellp() > 0) rej << "; ";
            rej << format_device_label(db) << ": VRAM deficit "
                << mib_ceil(db.deficit_bytes()) << " MiB (required "
                << mib_ceil(db.required_bytes()) << " MiB, available "
                << (db.available_bytes / kMiB) << " MiB)";
        }
        plan.gpu_budgets.push_back(std::move(db));
    }

    plan.gpu_budget = plan.gpu_budgets.front();
    plan.rejection_reason = rej.str();

    const std::uint64_t ram_avail =
        cpu.mem_available_bytes > 0 ? cpu.mem_available_bytes : cpu.mem_total_bytes;
    plan.ram_budget.gpu_index = -1;
    plan.ram_budget.device_name = "Host RAM";
    plan.ram_budget.available_bytes = ram_avail;
    plan.ram_budget.reserve_bytes = 2ULL * kGiB;
    plan.ram_budget.weights_bytes = host_expert_bytes;
    plan.ram_budget.scratch_bytes = 1ULL * kGiB;
    plan.fits_ram = plan.ram_budget.fits();
    plan.can_pin_dio = (host_expert_bytes > 0) && (ram_avail >= sat_add(host_expert_bytes, 4ULL * kGiB));
    return plan;
}

RecheckResult MemoryManager::recheck_before_launch(const MemoryPlan& plan,
                                                   const std::vector<hardware::GpuInfo>& fresh_gpus) {
    RecheckResult res;
    if (plan.gpu_budgets.empty()) {
        return res;
    }

    std::ostringstream err;
    for (const auto& budget : plan.gpu_budgets) {
        const hardware::GpuInfo* match = nullptr;
        if (!budget.device_uuid.empty()) {
            for (const auto& g : fresh_gpus) {
                if (g.uuid == budget.device_uuid) {
                    match = &g;
                    break;
                }
            }
        }
        if (!match && !budget.pci_bus_id.empty()) {
            for (const auto& g : fresh_gpus) {
                if (g.pci_bus_id == budget.pci_bus_id) {
                    match = &g;
                    break;
                }
            }
        }
        if (!match && budget.gpu_index >= 0) {
            for (const auto& g : fresh_gpus) {
                if (g.index == budget.gpu_index) {
                    match = &g;
                    break;
                }
            }
        }

        if (!match) {
            res.ok = false;
            if (err.tellp() > 0) err << "; ";
            err << format_device_label(budget) << " is no longer available";
            continue;
        }

        const std::uint64_t req = budget.required_bytes();
        if (match->free_vram_bytes == 0 || match->free_vram_bytes < req) {
            const std::uint64_t deficit = sat_sub(req, match->free_vram_bytes);
            res.ok = false;
            if (err.tellp() > 0) err << "; ";
            err << format_device_label(budget) << ": pre-launch VRAM check failed (deficit "
                << mib_ceil(deficit) << " MiB, required " << mib_ceil(req)
                << " MiB, free now " << (match->free_vram_bytes / kMiB) << " MiB)";
        }
    }

    res.diagnostic = err.str();
    return res;
}

} // namespace engine::memory
