#!/usr/bin/env python3
"""
End-to-end benchmark harness for llama-server (OpenAI-compatible /v1/chat/completions).
Pure Python 3 stdlib. Supports quick, full, needle16k, prompt_file, and protocol suites
with structured error classification, port hygiene, per-GPU VRAM / RAM peak sampling,
and log-based placement verification.
"""

import argparse
import hashlib
import json
import os
import re
import signal
import socket
import statistics
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

PROTOCOL_SCENARIOS = {
    "16k_short": {"ctx": 16384, "target_input_tokens": 1024, "output_tokens": 256, "label": "16K: 1024/256"},
    "16k_long": {"ctx": 16384, "target_input_tokens": 12288, "output_tokens": 256, "label": "16K: 12288/256"},
    "256k_short": {"ctx": 262144, "target_input_tokens": 1024, "output_tokens": 256, "label": "256K: 1024/256"},
    "256k_full": {"ctx": 262144, "target_input_tokens": 245760, "output_tokens": 256, "label": "256K: 245760/256"},
}

PORT_IN_USE_EXIT_CODE = 98

_OOM_PATTERNS = (
    "out of memory",
    "cudaerrormemoryallocation",
    "failed to allocate",
    "not enough vram",
    "insufficient memory",
    "bad_alloc",
    "ggml_backend_cuda_buffer_type_alloc_buffer",
    "cublas_status_alloc_failed",
    "unable to fit",
)

_PORT_IN_USE_PATTERNS = (
    "address already in use",
    "couldn't bind",
    "failed to bind",
    "eaddrinuse",
)

_UNSUPPORTED_FLAG_PATTERNS = (
    "invalid argument",
    "unknown option",
    "unrecognized option",
    "error while handling argument",
    "unknown flag",
)

_MODEL_ERROR_PATTERNS = (
    "failed to load model",
    "failed to open",
    "no such file",
    "not a gguf",
    "invalid gguf",
    "unsupported architecture",
    "unknown model architecture",
)


QA_CHECK_SUITE = [
    {
        "name": "qa_retrieval",
        "prompt": "Read this record carefully and reply only with the exact code: [NODE-77 | LATENCY=18.4ms | CODE=SIGMA-4902-KILO]. What is CODE?",
        "expected": "SIGMA-4902-KILO",
        "max_tokens": 512,
        "case_insensitive": False,
    },
    {
        "name": "qa_arithmetic",
        "prompt": "Compute (137 * 24) - 891. Reply with the final integer only.",
        "expected": "2397",
        "max_tokens": 1024,
        "case_insensitive": False,
    },
    {
        "name": "qa_logic",
        "prompt": "If A implies B, B implies C, and C is false, what must be the truth value of A? Reply with one word: true or false.",
        "expected": "false",
        "max_tokens": 512,
        "case_insensitive": True,
    },
    {
        "name": "qa_python",
        "prompt": "In Python 3, what exact list is returned by [x*x for x in range(5) if x % 2 == 1]? Reply with the exact list literal only.",
        "expected": "[1, 9]",
        "max_tokens": 512,
        "case_insensitive": False,
    },
]


def evaluate_qa_answer(full_text: str, expected: str, case_insensitive: bool = False) -> bool:
    if case_insensitive:
        return expected.lower() in full_text.lower()
    return expected in full_text


def build_long_prompt_7k() -> str:
    topics = [
        "PCIe Gen3 x16 versus x1 riser transfer latency for sparse MoE expert activations",
        "Hybrid Gated DeltaNet and periodic full-attention KV cache streaming across VRAM and pinned DDR5",
        "NUMA and physical core pinning on Zen 4 Ryzen 5 7500F to avoid SMT cache thrashing during quantized matvec",
        "Profile-guided hot expert slot residency versus adaptive background eviction on 8 GiB Turing GPUs",
        "Multi-token prediction and suffix speculative verification windows with CUDA graph capture",
    ]
    paragraphs = []
    for i in range(60):
        t = topics[i % len(topics)]
        paragraphs.append(
            f"Section {i+1}: In heterogeneous inference node design ({t}), measurement iteration #{i+101} "
            f"observes that block {i%41} routes 8 of 256 experts with weight quantization Q4_K_XL and int8 KV cells. "
            f"When resident slots hold {1400 + i*3} experts in 3.0 GiB of VRAM, cache misses execute on 5 physical CPU cores "
            f"at roughly {36 + (i%5)} microseconds per expert while keeping PCIe traffic bounded below {10 + (i%4)} percent."
        )
    return (
        "\n".join(paragraphs)
        + "\n\nSummarize in 5 concise bullet points the main bottlenecks described in Sections 1 to 60 above."
    )


def build_needle_16k_prompt() -> str:
    topics = [
        "CUDA graph capture stability under asynchronous expert eviction",
        "Gated DeltaNet recurrent state footprint compared to periodic GQA KV blocks",
        "Pinned host memory registration cost with cudaHostRegister portable flags",
        "Physical core affinity isolation from SMT sibling contention on Zen 4",
        "Quantized KV cache accuracy trade-offs between Q8_0 and Q4_0 at 128K context",
        "Microbatch sizing effects on temporary compute buffer allocation in Turing SM 7.5",
    ]
    paragraphs = []
    needle_idx = 68
    for i in range(135):
        t = topics[i % len(topics)]
        paragraphs.append(
            f"Log Entry {i+1:03d}: Subsystem audit focusing on {t} during stress pass #{2000 + i * 7}. "
            f"Block {i % 41} activated experts [{(i*3)%256}, {(i*7+1)%256}, {(i*11+2)%256}, {(i*13+5)%256}] "
            f"with effective DDR5 bandwidth {52.1 + (i % 9) * 0.3:.1f} GB/s, VRAM cache occupancy {1450 + (i % 80)} slots, "
            f"compute buffer overhead {512 + (i % 7) * 32} MiB, and activation transfer latency {14.2 + (i % 11) * 0.4:.1f} us."
        )
        if i == needle_idx:
            paragraphs.append(
                "CRITICAL CALIBRATION FACT: The exact riser latency token code is ZETA-7391-OMEGA measured at 42.7 microseconds."
            )
    return (
        "\n".join(paragraphs)
        + "\n\nQuestion: What is the exact riser latency token code and microsecond value mentioned in the calibration fact? "
        "Answer in two sentences."
    )


