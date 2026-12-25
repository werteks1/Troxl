#!/usr/bin/env python3
"""Unit tests for scripts/bench_server_e2e.py (pure stdlib)."""

import importlib.util
import http.server
import json
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

SCRIPT_PATH = Path(__file__).resolve().parent.parent / "scripts" / "bench_server_e2e.py"
spec = importlib.util.spec_from_file_location("bench_server_e2e", SCRIPT_PATH)
assert spec and spec.loader
bench = importlib.util.module_from_spec(spec)
spec.loader.exec_module(bench)


class BenchE2ETests(unittest.TestCase):
    def test_classify_error_categories(self):
        cat, msg = bench.classify_error(
            RuntimeError("llama-server exited prematurely with code 1"),
            1,
            "ggml_backend_cuda_buffer_type_alloc_buffer: failed to allocate buffer of size 1024 MiB\nCUDA error: out of memory",
        )
        self.assertEqual(cat, "oom")
        self.assertIn("Out of memory", msg)

        cat, _ = bench.classify_error(
            RuntimeError("exited"),
            1,
            "error: couldn't bind HTTP server socket: Address already in use",
        )
        self.assertEqual(cat, "port_in_use")

        cat, _ = bench.classify_error(
            RuntimeError("exited"),
            1,
            "error: invalid argument: --moe-cache-magic",
        )
        self.assertEqual(cat, "unsupported_flag")

        cat, _ = bench.classify_error(
            RuntimeError("exited"),
            1,
            "llama_model_load: failed to load model from '/bad/model.gguf'",
        )
        self.assertEqual(cat, "model_error")

        cat, _ = bench.classify_error(
            TimeoutError("llama-server did not become healthy within 10s"),
            None,
            "loading model...",
        )
        self.assertEqual(cat, "timeout")

        cat, _ = bench.classify_error(
            RuntimeError("unexpected crash"),
            139,
            "segmentation fault",
        )
        self.assertEqual(cat, "unknown")

    def test_port_in_use_probe_and_cli_rejection(self):
        srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        srv.bind(("127.0.0.1", 0))
        srv.listen(1)
        port = srv.getsockname()[1]
        try:
            self.assertTrue(bench.check_port_in_use("127.0.0.1", port))
            self.assertFalse(bench.wait_for_port_free("127.0.0.1", port, timeout_s=0.3))

            with tempfile.TemporaryDirectory() as tmpdir:
                proc = subprocess.run(
                    [
                        sys.executable,
                        str(SCRIPT_PATH),
                        "--tag",
                        "port_busy_test",
                        "--model",
                        "/nonexistent.gguf",
                        "--server-bin",
                        "/nonexistent/llama-server",
                        "--port",
                        str(port),
                        "--results-dir",
                        tmpdir,
                        "--mode",
                        "quick",
                    ],
                    capture_output=True,
                    text=True,
                    timeout=10,
                )
                self.assertEqual(proc.returncode, bench.PORT_IN_USE_EXIT_CODE)
                out_json = Path(tmpdir) / "e2e_port_busy_test.json"
                self.assertTrue(out_json.exists())
                data = json.loads(out_json.read_text(encoding="utf-8"))
                self.assertEqual(data["status"], "error")
                self.assertEqual(data["error_category"], "port_in_use")
                self.assertEqual(data["exit_code"], bench.PORT_IN_USE_EXIT_CODE)
                self.assertFalse(data["port_released"])
        finally:
            srv.close()

        self.assertTrue(bench.wait_for_port_free("127.0.0.1", port, timeout_s=2.0))

    def test_compute_protocol_summary_skips_missing(self):
        runs = [
            {"ttft_ms": 100.0, "server_prompt_tok_s": 500.0, "server_decode_tok_s": 50.0, "total_time_s": 5.0},
            {"ttft_ms": None, "server_prompt_tok_s": 600.0, "server_decode_tok_s": 54.0, "total_time_s": 4.0},
            {"ttft_ms": 140.0, "server_prompt_tok_s": None, "server_decode_tok_s": None, "decode_tok_s_client": 52.0, "total_time_s": 6.0},
        ]
        summary = bench.compute_protocol_summary(runs)
        self.assertEqual(summary["measured_count"], 3)
        self.assertEqual(summary["ttft_ms_median"], 120.0)
        self.assertEqual(summary["ttft_ms_min"], 100.0)
        self.assertEqual(summary["ttft_ms_max"], 140.0)
        self.assertEqual(summary["prefill_tok_s_median"], 550.0)
        self.assertEqual(summary["prefill_tok_s_min"], 500.0)
        self.assertEqual(summary["prefill_tok_s_max"], 600.0)
        self.assertEqual(summary["decode_tok_s_median"], 52.0)
        self.assertEqual(summary["decode_tok_s_min"], 50.0)
        self.assertEqual(summary["decode_tok_s_max"], 54.0)
        self.assertEqual(summary["total_time_s_median"], 5.0)
        self.assertEqual(summary["total_time_s_min"], 4.0)
        self.assertEqual(summary["total_time_s_max"], 6.0)

    def test_parse_fit_breakdown_from_log(self):
        log = (
            "0.01.268.847 I common_moe_cache_fit:   --moe-cache-mib        : 1380 "
            "(7559 free - 2362 model - 2513 context - 719 compute - 512 margin - 72, "
            "at most the 21200 MiB of host weights)\n"
        )
        fb = bench.parse_fit_breakdown_from_log(log)
        self.assertEqual(fb["moe_cache_mib"], 1380)
        self.assertEqual(fb["free_mib"], 7559)
        self.assertEqual(fb["model_mib"], 2362)
        self.assertEqual(fb["context_mib"], 2513)
        self.assertEqual(fb["compute_mib"], 719)
        self.assertEqual(fb["margin_mib"], 512)
        self.assertEqual(fb["overhead_mib"], 72)

        empty = bench.parse_fit_breakdown_from_log("no fit line here")
        self.assertIsNone(empty["moe_cache_mib"])
        self.assertIsNone(empty["context_mib"])

    def test_parse_placement_from_log(self):
        sample_log = (
            "ggml_cuda_init: found 2 CUDA devices:\n"
            "  Device 0: NVIDIA GeForce RTX 2060 SUPER (CUDA0)\n"
            "  Device 1: NVIDIA GeForce GTX 1660 Ti (CUDA1)\n"
            "load_tensors: offloaded 42/42 layers to GPU\n"
            "llama_kv_cache:      CUDA0 KV buffer size = 160.00 MiB\n"
            "llama_context:      CUDA0 compute buffer size = 312.00 MiB\n"
            "moe-cache: allocated 3520 MiB across 1760 slots\n"
        )
        parsed = bench.parse_placement_from_log(sample_log)
        self.assertEqual(parsed["offloaded_layers"], "offloaded 42/42 layers to GPU")
        self.assertEqual(parsed["active_cuda_devices"], ["CUDA0", "CUDA1"])
        self.assertEqual(len(parsed["moe_cache_lines"]), 1)
        self.assertEqual(len(parsed["kv_buffer_lines"]), 1)
        self.assertEqual(len(parsed["compute_buffer_lines"]), 1)

    def test_build_protocol_prompt_determinism_and_tags(self):
        p1 = bench.build_protocol_prompt(1024, run_tag="abc")
        p2 = bench.build_protocol_prompt(1024, run_tag="abc")
        p3 = bench.build_protocol_prompt(1024, run_tag="def")
        self.assertEqual(p1, p2)
        self.assertNotEqual(p1, p3)
        self.assertTrue(p1.startswith("[R:"))
        self.assertGreater(len(p1), 4000)
        p_cal = bench.build_protocol_prompt(
            1024,
            run_tag="abc",
            calibration_fact="CODE=ORION-8421-GAMMA",
            question_override="What is CODE?",
        )
        self.assertIn("CODE=ORION-8421-GAMMA", p_cal)
        self.assertTrue(p_cal.endswith("What is CODE?"))

        p_tri = bench.build_protocol_prompt(
            2048,
            run_tag="tri",
            calibration_fact="[FACT_START] A1",
            mid_fact="[FACT_MID] B2",
            end_fact="[FACT_END] C3",
            question_override="List all three.",
        )
        i_s = p_tri.find("[FACT_START] A1")
        i_m = p_tri.find("[FACT_MID] B2")
        i_e = p_tri.find("[FACT_END] C3")
        i_q = p_tri.find("List all three.")
        self.assertTrue(0 <= i_s < i_m < i_e < i_q)

    def test_parse_prefill_progress_and_truncation(self):
        sample_log = (
            "0.30.219.159 I slot print_timing: id  0 | task 0 | prompt processing, "
            "n_tokens =   1037, progress = 0.09, t =   3.15 s / 329.40 tokens per second\n"
            "0.59.574.854 I slot print_timing: id  0 | task 0 | prompt processing, "
            "n_tokens =  11538, progress = 0.96, t =  32.56 s / 354.37 tokens per second\n"
            "1.06.854.012 I slot      release: id  0 | task 0 | stop processing: n_tokens = 12309, truncated = 0\n"
        )
        prog = bench.parse_prefill_progress(sample_log)
        self.assertEqual(len(prog), 2)
        self.assertEqual(prog[0], {"n_tokens": 1037, "progress": 0.09, "t_s": 3.15, "tok_s": 329.40})
        self.assertEqual(prog[-1]["n_tokens"], 11538)
        parsed = bench.parse_placement_from_log(sample_log)
        self.assertEqual(parsed["last_processed_tokens"], 11538)
        self.assertFalse(parsed["truncation_detected"])

        empty = bench.parse_placement_from_log("no progress")
        self.assertEqual(empty["prefill_progress"], [])
        self.assertIsNone(empty["last_processed_tokens"])
        self.assertFalse(empty["truncation_detected"])

        self.assertTrue(bench.detect_truncation_from_log("stop processing: n_tokens = 100, truncated = 1"))
        self.assertTrue(bench.detect_truncation_from_log("warning: context shift triggered"))

    def test_parse_moe_telemetry_and_mtp_stats(self):
        log = (
            "llama_moe_cache_telemetry: phase=decode accesses=1000 hits=750 misses=250 "
            "gpu_fills=100 cpu_misses=150 evictions=80 hit_rate=75.00% bytes=1048576 wait_ms=12.345\n"
            "llama_moe_cache_telemetry: phase=prefill accesses=0 hits=0 misses=0 "
            "gpu_fills=0 cpu_misses=0 evictions=0 hit_rate=N/A bytes=0 wait_ms=0.000\n"
            "1.06.853.796 I slot print_timing: id  0 | task 0 | draft acceptance = 0.75369 "
            "(  153 accepted /   203 generated), mean len =  2.50\n"
            "1.47.020.884 I slot print_timing: id  0 | task 1 | draft acceptance = 0.50000 "
            "(  100 accepted /   200 generated), mean len =  2.00\n"
        )
        tel = bench.parse_moe_telemetry_from_log(log)
        self.assertEqual(tel["decode"]["accesses"], 1000)
        self.assertEqual(tel["decode"]["hits"] + tel["decode"]["misses"], 1000)
        self.assertTrue(tel["decode"]["invariant_ok"])
        self.assertEqual(tel["decode"]["hit_rate_pct"], 75.0)
        self.assertEqual(tel["decode"]["evictions"], 80)
        self.assertEqual(tel["decode"]["wait_ms"], 12.345)
        self.assertIsNone(tel["prefill"]["hit_rate_pct"])
        self.assertTrue(tel["prefill"]["invariant_ok"])

        mtp = bench.parse_mtp_stats_from_log(log)
        self.assertEqual(mtp["total_accepted"], 253)
        self.assertEqual(mtp["total_generated"], 403)
        self.assertAlmostEqual(mtp["acceptance_rate"], 253 / 403, places=4)
        self.assertAlmostEqual(mtp["mean_len_avg"], 2.25, places=3)

        empty_mtp = bench.parse_mtp_stats_from_log("no mtp lines")
        self.assertIsNone(empty_mtp["acceptance_rate"])
        self.assertIsNone(empty_mtp["mean_len_avg"])

    def test_soak_schedule_summary_and_stream_cancel(self):
        sched = bench.build_soak_schedule(100)
        self.assertEqual(len(sched), 100)
        probes = [x for x in sched if x["label"] == "control_probe"]
        self.assertEqual([x["idx"] for x in probes], [1, 20, 40, 60, 80, 100])
        self.assertEqual(sched[1]["target_tokens"], 4096)
        self.assertEqual(sched[2]["target_tokens"], 12000)
        self.assertEqual(sched[3]["target_tokens"], 1024)

        summary = bench.summarize_soak_results(
            [
                {"req_idx": 0, "ram_used_mib": 24000, "proc_vram_mib": 7200, "card_vram_mib": 7400, "gpu_temp_c": 40.0},
                {"req_idx": 50, "ram_used_mib": 24100, "proc_vram_mib": 7380, "card_vram_mib": 7580, "gpu_temp_c": 58.0},
                {"req_idx": 100, "ram_used_mib": 24120, "proc_vram_mib": 7390, "card_vram_mib": 7590, "gpu_temp_c": 61.0},
            ],
            [
                {"ttft_ms": 2200.0, "server_decode_tok_s": 46.0},
                {"ttft_ms": 2230.0, "server_decode_tok_s": 45.5},
            ],
            errors=0,
            requested=100,
            completed=100,
        )
        self.assertEqual(summary["temp_max_c"], 61.0)
        self.assertEqual(summary["ram_max_mib"], 24120)
        self.assertEqual(summary["proc_vram_max_mib"], 7390)
        self.assertEqual(summary["control_probe_count"], 2)
        self.assertEqual(summary["control_ttft_last_ms"], 2230.0)

        class StreamHandler(http.server.BaseHTTPRequestHandler):
            def do_POST(self):
                length = int(self.headers.get("Content-Length", "0"))
                if length > 0:
                    self.rfile.read(length)
                self.send_response(200)
                self.send_header("Content-Type", "text/event-stream")
                self.end_headers()
                try:
                    for i in range(20):
                        chunk = {"choices": [{"delta": {"content": f"t{i} "}}]}
                        self.wfile.write(f"data: {json.dumps(chunk)}\n\n".encode("utf-8"))
                        self.wfile.flush()
                        time.sleep(0.01)
                except OSError:
                    pass

            def log_message(self, format, *args):
                pass

        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), StreamHandler)
        port = server.server_address[1]
        t = threading.Thread(target=server.serve_forever, daemon=True)
        t.start()
        try:
            res = bench.run_stream_cancel_probe(port, min_chunks=3, timeout_s=5)
            self.assertTrue(res["aborted_mid_stream"])
            self.assertEqual(res["chunks_before_cancel"], 3)
        finally:
            server.shutdown()
            server.server_close()

    def test_finish_reason_and_multi_expected_answers(self):
        class MockSSEHandler(http.server.BaseHTTPRequestHandler):
            def do_POST(self):
                length = int(self.headers.get("Content-Length", "0"))
                if length > 0:
                    self.rfile.read(length)
                self.send_response(200)
                self.send_header("Content-Type", "text/event-stream")
                self.end_headers()
                chunks = [
                    {"choices": [{"delta": {"content": "Codes: ORION-8421-GAMMA, VEGA-3195-DELTA"}, "finish_reason": None}]},
                    {"choices": [{"delta": {"content": ""}, "finish_reason": "stop"}], "usage": {"prompt_tokens": 10, "completion_tokens": 8}, "timings": {"prompt_per_second": 100.0, "predicted_per_second": 40.0, "cache_n": 0}},
                ]
                for c in chunks:
                    self.wfile.write(f"data: {json.dumps(c)}\n\n".encode("utf-8"))
                self.wfile.write(b"data: [DONE]\n\n")
                self.wfile.flush()

            def log_message(self, format, *args):
                pass

        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), MockSSEHandler)
        port = server.server_address[1]
        t = threading.Thread(target=server.serve_forever, daemon=True)
        t.start()
        try:
            res = bench.run_chat_request(
                port,
                "multi_expect",
                "hi",
                max_tokens=32,
                expected_answers=["ORION-8421-GAMMA", "VEGA-3195-DELTA", "SIRIUS-6042-SIGMA"],
            )
            self.assertEqual(res["finish_reason"], "stop")
            self.assertEqual(
                res["expected_answers_found"],
                {"ORION-8421-GAMMA": True, "VEGA-3195-DELTA": True, "SIRIUS-6042-SIGMA": False},
            )
            self.assertFalse(res["all_expected_found"])
            self.assertFalse(res["needle_found"])
        finally:
            server.shutdown()
            server.server_close()

    def test_evaluate_qa_answer(self):
        self.assertTrue(bench.evaluate_qa_answer("The answer is [1, 9].", "[1, 9]", False))
        self.assertFalse(bench.evaluate_qa_answer("The answer is [1, 4].", "[1, 9]", False))
        self.assertTrue(bench.evaluate_qa_answer("FALSE", "false", True))
        self.assertEqual(len(bench.QA_CHECK_SUITE), 4)

    def test_wall_clock_timeout_with_sse_keepalives(self):
        stop_evt = threading.Event()

        class KeepAliveHandler(http.server.BaseHTTPRequestHandler):
            def do_POST(self):
                length = int(self.headers.get("Content-Length", "0"))
                if length > 0:
                    self.rfile.read(length)
                self.send_response(200)
                self.send_header("Content-Type", "text/event-stream")
                self.end_headers()
                try:
                    while not stop_evt.is_set():
                        self.wfile.write(b": keep-alive\n\n")
                        self.wfile.flush()
                        time.sleep(0.15)
                except OSError:
                    pass

            def log_message(self, format, *args):
                pass

        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), KeepAliveHandler)
        port = server.server_address[1]
        t = threading.Thread(target=server.serve_forever, daemon=True)
        t.start()
        try:
            t0 = time.perf_counter()
            with self.assertRaises(TimeoutError):
                bench.run_chat_request(port, "keepalive_timeout", "hello", max_tokens=16, timeout_s=1)
            elapsed = time.perf_counter() - t0
            self.assertLess(elapsed, 3.0)
        finally:
            stop_evt.set()
            server.shutdown()
            server.server_close()


if __name__ == "__main__":
    unittest.main()
