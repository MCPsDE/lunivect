#!/usr/bin/env python3
"""Self-tests for tools/release/check_release.py and tools/release/gen_changelog.py (T4S-REL-01).

Verifies:
  - check_release.py checks G-01..G-07, version consistency, and KNOWN_ISSUES.md;
  - check_release.py NEVER signs off on human/owner-only items (always blocked);
  - check_release.py fails loudly on ABI break, -modified bench report, failing regression gate,
    incomplete G-07 fuzz report, version mismatch, or unwaived open KNOWN_ISSUES.md rows;
  - gen_changelog.py groups Merge PR #N commits by Phase and Module deterministically with TBD date.

SPDX-License-Identifier: MIT
"""

from __future__ import annotations

import json
import pathlib
import sys
import tempfile
import textwrap
import unittest

HERE = pathlib.Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
import check_release as cr  # noqa: E402
import gen_changelog as gc  # noqa: E402


def _write(path: pathlib.Path, content: str) -> pathlib.Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content, encoding="utf-8", newline="\n")
    return path


def _make_synthetic_repo(root: pathlib.Path, *, version: str = "1.0.0", header_patch: str = "0",
                         abi_exit: int = 0, deps_exit: int = 0, repo_check_exit: int = 0,
                         reg_exit: int = 0, bench_commit: str = "abc123def456",
                         fuzz_verdict: str = "PASS", ki_text: str | None = None) -> pathlib.Path:
    maj, mn, pat = version.split(".")
    _write(root / "CMakeLists.txt", f"cmake_minimum_required(VERSION 3.25)\nproject(Lunivect VERSION {version} LANGUAGES C CXX)\n")
    _write(
        root / "include" / "lunivect" / "core" / "base.h",
        f"#define LNV_VERSION_MAJOR {maj}\n#define LNV_VERSION_MINOR {mn}\n#define LNV_VERSION_PATCH {header_patch}\n",
    )
    _write(root / "CMakePresets.json", "{}\n")
    _write(root / "specs" / "1.0-stable-scope.md", "# 1.0 Stable Scope\n> Accepted\n")
    _write(root / "specs" / "abi-1.0.json", "{}\n")
    _write(root / "specs" / "perf-thresholds-1.0.json", "{}\n")
    _write(root / "tests" / "abi" / "test_abi_layout.c", "int main(void) { return 0; }\n")
    _write(
        root / "schemas" / "api.schema.json",
        json.dumps({"x-modules": {"core": {"functions": [{"name": "lnv_version", "stability": "stable"}]}}}),
    )
    for rel in cr.REQUIRED_DOCS:
        _write(root / rel, f"# {rel}\n")
    _write(root / "docs" / "guides" / "01-quickstart.md", "# Quickstart\n")
    for rel in cr.REQUIRED_LEGAL_FILES:
        _write(root / rel, f"{rel}\n")
    _write(root / "tools" / "sdk" / "package_sdk.py", "# stub\n")
    _write(root / "tools" / "amalgamate" / "amalgamate.py", "# stub\n")

    _write(root / "tools" / "checks" / "check_repo.py", f"import sys; print('repo check rc={repo_check_exit}'); sys.exit({repo_check_exit})\n")
    _write(root / "tools" / "checks" / "check_abi.py", f"import sys; print('ABI check rc={abi_exit}'); sys.exit({abi_exit})\n")
    _write(root / "tools" / "deps" / "deps.py", f"import sys; print('deps verify rc={deps_exit}'); sys.exit({deps_exit})\n")
    _write(root / "tools" / "bench" / "check_regression.py", f"import sys; print('reg rc={reg_exit}'); sys.exit({reg_exit})\n")

    _write(
        root / "reports" / "2026-12-14-release-bench.json",
        json.dumps({
            "schema_version": 1,
            "generator": {"tool": "tools/bench/bench.py", "quick": False},
            "environment": {"build": {"commit": {"value": bench_commit, "source": "git"}}},
            "suites": [],
        }),
    )
    _write(
        root / "reports" / "2026-12-14-g07-fuzz-campaign.json",
        json.dumps({
            "g07_verdict": fuzz_verdict,
            "reasons": [] if fuzz_verdict == "PASS" else ["2 target(s) not saturated"],
            "meta": {"os": "Linux", "sanitizers": "fuzzer-no-link,address,undefined"},
            "results": [],
        }),
    )
    default_ki = textwrap.dedent("""\
        # Known Issues
        | ID | 描述 | 影响 | 状态 | 登记 |
        |---|---|---|---|---|
        | KI-001 | 商标检索 | 发布 | 部分解决：待负责人正式检索 | 2026-12-01 |
        | KI-002 | 已闭环 | 构建 | **已解决（2026-12-13）**：完成 | 2026-12-01 |
        | KI-003 | 带转义竖线 `a \\| b` | 渲染 | fixed（2026-12-13） | 2026-12-01 |
        | KI-004 | 延后项 | 文本 | open（1.x 修复方向） | 2026-12-01 |
    """)
    _write(root / "KNOWN_ISSUES.md", ki_text if ki_text is not None else default_ki)
    return root