def build_protocol_prompt(
    target_tokens: int,
    run_tag: str = "",
    calibration_fact: str = "",
    question_override: str = "",
    mid_fact: str = "",
    end_fact: str = "",
) -> str:
    """Deterministic prompt generator targeting an approximate input token budget."""
    short_tag = hashlib.sha1(run_tag.encode("utf-8")).hexdigest()[:8] if run_tag else ""
    header = f"[R:{short_tag}] " if short_tag else ""
    if calibration_fact:
        header += f"{calibration_fact.strip()}\n\n"
    mid_block = f"{mid_fact.strip()}\n" if mid_fact else ""
    end_block = f"\n{end_fact.strip()}\n" if end_fact else ""
    question = (
        f"\n\n{question_override.strip()}"
        if question_override
        else (
            "\n\nSummarize the key hardware bottlenecks and memory trade-offs described above "
            "in structured bullet points with concrete numbers."
        )
    )
    unit_phrases = (
        "alpha beta gamma delta memory bandwidth cache latency router expert layer attention tensor "
        "kv-cache pcie riser transfer prefill decode thread core buffer quantize profile stream "
        "cuda kernel graph batch block weight slot miss hit warm cold window prompt token "
    )
    # Calibrated on Qwen4 BPE tokenizer: ~5.2 chars/token for the fixed technical vocabulary above.
    target_chars = max(256, int(target_tokens * 5.2))
    fixed_len = len(header) + len(mid_block) + len(end_block) + len(question)
    body_budget = max(128, target_chars - fixed_len)
    mid_target = body_budget // 2

    chunk_list = []
    current_len = 0
    idx = 0
    mid_inserted = not bool(mid_block)
    while current_len < body_budget:
        if not mid_inserted and current_len >= mid_target:
            chunk_list.append(mid_block)
            mid_inserted = True
        line = f"row {idx}: {unit_phrases}\n"
        chunk_list.append(line)
        current_len += len(line)
        idx += 1
    body = "".join(chunk_list)
    if len(body) > body_budget + len(mid_block):
        # Trim on a whitespace boundary while keeping mid_block intact if already inserted.
        max_len = body_budget + (len(mid_block) if mid_inserted else 0)
        cut = body.rfind(" ", 0, max_len)
        if cut > 0 and (not mid_block or mid_block in body[:cut]):
            body = body[:cut]
    if mid_block and not mid_inserted:
        body = body + "\n" + mid_block
    return header + body + end_block + question


def check_port_in_use(host: str, port: int) -> bool:
    """Return True if a process is already accepting connections or holding the bind address."""
    try:
        with socket.create_connection((host, port), timeout=0.5):
            return True
    except OSError:
        pass

    bind_host = host or "127.0.0.1"
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        sock.bind((bind_host, port))
        return False
    except OSError:
        return True
    finally:
        sock.close()


def wait_for_port_free(host: str, port: int, timeout_s: float = 10.0) -> bool:
    deadline = time.perf_counter() + timeout_s
    while time.perf_counter() < deadline:
        if not check_port_in_use(host, port):
            return True
        time.sleep(0.2)
    return not check_port_in_use(host, port)


def classify_error(
    exc: Exception | None,
    returncode: int | None,
    log_text: str,
) -> tuple[str, str]:
    """Classify a benchmark failure into a stable category and concise diagnostic message."""
    exc_text = f"{type(exc).__name__}: {exc}" if exc is not None else ""
    combined = f"{exc_text}\n{log_text}".lower()

    tail_lines = [ln.strip() for ln in (log_text or "").splitlines() if ln.strip()][-12:]
    tail_summary = " | ".join(tail_lines) if tail_lines else ""

    def _msg(prefix: str) -> str:
        parts = [prefix]
        if exc_text:
            parts.append(exc_text)
        if returncode is not None:
            parts.append(f"exit_code={returncode}")
        if tail_summary:
            parts.append(f"log_tail={tail_summary[-500:]}")
        return "; ".join(parts)

    if any(p in combined for p in _PORT_IN_USE_PATTERNS):
        return "port_in_use", _msg("Port already in use")
    if any(p in combined for p in _OOM_PATTERNS):
        return "oom", _msg("Out of memory")
    if any(p in combined for p in _UNSUPPORTED_FLAG_PATTERNS):
        return "unsupported_flag", _msg("Unsupported server flag")
    if any(p in combined for p in _MODEL_ERROR_PATTERNS):
        return "model_error", _msg("Model load error")
    if isinstance(exc, (TimeoutError, socket.timeout)) or (
        isinstance(exc, urllib.error.URLError) and isinstance(exc.reason, (TimeoutError, socket.timeout))
    ) or "timed out" in combined:
        return "timeout", _msg("Operation timed out")
    return "unknown", _msg("Benchmark failed")


def parse_fit_breakdown_from_log(log_text: str) -> dict:
    """Parse common_moe_cache_fit line into structured MiB breakdown (missing fields -> None)."""
    m = re.search(
        r"--moe-cache-mib\s*:\s*(\d+)\s*\(\s*(\d+)\s*free\s*-\s*(\d+)\s*model\s*-\s*(\d+)\s*context\s*-\s*(\d+)\s*compute\s*-\s*(\d+)\s*margin(?:\s*-\s*(\d+))?",
        log_text,
        flags=re.IGNORECASE,
    )
    if not m:
        return {
            "moe_cache_mib": None,
            "free_mib": None,
            "model_mib": None,
            "context_mib": None,
            "compute_mib": None,
            "margin_mib": None,
            "overhead_mib": None,
        }
    return {
        "moe_cache_mib": int(m.group(1)),
        "free_mib": int(m.group(2)),
        "model_mib": int(m.group(3)),
        "context_mib": int(m.group(4)),
        "compute_mib": int(m.group(5)),
        "margin_mib": int(m.group(6)),
        "overhead_mib": int(m.group(7)) if m.group(7) is not None else None,
    }


def parse_prefill_progress(log_text: str) -> list[dict]:
    """Parse llama-server prompt processing progress lines."""
    entries = []
    pattern = re.compile(
        r"prompt processing,\s*n_tokens\s*=\s*(\d+),\s*progress\s*=\s*([0-9.]+),\s*t\s*=\s*([0-9.]+)\s*s\s*/\s*([0-9.]+)\s*tokens per second",
        flags=re.IGNORECASE,
    )
    for m in pattern.finditer(log_text or ""):
        entries.append(
            {
                "n_tokens": int(m.group(1)),
                "progress": float(m.group(2)),
                "t_s": float(m.group(3)),
                "tok_s": float(m.group(4)),
            }
        )
    return entries


def detect_truncation_from_log(log_text: str) -> bool:
    """Detect prompt truncation or context-shift events in llama-server logs."""
    txt = log_text or ""
    if re.search(r"truncated\s*=\s*[1-9]\d*", txt, flags=re.IGNORECASE):
        return True
    low = txt.lower()
    return any(
        pat in low
        for pat in (
            "prompt is truncated",
            "context shift",
            "truncating prompt",
            "exceeds the available context",
        )
    )


