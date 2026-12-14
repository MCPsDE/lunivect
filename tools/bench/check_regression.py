#!/usr/bin/env python3
"""Lunivect 1.0 performance regression gate comparator (T4S-PERF-01, G-06).

Evaluates a JSON benchmark report produced by tools/bench/bench.py (conforming to
schemas/benchmark-report.schema.json) against declarative 1.0 thresholds in
specs/perf-thresholds-1.0.json, optionally comparing against a prior baseline report
for relative regression detection and surfacing bench.py environment interference warnings.

Usage:
  python tools/bench/check_regression.py --report reports/<report>.json
      [--thresholds specs/perf-thresholds-1.0.json]
      [--profile release|ci]
      [--baseline reports/<prev>.json] [--max-regression-pct 25]
      [--require-all] [--allow-quick] [--json-out OUT.json]

SPDX-License-Identifier: MIT
"""
import argparse
import json
import math
import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
DEFAULT_THRESHOLDS = ROOT / "specs" / "perf-thresholds-1.0.json"
DEFAULT_SCHEMA = ROOT / "schemas" / "benchmark-report.schema.json"


class RegressionGateError(RuntimeError):
    """Raised when the thresholds file or report cannot be loaded or validated."""


def validate_report_schema(
    report: dict,
    schema_path: pathlib.Path = DEFAULT_SCHEMA,
    *,
    strict: bool = False,
) -> None:
    try:
        import jsonschema  # type: ignore
    except ImportError as exc:
        if strict:
            raise RegressionGateError("jsonschema is required for strict schema validation") from exc
        print("check_regression: note: jsonschema not installed, skipping schema validation", file=sys.stderr)
        return
    if not schema_path.is_file():
        if strict:
            raise RegressionGateError(f"benchmark report schema file not found: {schema_path}")
        print(f"check_regression: note: schema file missing ({schema_path}), skipping schema validation", file=sys.stderr)
        return
    schema = json.loads(schema_path.read_text(encoding="utf-8"))
    try:
        jsonschema.validate(report, schema)
    except jsonschema.ValidationError as exc:
        raise RegressionGateError(f"report failed schema validation: {exc.message}") from exc


def find_metric(report: dict, suite_id: str, subject_program: str | None, metric_name: str) -> dict | None:
    for suite in report.get("suites", []):
        if suite.get("id") != suite_id:
            continue
        prog = (suite.get("subject") or {}).get("program")
        if subject_program is not None and prog != subject_program:
            continue
        for metric in suite.get("metrics", []):
            if metric.get("name") == metric_name:
                return metric
    return None


def _finite_number(v) -> float | None:
    if isinstance(v, bool) or not isinstance(v, (int, float)):
        return None
    fv = float(v)
    return fv if math.isfinite(fv) else None


def extract_numeric(metric: dict, stat_key: str) -> float | None:
    if "not_measured" in metric:
        return None
    if stat_key == "value":
        return _finite_number(metric.get("value"))
    st = metric.get("stats")
    if isinstance(st, dict):
        return _finite_number(st.get(stat_key))
    return None


def collect_interference_warnings(report: dict) -> list[str]:
    warnings = []
    for suite in report.get("suites", []):
        sid = suite.get("id", "?")
        prog = (suite.get("subject") or {}).get("program", "?")
        for metric in suite.get("metrics", []):
            note = metric.get("note") or ""
            if "ENV WARNING:" in note:
                warnings.append(f"{sid} ({prog}) {metric.get('name', '?')}: {note}")
    return warnings


