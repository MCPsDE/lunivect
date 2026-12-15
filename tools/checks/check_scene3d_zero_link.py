#!/usr/bin/env python3
"""Verify LNV_ENABLE_SCENE3D=OFF zero-linking & SCENE3D=ON counter-proof (RFC-0024 §3, T6-S3D-01).

Checks:
  1. Linker map file (MSVC/lld-link /MAP, GNU ld -Wl,-Map, Apple ld64 -Wl,-map):
     - Default (OFF mode): asserts ZERO object files / symbols from lunivect_scene3d,
       scene3d.c, s3d_anim.c, or lnv_s3d_*. Also asserts Core + GPU remain linked intact.
     - --expect-present (ON counter-proof): asserts Scene3D objects and representative
       lnv_s3d_* symbols ARE present in the map.
  2. Exported symbol table (optional --binary):
     - Windows PE export directory (pure-Python parser): asserts zero lnv_s3d_* exports in OFF
       mode and presence of representative lnv_s3d_* exports in ON mode.
     - Linux (nm -D --defined-only) / macOS (nm -gU): same OFF/ON assertions.

SPDX-License-Identifier: MIT
"""
import argparse
import pathlib
import re
import struct
import subprocess
import sys


FORBIDDEN_SCENE3D_MAP_PATTERNS = [
    r"lunivect_scene3d",
    r"scene3d\.c",
    r"s3d_anim\.c",
    r"\b_?lnv_s3d_create\b",
    r"\b_?lnv_s3d_node_create\b",
    r"\b_?lnv_s3d_skin_create\b",
    r"\b_?lnv_s3d_clip_create\b",
    r"\b_?lnv_s3d_update\b",
    r"\b_?lnv_s3d_render\b",
    r"\b_?lnv_s3d_submit\b",
    r"\b_?lnv_s3d_asset_destroy\b",
]

EXPECTED_SCENE3D_ON_GROUPS = {
    "core": [r"scene3d\.c", r"\b_?lnv_s3d_create\b", r"\b_?lnv_s3d_node_create\b"],
    "anim": [r"s3d_anim\.c", r"\b_?lnv_s3d_clip_create\b", r"\b_?lnv_s3d_update\b"],
}

EXPECTED_CORE_INTACT_PATTERNS = [
    r"\b_?lnv_gpu_device_create\b",
    r"\b_?lnv_context_create\b",
]

EXPECTED_SCENE3D_EXPORTS = [
    "lnv_s3d_create",
    "lnv_s3d_node_create",
    "lnv_s3d_skin_create",
    "lnv_s3d_clip_create",
    "lnv_s3d_update",
    "lnv_s3d_render",
    "lnv_s3d_submit",
    "lnv_s3d_asset_destroy",
]


def parse_pe_exports(path: pathlib.Path) -> list[str]:
    """Minimal pure-Python PE32/PE32+ export symbol name extractor (zero external tools)."""
    data = path.read_bytes()
    if len(data) < 0x40 or data[0:2] != b"MZ":
        return []
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    if pe_off + 24 > len(data) or data[pe_off : pe_off + 4] != b"PE\x00\x00":
        return []
    num_sec = struct.unpack_from("<H", data, pe_off + 6)[0]
    opt_sz = struct.unpack_from("<H", data, pe_off + 20)[0]
    opt_off = pe_off + 24
    magic = struct.unpack_from("<H", data, opt_off)[0]
    dd_off = opt_off + (112 if magic == 0x20B else 96)
    if dd_off + 8 > len(data):
        return []
    exp_rva, exp_sz = struct.unpack_from("<II", data, dd_off)
    if exp_rva == 0 or exp_sz == 0:
        return []

    sec_off = opt_off + opt_sz
    sections = []
    for i in range(num_sec):
        s = sec_off + i * 40
        if s + 40 > len(data):
            break
        vsz, va, rsz, ra = struct.unpack_from("<IIII", data, s + 8)
        sections.append((va, max(vsz, rsz), ra))

    def rva_to_off(rva: int):
        for va, span, ra in sections:
            if va <= rva < va + span:
                return ra + (rva - va)
        return None

    off = rva_to_off(exp_rva)
    if off is None or off + 40 > len(data):
        return []
    num_names = struct.unpack_from("<I", data, off + 24)[0]
    names_rva = struct.unpack_from("<I", data, off + 32)[0]
    names_off = rva_to_off(names_rva)
    if names_off is None:
        return []
    names = []
    for i in range(num_names):
        pos = names_off + i * 4
        if pos + 4 > len(data):
            break
        nrva = struct.unpack_from("<I", data, pos)[0]
        noff = rva_to_off(nrva)
        if noff is None:
            continue
        end = data.find(b"\x00", noff)
        if end != -1:
            names.append(data[noff:end].decode("ascii", errors="replace"))
    return names