def parse_moe_telemetry_from_log(log_text: str) -> dict:
    """Parse LLAMA_MOE_CACHE_STATS=1 telemetry lines into per-phase dicts."""
    pattern = re.compile(
        r"llama_moe_cache_telemetry:\s*phase=(\w+)\s+"
        r"accesses=(\d+)\s+hits=(\d+)\s+misses=(\d+)\s+"
        r"gpu_fills=(\d+)\s+cpu_misses=(\d+)\s+evictions=(\d+)\s+"
        r"hit_rate=([0-9.]+%|N/A)\s+bytes=(\d+)\s+wait_ms=([0-9.]+)",
        flags=re.IGNORECASE,
    )
    out: dict = {}
    for m in pattern.finditer(log_text or ""):
        phase = m.group(1).lower()
        accesses = int(m.group(2))
        hits = int(m.group(3))
        misses = int(m.group(4))
        gpu_fills = int(m.group(5))
        cpu_misses = int(m.group(6))
        evictions = int(m.group(7))
        hr_raw = m.group(8)
        hit_rate = None if (hr_raw.upper() == "N/A" or accesses == 0) else float(hr_raw.rstrip("%"))
        out[phase] = {
            "accesses": accesses,
            "hits": hits,
            "misses": misses,
            "gpu_fills": gpu_fills,
            "cpu_misses": cpu_misses,
            "evictions": evictions,
            "hit_rate_pct": hit_rate,
            "bytes": int(m.group(9)),
            "wait_ms": float(m.group(10)),
            "invariant_ok": (hits + misses == accesses) and (gpu_fills + cpu_misses == misses),
        }
    return out


def parse_mtp_stats_from_log(log_text: str) -> dict:
    """Parse draft acceptance lines emitted by llama-server when MTP is enabled."""
    pattern = re.compile(
        r"draft acceptance\s*=\s*([0-9.]+)\s*\(\s*(\d+)\s*accepted\s*/\s*(\d+)\s*generated\),\s*mean len\s*=\s*([0-9.]+)",
        flags=re.IGNORECASE,
    )
    samples = []
    tot_acc = 0
    tot_gen = 0
    mean_lens = []
    for m in pattern.finditer(log_text or ""):
        acc = int(m.group(2))
        gen = int(m.group(3))
        ml = float(m.group(4))
        samples.append({"rate": float(m.group(1)), "accepted": acc, "generated": gen, "mean_len": ml})
        tot_acc += acc
        tot_gen += gen
        mean_lens.append(ml)
    return {
        "samples": samples,
        "total_accepted": tot_acc,
        "total_generated": tot_gen,
        "acceptance_rate": round(tot_acc / tot_gen, 5) if tot_gen > 0 else None,
        "mean_len_avg": round(sum(mean_lens) / len(mean_lens), 3) if mean_lens else None,
    }


def parse_placement_from_log(log_text: str) -> dict:
    """Extract GPU layer offload, active CUDA devices, MoE cache allocations, and prefill progress."""
    offload_lines = re.findall(r"(offloaded\s+\d+/\d+\s+layers[^\n]*)", log_text, flags=re.IGNORECASE)
    cuda_devices = sorted(set(re.findall(r"\b(CUDA\d+)\b", log_text)))
    moe_cache_lines = [
        ln.strip()
        for ln in log_text.splitlines()
        if re.search(r"moe[-_ ]cache", ln, flags=re.IGNORECASE) and re.search(r"\d+\s*(MiB|MB|slots|experts)", ln, flags=re.IGNORECASE)
    ][:10]
    kv_lines = [
        ln.strip()
        for ln in log_text.splitlines()
        if re.search(r"KV buffer size", ln, flags=re.IGNORECASE)
    ][:10]
    compute_lines = [
        ln.strip()
        for ln in log_text.splitlines()
        if re.search(r"compute buffer size", ln, flags=re.IGNORECASE)
    ][:10]
    prefill_progress = parse_prefill_progress(log_text)
    return {
        "offloaded_layers": offload_lines[-1] if offload_lines else "",
        "active_cuda_devices": cuda_devices,
        "moe_cache_lines": moe_cache_lines,
        "kv_buffer_lines": kv_lines,
        "compute_buffer_lines": compute_lines,
        "fit_breakdown": parse_fit_breakdown_from_log(log_text),
        "prefill_progress": prefill_progress,
        "last_processed_tokens": prefill_progress[-1]["n_tokens"] if prefill_progress else None,
        "truncation_detected": detect_truncation_from_log(log_text),
        "moe_telemetry": parse_moe_telemetry_from_log(log_text),
        "mtp_stats": parse_mtp_stats_from_log(log_text),
    }


def query_process_vram_mib(pid: int | None) -> int | None:
    """Return VRAM used by the specified process PID via nvidia-smi compute-apps, or None if unavailable."""
    if not pid or pid <= 0:
        return None
    try:
        out = subprocess.check_output(
            [
                "nvidia-smi",
                "--query-compute-apps=pid,used_memory",
                "--format=csv,noheader,nounits",
            ],
            text=True,
            timeout=5,
        ).strip()
        total_mib = 0
        found = False
        for line in out.splitlines():
            line = line.strip()
            if not line:
                continue
            parts = [x.strip() for x in line.split(",")]
            if len(parts) < 2:
                continue
            try:
                app_pid = int(parts[0])
                mem = int(parts[1])
            except ValueError:
                continue
            if app_pid == pid:
                total_mib += mem
                found = True
        return total_mib if found else None
    except Exception:
        return None


def query_all_gpus_vram_mib() -> list[dict]:
    try:
        out = subprocess.check_output(
            [
                "nvidia-smi",
                "--query-gpu=index,uuid,memory.used,memory.free,memory.total",
                "--format=csv,noheader,nounits",
            ],
            text=True,
            timeout=5,
        ).strip()
        gpus = []
        for line in out.splitlines():
            line = line.strip()
            if not line:
                continue
            parts = [x.strip() for x in line.split(",")]
            if len(parts) < 5:
                continue
            gpus.append(
                {
                    "index": int(parts[0]),
                    "uuid": parts[1],
                    "used_mib": int(parts[2]),
                    "free_mib": int(parts[3]),
                    "total_mib": int(parts[4]),
                }
            )
        return gpus
    except Exception:
        return []


def query_vram_mib() -> dict:
    gpus = query_all_gpus_vram_mib()
    if gpus:
        g0 = gpus[0]
        return {"used_mib": g0["used_mib"], "free_mib": g0["free_mib"], "total_mib": g0["total_mib"]}
    return {"error": "nvidia-smi unavailable"}


