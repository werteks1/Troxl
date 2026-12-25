#include "engine/model/ModelInspector.hpp"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace engine::model {

namespace {

enum class GgufValueType : std::uint32_t {
    UINT8 = 0,
    INT8 = 1,
    UINT16 = 2,
    INT16 = 3,
    UINT32 = 4,
    INT32 = 5,
    FLOAT32 = 6,
    BOOL = 7,
    STRING = 8,
    ARRAY = 9,
    UINT64 = 10,
    INT64 = 11,
    FLOAT64 = 12,
};

struct GgmlTypeSpec {
    const char* name;
    std::uint64_t block_size;
    std::uint64_t type_size;
};

GgmlTypeSpec get_ggml_type_spec(std::uint32_t type_id) {
    switch (type_id) {
        case 0:  return {"F32",     1,   4};
        case 1:  return {"F16",     1,   2};
        case 2:  return {"Q4_0",    32,  18};
        case 3:  return {"Q4_1",    32,  20};
        case 6:  return {"Q5_0",    32,  22};
        case 7:  return {"Q5_1",    32,  24};
        case 8:  return {"Q8_0",    32,  34};
        case 9:  return {"Q8_1",    32,  36};
        case 10: return {"Q2_K",    256, 84};
        case 11: return {"Q3_K",    256, 110};
        case 12: return {"Q4_K",    256, 144};
        case 13: return {"Q5_K",    256, 176};
        case 14: return {"Q6_K",    256, 210};
        case 15: return {"Q8_K",    256, 292};
        case 16: return {"IQ2_XXS", 256, 66};
        case 17: return {"IQ2_XS",  256, 74};
        case 18: return {"IQ3_XXS", 256, 98};
        case 19: return {"IQ1_S",   256, 50};
        case 20: return {"IQ4_NL",  32,  18};
        case 21: return {"IQ3_S",   256, 110};
        case 22: return {"IQ2_S",   256, 82};
        case 23: return {"IQ4_XS",  256, 136};
        case 24: return {"I8",      1,   1};
        case 25: return {"I16",     1,   2};
        case 26: return {"I32",     1,   4};
        case 27: return {"I64",     1,   8};
        case 28: return {"F64",     1,   8};
        case 29: return {"IQ1_M",   256, 56};
        case 30: return {"BF16",    1,   2};
        case 34: return {"TQ1_0",   256, 54};
        case 35: return {"TQ2_0",   256, 66};
        case 39: return {"MXFP4",   32,  17};
        default: return {"UNKNOWN", 1,   0};
    }
}

template <typename T>
T read_le(std::ifstream& in) {
    T val{};
    in.read(reinterpret_cast<char*>(&val), sizeof(T));
    if (!in) {
        throw std::runtime_error("Unexpected EOF while reading GGUF file");
    }
    return val;
}

std::string read_gguf_string(std::ifstream& in) {
    const auto len = read_le<std::uint64_t>(in);
    if (len > (1ULL << 26)) {
        throw std::runtime_error("GGUF string length exceeds safety limit");
    }
    std::string s(static_cast<std::size_t>(len), '\0');
    if (len > 0) {
        in.read(s.data(), static_cast<std::streamsize>(len));
        if (!in) {
            throw std::runtime_error("Unexpected EOF while reading GGUF string");
        }
    }
    return s;
}

void skip_bytes(std::ifstream& in, std::uint64_t count) {
    if (count == 0) {
        return;
    }
    in.seekg(static_cast<std::streamoff>(count), std::ios::cur);
    if (!in) {
        throw std::runtime_error("Unexpected EOF while skipping bytes in GGUF file");
    }
}

void skip_gguf_string(std::ifstream& in) {
    const auto len = read_le<std::uint64_t>(in);
    skip_bytes(in, len);
}

std::size_t scalar_size(GgufValueType t) {
    switch (t) {
        case GgufValueType::UINT8:
        case GgufValueType::INT8:
        case GgufValueType::BOOL:    return 1;
        case GgufValueType::UINT16:
        case GgufValueType::INT16:   return 2;
        case GgufValueType::UINT32:
        case GgufValueType::INT32:
        case GgufValueType::FLOAT32: return 4;
        case GgufValueType::UINT64:
        case GgufValueType::INT64:
        case GgufValueType::FLOAT64: return 8;
        default:                     return 0;
    }
}

void skip_gguf_value(std::ifstream& in, GgufValueType type) {
    if (const std::size_t sz = scalar_size(type); sz > 0) {
        skip_bytes(in, sz);
        return;
    }
    if (type == GgufValueType::STRING) {
        skip_gguf_string(in);
        return;
    }
    if (type == GgufValueType::ARRAY) {
        const auto elem_type = static_cast<GgufValueType>(read_le<std::uint32_t>(in));
        const auto len = read_le<std::uint64_t>(in);
        if (const std::size_t elem_sz = scalar_size(elem_type); elem_sz > 0) {
            skip_bytes(in, len * elem_sz);
        } else {
            for (std::uint64_t i = 0; i < len; ++i) {
                skip_gguf_value(in, elem_type);
            }
        }
        return;
    }
    throw std::runtime_error("Unknown GGUF value type: " + std::to_string(static_cast<std::uint32_t>(type)));
}

struct ParsedValue {
    bool has_uint = false;
    std::uint64_t uint_val = 0;
    bool has_string = false;
    std::string str_val;
    std::vector<std::uint64_t> uint_array;
    std::string display;
};

bool is_interesting_key(const std::string& key) {
    if (key == "general.architecture" || key == "general.name") {
        return true;
    }
    const char* suffixes[] = {
        ".block_count",
        ".context_length",
        ".embedding_length",
        ".attention.head_count",
        ".attention.head_count_kv",
        ".attention.key_length",
        ".attention.value_length",
        ".attention.compress_ratios",
        ".attention.indexer.head_count",
        ".attention.indexer.key_length",
        ".attention.indexer.top_k",
        ".hyper_connection.count",
        ".expert_count",
        ".expert_used_count",
        ".nextn_predict_layers",
    };
    for (const char* s : suffixes) {
        const std::size_t slen = std::strlen(s);
        if (key.size() >= slen && key.compare(key.size() - slen, slen, s) == 0) {
            return true;
        }
    }
    if (key.find("full_attention") != std::string::npos ||
        key.find("interval") != std::string::npos ||
        key.find("ssm") != std::string::npos ||
        key.find("nextn") != std::string::npos ||
        key.find("indexer") != std::string::npos) {
        return true;
    }
    return false;
}

ParsedValue read_gguf_value(std::ifstream& in, GgufValueType type) {
    ParsedValue pv;
    switch (type) {
        case GgufValueType::UINT8: {
            const auto v = read_le<std::uint8_t>(in);
            pv.has_uint = true;
            pv.uint_val = v;
            pv.display = std::to_string(v);
            return pv;
        }
        case GgufValueType::INT8: {
            const auto v = read_le<std::int8_t>(in);
            pv.display = std::to_string(static_cast<int>(v));
            return pv;
        }
        case GgufValueType::UINT16: {
            const auto v = read_le<std::uint16_t>(in);
            pv.has_uint = true;
            pv.uint_val = v;
            pv.display = std::to_string(v);
            return pv;
        }
        case GgufValueType::INT16: {
            const auto v = read_le<std::int16_t>(in);
            pv.display = std::to_string(v);
            return pv;
        }
        case GgufValueType::UINT32: {
            const auto v = read_le<std::uint32_t>(in);
            pv.has_uint = true;
            pv.uint_val = v;
            pv.display = std::to_string(v);
            return pv;
        }
        case GgufValueType::INT32: {
            const auto v = read_le<std::int32_t>(in);
            if (v >= 0) {
                pv.has_uint = true;
                pv.uint_val = static_cast<std::uint64_t>(v);
            }
            pv.display = std::to_string(v);
            return pv;
        }
        case GgufValueType::FLOAT32: {
            const auto v = read_le<float>(in);
            pv.display = std::to_string(v);
            return pv;
        }
        case GgufValueType::BOOL: {
            const auto v = read_le<std::uint8_t>(in);
            pv.display = v ? "true" : "false";
            return pv;
        }
        case GgufValueType::STRING: {
            pv.str_val = read_gguf_string(in);
            pv.has_string = true;
            pv.display = pv.str_val;
            return pv;
        }
        case GgufValueType::UINT64: {
            const auto v = read_le<std::uint64_t>(in);
            pv.has_uint = true;
            pv.uint_val = v;
            pv.display = std::to_string(v);
            return pv;
        }
        case GgufValueType::INT64: {
            const auto v = read_le<std::int64_t>(in);
            if (v >= 0) {
                pv.has_uint = true;
                pv.uint_val = static_cast<std::uint64_t>(v);
            }
            pv.display = std::to_string(v);
            return pv;
        }
        case GgufValueType::FLOAT64: {
            const auto v = read_le<double>(in);
            pv.display = std::to_string(v);
            return pv;
        }
        case GgufValueType::ARRAY: {
            const auto elem_type = static_cast<GgufValueType>(read_le<std::uint32_t>(in));
            const auto len = read_le<std::uint64_t>(in);
            if (elem_type == GgufValueType::STRING) {
                for (std::uint64_t i = 0; i < len; ++i) {
                    skip_gguf_string(in);
                }
                pv.display = "[string array, len=" + std::to_string(len) + "]";
                return pv;
            }
            if (len <= 256 && scalar_size(elem_type) > 0) {
                const bool is_int = (elem_type == GgufValueType::UINT8 || elem_type == GgufValueType::INT8 ||
                                     elem_type == GgufValueType::UINT16 || elem_type == GgufValueType::INT16 ||
                                     elem_type == GgufValueType::UINT32 || elem_type == GgufValueType::INT32 ||
                                     elem_type == GgufValueType::UINT64 || elem_type == GgufValueType::INT64);
                std::ostringstream oss;
                oss << "[";
                for (std::uint64_t i = 0; i < len; ++i) {
                    const auto elem = read_gguf_value(in, elem_type);
                    if (is_int && elem.has_uint) {
                        pv.uint_array.push_back(elem.uint_val);
                    }
                    if (len <= 16) {
                        if (i > 0) oss << ", ";
                        oss << elem.display;
                    }
                }
                if (len <= 16) {
                    oss << "]";
                    pv.display = oss.str();
                } else {
                    pv.display = "[array, len=" + std::to_string(len) + "]";
                }
                return pv;
            }
            if (const std::size_t elem_sz = scalar_size(elem_type); elem_sz > 0) {
                skip_bytes(in, len * elem_sz);
            } else {
                for (std::uint64_t i = 0; i < len; ++i) {
                    skip_gguf_value(in, elem_type);
                }
            }
            pv.display = "[array, len=" + std::to_string(len) + "]";
            return pv;
        }
    }
    throw std::runtime_error("Unknown GGUF value type");
}

bool ends_with(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

int extract_block_index(const std::string& tensor_name) {
    if (tensor_name.rfind("blk.", 0) != 0) {
        return -1;
    }
    const auto dot2 = tensor_name.find('.', 4);
    if (dot2 == std::string::npos) {
        return -1;
    }
    try {
        return std::stoi(tensor_name.substr(4, dot2 - 4));
    } catch (...) {
        return -1;
    }
}

void read_shard_tensors(const std::string& path,
                        ModelMetadata& meta,
                        bool parse_kvs,
                        std::set<int>& attn_blocks,
                        std::set<int>& mtp_blocks) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        throw std::runtime_error("Failed to open GGUF file: " + path);
    }

