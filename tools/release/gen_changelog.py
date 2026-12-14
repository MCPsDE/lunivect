#!/usr/bin/env python3
"""Generate a grouped CHANGELOG.md draft from git `Merge PR #N: <title>` commits (T4S-REL-01).

Parses first-parent merge commits on the target branch, groups entries by Phase
(Phase 4S -> Phase 4 -> Phase 3 -> Phase 2 -> Phase 1 -> Phase 0 & Infrastructure)
and Module/Area, and emits a deterministic Markdown draft with an intentionally
blank/TBD release date (`YYYY-MM-DD`, to be filled only at release sign-off).

Usage:
  python tools/release/gen_changelog.py [--repo ROOT] [--rev HEAD] [--out CHANGELOG.md]
  python tools/release/gen_changelog.py --input-log FILE [--out FILE]

SPDX-License-Identifier: MIT
"""

from __future__ import annotations

import argparse
import dataclasses
import pathlib
import re
import subprocess
import sys
from typing import Dict, List, Optional, Tuple


DEFAULT_REPO = pathlib.Path(__file__).resolve().parents[2]

MERGE_PR_RE = re.compile(r"^Merge PR #(\d+):\s*(.+)$")
TASK_PHASE_RE = re.compile(r"\bT(4S|[0-4])(?:-|\b)", re.IGNORECASE)

PHASE_ORDER = [
    "Phase 4S — 1.0 Stabilization (API/ABI Freeze, Security, SDK, Docs & macOS Tier 1)",
    "Phase 4 — Timeline, Accessibility (UIA), LSP, Video, Game2D & Rhythm",
    "Phase 3 — Audio, Media Audio, Extended Widgets, Layout v1 & AI Eval",
    "Phase 2 — Render2D, Text, UI Core, Metal & Gallery v1",
    "Phase 1 — Foundation (Core, GPU D3D11/Vulkan, Platform, Image, App & Tooling)",
    "Phase 0 & Cross-Phase Infrastructure",
]

MODULE_ORDER = [
    "Core",
    "GPU & Shaders",
    "Render2D",
    "Text",
    "Animation",
    "Platform & Input",
    "Image",
    "UI & Accessibility",
    "Layout & LSP",
    "Audio",
    "Media",
    "Game2D",
    "App & Validation Apps",
    "SDK, Amalgamation & Build",
    "Security & Fuzzing",
    "Performance & Benchmarks",
    "Specs, Docs, Licensing & AI",
    "CI & Infrastructure",
]


@dataclasses.dataclass(frozen=True)
class PrEntry:
    pr_number: int
    title: str
    phase: str
    module: str
    is_handoff: bool = False


def classify_phase(pr_number: int, title: str) -> str:
    """Determine the development phase of a merged PR from its task ID or PR number range."""
    t_low = title.lower()
    m = TASK_PHASE_RE.search(title)
    if m:
        tag = m.group(1).upper()
        if tag == "4S":
            return PHASE_ORDER[0]
        if tag == "4":
            return PHASE_ORDER[1]
        if tag == "3":
            return PHASE_ORDER[2]
        if tag == "2":
            return PHASE_ORDER[3]
        if tag == "1":
            return PHASE_ORDER[4]
        if tag == "0":
            return PHASE_ORDER[5]

    if "t1 " in t_low or t_low.startswith("t1-"):
        return PHASE_ORDER[4]
    if "rfc-0021" in t_low or "adr-0018" in t_low or re.search(r"(?<![0-9.])1\.0\b", t_low) or pr_number >= 177:
        return PHASE_ORDER[0]
    if pr_number >= 123:
        return PHASE_ORDER[1]
    if pr_number >= 100:
        return PHASE_ORDER[2]
    if pr_number >= 24:
        return PHASE_ORDER[3]
    if pr_number >= 1:
        return PHASE_ORDER[4]
    return PHASE_ORDER[5]


