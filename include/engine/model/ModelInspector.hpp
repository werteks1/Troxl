#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace engine::model {

struct TensorInfo {
    std::string name;
    std::vector<std::uint64_t> dims;
    std::uint32_t ggml_type = 0;
    std::string type_name;
    std::uint64_t offset = 0;
    std::uint64_t size_bytes = 0;
};

struct ModelMetadata {
    std::uint32_t gguf_version = 0;
    std::uint64_t tensor_count = 0;
    std::uint64_t kv_count = 0;
    std::uint32_t shard_count = 1;

    std::string architecture;
    std::string name;
    std::uint64_t block_count = 0;
    std::uint64_t context_length = 0;
    std::uint64_t embedding_length = 0;
    std::uint64_t attention_head_count = 0;
    std::uint64_t attention_head_count_kv = 0;
    std::uint64_t head_dim_k = 0;
    std::uint64_t head_dim_v = 0;
    std::uint64_t expert_count = 0;
    std::uint64_t expert_used_count = 0;

    // Гибридные слои и встроенная MTP-голова
    std::uint64_t full_attention_interval = 0;
    std::uint64_t full_attention_layers = 0;
    std::uint64_t ssm_layers = 0;
    bool has_mtp = false;
    std::uint64_t mtp_layers = 0;

    // Точные параметры SSM / Indexer (QSA) / Hyper-Connection из GGUF
    std::uint64_t ssm_conv_kernel = 0;
    std::uint64_t ssm_inner_size = 0;
    std::uint64_t ssm_state_size = 0;
    std::uint64_t ssm_group_count = 0;
    std::uint64_t ssm_time_step_rank = 0;
    std::uint64_t indexer_head_count = 0;
    std::uint64_t indexer_key_length = 0;
    std::uint64_t indexer_top_k = 0;
    std::uint64_t indexer_kpool_ratio = 0;
    std::uint64_t indexer_layers = 0;
    std::uint64_t hyper_connection_count = 0;

    // Дополнительные ключи (например, с "full_attention", "interval", "ssm", "nextn")
    std::map<std::string, std::string> extra_keys;

    std::vector<TensorInfo> tensors;
    std::map<std::string, std::uint64_t> bytes_by_type;
    std::uint64_t total_tensor_bytes = 0;
    std::uint64_t trunk_tensor_bytes = 0;
    std::uint64_t token_embd_bytes = 0;
    std::uint64_t expert_tensor_bytes = 0;
    std::uint64_t expert_tensor_count = 0;
    std::uint64_t ple_tensor_bytes = 0;
};

class ModelInspector {
public:
    static ModelMetadata inspect(const std::string& gguf_path);
    static std::string ggml_type_name(std::uint32_t type_id);
    static std::uint64_t estimate_tensor_bytes(std::uint32_t type_id, const std::vector<std::uint64_t>& dims);
};

} // namespace engine::model