    char magic[4]{};
    in.read(magic, 4);
    if (!in || std::memcmp(magic, "GGUF", 4) != 0) {
        throw std::runtime_error("Not a valid GGUF file (bad magic): " + path);
    }

    const auto version = read_le<std::uint32_t>(in);
    if (version < 2 || version > 3) {
        throw std::runtime_error("Unsupported GGUF version: " + std::to_string(version));
    }

    const auto shard_tensors = read_le<std::uint64_t>(in);
    const auto shard_kvs = read_le<std::uint64_t>(in);

    if (parse_kvs) {
        meta.gguf_version = version;
        meta.kv_count = shard_kvs;
    }
    meta.tensor_count += shard_tensors;

    std::map<std::string, ParsedValue> parsed_kvs;
    for (std::uint64_t i = 0; i < shard_kvs; ++i) {
        const std::string key = read_gguf_string(in);
        const auto val_type = static_cast<GgufValueType>(read_le<std::uint32_t>(in));
        if (parse_kvs && is_interesting_key(key)) {
            parsed_kvs.emplace(key, read_gguf_value(in, val_type));
        } else {
            skip_gguf_value(in, val_type);
        }
    }

    if (parse_kvs) {
        if (auto it = parsed_kvs.find("general.architecture"); it != parsed_kvs.end() && it->second.has_string) {
            meta.architecture = it->second.str_val;
        }
        if (auto it = parsed_kvs.find("general.name"); it != parsed_kvs.end() && it->second.has_string) {
            meta.name = it->second.str_val;
        }

        const std::string prefix = meta.architecture.empty() ? std::string() : (meta.architecture + ".");
        for (const auto& [k, v] : parsed_kvs) {
            auto match_key = [&](const std::string& suffix) {
                return (!prefix.empty() && k == prefix + suffix) || (prefix.empty() && ends_with(k, "." + suffix));
            };
            if (v.has_uint) {
                if (match_key("block_count")) meta.block_count = v.uint_val;
                else if (match_key("context_length")) meta.context_length = v.uint_val;
                else if (match_key("embedding_length")) meta.embedding_length = v.uint_val;
                else if (match_key("attention.head_count")) meta.attention_head_count = v.uint_val;
                else if (match_key("attention.head_count_kv")) meta.attention_head_count_kv = v.uint_val;
                else if (match_key("attention.key_length")) meta.head_dim_k = v.uint_val;
                else if (match_key("attention.value_length")) meta.head_dim_v = v.uint_val;
                else if (match_key("expert_count")) meta.expert_count = v.uint_val;
                else if (match_key("expert_used_count")) meta.expert_used_count = v.uint_val;
                else if (match_key("ssm.conv_kernel")) meta.ssm_conv_kernel = v.uint_val;
                else if (match_key("ssm.inner_size")) meta.ssm_inner_size = v.uint_val;
                else if (match_key("ssm.state_size")) meta.ssm_state_size = v.uint_val;
                else if (match_key("ssm.group_count")) meta.ssm_group_count = v.uint_val;
                else if (match_key("ssm.time_step_rank")) meta.ssm_time_step_rank = v.uint_val;
                else if (match_key("attention.indexer.head_count")) meta.indexer_head_count = v.uint_val;
                else if (match_key("attention.indexer.key_length")) meta.indexer_key_length = v.uint_val;
                else if (match_key("attention.indexer.top_k")) meta.indexer_top_k = v.uint_val;
                else if (match_key("hyper_connection.count")) meta.hyper_connection_count = v.uint_val;
                else if (match_key("full_attention_interval") || ends_with(k, ".full_attention_interval")) {
                    meta.full_attention_interval = v.uint_val;
                } else if (match_key("nextn_predict_layers") || ends_with(k, ".nextn_predict_layers")) {
                    meta.mtp_layers = v.uint_val;
                    if (v.uint_val > 0) meta.has_mtp = true;
                }
            }
            if (k.find("full_attention") != std::string::npos ||
                k.find("interval") != std::string::npos ||
                k.find("ssm") != std::string::npos ||
                k.find("nextn") != std::string::npos ||
                k.find("indexer") != std::string::npos) {
                meta.extra_keys[k] = v.display;
            }
        }
        // Parse compress_ratios after block_count/mtp_layers are known (std::map iterates alphabetically).
        const std::uint64_t target_layers =
            (meta.block_count > meta.mtp_layers) ? (meta.block_count - meta.mtp_layers) : meta.block_count;
        for (const auto& [k, v] : parsed_kvs) {
            auto match_key = [&](const std::string& suffix) {
                return (!prefix.empty() && k == prefix + suffix) || (prefix.empty() && ends_with(k, "." + suffix));
            };
            if (!v.uint_array.empty() && match_key("attention.compress_ratios")) {
                const std::size_t limit =
                    (target_layers > 0 && target_layers < v.uint_array.size())
                        ? static_cast<std::size_t>(target_layers)
                        : v.uint_array.size();
                std::uint64_t non_zero = 0;
                for (std::size_t idx = 0; idx < limit; ++idx) {
                    if (v.uint_array[idx] > 0) {
                        ++non_zero;
                        if (meta.indexer_kpool_ratio == 0) {
                            meta.indexer_kpool_ratio = v.uint_array[idx];
                        }
                    }
                }
                meta.indexer_layers = non_zero;
            }
        }
    }