def classify_module(title: str) -> str:
    """Classify a PR title into a single stable module/area bucket."""
    t = title
    tl = title.lower()

    # Specific task-prefix matches first (highest signal).
    prefix_rules: List[Tuple[str, str]] = [
        ("T4S-ABI", "SDK, Amalgamation & Build"),
        ("T4S-SDK", "SDK, Amalgamation & Build"),
        ("T4S-SEC", "Security & Fuzzing"),
        ("T4S-LIC", "Specs, Docs, Licensing & AI"),
        ("T4S-DOC", "Specs, Docs, Licensing & AI"),
        ("T4S-SPEC", "Specs, Docs, Licensing & AI"),
        ("T4S-PLAN", "Specs, Docs, Licensing & AI"),
        ("T4S-RFC", "Specs, Docs, Licensing & AI"),
        ("T4S-ADR", "Specs, Docs, Licensing & AI"),
        ("T4S-API", "Core"),
        ("T4S-MAC", "Platform & Input"),
        ("T4S-PLAT", "Platform & Input"),
        ("T4S-PERF", "Performance & Benchmarks"),
        ("T4S-TEST", "CI & Infrastructure"),
        ("T4-LSP", "Layout & LSP"),
        ("T4-A11Y", "UI & Accessibility"),
        ("T4-ANIM", "Animation"),
        ("T4-G2D", "Game2D"),
        ("T4-MED", "Media"),
        ("T4-PLAT", "Platform & Input"),
        ("T4-VAL", "App & Validation Apps"),
        ("T4-BENCH", "Performance & Benchmarks"),
        ("T4-AUDIT", "Security & Fuzzing"),
        ("T3-LAY", "Layout & LSP"),
        ("T3-AUD", "Audio"),
        ("T3-MED", "Media"),
        ("T3-UI", "UI & Accessibility"),
        ("T3-VAL", "App & Validation Apps"),
        ("T3-AI", "Specs, Docs, Licensing & AI"),
        ("T2-R2D", "Render2D"),
        ("T2-TEXT", "Text"),
        ("T2-MTL", "GPU & Shaders"),
        ("T2-GPU", "GPU & Shaders"),
        ("T2-ANIM", "Animation"),
        ("T2-UI", "UI & Accessibility"),
        ("T2-APP", "App & Validation Apps"),
        ("T2-GAL", "App & Validation Apps"),
        ("T2-PLAT", "Platform & Input"),
        ("T2-META", "UI & Accessibility"),
        ("T2-AI", "Specs, Docs, Licensing & AI"),
        ("T2-BENCH", "Performance & Benchmarks"),
        ("T2-AND", "Platform & Input"),
        ("T1-CORE", "Core"),
        ("T1-GPU", "GPU & Shaders"),
        ("T1-PLAT", "Platform & Input"),
        ("T1-IMG", "Image"),
        ("T1-APP", "App & Validation Apps"),
        ("T1-AMAL", "SDK, Amalgamation & Build"),
        ("T1-BENCH", "Performance & Benchmarks"),
        ("T1-AND", "Platform & Input"),
        ("T1-BRAND", "Specs, Docs, Licensing & AI"),
        ("T1-DOC", "Specs, Docs, Licensing & AI"),
        ("T1-DEP", "SDK, Amalgamation & Build"),
        ("T1-INFRA", "CI & Infrastructure"),
    ]
    tu = t.upper()
    for pref, mod in prefix_rules:
        if pref in tu:
            return mod

    # Keyword fallbacks (word-bounded regexes so e.g. 'stabilization' never matches 'abi').
    keyword_rules: List[Tuple[str, str]] = [
        (r"\b(fuzz|asan|ubsan|security|audit|ki-067|ki-068|ki-069|ki-070)\b", "Security & Fuzzing"),
        (r"\b(shader|shaderc|vulkan|d3d11|metal|gpu|golden|ki-065)\b", "GPU & Shaders"),
        (r"\b(render2d|r2d)\b", "Render2D"),
        (r"\b(text|font|harfbuzz|freetype|emoji|colrv1|unicode)\b|core text", "Text"),
        (r"\b(animation|storyboard|timeline)\b", "Animation"),
        (r"\b(layout|lnvl|lsp|formatter|ki-053|ki-054|ki-055)\b", "Layout & LSP"),
        (r"\b(audio|speex|resampler|dsp|bitperfect)\b", "Audio"),
        (r"\b(media|video|dav1d|ffmpeg|subtitle|mp4|ki-060|ki-066)\b", "Media"),
        (r"\b(game2d|g2d|rhythm|lnvpak|ki-057)\b", "Game2D"),
        (r"\b(uia|a11y|widget|widgets|listview|splitview|ui)\b", "UI & Accessibility"),
        (r"\b(wayland|sdl3|ime|ki-047|ki-056|ki-058|platform|android|macos)\b|raw input", "Platform & Input"),
        (r"\b(image|wuffs|png|jpeg)\b", "Image"),
        (r"\b(gallery|player-demo|hello-quad|opus|app)\b", "App & Validation Apps"),
        (r"\b(bench|benchmark|perf|startup|ki-030|b-size|b-lsp)\b", "Performance & Benchmarks"),
        (r"\b(amalgamat\w*|sdk|install|abi|shared\.exports|ki-061|vendor|dep|deps)\b", "SDK, Amalgamation & Build"),
        (r"\b(rfc|adr|doc|docs|skill|license|trademark|plan|taskbook|decision|r-01)\b", "Specs, Docs, Licensing & AI"),
        (r"merge-on-green|\b(ci|workflow|ki-033|ki-036|ki-037|ki-059)\b", "CI & Infrastructure"),
        (r"\b(core|alloc|crc32|locale|fs)\b", "Core"),
    ]
    for pattern, mod in keyword_rules:
        if re.search(pattern, tl):
            return mod
    return "CI & Infrastructure"