class CheckReleaseTest(unittest.TestCase):
    """Tests for tools/release/check_release.py (T4S-REL-01)."""

    def test_passing_automated_gates_still_block_owner_signoffs(self):
        with tempfile.TemporaryDirectory() as td:
            root = _make_synthetic_repo(pathlib.Path(td))
            rep = cr.run_release_checks(
                root,
                bench_report=root / "reports" / "2026-12-14-release-bench.json",
                fuzz_report=root / "reports" / "2026-12-14-g07-fuzz-campaign.json",
            )
            by_id = {g["gate_id"]: g for g in rep["gates"]}
            self.assertEqual(by_id["VER"]["status"], cr.STATUS_PASS)
            self.assertEqual(by_id["G-01"]["status"], cr.STATUS_PASS)
            self.assertEqual(by_id["G-02"]["status"], cr.STATUS_PASS)
            self.assertEqual(by_id["G-03"]["status"], cr.STATUS_PASS)
            self.assertEqual(by_id["KI"]["status"], cr.STATUS_PASS)

            # Owner-only gates MUST NEVER be signed off automatically by the script.
            for gid in ("G-04", "G-05", "G-06", "G-07", "OWNER"):
                self.assertTrue(by_id[gid]["status"].startswith("blocked（待负责人确认"), f"{gid}: {by_id[gid]}")
                self.assertTrue(by_id[gid]["owner_action_required"])

            self.assertEqual(rep["summary"]["failed"], 0)
            self.assertTrue(rep["summary"]["ready_for_owner_signoff"])
            md = cr.render_markdown(rep)
            self.assertIn("不替任何人签字", md)
            self.assertIn("blocked（待负责人确认", md)

    def test_detects_failures_across_abi_perf_fuzz_version_and_ki(self):
        with tempfile.TemporaryDirectory() as td:
            ki_bad = textwrap.dedent("""\
                | ID | 描述 | 影响 | 状态 | 登记 |
                |---|---|---|---|---|
                | KI-099 | 严重未解决缺陷 | 运行时 | open（尚未排查） | 2026-12-14 |
            """)
            root = _make_synthetic_repo(
                pathlib.Path(td),
                version="1.0.0",
                header_patch="1",
                abi_exit=1,
                reg_exit=1,
                bench_commit="abc123def456-modified",
                fuzz_verdict="INCOMPLETE",
                ki_text=ki_bad,
            )
            rep = cr.run_release_checks(
                root,
                bench_report=root / "reports" / "2026-12-14-release-bench.json",
                fuzz_report=root / "reports" / "2026-12-14-g07-fuzz-campaign.json",
            )
            by_id = {g["gate_id"]: g for g in rep["gates"]}
            self.assertEqual(by_id["VER"]["status"], cr.STATUS_FAIL)
            self.assertEqual(by_id["G-02"]["status"], cr.STATUS_FAIL)
            self.assertEqual(by_id["G-06"]["status"], cr.STATUS_FAIL)
            self.assertIn("-modified", " ".join(by_id["G-06"]["evidence"]))
            self.assertEqual(by_id["G-07"]["status"], cr.STATUS_FAIL)
            self.assertEqual(by_id["KI"]["status"], cr.STATUS_FAIL)
            self.assertEqual(rep["known_issues"]["open_unwaived_ids"], ["KI-099"])
            self.assertFalse(rep["summary"]["ready_for_owner_signoff"])

            # --strict must return exit code 1 when any automated gate fails.
            rc = cr.main([
                "--repo", str(root),
                "--bench-report", str(root / "reports" / "2026-12-14-release-bench.json"),
                "--fuzz-report", str(root / "reports" / "2026-12-14-g07-fuzz-campaign.json"),
                "--strict",
                "--md-out", str(root / "out.md"),
            ])
            self.assertEqual(rc, 1)

    def test_parse_known_issues_handles_escaped_pipes(self):
        with tempfile.TemporaryDirectory() as td:
            ki = _write(
                pathlib.Path(td) / "KNOWN_ISSUES.md",
                "| ID | 描述 | 影响 | 状态 | 登记 |\n"
                "|---|---|---|---|---|\n"
                "| KI-060 | `!a \\|\\| b` condition | player | 已解决（2026-12-10） | 2026-12-10 |\n"
                "| KI-061 | macOS dylib | CI | fixed（2026-12-11） | 2026-12-11 |\n"
                "| KI-099 | unwaived bug | core | open | 2026-12-14 |\n",
            )
            res = cr.parse_known_issues(ki)
            self.assertEqual([e["id"] for e in res["closed"]], ["KI-060", "KI-061"])
            self.assertEqual([e["id"] for e in res["open_unwaived"]], ["KI-099"])


