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
LLAMA_BENCH="${LLAMA_BENCH:-${ROOT_DIR}/external/llama.cpp/build/bin/llama-bench}"
RESULTS_DIR="${ROOT_DIR}/results"
mkdir -p "${RESULTS_DIR}"

if [[ ! -x "${LLAMA_BENCH}" ]]; then
    echo "Error: llama-bench not found at ${LLAMA_BENCH}. Run ./scripts/build_llama.sh first." >&2
    exit 1
fi

NCPUMOE="${NCPUMOE:-0 8 16 24 32 40}"
THREADS="${THREADS:-6 12}"
KV="${KV:-f16 q8_0}"
FA="${FA:-1}"
PP="${PP:-512}"
TG="${TG:-128}"
REPS="${REPS:-3}"
EXTRA_ARGS="${EXTRA_ARGS:-}"

TS="$(date +%Y%m%d_%H%M%S)"
OUT_JSONL="${RESULTS_DIR}/sweep_${TS}.jsonl"
ERR_LOG="${RESULTS_DIR}/sweep_${TS}.err.log"

HAS_N_CPU_MOE=0
HELP_OUT="$("${LLAMA_BENCH}" --help 2>&1 || true)"
if grep -q -- "--n-cpu-moe" <<< "${HELP_OUT}"; then
    HAS_N_CPU_MOE=1
else
    echo "[WARN] llama-bench does not support --n-cpu-moe in this build; running without it." | tee -a "${ERR_LOG}"
    NCPUMOE="none"
fi

echo "Starting sweep -> ${OUT_JSONL}"
echo "Error/OOM log  -> ${ERR_LOG}"

# Split EXTRA_ARGS safely into an array if non-empty
EXTRA_ARR=()
if [[ -n "${EXTRA_ARGS}" ]]; then
    read -r -a EXTRA_ARR <<< "${EXTRA_ARGS}"
fi

for ncm in ${NCPUMOE}; do
    for t in ${THREADS}; do
        for k in ${KV}; do
            for fa in ${FA}; do
                cmd=(
                    "${LLAMA_BENCH}"
                    -m "${MODEL}"
                    -ngl 99
                    -t "${t}"
                    -ctk "${k}"
                    -ctv "${k}"
                    -fa "${fa}"
                    -p "${PP}"
                    -n "${TG}"
                    -r "${REPS}"
                    -o jsonl
                )
                if (( HAS_N_CPU_MOE == 1 )); then
                    cmd+=(--n-cpu-moe "${ncm}")
                fi
                if (( ${#EXTRA_ARR[@]} > 0 )); then
                    cmd+=("${EXTRA_ARR[@]}")
                fi

                echo ">>> Running: ${cmd[*]}"
                if ! "${cmd[@]}" >> "${OUT_JSONL}" 2>> "${ERR_LOG}"; then
                    echo "[FAIL/OOM] Command failed (continuing): ${cmd[*]}" | tee -a "${ERR_LOG}"
                fi
            done
        done
    done
done

echo ""
echo "=== Sweep Summary ==="
if [[ ! -s "${OUT_JSONL}" ]]; then
    echo "No successful benchmark records in ${OUT_JSONL}. Check ${ERR_LOG}."
    exit 0
fi

if command -v python3 >/dev/null 2>&1; then
    python3 - "${OUT_JSONL}" <<'PY'
import json, sys

path = sys.argv[1]
rows = []
with open(path, "r", encoding="utf-8") as f:
    for line in f:
        line = line.strip()
        if not line:
            continue
        try:
            rows.append(json.loads(line))
        except json.JSONDecodeError:
            pass

pp = [r for r in rows if r.get("n_prompt", 0) > 0 and r.get("n_gen", 0) == 0]
tg = [r for r in rows if r.get("n_gen", 0) > 0 and r.get("n_prompt", 0) == 0]

def fmt(r):
    return (
        f"{r.get('avg_ts', 0):.2f} +/- {r.get('stddev_ts', 0):.2f} t/s "
        f"(t={r.get('n_threads')}, ngl={r.get('n_gpu_layers')}, "
        f"kv={r.get('type_k')}/{r.get('type_v')}, fa={r.get('flash_attn')}, "
        f"ncm={r.get('n_cpu_moe', 'n/a')})"
    )

if tg:
    best_tg = max(tg, key=lambda r: r.get("avg_ts", 0))
    print("Best decode (tg):", fmt(best_tg))
if pp:
    best_pp = max(pp, key=lambda r: r.get("avg_ts", 0))
    print("Best prefill (pp):", fmt(best_pp))
print(f"Total valid records: {len(rows)}")
PY
elif command -v jq >/dev/null 2>&1; then
    echo "Best decode (tg):"
    jq -s '[.[] | select(.n_gen > 0 and .n_prompt == 0)] | max_by(.avg_ts) | {avg_ts, stddev_ts, n_threads, type_k, type_v, flash_attn}' "${OUT_JSONL}"
    echo "Best prefill (pp):"
    jq -s '[.[] | select(.n_prompt > 0 and .n_gen == 0)] | max_by(.avg_ts) | {avg_ts, stddev_ts, n_threads, type_k, type_v, flash_attn}' "${OUT_JSONL}"
else
    echo "Install python3 or jq to print summary. Raw JSONL saved to ${OUT_JSONL}"
fi
