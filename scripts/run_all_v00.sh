#!/usr/bin/env bash
set -euo pipefail

if (( $# < 1 )); then
    echo "Usage: $0 <path/to/model.gguf>" >&2
    exit 1
fi

MODEL="$1"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

echo "=== [1/6] setup_check.sh ==="
"${SCRIPT_DIR}/setup_check.sh"

echo "=== [2/6] fetch_llama.sh ==="
"${SCRIPT_DIR}/fetch_llama.sh"

echo "=== [3/6] build_llama.sh ==="
"${SCRIPT_DIR}/build_llama.sh"

echo "=== [4/6] gguf_info.sh ==="
"${SCRIPT_DIR}/gguf_info.sh" "${MODEL}"

echo "=== [5/6] mem_bandwidth.sh ==="
if ! "${SCRIPT_DIR}/mem_bandwidth.sh"; then
    echo "[WARN] mem_bandwidth.sh skipped or failed (continuing to bench_sweep.sh)."
fi

echo "=== [6/6] bench_sweep.sh ==="
"${SCRIPT_DIR}/bench_sweep.sh" "${MODEL}"