def evaluate(
    report: dict,
    thresholds: dict,
    profile: str = "release",
    baseline: dict | None = None,
    max_regression_pct: float | None = None,
    require_all: bool = False,
    allow_quick: bool = False,
    validate_schema: bool = True,
    strict_schema: bool = False,
) -> dict:
    if profile not in ("release", "ci"):
        raise RegressionGateError(f"unknown profile '{profile}' (expected 'release' or 'ci')")
    if validate_schema:
        validate_report_schema(report, strict=strict_schema)
        if baseline is not None:
            validate_report_schema(baseline, strict=strict_schema)

    limit_key = "release_limit" if profile == "release" else "ci_limit"
    reg_pct_limit = (
        float(max_regression_pct)
        if max_regression_pct is not None
        else float(thresholds.get("default_max_regression_pct", 25.0))
    )

    reasons: list[str] = []
    is_quick = bool((report.get("generator") or {}).get("quick", False))
    if profile == "release" and is_quick and not allow_quick:
        reasons.append("quick-mode reports (--quick) are rejected under the 'release' profile")

    interference = collect_interference_warnings(report)
    results = []
    checked = 0
    failed = 0
    skipped = 0

    for rule in thresholds.get("rules", []):
        rid = rule["id"]
        suite_id = rule["suite_id"]
        subj = rule.get("subject_program")
        mname = rule["metric"]
        stat_key = rule["stat"]
        op = rule["op"]
        if op not in ("<=", ">="):
            raise RegressionGateError(f"rule '{rid}' has unsupported comparison operator {op!r} (expected '<=' or '>=')")
        limit = float(rule[limit_key])
        unit = rule.get("unit", "")

        metric = find_metric(report, suite_id, subj, mname)
        if metric is None:
            status = "FAIL" if require_all else "SKIP"
            note = "missing from report"
            if require_all:
                failed += 1
                reasons.append(f"{rid}: missing from report (--require-all)")
            else:
                skipped += 1
            results.append({
                "id": rid,
                "suite_id": suite_id,
                "subject": subj,
                "metric": f"{mname}.{stat_key}",
                "unit": unit,
                "actual": None,
                "limit": limit,
                "op": op,
                "baseline": None,
                "delta_pct": None,
                "status": status,
                "note": note,
            })
            continue

        if "not_measured" in metric:
            status = "FAIL" if require_all else "SKIP"
            note = f"not measured: {metric['not_measured']}"
            if require_all:
                failed += 1
                reasons.append(f"{rid}: {note}")
            else:
                skipped += 1
            results.append({
                "id": rid,
                "suite_id": suite_id,
                "subject": subj,
                "metric": f"{mname}.{stat_key}",
                "unit": unit,
                "actual": None,
                "limit": limit,
                "op": op,
                "baseline": None,
                "delta_pct": None,
                "status": status,
                "note": note,
            })
            continue

        actual = extract_numeric(metric, stat_key)
        if actual is None:
            failed += 1
            note = f"stat '{stat_key}' unavailable in metric '{mname}'"
            reasons.append(f"{rid}: {note}")
            results.append({
                "id": rid,
                "suite_id": suite_id,
                "subject": subj,
                "metric": f"{mname}.{stat_key}",
                "unit": unit,
                "actual": None,
                "limit": limit,
                "op": op,
                "baseline": None,
                "delta_pct": None,
                "status": "FAIL",
                "note": note,
            })
            continue

        checked += 1
        ok = (actual <= limit) if op == "<=" else (actual >= limit)
        notes = []
        if not ok:
            notes.append(f"threshold exceeded ({actual:g} {op} {limit:g} {unit})")

        base_val = None
        delta_pct = None
        if baseline is not None:
            bm = find_metric(baseline, suite_id, subj, mname)
            if bm is not None:
                base_val = extract_numeric(bm, stat_key)
            if base_val is not None:
                if base_val > 0.0:
                    delta_pct = round(((actual - base_val) / base_val) * 100.0, 2)
                    if op == "<=" and delta_pct > reg_pct_limit:
                        ok = False
                        notes.append(f"regressed +{delta_pct:.1f}% vs baseline {base_val:g} (max +{reg_pct_limit:g}%)")
                    elif op == ">=" and delta_pct < -reg_pct_limit:
                        ok = False
                        notes.append(f"regressed {delta_pct:.1f}% vs baseline {base_val:g} (max -{reg_pct_limit:g}%)")
                elif base_val == 0.0 and op == "<=" and actual > 0.0:
                    delta_pct = None
                    ok = False
                    notes.append(f"regressed from zero baseline 0 to {actual:g} {unit}".strip())

        if "ENV WARNING:" in (metric.get("note") or ""):
            notes.append("env interference warning")

        if not ok:
            failed += 1
            reasons.append(f"{rid}: {'; '.join(notes)}")

        results.append({
            "id": rid,
            "suite_id": suite_id,
            "subject": subj,
            "metric": f"{mname}.{stat_key}",
            "unit": unit,
            "actual": round(actual, 6),
            "limit": limit,
            "op": op,
            "baseline": round(base_val, 6) if base_val is not None else None,
            "delta_pct": delta_pct,
            "status": "PASS" if ok else "FAIL",
            "note": "; ".join(notes),
        })

    if checked == 0:
        reasons.append("no threshold rules matched any measured metric in report")

    passed = (len(reasons) == 0 and failed == 0 and checked > 0)
    return {
        "passed": passed,
        "profile": profile,
        "quick_report": is_quick,
        "checked": checked,
        "failed": failed,
        "skipped": skipped,
        "interference_warnings": interference,
        "reasons": reasons,
        "results": results,
    }


