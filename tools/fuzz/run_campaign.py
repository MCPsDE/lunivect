#!/usr/bin/env python3
"""Run an extended multi-target libFuzzer campaign and emit machine-generated JSON + Markdown reports.

Zero hand-written numbers: every metric (duration, executions, exec/s, initial/final coverage and
features, peak RSS, corpus growth, crash/timeout artifacts) is parsed directly from libFuzzer's
own `-print_final_stats=1` output and filesystem artifacts. Supports merging incremental target
runs (e.g. after fixing a crash and re-running affected targets) into a single canonical report.

Usage:
  python tools/fuzz/run_campaign.py --repo . --bin-dir build/fuzz/tests --work-dir work \\
      --out-json reports/fuzz.json --out-md reports/fuzz.md --seconds 300 --jobs 8
  python tools/fuzz/run_campaign.py --merge-json base.json rerun.json \\
      --out-json reports/merged.json --out-md reports/merged.md

SPDX-License-Identifier: MIT
"""
import argparse
import concurrent.futures
import datetime
import json
import os
import pathlib
import platform
import re
import shutil
import subprocess
import sys
import time

TARGETS = [
    "utf8",
    "path",
    "lnvpak",
    "image_png",
    "image_jpeg",
    "r2d_path",
    "font",
    "text_layout",
    "text_field",
    "layout_syntax",
    "layout_bind",
    "layout_sema_inc",
    "layout_binary",
    "lnvl_lsp",
    "media_wav",
    "media_flac",
    "media_mp3",
    "media_ogg_opus",
    "media_ogg_vorbis",
    "media_meta_id3",
    "media_meta_flac",
    "media_meta_ogg",
    "media_meta_mp4",
    "media_video_container",
    "media_subtitle",
    "rhythm_chart",
    "osu_parser",
]

RE_INITED = re.compile(r"INITED\s+cov:\s*(\d+)\s+ft:\s*(\d+)")
RE_COV_FT = re.compile(r"\bcov:\s*(\d+)\s+ft:\s*(\d+)")
RE_EXECS = re.compile(r"stat::number_of_executed_units:\s*(\d+)")
RE_EXEC_S = re.compile(r"stat::average_exec_per_sec:\s*(\d+)")
RE_RSS = re.compile(r"stat::peak_rss_mb:\s*(\d+)")
RE_DONE = re.compile(r"Done\s+(\d+)\s+runs\s+in\s+(\d+)\s+second")


def parse_fuzz_log(text):
    """Extract coverage, feature, execution, throughput, and peak RSS metrics from a libFuzzer log."""
    init_cov = None
    init_ft = None
    final_cov = None
    final_ft = None
    execs = None
    exec_per_sec = None
    peak_rss_mb = None

    m = RE_INITED.search(text)
    if m:
        init_cov = int(m.group(1))
        init_ft = int(m.group(2))

    for m in RE_COV_FT.finditer(text):
        final_cov = int(m.group(1))
        final_ft = int(m.group(2))
        if init_cov is None:
            init_cov = final_cov
            init_ft = final_ft

    m = RE_EXECS.search(text)
    if m:
        execs = int(m.group(1))
    else:
        m2 = RE_DONE.search(text)
        if m2:
            execs = int(m2.group(1))

    m = RE_EXEC_S.search(text)
    if m:
        exec_per_sec = int(m.group(1))

    m = RE_RSS.search(text)
    if m:
        peak_rss_mb = int(m.group(1))

    return {
        "init_cov": init_cov if init_cov is not None else 0,
        "init_ft": init_ft if init_ft is not None else 0,
        "final_cov": final_cov if final_cov is not None else 0,
        "final_ft": final_ft if final_ft is not None else 0,
        "execs": execs if execs is not None else 0,
        "exec_per_sec": exec_per_sec if exec_per_sec is not None else 0,
        "peak_rss_mb": peak_rss_mb if peak_rss_mb is not None else 0,
    }


