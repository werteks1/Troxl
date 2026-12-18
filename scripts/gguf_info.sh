#!/usr/bin/env bash
set -euo pipefail

if (( $# < 1 )); then
    echo "Usage: $0 <path/to/model.gguf>" >&2
    exit 1
fi

MODEL="$1"
if [[ ! -f "${MODEL}" ]]; then
    echo "Error: model file not found: ${MODEL}" >&2
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
LLAMA_DIR="${ROOT_DIR}/external/llama.cpp"
RESULTS_DIR="${ROOT_DIR}/results"
mkdir -p "${RESULTS_DIR}"

TS="$(date +%Y%m%d_%H%M%S)"
OUT_FILE="${RESULTS_DIR}/gguf_info_${TS}.txt"

DUMP_PY=""
if [[ -d "${LLAMA_DIR}" ]]; then
    DUMP_PY="$(find "${LLAMA_DIR}" -maxdepth 4 -name "gguf_dump.py" 2>/dev/null | head -n 1 || true)"
fi

if [[ -n "${DUMP_PY}" ]] && command -v python3 >/dev/null 2>&1; then
    echo "Using ${DUMP_PY}..."
    python3 "${DUMP_PY}" --no-tensors "${MODEL}" | tee "${OUT_FILE}"
elif [[ -x "${ROOT_DIR}/build/engine" ]]; then
    echo "gguf_dump.py not found; falling back to ${ROOT_DIR}/build/engine inspect..."
    "${ROOT_DIR}/build/engine" inspect "${MODEL}" | tee "${OUT_FILE}"
elif [[ -x "${ROOT_DIR}/build/bin/engine" ]]; then
    echo "gguf_dump.py not found; falling back to ${ROOT_DIR}/build/bin/engine inspect..."
    "${ROOT_DIR}/build/bin/engine" inspect "${MODEL}" | tee "${OUT_FILE}"
else
    echo "Error: neither gguf_dump.py nor built engine CLI found." >&2
    echo "Run ./scripts/fetch_llama.sh or build the C++ CLI first." >&2
    exit 1
fi

echo "Saved GGUF info to ${OUT_FILE}"
