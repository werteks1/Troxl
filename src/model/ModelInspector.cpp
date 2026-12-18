#include "engine/model/ModelInspector.hpp"

#include <cstring>
#include <fstream>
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
        ".expert_count",
        ".expert_used_count",
    };
    for (const char* s : suffixes) {
        const std::size_t slen = std::strlen(s);
        if (key.size() >= slen && key.compare(key.size() - slen, slen, s) == 0) {
            return true;
        }
    }
    if (key.find("full_attention") != std::string::npos ||
        key.find("interval") != std::string::npos ||
        key.find("ssm") != std::string::npos) {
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
            // Для массивов строк пропускаем без загрузки в память; для коротких скалярных массивов можно показать сводку.
            if (elem_type == GgufValueType::STRING) {
                for (std::uint64_t i = 0; i < len; ++i) {
                    skip_gguf_string(in);
                }
                pv.display = "[string array, len=" + std::to_string(len) + "]";
                return pv;
            }
            if (len <= 16 && scalar_size(elem_type) > 0) {
                std::ostringstream oss;
                oss << "[";
                for (std::uint64_t i = 0; i < len; ++i) {
                    if (i > 0) oss << ", ";
                    oss << read_gguf_value(in, elem_type).display;
                }
                oss << "]";
                pv.display = oss.str();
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
    std::ifstream in(gguf_path, std::ios::binary);
    if (!in.is_open()) {
        throw std::runtime_error("Failed to open GGUF file: " + gguf_path);
    }

    char magic[4]{};
    in.read(magic, 4);
    if (!in || std::memcmp(magic, "GGUF", 4) != 0) {
        throw std::runtime_error("Not a valid GGUF file (bad magic): " + gguf_path);
    }

    ModelMetadata meta;
    meta.gguf_version = read_le<std::uint32_t>(in);
    if (meta.gguf_version < 2 || meta.gguf_version > 3) {
        throw std::runtime_error("Unsupported GGUF version: " + std::to_string(meta.gguf_version));
    }

    meta.tensor_count = read_le<std::uint64_t>(in);
    meta.kv_count = read_le<std::uint64_t>(in);

    // Временное хранилище для arch-зависимых ключей (general.architecture может встретиться не первым)
    std::map<std::string, ParsedValue> parsed_kvs;

    for (std::uint64_t i = 0; i < meta.kv_count; ++i) {
        const std::string key = read_gguf_string(in);
        const auto val_type = static_cast<GgufValueType>(read_le<std::uint32_t>(in));
        if (is_interesting_key(key)) {
            parsed_kvs.emplace(key, read_gguf_value(in, val_type));
        } else {
            skip_gguf_value(in, val_type);
        }
    }

    if (auto it = parsed_kvs.find("general.architecture"); it != parsed_kvs.end() && it->second.has_string) {
        meta.architecture = it->second.str_val;
    }
    if (auto it = parsed_kvs.find("general.name"); it != parsed_kvs.end() && it->second.has_string) {
        meta.name = it->second.str_val;
    }

    const std::string prefix = meta.architecture.empty() ? std::string() : (meta.architecture + ".");
    for (const auto& [k, v] : parsed_kvs) {
        if (!prefix.empty() && k.rfind(prefix, 0) == 0) {
            if (k == prefix + "block_count" && v.has_uint) {
                meta.block_count = v.uint_val;
            } else if (k == prefix + "context_length" && v.has_uint) {
                meta.context_length = v.uint_val;
            } else if (k == prefix + "embedding_length" && v.has_uint) {
                meta.embedding_length = v.uint_val;
            } else if (k == prefix + "attention.head_count" && v.has_uint) {
                meta.attention_head_count = v.uint_val;
            } else if (k == prefix + "attention.head_count_kv" && v.has_uint) {
                meta.attention_head_count_kv = v.uint_val;
            } else if (k == prefix + "expert_count" && v.has_uint) {
                meta.expert_count = v.uint_val;
            } else if (k == prefix + "expert_used_count" && v.has_uint) {
                meta.expert_used_count = v.uint_val;
            }
        } else if (prefix.empty() && v.has_uint) {
            if (ends_with(k, ".block_count")) meta.block_count = v.uint_val;
            else if (ends_with(k, ".context_length")) meta.context_length = v.uint_val;
            else if (ends_with(k, ".embedding_length")) meta.embedding_length = v.uint_val;
            else if (ends_with(k, ".attention.head_count")) meta.attention_head_count = v.uint_val;
            else if (ends_with(k, ".attention.head_count_kv")) meta.attention_head_count_kv = v.uint_val;
            else if (ends_with(k, ".expert_count")) meta.expert_count = v.uint_val;
            else if (ends_with(k, ".expert_used_count")) meta.expert_used_count = v.uint_val;
        }

        if (k.find("full_attention") != std::string::npos ||
            k.find("interval") != std::string::npos ||
            k.find("ssm") != std::string::npos) {
            meta.extra_keys[k] = v.display;
        }
    }

    meta.tensors.reserve(static_cast<std::size_t>(meta.tensor_count));
    for (std::uint64_t i = 0; i < meta.tensor_count; ++i) {
        TensorInfo t;
        t.name = read_gguf_string(in);
        const auto n_dims = read_le<std::uint32_t>(in);
        t.dims.resize(n_dims);
        for (std::uint32_t d = 0; d < n_dims; ++d) {
            t.dims[d] = read_le<std::uint64_t>(in);
        }
        t.ggml_type = read_le<std::uint32_t>(in);
        t.type_name = ggml_type_name(t.ggml_type);
        t.offset = read_le<std::uint64_t>(in);
        t.size_bytes = estimate_tensor_bytes(t.ggml_type, t.dims);

        meta.bytes_by_type[t.type_name] += t.size_bytes;
        meta.total_tensor_bytes += t.size_bytes;
        if (t.name.find("_exps") != std::string::npos) {
            meta.expert_tensor_bytes += t.size_bytes;
            ++meta.expert_tensor_count;
        }

        meta.tensors.push_back(std::move(t));
    }

    return meta;
}

} // namespace engine::model