def run_one(target, bin_dir, repo_root, work_root, seconds, timeout_s, rss_mb, extra_path):
    exe_name = f"lnv_fuzz_{target}.exe" if os.name == "nt" else f"lnv_fuzz_{target}"
    exe = bin_dir / exe_name
    if not exe.is_file():
        return {"target": target, "error": f"missing binary: {exe_name}", "exit_code": -1}

    seed_src = repo_root / "tests" / "fuzz" / "corpus" / target
    tdir = work_root / target
    corpus_dir = tdir / "corpus"
    art_dir = tdir / "artifacts"
    if tdir.exists():
        shutil.rmtree(tdir)
    corpus_dir.mkdir(parents=True, exist_ok=True)
    art_dir.mkdir(parents=True, exist_ok=True)

    seed_files = []
    if seed_src.is_dir():
        for p in sorted(seed_src.iterdir()):
            if p.is_file():
                shutil.copy2(p, corpus_dir / p.name)
                seed_files.append(p.name)

    env = os.environ.copy()
    if extra_path:
        env["PATH"] = extra_path + os.pathsep + env.get("PATH", "")
    if os.name == "nt":
        env.setdefault("ASAN_OPTIONS", "detect_leaks=0:abort_on_error=1:symbolize=1")

    art_prefix = str(art_dir) + os.sep
    cmd = [
        str(exe),
        f"-max_total_time={seconds}",
        f"-timeout={timeout_s}",
        f"-rss_limit_mb={rss_mb}",
        "-print_final_stats=1",
        f"-artifact_prefix={art_prefix}",
        str(corpus_dir),
    ]

    t0 = time.monotonic()
    proc = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", env=env)
    elapsed = round(time.monotonic() - t0, 2)

    combined = (proc.stdout or "") + "\n" + (proc.stderr or "")
    (tdir / "fuzz.log").write_text(combined, encoding="utf-8", errors="replace")

    stats = parse_fuzz_log(combined)
    if stats["exec_per_sec"] == 0 and elapsed > 0 and stats["execs"] > 0:
        stats["exec_per_sec"] = int(round(stats["execs"] / elapsed))

    final_files = sorted(p.name for p in corpus_dir.iterdir() if p.is_file())
    artifacts = sorted(p.name for p in art_dir.iterdir() if p.is_file())

    return {
        "target": target,
        "exit_code": proc.returncode,
        "elapsed_sec": elapsed,
        "seed_initial": len(seed_files),
        "corpus_final": len(final_files),
        "corpus_added": max(0, len(final_files) - len(seed_files)),
        "init_cov": stats["init_cov"],
        "final_cov": stats["final_cov"],
        "cov_delta": stats["final_cov"] - stats["init_cov"],
        "init_ft": stats["init_ft"],
        "final_ft": stats["final_ft"],
        "ft_delta": stats["final_ft"] - stats["init_ft"],
        "execs": stats["execs"],
        "exec_per_sec": stats["exec_per_sec"],
        "peak_rss_mb": stats["peak_rss_mb"],
        "artifacts": artifacts,
    }


def merge_reports(reports):
    """Overlay later campaign JSON reports onto earlier ones by target name (preserving TARGETS order)."""
    if not reports:
        raise ValueError("merge_reports requires at least one report")
    by_target = {}
    base_meta = dict(reports[0]["meta"])
    commits = []
    wall_total = 0.0
    for rep in reports:
        c = rep["meta"].get("commit")
        if c and c not in commits:
            commits.append(c)
        wall_total += float(rep["meta"].get("wall_sec", 0.0))
        for row in rep["results"]:
            by_target[row["target"]] = row

    ordered = [by_target[t] for t in TARGETS if t in by_target]
    for t, row in by_target.items():
        if t not in TARGETS:
            ordered.append(row)

    merged_meta = dict(base_meta)
    merged_meta["timestamp_utc"] = reports[-1]["meta"].get("timestamp_utc", base_meta.get("timestamp_utc", ""))
    merged_meta["commit"] = reports[-1]["meta"].get("commit", base_meta.get("commit", ""))
    if len(commits) > 1:
        merged_meta["commits"] = commits
    merged_meta["wall_sec"] = round(wall_total, 1)
    return {"meta": merged_meta, "results": ordered}