    meta.tensors.reserve(meta.tensors.size() + static_cast<std::size_t>(shard_tensors));
    for (std::uint64_t i = 0; i < shard_tensors; ++i) {
        TensorInfo t;
        t.name = read_gguf_string(in);
        const auto n_dims = read_le<std::uint32_t>(in);
        t.dims.resize(n_dims);
        for (std::uint32_t d = 0; d < n_dims; ++d) {
            t.dims[d] = read_le<std::uint64_t>(in);
        }
        t.ggml_type = read_le<std::uint32_t>(in);
        t.type_name = ModelInspector::ggml_type_name(t.ggml_type);
        t.offset = read_le<std::uint64_t>(in);
        t.size_bytes = ModelInspector::estimate_tensor_bytes(t.ggml_type, t.dims);

        meta.bytes_by_type[t.type_name] += t.size_bytes;
        meta.total_tensor_bytes += t.size_bytes;

        const int blk_idx = extract_block_index(t.name);
        if (t.name.find(".nextn.") != std::string::npos) {
            meta.has_mtp = true;
            if (blk_idx >= 0) {
                mtp_blocks.insert(blk_idx);
            }
        }
        if (t.name.find("attn_k.weight") != std::string::npos && blk_idx >= 0) {
            attn_blocks.insert(blk_idx);
        }

        if (t.name.find("per_layer_token_embd") != std::string::npos) {
            meta.ple_tensor_bytes += t.size_bytes;
        } else if (t.name.find("_exps") != std::string::npos) {
            meta.expert_tensor_bytes += t.size_bytes;
            ++meta.expert_tensor_count;
        } else {
            meta.trunk_tensor_bytes += t.size_bytes;
            if (t.name == "token_embd.weight") {
                meta.token_embd_bytes += t.size_bytes;
            }
        }

        meta.tensors.push_back(std::move(t));
    }
}

