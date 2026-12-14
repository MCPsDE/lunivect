#!/usr/bin/env python3
"""Lunivect 1.0 release gate verifier (T4S-REL-01 preparation).

Checks machine-verifiable evidence for Release Gates G-01 through G-07,
version consistency, and open KNOWN_ISSUES.md items, emitting a Markdown
(and optional JSON) readiness checklist.

Non-negotiable rule: this script NEVER signs off on behalf of the owner,
legal counsel, or external auditors. Every human-only item (legal/trademark
approval, third-party security audit sign-off, hardware/manual acceptance)
is unconditionally emitted as `blocked（待负责人确认）`.

Usage:
  python tools/release/check_release.py [--repo ROOT]
      [--bench-report PATH] [--fuzz-report PATH]
      [--skip-repo-check] [--md-out PATH] [--json-out PATH]

SPDX-License-Identifier: MIT
"""

from __future__ import annotations

import argparse
import dataclasses
import datetime
import importlib.util
import json
import pathlib
import re
import subprocess
import sys
from typing import Any, Dict, List, Optional, Tuple


DEFAULT_REPO = pathlib.Path(__file__).resolve().parents[2]

STATUS_PASS = "通过"
STATUS_FAIL = "未通过"

REQUIRED_DOCS = [
    "docs/api/reference/README.md",
    "docs/api/reference/core.md",
    "docs/api/reference/gpu.md",
    "docs/api/reference/render2d.md",
    "docs/api/reference/text.md",
    "docs/api/reference/animation.md",
    "docs/api/reference/audio.md",
    "docs/api/reference/media.md",
    "docs/api/reference/platform.md",
    "docs/api/reference/image.md",
    "docs/api/reference/app.md",
    "docs/api/reference/ui.md",
    "docs/api/reference/layout.md",
    "docs/api/reference/game2d.md",
    "docs/migration/0.x-to-1.0.md",
    "docs/release/1.0-checklist.md",
    "SKILL.md",
    "llms.txt",
    "llms-full.txt",
    "CHANGELOG.md",
]

REQUIRED_LEGAL_FILES = [
    "LICENSE",
    "TRADEMARK.md",
    "THIRD_PARTY_NOTICES.txt",
    "third_party/UNICODE_LICENSE_V3.txt",
    "third_party/MANIFEST.json",
]

# Keywords in KNOWN_ISSUES.md status column indicating closed/mitigated vs explicitly deferred/manual/accepted.
_CLOSED_MARKERS = ("已解决", "fixed", "mitigated", "closed")
# Tight explicit deferral/waiver markers (avoid broad substrings like "平台限制"/"依赖后端"/"1.x"/"真机" alone).
_WAIVED_OR_DEFERRED_MARKERS = (
    "waived",
    "deferred",
    "deferred(1.x)",
    "1.x 修复方向",
    "留待 phase 5",
    "留待 phase 6",
    "留待 phase 7",
    "留待 1.x",
    "phase 5",
    "phase 6",
    "phase 7",
    "待负责人",
    "负责人实机",
    "负责人验收",
    "人工验收",
    "正式检索",
    "已登记例外",
    "可接受",
    "已知限制",
    "模拟器的问题",
    "半虚拟化",
    "需要自托管",
    "需要管理员",
    "持续观察",
    "待长期 ci 观察",
    "网络盘",
    "升级 dxc",
    "若有真实需求",
    "其他 android",
    "延后至 1.x",
    "延后至 phase",
)


@dataclasses.dataclass
class GateItem:
    gate_id: str
    title: str
    status: str  # "通过" | "未通过" | "blocked（...）"
    evidence: List[str]
    owner_action_required: bool = False

    def to_dict(self) -> Dict[str, Any]:
        return {
            "gate_id": self.gate_id,
            "title": self.title,
            "status": self.status,
            "evidence": self.evidence,
            "owner_action_required": self.owner_action_required,
        }


def blocked(reason: str) -> str:
    return f"blocked（{reason}）"