class GenChangelogTest(unittest.TestCase):
    """Tests for tools/release/gen_changelog.py (T4S-REL-01)."""

    def test_groups_by_phase_and_module_deterministically_with_blank_date(self):
        subjects = [
            "Merge PR #209: T4S-PERF-01 (Part 1): 1.0 performance regression gate",
            "Merge PR #179: handoff: 2026-12-13 汇总",
            "Merge PR #145: R-01: insert Phase 4S (1.0 stabilization) after Phase 4",
            "Merge PR #160: T4-VAL-02: Lunivect Rhythm 4K rhythm game",
            "Merge PR #114: T3-AUD-01: Audio core engine and BITPERFECT",
            "Merge PR #49: T2-R2D-01: Render2D primitives and batching",
            "Merge PR #1: T1 Core foundation",
            "T0-ARCH: Phase 0 architecture docs",
        ]
        entries, handoff_skipped = gc.parse_merge_subjects(subjects)
        self.assertEqual(handoff_skipped, 1)
        self.assertEqual(len(entries), 6)

        by_pr = {e.pr_number: e for e in entries}
        self.assertEqual(by_pr[209].phase, gc.PHASE_ORDER[0])
        self.assertEqual(by_pr[209].module, "Performance & Benchmarks")
        # 'stabilization' must NOT misclassify as ABI/SDK.
        self.assertEqual(by_pr[145].module, "Specs, Docs, Licensing & AI")
        self.assertEqual(by_pr[160].phase, gc.PHASE_ORDER[1])
        self.assertEqual(by_pr[114].phase, gc.PHASE_ORDER[2])
        self.assertEqual(by_pr[114].module, "Audio")
        self.assertEqual(by_pr[49].phase, gc.PHASE_ORDER[3])
        self.assertEqual(by_pr[49].module, "Render2D")
        self.assertEqual(by_pr[1].phase, gc.PHASE_ORDER[4])
        self.assertEqual(by_pr[1].module, "Core")

        md1 = gc.render_changelog(entries, handoff_skipped)
        md2 = gc.render_changelog(list(reversed(entries)), handoff_skipped)
        self.assertEqual(md1, md2)
        self.assertIn("## [1.0.0] - YYYY-MM-DD (TBD)", md1)
        self.assertNotIn("handoff: 2026-12-13", md1)

    def test_checked_in_changelog_draft_has_tbd_date_and_no_version_bump(self):
        cl = REPO_ROOT / "CHANGELOG.md"
        if not cl.is_file():
            self.skipTest("CHANGELOG.md draft not present")
        txt = cl.read_text(encoding="utf-8")
        self.assertIn("## [1.0.0] - YYYY-MM-DD (TBD)", txt)
        self.assertIn("### Phase 4S", txt)
        self.assertIn("### Phase 1", txt)
        # Ensure checklist exists and versions remain synchronized.
        self.assertTrue((REPO_ROOT / "docs" / "release" / "1.0-checklist.md").is_file())
        cmake_v, hdr_v, errs = cr.read_versions(REPO_ROOT)
        self.assertEqual(errs, [])
        self.assertEqual(cmake_v, hdr_v)


if __name__ == "__main__":
    unittest.main(verbosity=2)
