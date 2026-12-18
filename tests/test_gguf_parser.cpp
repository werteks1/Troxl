#include "engine/model/ModelInspector.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

template <typename T>
void write_le(std::ofstream& out, T v) {
    out.write(reinterpret_cast<const char*>(&v), sizeof(T));
}

void write_str(std::ofstream& out, const std::string& s) {
    write_le<std::uint64_t>(out, s.size());
    out.write(s.data(), static_cast<std::streamsize>(s.size()));
}

void write_kv_str(std::ofstream& out, const std::string& k, const std::string& v) {
    write_str(out, k);
    write_le<std::uint32_t>(out, 8); // STRING
    write_str(out, v);
}

void write_kv_u32(std::ofstream& out, const std::string& k, std::uint32_t v) {
    write_str(out, k);
    write_le<std::uint32_t>(out, 4); // UINT32
    write_le<std::uint32_t>(out, v);
}

void write_kv_str_array(std::ofstream& out, const std::string& k, const std::vector<std::string>& vals) {
    write_str(out, k);
    write_le<std::uint32_t>(out, 9); // ARRAY
    write_le<std::uint32_t>(out, 8); // STRING
    write_le<std::uint64_t>(out, vals.size());
    for (const auto& s : vals) {
        write_str(out, s);
    }
}

void write_tensor(std::ofstream& out,
                  const std::string& name,
                  const std::vector<std::uint64_t>& dims,
                  std::uint32_t ggml_type,
                  std::uint64_t offset) {
    write_str(out, name);
    write_le<std::uint32_t>(out, static_cast<std::uint32_t>(dims.size()));
    for (auto d : dims) {
        write_le<std::uint64_t>(out, d);
    }
    write_le<std::uint32_t>(out, ggml_type);
    write_le<std::uint64_t>(out, offset);
}

#define EXPECT_EQ(actual, expected)                                                                 \
    do {                                                                                            \
        if ((actual) != (expected)) {                                                               \
            std::cerr << "FAIL at line " << __LINE__ << ": expected " << (expected)                 \
                      << ", got " << (actual) << "\n";                                              \
            return 1;                                                                               \
        }                                                                                           \
    } while (0)

} // namespace

int main() {
    const auto tmp_path = std::filesystem::temp_directory_path() / "synthetic_test_model.gguf";
    {
        std::ofstream out(tmp_path, std::ios::binary);
        out.write("GGUF", 4);
        write_le<std::uint32_t>(out, 3);  // version 3
        write_le<std::uint64_t>(out, 4);  // tensor_count
        write_le<std::uint64_t>(out, 11); // kv_count

        write_kv_str(out, "general.architecture", "qwen4exp");
        write_kv_str(out, "general.name", "Synthetic-Qwen4-MoE");
        write_kv_u32(out, "qwen4exp.block_count", 41);
        write_kv_u32(out, "qwen4exp.context_length", 262144);
        write_kv_u32(out, "qwen4exp.embedding_length", 2048);
        write_kv_u32(out, "qwen4exp.attention.head_count", 16);
        write_kv_u32(out, "qwen4exp.attention.head_count_kv", 2);
        write_kv_u32(out, "qwen4exp.expert_count", 256);
        write_kv_u32(out, "qwen4exp.expert_used_count", 8);
        write_kv_u32(out, "qwen4exp.full_attention_interval", 4);
        write_kv_str_array(out, "tokenizer.ggml.tokens", {"<bos>", "hello", "world"});

        // Tensor 0: F16 [2048, 2048] -> 8,388,608 bytes (trunk + full attention block 3)
        write_tensor(out, "blk.3.attn_k.weight", {2048, 2048}, 1, 0);
        // Tensor 1: Q4_K [2048, 256] -> 294,912 bytes (expert)
        write_tensor(out, "blk.0.ffn_gate_exps.weight", {2048, 256}, 12, 8388608);
        // Tensor 2: F16 [1024, 1024] -> 2,097,152 bytes (MTP nextn)
        write_tensor(out, "blk.40.nextn.eh_proj.weight", {1024, 1024}, 1, 8683520);
        // Tensor 3: IQ4_NL [1024, 64] -> 36,864 bytes (PLE)
        write_tensor(out, "per_layer_token_embd.weight", {1024, 64}, 20, 10780672);
    }

    const auto meta = engine::model::ModelInspector::inspect(tmp_path.string());
    std::filesystem::remove(tmp_path);

    EXPECT_EQ(meta.gguf_version, 3U);
    EXPECT_EQ(meta.architecture, "qwen4exp");
    EXPECT_EQ(meta.name, "Synthetic-Qwen4-MoE");
    EXPECT_EQ(meta.block_count, 41U);
    EXPECT_EQ(meta.has_mtp, true);
    EXPECT_EQ(meta.mtp_layers, 1U);
    EXPECT_EQ(meta.full_attention_layers, 1U);
    EXPECT_EQ(meta.ssm_layers, 39U);
    EXPECT_EQ(meta.expert_count, 256U);
    EXPECT_EQ(meta.expert_used_count, 8U);
    EXPECT_EQ(meta.extra_keys.at("qwen4exp.full_attention_interval"), "4");
    EXPECT_EQ(meta.tensors.size(), 4U);
    EXPECT_EQ(meta.expert_tensor_count, 1U);
    EXPECT_EQ(meta.expert_tensor_bytes, 294912U);
    EXPECT_EQ(meta.ple_tensor_bytes, 36864U);
    EXPECT_EQ(meta.trunk_tensor_bytes, 8388608U + 2097152U);

    std::cout << "test_gguf_parser PASSED\n";
    return 0;
}