def format_summary(verdict: dict) -> str:
    lines = [
        f"Performance regression gate [{verdict['profile']}]: "
        f"{'PASS' if verdict['passed'] else 'FAIL'} "
        f"(checked={verdict['checked']}, failed={verdict['failed']}, skipped={verdict['skipped']})",
    ]
    if verdict["interference_warnings"]:
        lines.append("Environment interference warnings:")
        for w in verdict["interference_warnings"]:
            lines.append(f"  - {w}")
    lines.append("")
    lines.append(f"{'Rule':<42} {'Actual':>12} {'Limit':>14} {'Status':<6} Note")
    lines.append("-" * 96)
    for r in verdict["results"]:
        if r["status"] == "SKIP":
            continue
        act = "n/a" if r["actual"] is None else f"{r['actual']:g} {r['unit']}".strip()
        lim = f"{r['op']} {r['limit']:g} {r['unit']}".strip()
        lines.append(f"{r['id']:<42} {act:>12} {lim:>14} {r['status']:<6} {r['note']}")
    if verdict["reasons"]:
        lines.append("")
        lines.append("Failure reasons:")
        for reason in verdict["reasons"]:
            lines.append(f"  - {reason}")
    return "\n".join(lines)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--report", required=True, type=pathlib.Path, help="benchmark report JSON to evaluate")
    ap.add_argument("--thresholds", type=pathlib.Path, default=DEFAULT_THRESHOLDS,
                    help="thresholds JSON (default: specs/perf-thresholds-1.0.json)")
    ap.add_argument("--profile", default="release", choices=("release", "ci"),
                    help="threshold profile: strict 'release' or looser 'ci'")
    ap.add_argument("--baseline", type=pathlib.Path, default=None,
                    help="optional prior benchmark report JSON for relative regression comparison")
    ap.add_argument("--max-regression-pct", type=float, default=None,
                    help="maximum allowed percentage regression vs --baseline (default from thresholds file)")
    ap.add_argument("--require-all", action="store_true",
                    help="fail if any threshold rule is missing or not_measured in the report")
    ap.add_argument("--allow-quick", action="store_true",
                    help="permit --quick reports under the release profile")
    ap.add_argument("--json-out", type=pathlib.Path, default=None,
                    help="optional path to write machine-readable verdict JSON")
    args = ap.parse_args(argv)

    try:
        report = json.loads(args.report.read_text(encoding="utf-8"))
        thresholds = json.loads(args.thresholds.read_text(encoding="utf-8"))
        baseline = json.loads(args.baseline.read_text(encoding="utf-8")) if args.baseline is not None else None
        verdict = evaluate(
            report,
            thresholds,
            profile=args.profile,
            baseline=baseline,
            max_regression_pct=args.max_regression_pct,
            require_all=args.require_all,
            allow_quick=args.allow_quick,
        )
    except (OSError, json.JSONDecodeError, RegressionGateError) as exc:
        print(f"check_regression: ERROR: {exc}", file=sys.stderr)
        return 2

    print(format_summary(verdict))
    if args.json_out is not None:
        args.json_out.parent.mkdir(parents=True, exist_ok=True)
        args.json_out.write_text(json.dumps(verdict, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return 0 if verdict["passed"] else 1


if __name__ == "__main__":
    sys.exit(main())