std::vector<std::string> find_sibling_shards(const std::string& gguf_path) {
    namespace fs = std::filesystem;
    std::vector<std::string> siblings;
    const fs::path p(gguf_path);
    const std::string fname = p.filename().string();
    static const std::regex shard_re(R"(^(.*)-(\d{5})-of-(\d{5})\.gguf$)");
    std::smatch m;
    if (!std::regex_match(fname, m, shard_re)) {
        return siblings;
    }
    const std::string stem = m[1].str();
    const int idx = std::stoi(m[2].str());
    const int total = std::stoi(m[3].str());
    if (idx != 1 || total <= 1) {
        return siblings;
    }
    for (int i = 2; i <= total; ++i) {
        std::ostringstream oss;
        oss << stem << "-" << std::setw(5) << std::setfill('0') << i
            << "-of-" << std::setw(5) << std::setfill('0') << total << ".gguf";
        const fs::path sib = p.parent_path() / oss.str();
        if (fs::exists(sib)) {
            siblings.push_back(sib.string());
        }
    }
    return siblings;
}

} // namespace

std::string ModelInspector::ggml_type_name(std::uint32_t type_id) {
    return get_ggml_type_spec(type_id).name;
}

std::uint64_t ModelInspector::estimate_tensor_bytes(std::uint32_t type_id, const std::vector<std::uint64_t>& dims) {
    if (dims.empty()) {
        return 0;
    }
    std::uint64_t nelements = 1;
    for (std::uint64_t d : dims) {
        nelements *= d;
    }
    const auto spec = get_ggml_type_spec(type_id);
    if (spec.type_size == 0) {
        return 0;
    }
    const std::uint64_t nblocks = (nelements + spec.block_size - 1) / spec.block_size;
    return nblocks * spec.type_size;
}