def parse_merge_subjects(subjects: List[str]) -> Tuple[List[PrEntry], int]:
    """Parse commit subject lines into structured PrEntry items, separating pure handoff summaries."""
    entries: List[PrEntry] = []
    seen_prs = set()
    handoff_skipped = 0

    for raw in subjects:
        line = raw.strip()
        if not line:
            continue
        m = MERGE_PR_RE.match(line)
        if not m:
            continue
        pr_num = int(m.group(1))
        if pr_num in seen_prs:
            continue
        seen_prs.add(pr_num)
        title = m.group(2).strip()
        is_handoff = title.lower().startswith("handoff:")
        if is_handoff:
            handoff_skipped += 1
            continue
        entries.append(
            PrEntry(
                pr_number=pr_num,
                title=title,
                phase=classify_phase(pr_num, title),
                module=classify_module(title),
                is_handoff=False,
            )
        )

    entries.sort(key=lambda e: e.pr_number)
    return entries, handoff_skipped


def read_git_subjects(repo: pathlib.Path, rev: str = "HEAD") -> List[str]:
    if not rev or rev.startswith("-"):
        raise ValueError(f"invalid git revision (must not start with '-'): {rev!r}")
    resolved = subprocess.run(
        ["git", "rev-parse", "--verify", f"{rev}^{{commit}}"],
        cwd=str(repo),
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=True,
    ).stdout.strip()
    proc = subprocess.run(
        ["git", "log", "--first-parent", "--format=%s", resolved, "--"],
        cwd=str(repo),
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=True,
    )
    return proc.stdout.splitlines()


def render_changelog(entries: List[PrEntry], handoff_skipped: int, version: str = "1.0.0") -> str:
    """Render grouped Markdown changelog draft with an intentionally blank/TBD release date."""
    grouped: Dict[str, Dict[str, List[PrEntry]]] = {}
    for e in entries:
        grouped.setdefault(e.phase, {}).setdefault(e.module, []).append(e)

    lines: List[str] = [
        "# Changelog",
        "",
        "> Draft generated by `tools/release/gen_changelog.py` from git `Merge PR #N: <title>` history (T4S-REL-01 preparation).",
        "> Release date is intentionally left blank until final `v1.0.0` sign-off by the project owner.",
        "",
        f"## [{version}] - YYYY-MM-DD (TBD)",
        "",
        f"Summary: **{len(entries)}** feature, fix, specification, and verification PRs grouped by Phase and Module"
        + (f" ({handoff_skipped} periodic handoff summary PRs omitted)." if handoff_skipped else "."),
        "",
    ]

    for phase in PHASE_ORDER:
        mods = grouped.get(phase)
        if not mods:
            continue
        phase_count = sum(len(v) for v in mods.values())
        lines.append(f"### {phase} ({phase_count} PRs)")
        lines.append("")
        for mod in MODULE_ORDER:
            items = mods.get(mod)
            if not items:
                continue
            lines.append(f"#### {mod}")
            lines.append("")
            for it in sorted(items, key=lambda x: x.pr_number):
                lines.append(f"- **#{it.pr_number}**: {it.title}")
            lines.append("")

    return "\n".join(lines).rstrip() + "\n"


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Generate a Phase/Module grouped CHANGELOG.md draft from git merge PRs.")
    ap.add_argument("--repo", type=pathlib.Path, default=DEFAULT_REPO, help="Repository root directory")
    ap.add_argument("--rev", default="HEAD", help="Git revision to inspect (default: HEAD)")
    ap.add_argument("--input-log", type=pathlib.Path, default=None, help="Read commit subjects from file instead of git")
    ap.add_argument("--version", default="1.0.0", help="Target version heading (default: 1.0.0; date stays TBD)")
    ap.add_argument("--out", type=pathlib.Path, default=None, help="Write Markdown draft to path (default: stdout)")
    args = ap.parse_args(argv)

    if args.input_log is not None:
        subjects = args.input_log.read_text(encoding="utf-8").splitlines()
    else:
        subjects = read_git_subjects(args.repo, rev=args.rev)

    entries, handoff_skipped = parse_merge_subjects(subjects)
    md = render_changelog(entries, handoff_skipped=handoff_skipped, version=args.version)

    if args.out is not None:
        args.out.parent.mkdir(parents=True, exist_ok=True)
        args.out.write_text(md, encoding="utf-8", newline="\n")
    else:
        sys.stdout.write(md)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