def query_ram_used_mib() -> int:
    meminfo = Path("/proc/meminfo")
    if not meminfo.exists():
        return 0
    total_kb = 0
    avail_kb = 0
    try:
        for line in meminfo.read_text(encoding="utf-8").splitlines():
            if line.startswith("MemTotal:"):
                total_kb = int(line.split()[1])
            elif line.startswith("MemAvailable:"):
                avail_kb = int(line.split()[1])
        if total_kb > 0 and avail_kb >= 0:
            return max(0, (total_kb - avail_kb) // 1024)
    except Exception:
        return 0
    return 0


class TelemetrySampler:
    """Background VRAM (per-GPU + process PID) and Host RAM peak sampler across benchmark stages."""

    def __init__(self, interval_s: float = 0.25):
        self.interval_s = interval_s
        self._stop = threading.Event()
        self._lock = threading.Lock()
        self._stage = "load"
        self._pid: int | None = None
        self._thread: threading.Thread | None = None
        self.stage_gpu_peaks: dict[str, dict[int, dict]] = {
            "load": {},
            "prefill_decode": {},
            "overall": {},
        }
        self.stage_ram_peaks: dict[str, int] = {
            "load": 0,
            "prefill_decode": 0,
            "overall": 0,
        }
        self.stage_process_vram_peaks: dict[str, int | None] = {
            "load": None,
            "prefill_decode": None,
            "overall": None,
        }

    def set_pid(self, pid: int | None) -> None:
        with self._lock:
            self._pid = pid

    def set_stage(self, stage: str) -> None:
        with self._lock:
            self._stage = stage
            self.stage_gpu_peaks.setdefault(stage, {})
            self.stage_ram_peaks.setdefault(stage, 0)
            self.stage_process_vram_peaks.setdefault(stage, None)

    def sample_once(self) -> None:
        gpus = query_all_gpus_vram_mib()
        ram_mib = query_ram_used_mib()
        with self._lock:
            pid = self._pid
        proc_vram_mib = query_process_vram_mib(pid)
        with self._lock:
            for st in (self._stage, "overall"):
                st_gpus = self.stage_gpu_peaks.setdefault(st, {})
                for g in gpus:
                    idx = g["index"]
                    prev = st_gpus.get(idx)
                    if prev is None:
                        st_gpus[idx] = {
                            "index": idx,
                            "uuid": g["uuid"],
                            "peak_used_mib": g["used_mib"],
                            "min_free_mib": g["free_mib"],
                            "total_mib": g["total_mib"],
                        }
                    else:
                        if g["used_mib"] > prev["peak_used_mib"]:
                            prev["peak_used_mib"] = g["used_mib"]
                        if g["free_mib"] < prev["min_free_mib"]:
                            prev["min_free_mib"] = g["free_mib"]
                if ram_mib > self.stage_ram_peaks.get(st, 0):
                    self.stage_ram_peaks[st] = ram_mib
                if proc_vram_mib is not None:
                    prev_p = self.stage_process_vram_peaks.get(st)
                    if prev_p is None or proc_vram_mib > prev_p:
                        self.stage_process_vram_peaks[st] = proc_vram_mib

    def _run(self) -> None:
        while not self._stop.is_set():
            self.sample_once()
            self._stop.wait(self.interval_s)

    def start(self) -> None:
        self.sample_once()
        self._thread = threading.Thread(target=self._run, daemon=True)
        self._thread.start()

    def stop(self) -> None:
        self._stop.set()
        if self._thread is not None:
            self._thread.join(timeout=2.0)
        self.sample_once()

    def summary(self) -> dict:
        with self._lock:
            overall_gpus = [self.stage_gpu_peaks["overall"][k] for k in sorted(self.stage_gpu_peaks["overall"])]
            stages = {}
            for st, gmap in self.stage_gpu_peaks.items():
                stages[st] = {
                    "gpu_peaks": [gmap[k] for k in sorted(gmap)],
                    "peak_ram_mib": self.stage_ram_peaks.get(st, 0),
                    "peak_process_vram_mib": self.stage_process_vram_peaks.get(st),
                }
            return {
                "vram_peak_by_gpu_mib": [g["peak_used_mib"] for g in overall_gpus],
                "vram_peak_by_gpu_detail": overall_gpus,
                "peak_process_vram_mib": self.stage_process_vram_peaks.get("overall"),
                "peak_ram_mib": self.stage_ram_peaks.get("overall", 0),
                "vram_stages": stages,
            }


def compute_protocol_summary(measured_runs: list[dict]) -> dict:
    """Compute medians and min/max ranges over measured runs, skipping missing/None metrics."""
    def _stats(vals: list[float]) -> tuple[float | None, float | None, float | None]:
        if not vals:
            return None, None, None
        return (
            round(float(statistics.median(vals)), 3),
            round(float(min(vals)), 3),
            round(float(max(vals)), 3),
        )

    def _vals(key: str) -> list[float]:
        return [float(r[key]) for r in measured_runs if r.get(key) is not None]

    def _pick_decode(r: dict) -> float | None:
        if r.get("server_decode_tok_s") is not None:
            return float(r["server_decode_tok_s"])
        if r.get("decode_tok_s_client") is not None:
            return float(r["decode_tok_s_client"])
        return None

    ttft_med, ttft_min, ttft_max = _stats(_vals("ttft_ms"))
    pp_med, pp_min, pp_max = _stats(_vals("server_prompt_tok_s"))
    dec_med, dec_min, dec_max = _stats([v for v in (_pick_decode(r) for r in measured_runs) if v is not None])
    tot_med, tot_min, tot_max = _stats(_vals("total_time_s"))

    return {
        "measured_count": len(measured_runs),
        "ttft_ms_median": ttft_med,
        "ttft_ms_min": ttft_min,
        "ttft_ms_max": ttft_max,
        "prefill_tok_s_median": pp_med,
        "prefill_tok_s_min": pp_min,
        "prefill_tok_s_max": pp_max,
        "decode_tok_s_median": dec_med,
        "decode_tok_s_min": dec_min,
        "decode_tok_s_max": dec_max,
        "total_time_s_median": tot_med,
        "total_time_s_min": tot_min,
        "total_time_s_max": tot_max,
    }


def wait_for_health(port: int, proc: subprocess.Popen, timeout_s: int = 180) -> float:
    url = f"http://127.0.0.1:{port}/health"
    t0 = time.perf_counter()
    deadline = t0 + timeout_s
    while time.perf_counter() < deadline:
        if proc.poll() is not None:
            raise RuntimeError(f"llama-server exited prematurely with code {proc.returncode}")
        try:
            with urllib.request.urlopen(url, timeout=3) as resp:
                if resp.status == 200:
                    return round(time.perf_counter() - t0, 2)
        except Exception:
            pass
        time.sleep(0.5)
    raise TimeoutError(f"llama-server did not become healthy within {timeout_s}s")


def run_chat_request(
    port: int,
    name: str,
    prompt: str,
    max_tokens: int,
    temperature: float = 0.7,
    seed: int | None = None,
    cache_prompt: bool | None = None,
    needle_expected: str | None = None,
    expected_answers: list[str] | None = None,
    timeout_s: int = 300,
) -> dict:
    url = f"http://127.0.0.1:{port}/v1/chat/completions"
    payload = {
        "model": "local-model",
        "messages": [{"role": "user", "content": prompt}],
        "max_tokens": max_tokens,
        "temperature": temperature,
        "stream": True,
        "stream_options": {"include_usage": True},
        "timings_per_token": True,
    }
    if seed is not None:
        payload["seed"] = seed
    if cache_prompt is not None:
        payload["cache_prompt"] = cache_prompt

    req = urllib.request.Request(
        url,
        data=json.dumps(payload).encode("utf-8"),
        headers={"Content-Type": "application/json"},
        method="POST",
    )

    t0 = time.perf_counter()
    deadline = t0 + timeout_s
    t_first = None
    chunks = 0
    full_text_parts = []
    usage = None
    timings = None
    finish_reason = None

    with urllib.request.urlopen(req, timeout=timeout_s) as resp:
        raw_sock = None
        try:
            fp = getattr(resp, "fp", None)
            raw_obj = getattr(fp, "raw", None)
            raw_sock = getattr(raw_obj, "_sock", None)
        except Exception:
            raw_sock = None

        for raw_line in resp:
            now = time.perf_counter()
            remaining = deadline - now
            if remaining <= 0:
                raise TimeoutError(f"Request '{name}' exceeded wall-clock timeout of {timeout_s}s")
            if raw_sock is not None:
                try:
                    raw_sock.settimeout(max(0.1, remaining))
                except OSError:
                    pass
            line = raw_line.decode("utf-8", errors="replace").strip()
            if not line.startswith("data:"):
                continue
            body = line[5:].strip()
            if body == "[DONE]":
                break
            obj = json.loads(body)
            if obj.get("usage"):
                usage = obj["usage"]
            if obj.get("timings"):
                timings = obj["timings"]
            if obj.get("error"):
                raise RuntimeError(f"Server error in stream: {obj['error']}")
            choices = obj.get("choices") or []
            if choices:
                if choices[0].get("finish_reason") is not None:
                    finish_reason = choices[0]["finish_reason"]
                delta = choices[0].get("delta") or {}
                piece = delta.get("content") or delta.get("reasoning_content") or ""
                if piece:
                    if t_first is None:
                        t_first = time.perf_counter()
                    chunks += 1
                    full_text_parts.append(piece)

    t_end = time.perf_counter()
    full_text = "".join(full_text_parts)
    ttft_ms = round((t_first - t0) * 1000.0, 1) if t_first is not None else None
    gen_s = (t_end - t_first) if t_first is not None else (t_end - t0)
    comp_toks = (usage or {}).get("completion_tokens") or chunks
    prompt_toks = (usage or {}).get("prompt_tokens")
    decode_ts = round((comp_toks - 1) / gen_s, 2) if (comp_toks and comp_toks > 1 and gen_s > 0) else None

    server_pp = round(timings["prompt_per_second"], 2) if (timings and "prompt_per_second" in timings) else None
    server_tg = round(timings["predicted_per_second"], 2) if (timings and "predicted_per_second" in timings) else None
    cache_n = timings.get("cache_n") if (timings and "cache_n" in timings) else None

    res = {
        "name": name,
        "max_tokens": max_tokens,
        "prompt_tokens": prompt_toks,
        "completion_tokens": comp_toks,
        "cache_n": cache_n,
        "finish_reason": finish_reason,
        "stream_chunks": chunks,
        "ttft_ms": ttft_ms,
        "total_time_s": round(t_end - t0, 3),
        "decode_tok_s_client": decode_ts,
        "server_prompt_tok_s": server_pp,
        "server_decode_tok_s": server_tg,
        "timings": timings,
        "usage": usage,
        "preview": full_text[:260].replace("\n", " "),
    }
    check_list = list(expected_answers) if expected_answers else []
    if needle_expected is not None and needle_expected not in check_list:
        check_list.insert(0, needle_expected)
    if check_list:
        found_map = {ans: (ans in full_text) for ans in check_list}
        res["expected_answers_found"] = found_map
        res["all_expected_found"] = all(found_map.values())
        res["needle_expected"] = check_list[0] if len(check_list) == 1 else check_list
        res["needle_found"] = res["all_expected_found"]
        res["full_answer"] = full_text

    print(
        f"[{name}] prompt={prompt_toks} cache_n={cache_n} comp={comp_toks} finish={finish_reason} TTFT={ttft_ms}ms "
        f"pp={server_pp} tok/s tg_srv={server_tg} tg_cli={decode_ts} tok/s total={res['total_time_s']}s"
        + (f" expected={res['expected_answers_found']}" if check_list else ""),
        flush=True,
    )
    return res


def query_gpu_temp_c() -> float | None:
    try:
        out = subprocess.check_output(
            [
                "nvidia-smi",
                "--query-gpu=temperature.gpu",
                "--format=csv,noheader,nounits",
            ],
            text=True,
            timeout=5,
        ).strip()
        for line in out.splitlines():
            line = line.strip()
            if line:
                return float(line)
    except Exception:
        return None
    return None


def sample_boundary(pid: int | None, req_idx: int, label: str, error_count: int, t0: float) -> dict:
    gpus = query_all_gpus_vram_mib()
    return {
        "req_idx": req_idx,
        "label": label,
        "elapsed_s": round(time.perf_counter() - t0, 2),
        "proc_vram_mib": query_process_vram_mib(pid),
        "card_vram_mib": gpus[0]["used_mib"] if gpus else None,
        "ram_used_mib": query_ram_used_mib(),
        "gpu_temp_c": query_gpu_temp_c(),
        "error_count": error_count,
    }


def build_soak_schedule(n_requests: int) -> list[dict]:
    """Deterministic mix of 1K/4K/12K requests with fixed control probes at 1 and every 20th slot."""
    lengths = [1024, 4096, 12000]
    schedule = []
    for i in range(1, max(0, n_requests) + 1):
        is_probe = (i == 1 or i % 20 == 0)
        if is_probe:
            schedule.append({"idx": i, "label": "control_probe", "target_tokens": 1024, "max_tokens": 128})
        else:
            tok = lengths[(i - 1) % len(lengths)]
            schedule.append({"idx": i, "label": f"mix_{tok}", "target_tokens": tok, "max_tokens": 128})
    return schedule


def summarize_soak_results(
    boundaries: list[dict],
    control_probes: list[dict],
    errors: int,
    requested: int,
    completed: int,
) -> dict:
    def _vals(rows: list[dict], key: str) -> list[float]:
        return [float(r[key]) for r in rows if r.get(key) is not None]

    temps = _vals(boundaries, "gpu_temp_c")
    rams = _vals(boundaries, "ram_used_mib")
    pvrams = _vals(boundaries, "proc_vram_mib")
    cvrams = _vals(boundaries, "card_vram_mib")
    mid_b = boundaries[len(boundaries) // 2] if boundaries else {}
    start_b = boundaries[0] if boundaries else {}
    end_b = boundaries[-1] if boundaries else {}
    probe_ttft = _vals(control_probes, "ttft_ms")
    probe_tg = _vals(control_probes, "server_decode_tok_s")
    return {
        "requested": requested,
        "completed": completed,
        "errors": errors,
        "start_boundary": start_b,
        "mid_boundary": mid_b,
        "end_boundary": end_b,
        "temp_min_c": min(temps) if temps else None,
        "temp_max_c": max(temps) if temps else None,
        "ram_min_mib": int(min(rams)) if rams else None,
        "ram_max_mib": int(max(rams)) if rams else None,
        "proc_vram_min_mib": int(min(pvrams)) if pvrams else None,
        "proc_vram_max_mib": int(max(pvrams)) if pvrams else None,
        "card_vram_min_mib": int(min(cvrams)) if cvrams else None,
        "card_vram_max_mib": int(max(cvrams)) if cvrams else None,
        "control_probe_count": len(control_probes),
        "control_ttft_first_ms": probe_ttft[0] if probe_ttft else None,
        "control_ttft_last_ms": probe_ttft[-1] if probe_ttft else None,
        "control_ttft_min_ms": min(probe_ttft) if probe_ttft else None,
        "control_ttft_max_ms": max(probe_ttft) if probe_ttft else None,
        "control_decode_first_tok_s": probe_tg[0] if probe_tg else None,
        "control_decode_last_tok_s": probe_tg[-1] if probe_tg else None,
        "control_decode_min_tok_s": min(probe_tg) if probe_tg else None,
        "control_decode_max_tok_s": max(probe_tg) if probe_tg else None,
    }


def run_soak_suite(
    port: int,
    pid: int | None,
    n_requests: int,
    seed: int,
    request_timeout: int,
) -> dict:
    t0 = time.perf_counter()
    schedule = build_soak_schedule(n_requests)
    boundaries = [sample_boundary(pid, 0, "after_load", 0, t0)]
    control_probes = []
    errors = 0
    completed = 0
    fixed_probe_prompt = build_protocol_prompt(1024, run_tag="soak_fixed_control_v1")

    for item in schedule:
        idx = item["idx"]
        label = item["label"]
        prompt = (
            fixed_probe_prompt
            if label == "control_probe"
            else build_protocol_prompt(item["target_tokens"], run_tag=f"soak_{idx}_{seed}")
        )
        try:
            r = run_chat_request(
                port,
                f"soak_{idx:03d}_{label}",
                prompt,
                max_tokens=item["max_tokens"],
                temperature=0.0,
                seed=seed,
                cache_prompt=False,
                timeout_s=request_timeout,
            )
            completed += 1
            if label == "control_probe":
                control_probes.append(r)
        except Exception as exc:
            errors += 1
            print(f"[soak_{idx:03d}_{label}] ERROR: {type(exc).__name__}: {exc}", flush=True)
        b = sample_boundary(pid, idx, label, errors, t0)
        boundaries.append(b)
        if idx == 1 or idx % 10 == 0 or idx == n_requests or label == "control_probe":
            print(
                f"SOAK_PROGRESS {idx}/{n_requests} ok={completed} err={errors} "
                f"elapsed={b['elapsed_s']}s ram={b['ram_used_mib']}MiB "
                f"proc={b['proc_vram_mib']}MiB card={b['card_vram_mib']}MiB temp={b['gpu_temp_c']}C",
                flush=True,
            )

    return {
        "requested": n_requests,
        "completed": completed,
        "errors": errors,
        "boundaries": boundaries,
        "control_probes": control_probes,
        "summary": summarize_soak_results(boundaries, control_probes, errors, n_requests, completed),
    }


def run_stream_cancel_probe(port: int, min_chunks: int = 3, timeout_s: int = 60) -> dict:
    """Open an SSE completion stream, consume min_chunks token deltas, then abort the socket mid-stream."""
    url = f"http://127.0.0.1:{port}/v1/chat/completions"
    payload = {
        "model": "local-model",
        "messages": [{"role": "user", "content": "Write a detailed step-by-step explanation of PCIe DMA caching spanning many paragraphs."}],
        "max_tokens": 512,
        "temperature": 0.0,
        "seed": 42,
        "cache_prompt": False,
        "stream": True,
    }
    req = urllib.request.Request(
        url,
        data=json.dumps(payload).encode("utf-8"),
        headers={"Content-Type": "application/json"},
        method="POST",
    )
    chunks = 0
    t0 = time.perf_counter()
    with urllib.request.urlopen(req, timeout=timeout_s) as resp:
        for raw_line in resp:
            line = raw_line.decode("utf-8", errors="replace").strip()
            if not line.startswith("data:"):
                continue
            body = line[5:].strip()
            if body == "[DONE]":
                break
            obj = json.loads(body)
            choices = obj.get("choices") or []
            if choices:
                delta = choices[0].get("delta") or {}
                if delta.get("content") or delta.get("reasoning_content"):
                    chunks += 1
                    if chunks >= min_chunks:
                        break
    return {
        "chunks_before_cancel": chunks,
        "aborted_mid_stream": chunks >= min_chunks,
        "elapsed_s": round(time.perf_counter() - t0, 3),
    }


def terminate_process(proc: subprocess.Popen, sigint_timeout: float = 10.0, sigterm_timeout: float = 5.0) -> int | None:
    if proc.poll() is not None:
        return proc.returncode
    try:
        proc.send_signal(signal.SIGINT)
        proc.wait(timeout=sigint_timeout)
        return proc.returncode
    except subprocess.TimeoutExpired:
        pass
    try:
        proc.terminate()
        proc.wait(timeout=sigterm_timeout)
        return proc.returncode
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()
        return proc.returncode


def main() -> int:
    parser = argparse.ArgumentParser(description="Run E2E llama-server benchmarks")
    parser.add_argument("--tag", required=True, help="Output tag (results/e2e_<tag>.json)")
    parser.add_argument("--model", required=True, help="Path to GGUF model")
    parser.add_argument(
        "--server-bin",
        default="external/llama.cpp/build/bin/llama-server",
        help="Path to llama-server binary",
    )
    parser.add_argument("--port", type=int, default=8081, help="Server port (default: 8081)")
    parser.add_argument(
        "--mode",
        choices=["full", "quick", "needle16k", "protocol", "probe_memory", "qa_check", "soak", "lifecycle_check"],
        default="full",
        help="Benchmark suite mode",
    )
    parser.add_argument("--soak-requests", type=int, default=100, help="Number of requests for --mode soak (default: 100)")
    parser.add_argument(
        "--scenario",
        choices=list(PROTOCOL_SCENARIOS.keys()),
        default="16k_short",
        help="Scenario for --mode protocol",
    )
    parser.add_argument("--custom-input-tokens", type=int, default=0, help="Override protocol target input token count")
    parser.add_argument("--output-tokens", type=int, default=0, help="Override protocol output token count")
    parser.add_argument("--calibration-fact", default="", help="Optional control fact placed at start of prompt")
    parser.add_argument("--mid-fact", default="", help="Optional control fact placed in middle of prompt")
    parser.add_argument("--end-fact", default="", help="Optional control fact placed near end of prompt")
    parser.add_argument("--question", default="", help="Optional custom trailing question for protocol prompt")
    parser.add_argument(
        "--expect-answer",
        action="append",
        default=[],
        help="Substring expected in model answer (repeatable)",
    )
    parser.add_argument(
        "--extra-env",
        action="append",
        default=[],
        help="Extra KEY=VAL environment variable passed to llama-server (repeatable)",
    )
    parser.add_argument("--warmup", type=int, default=1, help="Warmup runs for --mode protocol (default: 1)")
    parser.add_argument("--repeats", type=int, default=3, help="Measured runs for --mode protocol (default: 3)")
    parser.add_argument("--seed", type=int, default=42, help="Fixed RNG seed for --mode protocol (default: 42)")
    parser.add_argument(
        "--disable-prefix-reuse",
        dest="disable_prefix_reuse",
        action="store_true",
        default=True,
        help="Disable KV prefix reuse during protocol measurements (default: enabled)",
    )
    parser.add_argument(
        "--allow-prefix-reuse",
        dest="disable_prefix_reuse",
        action="store_false",
        help="Allow KV prefix reuse during protocol measurements",
    )
    parser.add_argument("--taskset", default="", help="Optional CPU list for taskset -c")
    parser.add_argument("--results-dir", default="results", help="Output directory")
    parser.add_argument("--startup-timeout", type=int, default=180, help="Health wait timeout (s)")
    parser.add_argument("--request-timeout", type=int, default=300, help="Per-request HTTP timeout (s)")
    parser.add_argument("--prompt-file", type=Path, help="Benchmark once with this UTF-8 prompt instead of the selected suite")
    parser.add_argument("--min-prompt-tokens", type=int, default=0, help="Reject a file-based run below this measured input size")
    parser.add_argument("server_args", nargs=argparse.REMAINDER, help="Extra args for llama-server after --")

    args = parser.parse_args()
    if args.min_prompt_tokens < 0 or (args.min_prompt_tokens and args.prompt_file is None):
        parser.error("--min-prompt-tokens must be non-negative and requires --prompt-file")
    if args.warmup < 0 or args.repeats < 1:
        parser.error("--warmup must be >= 0 and --repeats must be >= 1")
    if args.custom_input_tokens < 0 or args.output_tokens < 0:
        parser.error("--custom-input-tokens and --output-tokens must be >= 0")
    if args.soak_requests < 1:
        parser.error("--soak-requests must be >= 1")

    child_env = os.environ.copy()
    applied_env = {}
    for item in args.extra_env:
        if "=" not in item:
            parser.error(f"--extra-env must be KEY=VAL, got: {item}")
        k, v = item.split("=", 1)
        child_env[k] = v
        applied_env[k] = v

    file_prompt = None
    if args.prompt_file is not None:
        try:
            file_prompt = args.prompt_file.read_text(encoding="utf-8")
        except (OSError, UnicodeError) as e:
            parser.error(f"cannot read prompt file: {e}")
        if not file_prompt.strip():
            parser.error("prompt file is empty")

    extra = list(args.server_args)
    if extra and extra[0] == "--":
        extra = extra[1:]

    os.makedirs(args.results_dir, exist_ok=True)
    log_path = os.path.join(args.results_dir, f"e2e_{args.tag}.server.log")
    json_path = os.path.join(args.results_dir, f"e2e_{args.tag}.json")

    host = "127.0.0.1"
    cmd = []
    if args.taskset:
        cmd.extend(["taskset", "-c", args.taskset])
    cmd.extend([args.server_bin, "--host", host, "--port", str(args.port), "-m", args.model])
    cmd.extend(extra)

    mode_name = "prompt_file" if file_prompt is not None else args.mode
    result = {
        "tag": args.tag,
        "mode": mode_name,
        "scenario": args.scenario if mode_name == "protocol" else None,
        "workload_id": f"protocol:{args.scenario}" if mode_name == "protocol" else mode_name,
        "cmd": cmd,
        "extra_env": applied_env,
        "log_path": log_path,
        "status": "error",
        "error_category": "none",
        "exit_code": 0,
        "port_released": True,
        "vram_before_load": query_all_gpus_vram_mib(),
        "runs": [],
    }

    if check_port_in_use(host, args.port):
        result["error_category"] = "port_in_use"
        result["exit_code"] = PORT_IN_USE_EXIT_CODE
        result["port_released"] = False
        result["error"] = f"Port {host}:{args.port} is already in use; refusing to launch llama-server"
        with open(json_path, "w", encoding="utf-8") as f:
            json.dump(result, f, indent=2, ensure_ascii=False)
        print(f"ERROR [port_in_use]: {result['error']}", file=sys.stderr, flush=True)
        print(f"Saved: {json_path} (status=error, category=port_in_use)", flush=True)
        return PORT_IN_USE_EXIT_CODE

    print(f"Launching: {' '.join(cmd)}", flush=True)
    log_f = open(log_path, "w", encoding="utf-8")
    sampler = TelemetrySampler(interval_s=0.25)
    proc = None
    caught_exc: Exception | None = None
    proc_rc: int | None = None

    try:
        proc = subprocess.Popen(cmd, stdout=log_f, stderr=subprocess.STDOUT, env=child_env)
        sampler.set_pid(proc.pid)
        sampler.start()

        load_s = wait_for_health(args.port, proc, timeout_s=args.startup_timeout)
        result["startup_time_s"] = load_s
        gpus_after_load = query_all_gpus_vram_mib()
        result["vram_by_gpu_after_load"] = gpus_after_load
        result["process_vram_after_load_mib"] = query_process_vram_mib(proc.pid)
        result["vram_after_load"] = (
            {
                "used_mib": gpus_after_load[0]["used_mib"],
                "free_mib": gpus_after_load[0]["free_mib"],
                "total_mib": gpus_after_load[0]["total_mib"],
            }
            if gpus_after_load
            else {"error": "nvidia-smi unavailable"}
        )
        print(
            f"Server ready in {load_s}s; VRAM={result['vram_after_load']} proc_vram={result['process_vram_after_load_mib']} MiB",
            flush=True,
        )
        if args.mode == "probe_memory":
            sampler.sample_once()
            result["status"] = "ok"
            result["error_category"] = "none"
            result["exit_code"] = 0
            # Skip chat requests; let finally stop server and parse fit_breakdown.
            raise StopIteration()
        sampler.set_stage("prefill_decode")

        if file_prompt is not None:
            run = run_chat_request(
                args.port,
                "long_prompt",
                file_prompt,
                max_tokens=512,
                temperature=0.0,
                seed=args.seed,
                timeout_s=max(args.request_timeout, 3600),
            )
            result["runs"].append(run)
            if (run["prompt_tokens"] or 0) < args.min_prompt_tokens:
                raise ValueError(
                    f"Measured {run['prompt_tokens']} input tokens, expected at least {args.min_prompt_tokens}"
                )
        elif args.mode == "protocol":
            spec = dict(PROTOCOL_SCENARIOS[args.scenario])
            if args.custom_input_tokens > 0:
                spec["target_input_tokens"] = args.custom_input_tokens
            if args.output_tokens > 0:
                spec["output_tokens"] = args.output_tokens
            result["scenario_spec"] = spec
            result["warmup_runs"] = []
            result["measured_runs"] = []
            result["seed"] = args.seed
            result["disable_prefix_reuse"] = args.disable_prefix_reuse
            expected_list = [x for x in args.expect_answer if x]

            for w in range(args.warmup):
                tag = f"cold_w{w+1}_{args.tag}" if args.disable_prefix_reuse else ""
                prompt = build_protocol_prompt(
                    spec["target_input_tokens"],
                    run_tag=tag,
                    calibration_fact=args.calibration_fact,
                    question_override=args.question,
                    mid_fact=args.mid_fact,
                    end_fact=args.end_fact,
                )
                r = run_chat_request(
                    args.port,
                    f"warmup_{w+1}_{args.scenario}",
                    prompt,
                    max_tokens=spec["output_tokens"],
                    temperature=0.0,
                    seed=args.seed,
                    cache_prompt=False if args.disable_prefix_reuse else None,
                    expected_answers=expected_list or None,
                    timeout_s=args.request_timeout,
                )
                r["phase"] = "warmup_cold" if w == 0 else "warmup"
                result["warmup_runs"].append(r)
                result["runs"].append(r)

            for i in range(args.repeats):
                tag = f"m{i+1}_{args.tag}_{time.time_ns()}" if args.disable_prefix_reuse else ""
                prompt = build_protocol_prompt(
                    spec["target_input_tokens"],
                    run_tag=tag,
                    calibration_fact=args.calibration_fact,
                    question_override=args.question,
                    mid_fact=args.mid_fact,
                    end_fact=args.end_fact,
                )
                r = run_chat_request(
                    args.port,
                    f"run{i+1}_{args.scenario}",
                    prompt,
                    max_tokens=spec["output_tokens"],
                    temperature=0.0,
                    seed=args.seed,
                    cache_prompt=False if args.disable_prefix_reuse else None,
                    expected_answers=expected_list or None,
                    timeout_s=args.request_timeout,
                )
                r["phase"] = "measured"
                result["measured_runs"].append(r)
                result["runs"].append(r)

            result["summary"] = compute_protocol_summary(result["measured_runs"])
        elif args.mode in ("full", "quick"):
            result["runs"].append(
                run_chat_request(
                    args.port,
                    "run1_cold_same_prompt",
                    "Explain step by step how PCIe bandwidth and VRAM caching affect Mixture-of-Experts LLM inference latency and throughput.",
                    max_tokens=512,
                    temperature=0.7,
                    timeout_s=args.request_timeout,
                )
            )
            result["runs"].append(
                run_chat_request(
                    args.port,
                    "run2_warm_decode",
                    "Design a C++20 memory manager for heterogeneous multi-GPU LLM inference over PCIe 3.0 x16 and PCIe 3.0 x1 risers, explaining KV cache streaming, expert pinning, and OOM fallback.",
                    max_tokens=512,
                    temperature=0.7,
                    timeout_s=args.request_timeout,
                )
            )
        if file_prompt is None and args.mode == "full":
            result["runs"].append(
                run_chat_request(
                    args.port,
                    "run3_prefill_7k",
                    build_long_prompt_7k(),
                    max_tokens=256,
                    temperature=0.7,
                    timeout_s=args.request_timeout,
                )
            )
        if file_prompt is None and args.mode == "needle16k":
            result["runs"].append(
                run_chat_request(
                    args.port,
                    "needle_16k",
                    build_needle_16k_prompt(),
                    max_tokens=192,
                    temperature=0.0,
                    needle_expected="ZETA-7391-OMEGA",
                    timeout_s=args.request_timeout,
                )
            )
        if file_prompt is None and args.mode == "qa_check":
            qa_passed = 0
            for item in QA_CHECK_SUITE:
                r = run_chat_request(
                    args.port,
                    item["name"],
                    item["prompt"],
                    max_tokens=item["max_tokens"],
                    temperature=0.0,
                    seed=args.seed,
                    cache_prompt=False,
                    needle_expected=item["expected"],
                    timeout_s=args.request_timeout,
                )
                r["expected"] = item["expected"]
                text_to_check = r.get("full_answer", r.get("preview", ""))
                ok = evaluate_qa_answer(text_to_check, item["expected"], item["case_insensitive"])
                r["qa_passed"] = ok
                r["needle_found"] = ok
                if ok:
                    qa_passed += 1
                result["runs"].append(r)
            result["qa_summary"] = {"passed": qa_passed, "total": len(QA_CHECK_SUITE)}
        if file_prompt is None and args.mode == "soak":
            soak_res = run_soak_suite(
                args.port,
                proc.pid if proc is not None else None,
                args.soak_requests,
                args.seed,
                args.request_timeout,
            )
            result["soak"] = soak_res
            result["summary"] = soak_res["summary"]
            if soak_res["errors"] > 0:
                raise RuntimeError(f"Soak test recorded {soak_res['errors']} request error(s)")
        if file_prompt is None and args.mode == "lifecycle_check":
            cancel_res = run_stream_cancel_probe(args.port, min_chunks=3, timeout_s=min(args.request_timeout, 120))
            time.sleep(1.0)
            after_cancel = run_chat_request(
                args.port,
                "post_cancel_recovery",
                "Reply with OK only.",
                max_tokens=64,
                temperature=0.0,
                seed=args.seed,
                cache_prompt=False,
                timeout_s=min(args.request_timeout, 120),
            )
            rc1 = terminate_process(proc)
            proc = None
            port_free_1 = wait_for_port_free(host, args.port, timeout_s=10.0)
            proc = subprocess.Popen(cmd, stdout=log_f, stderr=subprocess.STDOUT, env=child_env)
            sampler.set_pid(proc.pid)
            load2_s = wait_for_health(args.port, proc, timeout_s=args.startup_timeout)
            after_restart = run_chat_request(
                args.port,
                "post_restart_reload",
                "Reply with READY only.",
                max_tokens=64,
                temperature=0.0,
                seed=args.seed,
                cache_prompt=False,
                timeout_s=min(args.request_timeout, 120),
            )
            result["lifecycle"] = {
                "load1_s": load_s,
                "cancel_probe": cancel_res,
                "post_cancel_ok": bool(after_cancel.get("completion_tokens")),
                "stop1_rc": rc1,
                "port_released_after_stop1": port_free_1,
                "load2_s": load2_s,
                "post_restart_ok": bool(after_restart.get("completion_tokens")),
            }
            result["runs"].extend([after_cancel, after_restart])
            if not (cancel_res["aborted_mid_stream"] and port_free_1 and result["lifecycle"]["post_cancel_ok"] and result["lifecycle"]["post_restart_ok"]):
                raise RuntimeError(f"Lifecycle check failed: {result['lifecycle']}")

        result["vram_after_runs"] = query_vram_mib()
        result["status"] = "ok"
        result["error_category"] = "none"
        result["exit_code"] = 0
    except StopIteration:
        pass
    except Exception as e:
        caught_exc = e
    finally:
        sampler.stop()
        if proc is not None:
            proc_rc = terminate_process(proc)
        log_f.close()
        result["port_released"] = wait_for_port_free(host, args.port, timeout_s=10.0)
        result.update(sampler.summary())

    log_text = ""
    try:
        log_text = Path(log_path).read_text(encoding="utf-8", errors="replace")
    except OSError:
        pass
    result["placement_verification"] = parse_placement_from_log(log_text)

    if caught_exc is not None:
        category, message = classify_error(caught_exc, proc_rc, log_text)
        result["status"] = "error"
        result["error_category"] = category
        result["exit_code"] = proc_rc if (proc_rc is not None and proc_rc != 0) else 1
        result["error"] = message
        print(f"ERROR [{category}]: {message}", file=sys.stderr, flush=True)

    with open(json_path, "w", encoding="utf-8") as f:
        json.dump(result, f, indent=2, ensure_ascii=False)
    print(
        f"Saved: {json_path} (status={result['status']}, category={result['error_category']}, port_released={result['port_released']})",
        flush=True,
    )
    return 0 if result["status"] == "ok" else (result["exit_code"] or 1)


if __name__ == "__main__":
    sys.exit(main())
