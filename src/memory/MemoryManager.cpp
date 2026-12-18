#include "engine/memory/MemoryManager.hpp"

#include <algorithm>
#include <cmath>

namespace engine::memory {

namespace {

constexpr std::uint64_t kMiB = 1024ULL * 1024ULL;
constexpr std::uint64_t kGiB = 1024ULL * 1024ULL * 1024ULL;

} // namespace

std::uint64_t DeviceBudget::required_bytes() const {
    return weights_bytes + kv_cache_bytes + recurrent_state_bytes + scratch_bytes + reserve_bytes;
}

bool DeviceBudget::fits() const {
    return required_bytes() <= available_bytes;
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
    // ~4% на выравнивание блоков GGML и метаданные контекста
    return static_cast<std::uint64_t>(raw * 1.04);
}

std::uint64_t MemoryManager::estimate_recurrent_state_bytes(const model::ModelMetadata& meta) {
    if (meta.ssm_layers == 0) {
        return 0;
    }
    // ~5.5 MiB на SSM/DeltaNet слой (подтверждено замерами qwen4exp: ~160 MiB при 30 слоях)
    return static_cast<std::uint64_t>(static_cast<double>(meta.ssm_layers) * 5.5 * static_cast<double>(kMiB));
}

std::uint64_t MemoryManager::estimate_compute_scratch_bytes(const model::ModelMetadata& meta,
                                                            std::uint32_t ubatch_size,
                                                            std::uint64_t context_size,
                                                            bool enable_mtp) {
    // Калибровка по Stage 1 на SM 7.5:
    // ub=512: 284 MiB (16K), 444 MiB (64K), 514 MiB (128K); ub=2048: ~2078 MiB.
    const double ub_scale = static_cast<double>(ubatch_size) / 512.0;
    const double base_ub_mib = (ubatch_size <= 512)
                                   ? (240.0 * ub_scale)
                                   : (240.0 + 600.0 * (ub_scale - 1.0));
    const double ctx_mib = 18.0 * std::sqrt(static_cast<double>(context_size) / 1024.0);
    const double mtp_mib = (enable_mtp && meta.has_mtp) ? 64.0 : 0.0;
    return static_cast<std::uint64_t>((base_ub_mib + ctx_mib + mtp_mib) * static_cast<double>(kMiB));
}

MemoryPlan MemoryManager::plan_single_gpu(const model::ModelMetadata& meta,
                                          const hardware::GpuInfo& gpu,
                                          const hardware::CpuInfo& cpu,
                                          const MemoryRequest& req) {
    MemoryPlan plan;
    const std::uint64_t gpu_avail =
        gpu.free_vram_bytes > 0 ? gpu.free_vram_bytes : gpu.total_vram_bytes;
    const std::uint64_t ram_avail =
        cpu.mem_available_bytes > 0 ? cpu.mem_available_bytes : cpu.mem_total_bytes;

    plan.gpu_budget.device_name = gpu.name.empty() ? "CUDA0" : gpu.name;
    plan.gpu_budget.available_bytes = gpu_avail;
    plan.gpu_budget.reserve_bytes = req.vram_reserve_bytes;
    plan.gpu_budget.kv_cache_bytes =
        estimate_kv_cache_bytes(meta, req.context_size, req.cache_type_k, req.cache_type_v);
    plan.gpu_budget.recurrent_state_bytes = estimate_recurrent_state_bytes(meta);
    plan.gpu_budget.scratch_bytes =
        estimate_compute_scratch_bytes(meta, req.ubatch_size, req.context_size, req.enable_mtp);

    // Неэкспертные веса (trunk) всегда стремятся на GPU; PLE остаётся на CPU.
    const std::uint64_t trunk_bytes =
        meta.trunk_tensor_bytes > 0
            ? meta.trunk_tensor_bytes
            : (meta.total_tensor_bytes > meta.expert_tensor_bytes
                   ? (meta.total_tensor_bytes - meta.expert_tensor_bytes)
                   : 0);

    const std::uint64_t fixed_gpu_need =
        trunk_bytes + plan.gpu_budget.kv_cache_bytes + plan.gpu_budget.recurrent_state_bytes +
        plan.gpu_budget.scratch_bytes + plan.gpu_budget.reserve_bytes;

    const std::uint64_t headroom_for_experts =
        (gpu_avail > fixed_gpu_need) ? (gpu_avail - fixed_gpu_need) : 0;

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

    // Веса на GPU и RAM для конкретного запроса
    std::uint64_t gpu_expert_bytes = 0;
    std::uint64_t host_expert_bytes = 0;
    if (meta.expert_count > 0 && meta.expert_tensor_bytes > 0) {
        if (req.use_moe_cache) {
            gpu_expert_bytes = req.moe_cache_bytes > 0
                                   ? std::min(req.moe_cache_bytes, meta.expert_tensor_bytes)
                                   : plan.max_moe_cache_bytes;
            host_expert_bytes = meta.expert_tensor_bytes;
        } else {
            const int clamped_ncm = std::clamp(req.n_cpu_moe, 0, static_cast<int>(total_blocks));
            const double cpu_frac = static_cast<double>(clamped_ncm) / static_cast<double>(total_blocks);
            host_expert_bytes = static_cast<std::uint64_t>(static_cast<double>(meta.expert_tensor_bytes) * cpu_frac);
            gpu_expert_bytes = meta.expert_tensor_bytes - host_expert_bytes;
        }
    }

    plan.gpu_budget.weights_bytes = trunk_bytes + gpu_expert_bytes;
    plan.fits_vram = plan.gpu_budget.fits();

    plan.ram_budget.device_name = "Host RAM";
    plan.ram_budget.available_bytes = ram_avail;
    plan.ram_budget.reserve_bytes = 2ULL * kGiB;
    // PLE читается через mmap/direct I/O точечно, поэтому в обязательный pinned-бюджет идёт только host_expert_bytes
    plan.ram_budget.weights_bytes = host_expert_bytes;
    plan.ram_budget.scratch_bytes = 1ULL * kGiB;
    plan.fits_ram = plan.ram_budget.fits();

    // -lm dio пинит host_expert_bytes в RAM; требуем запас >= 4 GiB поверх экспертов
    plan.can_pin_dio = (host_expert_bytes > 0) && (ram_avail >= host_expert_bytes + 4ULL * kGiB);

    return plan;
}

} // namespace engine::memory