ModelMetadata ModelInspector::inspect(const std::string& gguf_path) {
    ModelMetadata meta;
    std::set<int> attn_blocks;
    std::set<int> mtp_blocks;

    read_shard_tensors(gguf_path, meta, /*parse_kvs=*/true, attn_blocks, mtp_blocks);

    const auto siblings = find_sibling_shards(gguf_path);
    for (const auto& sib : siblings) {
        try {
            read_shard_tensors(sib, meta, /*parse_kvs=*/false, attn_blocks, mtp_blocks);
            ++meta.shard_count;
        } catch (...) {
            // Игнорируем недоступные соседние шарды
        }
    }

    if (!mtp_blocks.empty() && meta.mtp_layers == 0) {
        meta.mtp_layers = mtp_blocks.size();
    }

    // Убираем MTP-блоки из числа обычных attention-блоков
    for (int mb : mtp_blocks) {
        attn_blocks.erase(mb);
    }

    const std::uint64_t trunk_blocks =
        (meta.block_count > meta.mtp_layers) ? (meta.block_count - meta.mtp_layers) : meta.block_count;

    if (!attn_blocks.empty()) {
        meta.full_attention_layers = attn_blocks.size();
    } else if (meta.full_attention_interval > 0 && trunk_blocks > 0) {
        meta.full_attention_layers = trunk_blocks / meta.full_attention_interval;
    } else {
        meta.full_attention_layers = trunk_blocks;
    }

    if (trunk_blocks >= meta.full_attention_layers) {
        meta.ssm_layers = trunk_blocks - meta.full_attention_layers;
    }

    // Фолбэк для head_dim_k / head_dim_v
    if (meta.head_dim_k == 0 && meta.embedding_length > 0 && meta.attention_head_count > 0) {
        meta.head_dim_k = meta.embedding_length / meta.attention_head_count;
    }
    if (meta.head_dim_v == 0) {
        meta.head_dim_v = meta.head_dim_k;
    }

    return meta;
}

} // namespace engine::model