def read_versions(repo: pathlib.Path) -> Tuple[Optional[str], Optional[str], List[str]]:
    """Read project version from CMakeLists.txt and include/lunivect/core/base.h without modifying either."""
    errors: List[str] = []
    cmake_ver: Optional[str] = None
    header_ver: Optional[str] = None

    cmake_path = repo / "CMakeLists.txt"
    if cmake_path.is_file():
        txt = cmake_path.read_text(encoding="utf-8", errors="replace")
        m = re.search(r"project\s*\(\s*Lunivect\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)", txt)
        if m:
            cmake_ver = m.group(1)
        else:
            errors.append("CMakeLists.txt: missing `project(Lunivect VERSION X.Y.Z)`")
    else:
        errors.append("CMakeLists.txt: file not found")

    base_h = repo / "include" / "lunivect" / "core" / "base.h"
    if base_h.is_file():
        txt = base_h.read_text(encoding="utf-8", errors="replace")
        maj = re.search(r"#define\s+LNV_VERSION_MAJOR\s+(\d+)", txt)
        mn = re.search(r"#define\s+LNV_VERSION_MINOR\s+(\d+)", txt)
        pat = re.search(r"#define\s+LNV_VERSION_PATCH\s+(\d+)", txt)
        if maj and mn and pat:
            header_ver = f"{maj.group(1)}.{mn.group(1)}.{pat.group(1)}"
        else:
            errors.append("include/lunivect/core/base.h: missing LNV_VERSION_{MAJOR,MINOR,PATCH}")
    else:
        errors.append("include/lunivect/core/base.h: file not found")

    if cmake_ver and header_ver and cmake_ver != header_ver:
        errors.append(f"version mismatch: CMakeLists.txt={cmake_ver} vs core/base.h={header_ver}")
    return cmake_ver, header_ver, errors


def parse_known_issues(ki_path: pathlib.Path) -> Dict[str, Any]:
    """Parse KNOWN_ISSUES.md table and categorize open items into deferred/waived vs unwaived."""
    closed: List[Dict[str, str]] = []
    open_waived: List[Dict[str, str]] = []
    open_unwaived: List[Dict[str, str]] = []

    if not ki_path.is_file():
        return {"closed": closed, "open_waived": open_waived, "open_unwaived": open_unwaived, "file_missing": True}

    for raw_line in ki_path.read_text(encoding="utf-8", errors="replace").splitlines():
        line = raw_line.strip()
        if not (line.startswith("|") and line.endswith("|")):
            continue
        # Split on unescaped pipes only (cells may contain `\|`).
        cells = [c.strip() for c in re.split(r"(?<!\\)\|", line[1:-1])]
        if len(cells) < 5:
            continue
        kid_clean = re.sub(r"^[`*\s]+|[`*\s]+$", "", cells[0])
        if not re.fullmatch(r"KI-\d+", kid_clean):
            continue
        kid, desc, impact, status, reg = kid_clean, cells[1], cells[2], cells[3], cells[4]
        entry = {"id": kid, "desc": desc, "impact": impact, "status": status, "registered": reg}
        st_low = status.lower()
        # A row is closed if its leading status phrase says 已解决 / fixed / mitigated / closed (not "部分解决").
        lead = re.sub(r"^[\*\s`]+", "", st_low)
        if any(lead.startswith(tok) for tok in _CLOSED_MARKERS):
            closed.append(entry)
        elif any(tok in st_low for tok in _WAIVED_OR_DEFERRED_MARKERS):
            open_waived.append(entry)
        else:
            open_unwaived.append(entry)
    return {"closed": closed, "open_waived": open_waived, "open_unwaived": open_unwaived, "file_missing": False}


def _run_py(cmd: List[str], cwd: pathlib.Path) -> Tuple[int, str]:
    proc = subprocess.run(cmd, cwd=str(cwd), capture_output=True, text=True, errors="replace")
    out = (proc.stdout + ("\n" + proc.stderr if proc.stderr else "")).strip()
    return proc.returncode, out


