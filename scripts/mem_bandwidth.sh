#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
RESULTS_DIR="${ROOT_DIR}/results"
mkdir -p "${RESULTS_DIR}"

TS="$(date +%Y%m%d_%H%M%S)"
OUT_FILE="${RESULTS_DIR}/mem_bandwidth_${TS}.txt"

if command -v mbw >/dev/null 2>&1; then
    echo "Running mbw (2048 MiB, 5 runs)..." | tee "${OUT_FILE}"
    mbw -n 5 2048 | tee -a "${OUT_FILE}"
    echo "Saved to ${OUT_FILE}"
elif command -v sysbench >/dev/null 2>&1; then
    echo "Running sysbench memory benchmark (threads=6 and threads=12)..." | tee "${OUT_FILE}"
    for t in 6 12; do
        echo "--- sysbench threads=${t} ---" | tee -a "${OUT_FILE}"
        sysbench memory \
            --memory-block-size=1M \
            --memory-total-size=32G \
            --threads="${t}" run | tee -a "${OUT_FILE}"
    done
    echo "Saved to ${OUT_FILE}"
else
    echo "Neither 'mbw' nor 'sysbench' is installed."
    echo "Install one of them to measure actual DDR5 bandwidth:"
    echo "  sudo apt install -y sysbench"
    echo "  # or: sudo apt install -y mbw"
    exit 1
fi