def render_markdown(report):
    meta = report["meta"]
    rows = report["results"]
    total_execs = sum(r.get("execs", 0) for r in rows)
    total_cpu_sec = round(sum(r.get("elapsed_sec", 0.0) for r in rows), 1)
    crashed = [r["target"] for r in rows if r.get("exit_code", 0) != 0 or r.get("artifacts")]
    commit_str = ", ".join(meta["commits"]) if "commits" in meta else meta["commit"]

    lines = [
        "# Lunivect G-07 Extended Fuzzing Report",
        "",
        "> Machine-generated by `tools/fuzz/run_campaign.py` directly from libFuzzer `-print_final_stats=1` output.",
        "",
        f"- **Date (UTC)**: `{meta['timestamp_utc']}`",
        f"- **Git commit(s)**: `{commit_str}`",
        f"- **Host**: `{meta['os']} {meta['arch']}` (`{meta['compiler']}`)",
        f"- **Sanitizers**: `{meta['sanitizers']}`",
        f"- **Per-target budget**: `{meta['seconds_per_target']} s` (`-timeout={meta['timeout_s']} -rss_limit_mb={meta['rss_limit_mb']}`, concurrency `{meta['jobs']}`)",
        f"- **Targets run**: `{len(rows)} / {len(TARGETS)}`",
        f"- **Cumulative target time**: `{total_cpu_sec} s` ({total_cpu_sec / 60.0:.1f} min); wall clock `{meta['wall_sec']} s`",
        f"- **Total executions**: `{total_execs:,}`",
        f"- **Unfixed crashes / timeouts / OOMs**: `{len(crashed)}`" + (f" ({', '.join(crashed)})" if crashed else " (0)"),
        "",
        "| Target | Exit | Time (s) | Execs | Exec/s | Seeds | Final Corpus | Cov (init -> final, delta) | Features (init -> final, delta) | Peak RSS (MB) | Artifacts |",
        "|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|",
    ]
    for r in rows:
        art = ", ".join(r.get("artifacts", [])) if r.get("artifacts") else "none"
        lines.append(
            f"| `{r['target']}` | {r['exit_code']} | {r['elapsed_sec']:.1f} | {r['execs']:,} | {r['exec_per_sec']:,} "
            f"| {r['seed_initial']} | {r['corpus_final']} (+{r['corpus_added']}) "
            f"| {r['init_cov']} -> {r['final_cov']} (+{r['cov_delta']}) "
            f"| {r['init_ft']} -> {r['final_ft']} (+{r['ft_delta']}) "
            f"| {r['peak_rss_mb']} | {art} |"
        )
    lines.append("")
    return "\n".join(lines)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--merge-json", nargs="+", help="Merge existing campaign JSON files in order (later overrides earlier)")
    ap.add_argument("--repo", help="Repository root")
    ap.add_argument("--bin-dir", help="Directory containing lnv_fuzz_* binaries")
    ap.add_argument("--work-dir", help="Scratch directory for copied corpora, logs, and artifacts")
    ap.add_argument("--out-json", required=True)
    ap.add_argument("--out-md", required=True)
    ap.add_argument("--seconds", type=int, default=300)
    ap.add_argument("--timeout", type=int, default=10)
    ap.add_argument("--rss-mb", type=int, default=2048)
    ap.add_argument("--jobs", type=int, default=6)
    ap.add_argument("--extra-path", default="")
    ap.add_argument("--compiler", default="clang")
    ap.add_argument("--sanitizers", default="fuzzer-no-link,address")
    ap.add_argument("--targets", nargs="*", default=None)
    args = ap.parse_args(argv)

    if args.merge_json:
        loaded = [json.loads(pathlib.Path(p).read_text(encoding="utf-8")) for p in args.merge_json]
        report = merge_reports(loaded)
    else:
        if not args.repo or not args.bin_dir or not args.work_dir:
            ap.error("--repo, --bin-dir, and --work-dir are required unless --merge-json is used")
        repo = pathlib.Path(args.repo).resolve()
        bin_dir = pathlib.Path(args.bin_dir).resolve()
        work_dir = pathlib.Path(args.work_dir).resolve()
        work_dir.mkdir(parents=True, exist_ok=True)
        targets = args.targets if args.targets else TARGETS
        commit = subprocess.check_output(["git", "rev-parse", "--short=12", "HEAD"], cwd=repo, text=True).strip()

        wall0 = time.monotonic()
        results_map = {}
        with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as ex:
            fut_to_t = {
                ex.submit(
                    run_one, t, bin_dir, repo, work_dir,
                    args.seconds, args.timeout, args.rss_mb, args.extra_path
                ): t
                for t in targets
            }
            for fut in concurrent.futures.as_completed(fut_to_t):
                res = fut.result()
                results_map[res["target"]] = res
                status = "OK" if (res.get("exit_code") == 0 and not res.get("artifacts")) else f"FAIL({res.get('exit_code')})"
                print(
                    f"[{len(results_map):2d}/{len(targets)}] {res['target']:22s} {status:8s} "
                    f"{res.get('elapsed_sec', 0):5.1f}s execs={res.get('execs', 0):10,d} "
                    f"cov={res.get('init_cov', 0)}->{res.get('final_cov', 0)} (+{res.get('cov_delta', 0)}) "
                    f"corpus={res.get('seed_initial', 0)}->{res.get('corpus_final', 0)}",
                    flush=True,
                )

        wall = round(time.monotonic() - wall0, 1)
        ordered = [results_map[t] for t in targets]
        report = {
            "meta": {
                "timestamp_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
                "commit": commit,
                "os": platform.system(),
                "arch": platform.machine(),
                "compiler": args.compiler,
                "sanitizers": args.sanitizers,
                "seconds_per_target": args.seconds,
                "timeout_s": args.timeout,
                "rss_limit_mb": args.rss_mb,
                "jobs": args.jobs,
                "wall_sec": wall,
            },
            "results": ordered,
        }

    out_json = pathlib.Path(args.out_json)
    out_md = pathlib.Path(args.out_md)
    out_json.parent.mkdir(parents=True, exist_ok=True)
    out_md.parent.mkdir(parents=True, exist_ok=True)
    out_json.write_bytes((json.dumps(report, indent=2) + "\n").encode("utf-8"))
    out_md.write_bytes(render_markdown(report).encode("utf-8"))
    failed = [r for r in report["results"] if r.get("exit_code", 0) != 0 or r.get("artifacts")]
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
