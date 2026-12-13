#!/usr/bin/env python3
"""Self-test for tools/fuzz/run_campaign.py (no binaries required).

SPDX-License-Identifier: MIT
"""
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import run_campaign as rc  # noqa: E402


SAMPLE_LOG = """
INFO: Running with entropic power schedule (0xFF, 100).
#6\tINITED cov: 120 ft: 340 corp: 6/512b exec/s: 0 rss: 45Mb
#1024\tNEW    cov: 185 ft: 512 corp: 42/2Kb lim: 32 exec/s: 1024 rss: 48Mb
#50000\tDONE   cov: 210 ft: 640 corp: 90/4Kb lim: 64 exec/s: 5000 rss: 52Mb
Done 50000 runs in 10 second(s)
stat::number_of_executed_units: 50000
stat::average_exec_per_sec:     5000
stat::peak_rss_mb:              52
"""


class RunCampaignTests(unittest.TestCase):
    def test_parse_fuzz_log_extracts_exact_stats(self):
        s = rc.parse_fuzz_log(SAMPLE_LOG)
        self.assertEqual(s["init_cov"], 120)
        self.assertEqual(s["init_ft"], 340)
        self.assertEqual(s["final_cov"], 210)
        self.assertEqual(s["final_ft"], 640)
        self.assertEqual(s["execs"], 50000)
        self.assertEqual(s["exec_per_sec"], 5000)
        self.assertEqual(s["peak_rss_mb"], 52)

    def test_evaluate_saturation_criteria(self):
        # 1 hour elapsed, coverage rose 100 -> 1000 by 75% (2700s), then +5 edges (+0.5%) in final 25%.
        curve = [(0.0, 100), (600.0, 800), (2600.0, 1000), (3500.0, 1005)]
        sat = rc.evaluate_saturation(curve, elapsed_sec=3600.0, init_cov=100, final_cov=1005, min_seconds=3600)
        self.assertTrue(sat["saturated"])
        self.assertEqual(sat["cov_at_75pct"], 1000)
        self.assertEqual(sat["tail_cov_gain"], 5)
        self.assertAlmostEqual(sat["tail_cov_gain_pct"], 0.498, places=2)

        # Still gaining 5% in final 25% -> not saturated.
        unsat = rc.evaluate_saturation([(0.0, 100), (2600.0, 950), (3500.0, 1000)],
                                       elapsed_sec=3600.0, init_cov=100, final_cov=1000, min_seconds=3600)
        self.assertFalse(unsat["saturated"])
        self.assertEqual(unsat["tail_cov_gain"], 50)

        # Flat curve but below 3600 s minimum -> not saturated.
        too_short = rc.evaluate_saturation([(0.0, 100), (200.0, 100)],
                                           elapsed_sec=300.0, init_cov=100, final_cov=100, min_seconds=3600)
        self.assertFalse(too_short["saturated"])

    def test_cap_corpus_dir_preserves_seeds_and_enforces_byte_cap(self):
        with tempfile.TemporaryDirectory() as td:
            d = pathlib.Path(td)
            (d / "01_seed.bin").write_bytes(b"a" * 60)
            (d / "new_small.bin").write_bytes(b"b" * 20)
            (d / "new_med.bin").write_bytes(b"c" * 30)
            (d / "new_big.bin").write_bytes(b"d" * 100)
            info = rc.cap_corpus_dir(d, preserve_names=["01_seed.bin"], max_bytes=100)
            self.assertEqual(info["minimized_files"], 2)  # 01_seed (60) + new_small (20) = 80 <= 100
            self.assertEqual(info["minimized_bytes"], 80)
            self.assertEqual(info["minimized_dropped_over_cap"], 2)
            self.assertTrue((d / "01_seed.bin").is_file())
            self.assertTrue((d / "new_small.bin").is_file())
            self.assertFalse((d / "new_big.bin").is_file())

    def test_merge_reports_and_g07_verdict(self):
        def make_row(target, elapsed=3600.0, saturated=True, exit_code=0):
            return {
                "target": target, "exit_code": exit_code, "elapsed_sec": elapsed,
                "seed_initial": 2, "corpus_final": 100, "corpus_added": 98,
                "init_cov": 100, "final_cov": 500, "cov_delta": 400,
                "init_ft": 200, "final_ft": 1000, "ft_delta": 800,
                "cov_at_75pct": 498, "tail_cov_gain": 2, "tail_cov_gain_pct": 0.4,
                "saturated": saturated, "minimized_files": 40, "minimized_bytes": 16384,
                "execs": 1000000, "exec_per_sec": 277, "peak_rss_mb": 120,
                "artifacts": [],
            }

        full_pass = {
            "meta": {
                "timestamp_utc": "2026-12-13T10:00:00Z",
                "commit": "aaaa1111bbbb",
                "os": "Linux",
                "arch": "x86_64",
                "compiler": "clang 18",
                "sanitizers": "fuzzer-no-link,address,undefined",
                "min_seconds": 3600,
                "max_seconds": 18000,
                "timeout_s": 10,
                "rss_limit_mb": 2048,
                "jobs": 1,
                "wall_sec": 3600.0,
            },
            "results": [make_row(t) for t in rc.TARGETS],
        }
        verdict, reasons = rc.g07_verdict(full_pass)
        self.assertEqual(verdict, "PASS", reasons)
        md = rc.render_markdown(full_pass)
        self.assertIn("**PASS**", md)
        self.assertIn("27 / 27", md)

        # Windows ASan-only report must be marked INCOMPLETE, never PASS.
        win_rep = dict(full_pass, meta=dict(full_pass["meta"], os="Windows", sanitizers="fuzzer-no-link,address"))
        verdict_w, reasons_w = rc.g07_verdict(win_rep)
        self.assertEqual(verdict_w, "INCOMPLETE")
        self.assertTrue(any("non-Linux" in r for r in reasons_w))
        self.assertTrue(any("ASan+UBSan" in r for r in reasons_w))


if __name__ == "__main__":
    unittest.main(verbosity=1)