def list_binary_exports(binary: pathlib.Path, errors: list[str]) -> list[str]:
    if not binary.is_file():
        errors.append(f"binary not found: {binary}")
        return []
    if sys.platform == "win32":
        return parse_pe_exports(binary)
    cmd = ["nm", "-gU", str(binary)] if sys.platform == "darwin" else ["nm", "-D", "--defined-only", str(binary)]
    res = subprocess.run(cmd, capture_output=True, text=True, check=False)
    if res.returncode != 0:
        errors.append(f"{' '.join(cmd)} failed: {res.stderr.strip()}")
        return []
    out = []
    for line in res.stdout.splitlines():
        parts = line.strip().split()
        if not parts:
            continue
        sym = parts[-1]
        if sym.startswith("_"):
            sym = sym[1:]
        if "@@" in sym:
            sym = sym.split("@@", 1)[0]
        out.append(sym)
    return out


def check_map_text(text: str, expect_present: bool, label: str = "<map>") -> list[str]:
    errors: list[str] = []
    if expect_present:
        for group, pats in EXPECTED_SCENE3D_ON_GROUPS.items():
            if not any(re.search(p, text) for p in pats):
                errors.append(f"counter-proof FAIL: expected Scene3D group '{group}' not found in {label}")
    else:
        for pat in FORBIDDEN_SCENE3D_MAP_PATTERNS:
            m = re.search(pat, text)
            if m:
                errors.append(f"zero-link FAIL: forbidden Scene3D pattern '{pat}' matched '{m.group(0)}' in {label}")
        for pat in EXPECTED_CORE_INTACT_PATTERNS:
            if not re.search(pat, text):
                errors.append(f"core-intact FAIL: expected Core/GPU symbol '{pat}' missing when SCENE3D=OFF in {label}")
    return errors


def check_exports_list(exports: list[str], expect_present: bool, label: str = "<binary>") -> list[str]:
    errors: list[str] = []
    if expect_present:
        for sym in EXPECTED_SCENE3D_EXPORTS:
            if sym not in exports:
                errors.append(f"counter-proof FAIL: expected export '{sym}' missing in {label}")
    else:
        s3d_exports = [s for s in exports if s.startswith("lnv_s3d_")]
        if s3d_exports:
            errors.append(
                f"zero-link FAIL: found {len(s3d_exports)} lnv_s3d_* exports in {label}: {s3d_exports[:5]}"
            )
        if "lnv_gpu_device_create" not in exports or "lnv_context_create" not in exports:
            errors.append(f"core-intact FAIL: lnv_gpu_device_create/lnv_context_create missing from {label} exports")
    return errors


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--map", type=pathlib.Path, required=True, help="Path to linker .map file")
    ap.add_argument("--binary", type=pathlib.Path, default=None, help="Optional shared library binary to inspect")
    ap.add_argument(
        "--expect-present",
        action="store_true",
        help="Counter-proof mode (LNV_ENABLE_SCENE3D=ON): verify Scene3D symbols ARE present",
    )
    args = ap.parse_args(argv)

    if not args.map.is_file():
        print(f"FAIL: linker map not found: {args.map}", file=sys.stderr)
        return 2

    text = args.map.read_text(encoding="utf-8", errors="replace")
    errors = check_map_text(text, args.expect_present, str(args.map))

    if args.binary is not None:
        exports = list_binary_exports(args.binary, errors)
        if not errors:
            errors.extend(check_exports_list(exports, args.expect_present, str(args.binary)))

    if errors:
        for e in errors:
            print(f"FAIL: {e}", file=sys.stderr)
        return 1

    mode = "SCENE3D=ON counter-proof" if args.expect_present else "SCENE3D=OFF zero-link (+ Core/GPU intact)"
    print(f"OK: {mode} passed ({args.map})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
