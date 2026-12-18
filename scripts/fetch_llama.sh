#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
LLAMA_DIR="${ROOT_DIR}/external/llama.cpp"
LLAMA_COMMIT="${LLAMA_COMMIT:-}"

mkdir -p "${ROOT_DIR}/external"

if [[ -d "${LLAMA_DIR}/.git" ]]; then
    echo "llama.cpp already exists at ${LLAMA_DIR}; fetching updates..."
    git -C "${LLAMA_DIR}" fetch --all --tags
else
    echo "Cloning llama.cpp into ${LLAMA_DIR}..."
    git clone https://github.com/ggml-org/llama.cpp.git "${LLAMA_DIR}"
fi

if [[ -n "${LLAMA_COMMIT}" ]]; then
    echo "Checking out pinned commit: ${LLAMA_COMMIT}"
    git -C "${LLAMA_DIR}" checkout "${LLAMA_COMMIT}"
fi

CURRENT_COMMIT="$(git -C "${LLAMA_DIR}" rev-parse HEAD)"
echo "llama.cpp is at commit: ${CURRENT_COMMIT}"
echo "Tip: pin this commit in future runs with: LLAMA_COMMIT=${CURRENT_COMMIT} ./scripts/fetch_llama.sh"