def _find_latest_bench_report(repo: pathlib.Path) -> Optional[pathlib.Path]:
    rep_dir = repo / "reports"
    if not rep_dir.is_dir():
        return None
    candidates: List[pathlib.Path] = []
    for p in sorted(rep_dir.glob("*.json"), reverse=True):
        try:
            data = json.loads(p.read_text(encoding="utf-8"))
        except Exception:
            continue
        if isinstance(data, dict) and data.get("generator", {}).get("tool") == "tools/bench/bench.py":
            candidates.append(p)
    return candidates[0] if candidates else None


def _find_latest_fuzz_report(repo: pathlib.Path) -> Optional[pathlib.Path]:
    rep_dir = repo / "reports"
    if not rep_dir.is_dir():
        return None
    matches = sorted(rep_dir.glob("*g07-fuzz*.json"), reverse=True)
    return matches[0] if matches else None


def _git_head_sha(repo: pathlib.Path) -> Optional[str]:
    if not (repo / ".git").exists():
        return None
    try:
        proc = subprocess.run(
            ["git", "rev-parse", "HEAD"],
            cwd=str(repo),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=10,
        )
        if proc.returncode == 0:
            sha = proc.stdout.strip()
            if re.fullmatch(r"[0-9a-fA-F]{7,40}", sha):
                return sha.lower()
    except (OSError, subprocess.TimeoutExpired):
        return None
    return None


def evaluate_g07_json(fuzz_json: pathlib.Path, repo: pathlib.Path) -> Tuple[str, List[str]]:
    """Evaluate a G-07 JSON report strictly via tools/fuzz/run_campaign.py's g07_verdict().
    Never falls back to trusting a self-reported `g07_verdict` field on malformed JSON."""
    try:
        data = json.loads(fuzz_json.read_text(encoding="utf-8"))
    except (OSError, ValueError) as exc:
        return "INCOMPLETE", [f"unreadable G-07 JSON report: {exc}"]

    rc_path = repo / "tools" / "fuzz" / "run_campaign.py"
    if not rc_path.is_file():
        return "INCOMPLETE", [f"missing {rc_path.relative_to(repo).as_posix()} (cannot verify G-07 verdict)"]

    try:
        spec = importlib.util.spec_from_file_location("_lnv_run_campaign", str(rc_path))
        if spec is None or spec.loader is None:
            return "INCOMPLETE", ["failed to create module spec for run_campaign.py"]
        rc_mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(rc_mod)
    except Exception as exc:
        return "INCOMPLETE", [f"failed to load tools/fuzz/run_campaign.py: {exc}"]

    try:
        return rc_mod.g07_verdict(data)
    except (KeyError, TypeError, ValueError) as exc:
        return "INCOMPLETE", [f"invalid G-07 report structure ({type(exc).__name__}: {exc})"]


