#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
LLAMA_DIR="${ROOT_DIR}/external/llama.cpp"
BUILD_DIR="${LLAMA_DIR}/build"
RESULTS_DIR="${ROOT_DIR}/results"
CUDA_ARCH="${CUDA_ARCH:-75}"
CUDA_HOST_CXX="${CUDA_HOST_CXX:-}"

if [[ -z "${CUDA_HOST_CXX}" ]] && command -v g++-12 >/dev/null 2>&1; then
    CUDA_HOST_CXX="$(command -v g++-12)"
fi

if [[ ! -d "${LLAMA_DIR}" ]]; then
    echo "Error: ${LLAMA_DIR} not found. Run ./scripts/fetch_llama.sh first." >&2
    exit 1
fi

CMAKE_ARGS=(
    -S "${LLAMA_DIR}"
    -B "${BUILD_DIR}"
    -G Ninja
    -DGGML_CUDA=ON
    -DCMAKE_CUDA_ARCHITECTURES="${CUDA_ARCH}"
    -DCMAKE_BUILD_TYPE=Release
)
if [[ -n "${CUDA_HOST_CXX}" ]]; then
    echo "Using CUDA host compiler: ${CUDA_HOST_CXX}"
    CMAKE_ARGS+=("-DCMAKE_CUDA_HOST_COMPILER=${CUDA_HOST_CXX}")
fi

# Workaround for CUDA 12.0 + GCC 12 amxtileintrin.h builtin mismatch on x86_64
CUDA_EXTRA_FLAGS="${CUDA_EXTRA_FLAGS:--D_AMXTILEINTRIN_H_INCLUDED -D_AMXINT8INTRIN_H_INCLUDED -D_AMXBF16INTRIN_H_INCLUDED}"
if [[ -n "${CUDA_EXTRA_FLAGS}" ]]; then
    CMAKE_ARGS+=("-DCMAKE_CUDA_FLAGS=${CUDA_EXTRA_FLAGS}")
fi

echo "Configuring llama.cpp (CUDA, SM ${CUDA_ARCH})..."
cmake "${CMAKE_ARGS[@]}"

JOBS="$(nproc 2>/dev/null || echo 4)"
echo "Building llama.cpp with ${JOBS} jobs..."
cmake --build "${BUILD_DIR}" -j "${JOBS}"

mkdir -p "${RESULTS_DIR}"
COMMIT="$(git -C "${LLAMA_DIR}" rev-parse HEAD)"
echo "${COMMIT}" > "${RESULTS_DIR}/llama_commit.txt"
echo "Build complete. Recorded commit ${COMMIT} in ${RESULTS_DIR}/llama_commit.txt"
