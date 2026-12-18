#!/usr/bin/env python3
"""
End-to-end benchmark harness for llama-server (OpenAI-compatible /v1/chat/completions).
Pure Python 3 stdlib. Runs the exact same prompts used for live Strata benchmarking,
or a 16K-token needle-in-a-haystack retrieval check for long-context scaling tests.
"""

import argparse
import json
import os
import signal
import subprocess
import sys
import time
import urllib.error
import urllib.request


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
    # ~135 sections * ~115 tokens/section ~= 15.5K - 16.5K tokens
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


def query_vram_mib() -> dict:
    try:
        out = subprocess.check_output(
            [
                "nvidia-smi",
                "--query-gpu=memory.used,memory.free,memory.total",
                "--format=csv,noheader,nounits",
            ],
            text=True,
            timeout=5,
        ).strip()
        first = out.splitlines()[0]
        used, free, total = [int(x.strip()) for x in first.split(",")]
        return {"used_mib": used, "free_mib": free, "total_mib": total}
    except Exception as e:
        return {"error": str(e)}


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
    needle_expected: str | None = None,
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
    req = urllib.request.Request(
        url,
        data=json.dumps(payload).encode("utf-8"),
        headers={"Content-Type": "application/json"},
        method="POST",
    )

    t0 = time.perf_counter()
    t_first = None
    chunks = 0
    full_text_parts = []
    usage = None
    timings = None

    with urllib.request.urlopen(req, timeout=300) as resp:
        for raw_line in resp:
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
            choices = obj.get("choices") or []
            if choices:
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

    res = {
        "name": name,
        "max_tokens": max_tokens,
        "prompt_tokens": prompt_toks,
        "completion_tokens": comp_toks,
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
    if needle_expected is not None:
        res["needle_expected"] = needle_expected
        res["needle_found"] = needle_expected in full_text
        res["full_answer"] = full_text

    print(
        f"[{name}] prompt={prompt_toks} comp={comp_toks} TTFT={ttft_ms}ms "
        f"pp={server_pp} tok/s tg_srv={server_tg} tg_cli={decode_ts} tok/s"
        + (f" needle={res['needle_found']}" if needle_expected is not None else ""),
        flush=True,
    )
    return res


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
        choices=["full", "quick", "needle16k"],
        default="full",
        help="Benchmark suite mode",
    )
    parser.add_argument("--taskset", default="", help="Optional CPU list for taskset -c")
    parser.add_argument("--results-dir", default="results", help="Output directory")
    parser.add_argument("--startup-timeout", type=int, default=180, help="Health wait timeout (s)")
    parser.add_argument("server_args", nargs=argparse.REMAINDER, help="Extra args for llama-server after --")

    args = parser.parse_args()
    extra = list(args.server_args)
    if extra and extra[0] == "--":
        extra = extra[1:]

    os.makedirs(args.results_dir, exist_ok=True)
    log_path = os.path.join(args.results_dir, f"e2e_{args.tag}.server.log")
    json_path = os.path.join(args.results_dir, f"e2e_{args.tag}.json")

    cmd = []
    if args.taskset:
        cmd.extend(["taskset", "-c", args.taskset])
    cmd.extend([args.server_bin, "--host", "127.0.0.1", "--port", str(args.port), "-m", args.model])
    cmd.extend(extra)

    print(f"Launching: {' '.join(cmd)}", flush=True)
    log_f = open(log_path, "w", encoding="utf-8")
    proc = subprocess.Popen(cmd, stdout=log_f, stderr=subprocess.STDOUT)

    result = {
        "tag": args.tag,
        "mode": args.mode,
        "cmd": cmd,
        "log_path": log_path,
        "status": "error",
        "runs": [],
    }

    try:
        load_s = wait_for_health(args.port, proc, timeout_s=args.startup_timeout)
        result["startup_time_s"] = load_s
        result["vram_after_load"] = query_vram_mib()
        print(f"Server ready in {load_s}s; VRAM={result['vram_after_load']}", flush=True)

        if args.mode in ("full", "quick"):
            result["runs"].append(
                run_chat_request(
                    args.port,
                    "run1_cold_same_prompt",
                    "Explain step by step how PCIe bandwidth and VRAM caching affect Mixture-of-Experts LLM inference latency and throughput.",
                    max_tokens=512,
                    temperature=0.7,
                )
            )
            result["runs"].append(
                run_chat_request(
                    args.port,
                    "run2_warm_decode",
                    "Design a C++20 memory manager for heterogeneous multi-GPU LLM inference over PCIe 3.0 x16 and PCIe 3.0 x1 risers, explaining KV cache streaming, expert pinning, and OOM fallback.",
                    max_tokens=512,
                    temperature=0.7,
                )
            )
        if args.mode == "full":
            result["runs"].append(
                run_chat_request(
                    args.port,
                    "run3_prefill_7k",
                    build_long_prompt_7k(),
                    max_tokens=256,
                    temperature=0.7,
                )
            )
        if args.mode == "needle16k":
            result["runs"].append(
                run_chat_request(
                    args.port,
                    "needle_16k",
                    build_needle_16k_prompt(),
                    max_tokens=192,
                    temperature=0.0,
                    needle_expected="ZETA-7391-OMEGA",
                )
            )

        result["vram_after_runs"] = query_vram_mib()
        result["status"] = "ok"
    except Exception as e:
        result["error"] = str(e)
        print(f"ERROR: {e}", file=sys.stderr, flush=True)
    finally:
        if proc.poll() is None:
            proc.send_signal(signal.SIGINT)
            try:
                proc.wait(timeout=15)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
        log_f.close()

    with open(json_path, "w", encoding="utf-8") as f:
        json.dump(result, f, indent=2, ensure_ascii=False)
    print(f"Saved: {json_path} (status={result['status']})", flush=True)
    return 0 if result["status"] == "ok" else 1


if __name__ == "__main__":
    sys.exit(main())