def run_release_checks(
    repo: pathlib.Path,
    bench_report: Optional[pathlib.Path] = None,
    fuzz_report: Optional[pathlib.Path] = None,
    skip_repo_check: bool = False,
    allow_stale_reports: bool = False,
) -> Dict[str, Any]:
    """Run all automated release checks and build the full G-01..G-07 + manual sign-off report."""
    repo = repo.resolve()
    items: List[GateItem] = []

    # ---- Pre-check: Version consistency (read-only) ----
    cmake_ver, header_ver, ver_errs = read_versions(repo)
    if ver_errs:
        items.append(GateItem("VER", "版本号一致性（只读核对，不自动修改）", STATUS_FAIL, ver_errs))
    else:
        note = "当前仍为预发布版本（符合 T4S-REL-01 准备期要求；正式升 1.0.0 须经负责人签字后执行）" if cmake_ver != "1.0.0" else "已为 1.0.0"
        items.append(GateItem(
            "VER",
            "版本号一致性（只读核对，不自动修改）",
            STATUS_PASS,
            [f"`CMakeLists.txt` = `{cmake_ver}`，`include/lunivect/core/base.h` = `{header_ver}`（{note}）"],
        ))

    # ---- Shared subprocess check: check_repo.py ----
    repo_check_rc: Optional[int] = None
    repo_check_summary = ""
    check_repo_py = repo / "tools" / "checks" / "check_repo.py"
    if skip_repo_check:
        repo_check_summary = "已通过 `--skip-repo-check` 跳过（仅限局部离线调试，正式发布前必须全量运行）"
    elif check_repo_py.is_file():
        repo_check_rc, out = _run_py([sys.executable, str(check_repo_py)], repo)
        tail = " | ".join(line.strip() for line in out.splitlines()[:6]) if out else "(no output)"
        repo_check_summary = f"`tools/checks/check_repo.py` exit={repo_check_rc}: {tail[:300]}"
    else:
        repo_check_rc = 127
        repo_check_summary = "`tools/checks/check_repo.py` 不存在"

    # ---- G-01: API Freeze ----
    g01_ev: List[str] = []
    g01_fail = False
    scope_doc = repo / "specs" / "1.0-stable-scope.md"
    if scope_doc.is_file() and "Accepted" in scope_doc.read_text(encoding="utf-8", errors="replace"):
        g01_ev.append("`specs/1.0-stable-scope.md` 存在且已标 `Accepted`")
    else:
        g01_fail = True
        g01_ev.append("缺少已 `Accepted` 的 `specs/1.0-stable-scope.md`")

    api_schema = repo / "schemas" / "api.schema.json"
    if api_schema.is_file():
        schema_data = json.loads(api_schema.read_text(encoding="utf-8"))
        funcs: List[Dict[str, Any]] = []
        if isinstance(schema_data.get("x-modules"), dict):
            for mod_info in schema_data["x-modules"].values():
                if isinstance(mod_info, dict) and isinstance(mod_info.get("functions"), list):
                    funcs.extend(mod_info["functions"])
        elif isinstance(schema_data.get("functions"), list):
            funcs = list(schema_data["functions"])
        n_stable = sum(1 for f in funcs if f.get("stability") == "stable")
        n_exp = sum(1 for f in funcs if f.get("stability") == "experimental")
        n_missing = sum(1 for f in funcs if f.get("stability") not in ("stable", "experimental"))
        g01_ev.append(f"`schemas/api.schema.json`: {n_stable} `stable` + {n_exp} `experimental`（未标注={n_missing}）")
        if n_missing > 0 or n_stable == 0:
            g01_fail = True
    else:
        g01_fail = True
        g01_ev.append("缺少 `schemas/api.schema.json`")

    g01_ev.append(repo_check_summary)
    if repo_check_rc not in (None, 0):
        g01_fail = True
    items.append(GateItem(
        "G-01",
        "API 冻结（稳定清单、`@stability` 标注与 `check_repo.py`）",
        STATUS_FAIL if g01_fail else (blocked("跳过了 check_repo.py") if skip_repo_check else STATUS_PASS),
        g01_ev,
    ))

    # ---- G-02: ABI Commitment ----
    g02_ev: List[str] = []
    g02_fail = False
    check_abi_py = repo / "tools" / "checks" / "check_abi.py"
    abi_baseline = repo / "specs" / "abi-1.0.json"
    abi_layout_c = repo / "tests" / "abi" / "test_abi_layout.c"
    if not abi_baseline.is_file():
        g02_fail = True
        g02_ev.append("缺少 `specs/abi-1.0.json`")
    if not abi_layout_c.is_file():
        g02_fail = True
        g02_ev.append("缺少 `tests/abi/test_abi_layout.c`")
    if check_abi_py.is_file() and abi_baseline.is_file():
        rc, out = _run_py([sys.executable, str(check_abi_py), "--check"], repo)
        first_line = out.splitlines()[0] if out else "(no output)"
        g02_ev.append(f"`tools/checks/check_abi.py --check` exit={rc}: {first_line}")
        if rc != 0:
            g02_fail = True
    else:
        g02_fail = True
        g02_ev.append("缺少 `tools/checks/check_abi.py`")
    items.append(GateItem("G-02", "ABI 承诺（1.0 C ABI 门禁与布局锁）", STATUS_FAIL if g02_fail else STATUS_PASS, g02_ev))

    # ---- G-03: Documentation Completeness ----
    g03_ev: List[str] = []
    missing_docs = [d for d in REQUIRED_DOCS if not (repo / d).is_file() or (repo / d).stat().st_size == 0]
    guides_dir = repo / "docs" / "guides"
    guide_files = sorted(p.name for p in guides_dir.glob("*.md")) if guides_dir.is_dir() else []
    g03_ev.append(f"必备文档检查：{len(REQUIRED_DOCS) - len(missing_docs)}/{len(REQUIRED_DOCS)} 齐全；`docs/guides/` 含 {len(guide_files)} 篇教程")
    if missing_docs:
        g03_ev.append("缺失或空文件：" + ", ".join(f"`{m}`" for m in missing_docs))
    g03_fail = bool(missing_docs) or len(guide_files) == 0 or (repo_check_rc not in (None, 0))
    items.append(GateItem(
        "G-03",
        "文档齐备（14 份 API 参考、教程、`SKILL.md`、迁移指南、`CHANGELOG.md`）",
        STATUS_FAIL if g03_fail else (blocked("跳过了 check_repo.py") if skip_repo_check else STATUS_PASS),
        g03_ev,
    ))

    # ---- G-04: Licensing, Third-Party Notices & Trademark ----
    g04_ev: List[str] = []
    g04_auto_fail = False
    missing_legal = [f for f in REQUIRED_LEGAL_FILES if not (repo / f).is_file()]
    if missing_legal:
        g04_auto_fail = True
        g04_ev.append("缺失合规文件：" + ", ".join(f"`{m}`" for m in missing_legal))
    else:
        g04_ev.append(f"合规文件齐全（{len(REQUIRED_LEGAL_FILES)}/{len(REQUIRED_LEGAL_FILES)}：`LICENSE`、`TRADEMARK.md`、`THIRD_PARTY_NOTICES.txt`、`UNICODE_LICENSE_V3.txt`、`MANIFEST.json`）")

    deps_py = repo / "tools" / "deps" / "deps.py"
    if deps_py.is_file():
        rc, out = _run_py([sys.executable, str(deps_py), "verify"], repo)
        first = out.splitlines()[0] if out else "(no output)"
        g04_ev.append(f"`tools/deps/deps.py verify` exit={rc}: {first}")
        if rc != 0:
            g04_auto_fail = True
    else:
        g04_auto_fail = True
        g04_ev.append("缺少 `tools/deps/deps.py`")

    g04_ev.append("人工签字项（脚本不可代签）：`LICENSE` / `TRADEMARK.md` / `THIRD_PARTY_NOTICES.txt` / `ADR-0008` 法律终审，以及 `KI-001` CNIPA/USPTO/EUIPO/WIPO 商标库正式检索")
    items.append(GateItem(
        "G-04",
        "许可证、第三方声明与商标合规",
        STATUS_FAIL if g04_auto_fail else blocked("待负责人确认：法律文件终审与 KI-001 商标库正式检索"),
        g04_ev,
        owner_action_required=True,
    ))

    # ---- G-05: Tier 1 Platforms, SDK & Amalgamation ----
    g05_ev: List[str] = []
    g05_auto_fail = False
    for rel in ("tools/sdk/package_sdk.py", "tools/amalgamate/amalgamate.py", "CMakePresets.json"):
        if not (repo / rel).is_file():
            g05_auto_fail = True
            g05_ev.append(f"缺少 `{rel}`")
    if not g05_auto_fail:
        g05_ev.append("SDK 打包器（`tools/sdk/package_sdk.py`）、合并发行版（`tools/amalgamate/amalgamate.py`）与三桌面 CMake 预设均就绪")
    g05_ev.append("说明：三桌面全绿 CI 与跨平台编译产物可复现性须在 RC 提交的 GitHub Actions 核对；Apple Silicon 真机 Metal 验证（`KI-039`/`RK-09`）属人工/硬件验收")
    items.append(GateItem(
        "G-05",
        "三桌面 Tier 1 CI、SDK 与合并发行版",
        STATUS_FAIL if g05_auto_fail else blocked("待负责人确认：RC 提交三桌面 CI 全绿与真机/硬件例外签核"),
        g05_ev,
        owner_action_required=True,
    ))

    # ---- G-06: Performance Regression Gate ----
    g06_ev: List[str] = []
    g06_auto_fail = False
    thresholds = repo / "specs" / "perf-thresholds-1.0.json"
    check_reg_py = repo / "tools" / "bench" / "check_regression.py"
    rep_path = bench_report if bench_report is not None else _find_latest_bench_report(repo)

    if not thresholds.is_file() or not check_reg_py.is_file():
        g06_auto_fail = True
        g06_ev.append("缺少 `specs/perf-thresholds-1.0.json` 或 `tools/bench/check_regression.py`")
    elif rep_path is None or not rep_path.is_file():
        g06_auto_fail = True
        g06_ev.append("未找到 `tools/bench/bench.py` 生成的 1.0 Release 基准报告")
    else:
        rel_rep = rep_path.relative_to(repo).as_posix() if repo in rep_path.resolve().parents else str(rep_path)
        rep_data = json.loads(rep_path.read_text(encoding="utf-8"))
        rep_commit = str(rep_data.get("environment", {}).get("build", {}).get("commit", {}).get("value", "") or "").strip()
        head_sha = _git_head_sha(repo)
        if not rep_commit or rep_commit.lower() == "unknown":
            g06_auto_fail = True
            g06_ev.append(f"基准报告 `{rel_rep}` 缺少有效提交号（`{rep_commit or 'missing'}`；拒绝放行）")
        elif rep_commit.endswith("-modified"):
            g06_auto_fail = True
            g06_ev.append(f"基准报告 `{rel_rep}` 提交号为 `{rep_commit}`（含未提交改动；1.0 正式报告须在干净提交重跑）")
        elif head_sha and not allow_stale_reports and not head_sha.startswith(rep_commit.lower()):
            g06_auto_fail = True
            g06_ev.append(
                f"基准报告 `{rel_rep}` 提交号 `{rep_commit}` 与当前 HEAD `{head_sha[:12]}` 不一致"
                "（须在当前 HEAD 重跑，或显式传 `--allow-stale-reports`）"
            )
        else:
            g06_ev.append(f"基准报告 `{rel_rep}` 来自干净提交 `{rep_commit}`")

        rc, out = _run_py(
            [
                sys.executable,
                str(check_reg_py),
                "--thresholds",
                str(thresholds),
                "--profile",
                "release",
                "--require-all",
                "--report",
                str(rep_path),
            ],
            repo,
        )
        headline = out.splitlines()[0] if out else "(no output)"
        g06_ev.append(f"`check_regression.py --profile release --require-all` exit={rc}: {headline}")
        if rc != 0:
            g06_auto_fail = True
            for ln in out.splitlines():
                if ln.strip().startswith("- ") and "threshold exceeded" in ln:
                    g06_ev.append(f"  {ln.strip()}")

    g06_ev.append("人工/硬件项（脚本不可代签）：R2 参考设备与无虚拟显示适配器参考机实测（`T4S-VAL-01` / `RK-04`）")
    items.append(GateItem(
        "G-06",
        "性能回归门槛（`--profile release` 严格校验）",
        STATUS_FAIL if g06_auto_fail else blocked("待负责人确认：R2 参考设备与无干扰参考机实测或例外签核"),
        g06_ev,
        owner_action_required=True,
    ))

    # ---- G-07: Security & Extended Fuzzing Gate ----
    g07_ev: List[str] = []
    g07_auto_fail = False
    f_path = fuzz_report if fuzz_report is not None else _find_latest_fuzz_report(repo)
    if f_path is None or not f_path.is_file():
        g07_auto_fail = True
        g07_ev.append("未找到 `reports/*g07-fuzz*.json` 长时间 Fuzz 报告")
    else:
        rel_f = f_path.relative_to(repo).as_posix() if repo in f_path.resolve().parents else str(f_path)
        verdict, reasons = evaluate_g07_json(f_path, repo)
        if verdict == "PASS":
            g07_ev.append(f"G-07 Fuzz 报告 `{rel_f}` 判定：**PASS**（满足 Linux ASan+UBSan、27 目标、>= 1 h 且覆盖饱和）")
        else:
            g07_auto_fail = True
            g07_ev.append(f"G-07 Fuzz 报告 `{rel_f}` 判定：**{verdict}**（{'; '.join(reasons)}）")

    g07_ev.append("人工/外部项（脚本不可代签）：`T4S-SEC-02` 第三方安全审计与高危问题清零签收")
    items.append(GateItem(
        "G-07",
        "安全与 27 目标长时间 Fuzz 门槛",
        STATUS_FAIL if g07_auto_fail else blocked("待负责人确认：T4S-SEC-02 第三方安全审计高危清零签收"),
        g07_ev,
        owner_action_required=True,
    ))

    # ---- Known Issues Audit ----
    ki_info = parse_known_issues(repo / "KNOWN_ISSUES.md")
    n_closed = len(ki_info["closed"])
    n_waived = len(ki_info["open_waived"])
    n_unwaived = len(ki_info["open_unwaived"])
    n_total_ki = n_closed + n_waived + n_unwaived
    ki_failed = ki_info.get("file_missing", False) or n_total_ki == 0 or n_unwaived > 0
    if ki_info.get("file_missing"):
        ki_ev = ["`KNOWN_ISSUES.md` 文件缺失，无法核查已知缺陷"]
    elif n_total_ki == 0:
        ki_ev = ["`KNOWN_ISSUES.md` 解析出 0 条 `KI-*` 记录（文件为空或表格式已破坏）"]
    else:
        ki_ev = [
            f"`KNOWN_ISSUES.md` 共解析 {n_total_ki} 条：已关闭/缓解 {n_closed} 条，已登记延后/人工/已知限制 {n_waived} 条，未关闭且无明确豁免/延后说明 **{n_unwaived}** 条",
        ]
        if n_unwaived > 0:
            ids = ", ".join(e["id"] for e in ki_info["open_unwaived"])
            ki_ev.append(f"需逐条确认或补记豁免的未关闭条目：{ids}")
    items.append(GateItem(
        "KI",
        "`KNOWN_ISSUES.md` 未关闭且无豁免条目核查",
        STATUS_FAIL if ki_failed else STATUS_PASS,
        ki_ev,
    ))

    # ---- Explicit Owner Sign-Off Gate (T4S-VAL-01 + Release Authorization) ----
    items.append(GateItem(
        "OWNER",
        "负责人实机验收（`T4S-VAL-01` 10 项）与 `v1.0.0` 正式发布签字",
        blocked("待负责人确认：10 项实机/硬件验收、例外项签核与最终打 Tag/Release 授权"),
        [
            "含 Gallery 30 分钟（真机输入法）、R2 性能、`BITPERFECT` 回环、变速变调听感、`player-demo`、Narrator/NVDA、1 小时视频硬解、Rhythm 240 Hz、Opus 72 小时长稳与外部迁移（R-18）、Android/macOS 真机硬解",
            "本脚本不能也不代替任何人工签字",
        ],
        owner_action_required=True,
    ))

    n_pass = sum(1 for it in items if it.status == STATUS_PASS)
    n_fail = sum(1 for it in items if it.status == STATUS_FAIL)
    n_blocked = sum(1 for it in items if it.status.startswith("blocked"))

    return {
        "schema_version": 1,
        "generated_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "cmake_version": cmake_ver,
        "header_version": header_ver,
        "summary": {
            "total": len(items),
            "passed": n_pass,
            "failed": n_fail,
            "blocked": n_blocked,
            "skip_repo_check": skip_repo_check,
            "ready_for_owner_signoff": (n_fail == 0) and (not skip_repo_check),
        },
        "known_issues": {
            "closed_count": n_closed,
            "open_waived_count": n_waived,
            "open_unwaived_ids": [e["id"] for e in ki_info["open_unwaived"]],
        },
        "gates": [it.to_dict() for it in items],
    }


