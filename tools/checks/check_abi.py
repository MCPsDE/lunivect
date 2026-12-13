#!/usr/bin/env python3
"""Lunivect 1.0 C ABI gate (T4S-ABI-01, ADR-0018 §2.3, RFC-0021 §4).

Derives the 1.0 stable C ABI baseline directly from the metagen-generated
`schemas/api.schema.json` (single source of truth; no second C header parser)
and enforces:
  1. No `@stability stable` exported function is deleted or moved across headers.
  2. No `@stability stable` function signature is altered.
  3. No `@stability stable` constant/enum/flag value is deleted or altered.
  4. Zero `@stability stable` functions reference any `@stability experimental` type.
  5. Purely additive new `stable` functions/constants and any `experimental` changes are allowed.

Usage:
  python tools/checks/check_abi.py --check [--root DIR]
  python tools/checks/check_abi.py --export-baseline [--root DIR]
  python tools/checks/check_abi.py --update-additive [--root DIR]

SPDX-License-Identifier: MIT
"""
import argparse
import json
import pathlib
import re
import sys

SCHEMA_VERSION = 1
BASELINE_VERSION = "1.0.0"


def derive_from_api_schema(api_schema):
    """Extract the stable ABI surface + experimental type set from schemas/api.schema.json."""
    modules = api_schema.get("x-modules")
    if not isinstance(modules, dict):
        raise ValueError("schemas/api.schema.json missing 'x-modules' object")

    stable_functions = {}
    stable_constants = {}
    experimental_types = set()

    for _mod, info in sorted(modules.items()):
        for fn in info.get("functions", []):
            st = fn.get("stability")
            if st == "stable":
                name = fn["name"]
                if name in stable_functions:
                    raise ValueError(f"duplicate stable function in api.schema.json: {name}")
                stable_functions[name] = {
                    "header": fn["header"],
                    "signature": fn["signature"],
                }
        for c in info.get("constants", []):
            if c.get("stability") == "stable":
                cname = c["name"]
                if cname in stable_constants and stable_constants[cname]["value"] != c["value"]:
                    raise ValueError(f"conflicting stable constant '{cname}' in api.schema.json")
                stable_constants[cname] = {
                    "header": c["header"],
                    "value": c["value"],
                }
        for t in info.get("types", []):
            if t.get("stability") == "experimental":
                experimental_types.add(t["name"])

    return {
        "schema_version": SCHEMA_VERSION,
        "baseline_version": BASELINE_VERSION,
        "source": "schemas/api.schema.json",
        "stable_functions": {k: stable_functions[k] for k in sorted(stable_functions)},
        "stable_constants": {k: stable_constants[k] for k in sorted(stable_constants)},
        "experimental_types": sorted(experimental_types),
    }


def check_abi(baseline, current):
    """Compare current derived ABI snapshot against frozen baseline; return list of violations."""
    errors = []
    base_fns = baseline.get("stable_functions", {})
    curr_fns = current.get("stable_functions", {})

    for name, bfn in sorted(base_fns.items()):
        cfn = curr_fns.get(name)
        if cfn is None:
            errors.append(f"ABI break: stable function '{name}' ({bfn['header']}) was deleted or demoted")
            continue
        if cfn.get("header") != bfn.get("header"):
            errors.append(
                f"ABI break: stable function '{name}' moved from {bfn['header']} to {cfn.get('header')}"
            )
        if cfn.get("signature") != bfn.get("signature"):
            errors.append(
                f"ABI break: stable function '{name}' signature changed:\n"
                f"    baseline: {bfn['signature']}\n"
                f"    current:  {cfn.get('signature')}"
            )

    base_consts = baseline.get("stable_constants", {})
    curr_consts = current.get("stable_constants", {})
    for cname, bc in sorted(base_consts.items()):
        cc = curr_consts.get(cname)
        if cc is None:
            errors.append(f"ABI break: stable constant '{cname}' ({bc['header']}) was deleted or demoted")
            continue
        if cc.get("value") != bc.get("value"):
            errors.append(
                f"ABI break: stable constant '{cname}' value changed from {bc['value']!r} to {cc.get('value')!r}"
            )

    # RFC-0021 §4.5: zero back-references from any current stable function to any experimental type.
    exp_types = sorted(set(current.get("experimental_types", [])))
    if exp_types:
        exp_pat = re.compile(r"\b(" + "|".join(re.escape(t) for t in exp_types) + r")\b")
        for name, cfn in sorted(curr_fns.items()):
            m = exp_pat.search(cfn.get("signature", ""))
            if m:
                errors.append(
                    f"ABI break: stable function '{name}' ({cfn.get('header')}) references "
                    f"experimental type '{m.group(1)}'"
                )

    return errors


