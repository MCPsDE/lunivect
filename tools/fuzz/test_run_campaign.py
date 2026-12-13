#!/usr/bin/env python3
"""Self-test for tools/fuzz/run_campaign.py (no binaries required).

SPDX-License-Identifier: MIT
"""
import pathlib
import sys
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

    def test_merge_reports_overrides_rerun_targets_and_renders_markdown(self):
        base = {
            "meta": {
                "timestamp_utc": "2026-12-13T09:56:00Z",
                "commit": "aaaa1111bbbb",
                "os": "Windows",
                "arch": "AMD64",
                "compiler": "clang 21.1.0",
                "sanitizers": "fuzzer-no-link,address",
                "seconds_per_target": 300,
                "timeout_s": 10,
                "rss_limit_mb": 2048,
                "jobs": 9,
                "wall_sec": 900.0,
            },
            "results": [
                {
                    "target": "utf8", "exit_code": 0, "elapsed_sec": 300.0,
                    "seed_initial": 5, "corpus_final": 100, "corpus_added": 95,
                    "init_cov": 90, "final_cov": 150, "cov_delta": 60,
                    "init_ft": 200, "final_ft": 400, "ft_delta": 200,
                    "execs": 1000000, "exec_per_sec": 3333, "peak_rss_mb": 50,
                    "artifacts": [],
                },
                {
                    "target": "media_wav", "exit_code": 3, "elapsed_sec": 4.0,
                    "seed_initial": 1, "corpus_final": 10, "corpus_added": 9,
                    "init_cov": 100, "final_cov": 120, "cov_delta": 20,
                    "init_ft": 150, "final_ft": 200, "ft_delta": 50,
                    "execs": 500, "exec_per_sec": 125, "peak_rss_mb": 120,
                    "artifacts": ["crash-abc"],
                },
            ],
        }
        rerun = {
            "meta": dict(base["meta"], timestamp_utc="2026-12-13T10:06:00Z", commit="cccc2222dddd", wall_sec=300.0),
            "results": [
                {
                    "target": "media_wav", "exit_code": 0, "elapsed_sec": 300.5,
                    "seed_initial": 2, "corpus_final": 200, "corpus_added": 198,
                    "init_cov": 100, "final_cov": 450, "cov_delta": 350,
                    "init_ft": 150, "final_ft": 1200, "ft_delta": 1050,
                    "execs": 250000, "exec_per_sec": 832, "peak_rss_mb": 140,
                    "artifacts": [],
                },
            ],
        }
        merged = rc.merge_reports([base, rerun])
        self.assertEqual(len(merged["results"]), 2)
        self.assertEqual([r["target"] for r in merged["results"]], ["utf8", "media_wav"])
        self.assertEqual(merged["results"][1]["exit_code"], 0)
        self.assertEqual(merged["results"][1]["artifacts"], [])
        self.assertEqual(merged["meta"]["wall_sec"], 1200.0)
        md = rc.render_markdown(merged)
        self.assertIn("1,250,000", md)
        self.assertIn("Unfixed crashes / timeouts / OOMs**: `0` (0)", md)
        self.assertIn("| `media_wav` | 0 |", md)


if __name__ == "__main__":
    unittest.main(verbosity=1)