def render_markdown(report: Dict[str, Any]) -> str:
    s = report["summary"]
    lines = [
        "# Lunivect 1.0 发布门槛机查清单（自动生成）",
        "",
        "> 由 `tools/release/check_release.py` 自动生成。**本脚本仅核验机器可查证据，不替任何人签字**；所有需负责人/法务/外部审计确认的条目均固定标为 `blocked（待负责人确认）`。",
        "",
        f"- **生成时间（UTC）**：`{report['generated_utc']}`",
        f"- **当前版本号（只读）**：`CMakeLists.txt` = `{report['cmake_version']}`，`core/base.h` = `{report['header_version']}`",
        f"- **汇总**：共 {s['total']} 项 — 通过 **{s['passed']}**、未通过 **{s['failed']}**、blocked **{s['blocked']}**",
        f"- **机查项是否已达标（可进入负责人终审）**：`{'YES' if s['ready_for_owner_signoff'] else 'NO'}`",
        "",
        "| 编号 | 门槛 / 检查项 | 状态 | 机器证据摘要 |",
        "|---|---|---|---|",
    ]
    for g in report["gates"]:
        ev_html = "<br>".join(g["evidence"])
        lines.append(f"| {g['gate_id']} | {g['title']} | **{g['status']}** | {ev_html} |")
    lines.append("")
    return "\n".join(lines)


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Verify machine-checkable Lunivect 1.0 release gates (G-01..G-07).")
    ap.add_argument("--repo", type=pathlib.Path, default=DEFAULT_REPO, help="Repository root directory")
    ap.add_argument("--bench-report", type=pathlib.Path, default=None, help="Explicit benchmark report JSON path")
    ap.add_argument("--fuzz-report", type=pathlib.Path, default=None, help="Explicit G-07 fuzz campaign JSON path")
    ap.add_argument("--skip-repo-check", action="store_true", help="Skip running tools/checks/check_repo.py (forces ready_for_owner_signoff=False)")
    ap.add_argument("--allow-stale-reports", action="store_true", help="Allow bench report commit != HEAD (explicit waiver for preview reports)")
    ap.add_argument("--md-out", type=pathlib.Path, default=None, help="Write Markdown checklist to path")
    ap.add_argument("--json-out", type=pathlib.Path, default=None, help="Write JSON report to path")
    ap.add_argument("--strict", action="store_true", help="Enforce non-zero exit on any automated failure or skipped check (default behavior)")
    ap.add_argument("--no-fail", action="store_true", help="Always exit 0 after writing report (report-only preview mode)")
    args = ap.parse_args(argv)

    report = run_release_checks(
        repo=args.repo,
        bench_report=args.bench_report,
        fuzz_report=args.fuzz_report,
        skip_repo_check=args.skip_repo_check,
        allow_stale_reports=args.allow_stale_reports,
    )
    md = render_markdown(report)
    if args.md_out:
        args.md_out.parent.mkdir(parents=True, exist_ok=True)
        args.md_out.write_text(md, encoding="utf-8", newline="\n")
    else:
        print(md)
    if args.json_out:
        args.json_out.parent.mkdir(parents=True, exist_ok=True)
        args.json_out.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")

    if args.no_fail:
        return 0
    if report["summary"]["failed"] > 0 or not report["summary"]["ready_for_owner_signoff"]:
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