def check_repo_abi(root):
    """Entry point called by check_repo.py. Skips silently only when baseline does not exist yet."""
    root = pathlib.Path(root)
    baseline_path = root / "specs" / "abi-1.0.json"
    schema_path = root / "schemas" / "api.schema.json"
    if not baseline_path.is_file():
        return []
    if not schema_path.is_file():
        return ["specs/abi-1.0.json exists but schemas/api.schema.json is missing"]
    try:
        baseline = json.loads(baseline_path.read_text(encoding="utf-8"))
        api_schema = json.loads(schema_path.read_text(encoding="utf-8"))
        current = derive_from_api_schema(api_schema)
    except (OSError, ValueError, KeyError) as exc:
        return [f"ABI check failed to load inputs: {exc}"]
    return check_abi(baseline, current)


def write_baseline(path, snapshot):
    path.parent.mkdir(parents=True, exist_ok=True)
    text = json.dumps(snapshot, indent=2, ensure_ascii=False) + "\n"
    path.write_bytes(text.encode("utf-8"))


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--root", default=str(pathlib.Path(__file__).resolve().parents[2]))
    mode = ap.add_mutually_exclusive_group(required=True)
    mode.add_argument("--check", action="store_true", help="Verify schemas/api.schema.json against specs/abi-1.0.json")
    mode.add_argument("--export-baseline", action="store_true", help="Write fresh specs/abi-1.0.json from schemas/api.schema.json")
    mode.add_argument("--update-additive", action="store_true", help="Verify zero breaking changes and append new stable items")
    args = ap.parse_args(argv)

    root = pathlib.Path(args.root)
    schema_path = root / "schemas" / "api.schema.json"
    baseline_path = root / "specs" / "abi-1.0.json"

    api_schema = json.loads(schema_path.read_text(encoding="utf-8"))
    current = derive_from_api_schema(api_schema)

    if args.export_baseline:
        errs = check_abi({"stable_functions": {}, "stable_constants": {}}, current)
        if errs:
            print("ABI export FAILED:")
            for e in errs:
                print("  " + e)
            return 1
        write_baseline(baseline_path, current)
        print(
            f"check_abi: wrote {baseline_path} "
            f"({len(current['stable_functions'])} stable functions, "
            f"{len(current['stable_constants'])} stable constants, "
            f"{len(current['experimental_types'])} experimental types)"
        )
        return 0

    if not baseline_path.is_file():
        print(f"check_abi: missing baseline {baseline_path}", file=sys.stderr)
        return 1
    baseline = json.loads(baseline_path.read_text(encoding="utf-8"))
    errs = check_abi(baseline, current)
    if errs:
        print("ABI check FAILED:")
        for e in errs:
            print("  " + e)
        return 1

    if args.update_additive:
        added_fns = len(current["stable_functions"]) - len(baseline.get("stable_functions", {}))
        added_consts = len(current["stable_constants"]) - len(baseline.get("stable_constants", {}))
        write_baseline(baseline_path, current)
        print(
            f"check_abi: updated {baseline_path} additively "
            f"(+{added_fns} functions, +{added_consts} constants)"
        )
        return 0

    print(
        f"ABI check passed: {len(baseline['stable_functions'])} baseline functions, "
        f"{len(baseline['stable_constants'])} baseline constants, "
        f"{len(current['experimental_types'])} experimental types (0 back-references)."
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
