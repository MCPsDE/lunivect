#!/usr/bin/env python3
"""Verify LNV_ENABLE_RENDER3D=OFF zero-linking & RENDER3D=ON counter-proof (RFC-0024, T6-R3D-01).

Checks:
  1. Linker map file (MSVC/lld-link /MAP, GNU ld -Wl,-Map, Apple ld64 -Wl,-map):
     - Default (OFF mode): asserts ZERO object files / symbols from lunivect_render3d,
       r3d_*.c, or lnv_r3d_*. Also asserts Core + GPU remain linked intact.
     - --expect-present (ON counter-proof): asserts Render3D objects and representative
       lnv_r3d_* symbols ARE present in the map (proving the guard catches Render3D when enabled).
  2. Exported symbol table (optional --binary):
     - Windows PE export directory (pure-Python parser): asserts zero lnv_r3d_* exports in OFF
       mode and presence of representative lnv_r3d_* exports in ON mode.
     - Linux (nm -D --defined-only) / macOS (nm -gU): same OFF/ON assertions.

SPDX-License-Identifier: MIT
"""
import argparse
import pathlib
import re
import struct
import subprocess
import sys


FORBIDDEN_RENDER3D_MAP_PATTERNS = [
    r"lunivect_render3d",
    r"r3d_core\.c",
    r"r3d_math\.c",
    r"r3d_mesh_mat\.c",
    r"r3d_frame\.c",
    r"r3d_ibl_csm\.c",
    r"r3d_post_particles\.c",
    r"\b_?lnv_r3d_create\b",
    r"\b_?lnv_r3d_mesh_create\b",
    r"\b_?lnv_r3d_material_create\b",
    r"\b_?lnv_r3d_begin\b",
    r"\b_?lnv_r3d_end\b",
    r"\b_?lnv_r3d_env_create_procedural_sky\b",
    r"\b_?lnv_r3d_particles_create\b",
    r"\b_?lnv_r3d_mat4_look_at\b",
]

EXPECTED_RENDER3D_ON_GROUPS = {
    "core":           [r"r3d_core", r"\b_?lnv_r3d_create\b", r"\b_?lnv_r3d_caps\b"],
    "math":           [r"r3d_math", r"\b_?lnv_r3d_mat4_look_at\b"],
    "mesh_mat":       [r"r3d_mesh_mat", r"\b_?lnv_r3d_mesh_create\b", r"\b_?lnv_r3d_material_create\b"],
    "frame":          [r"r3d_frame", r"\b_?lnv_r3d_begin\b", r"\b_?lnv_r3d_end\b"],
    "ibl_csm":        [r"r3d_ibl_csm", r"\b_?lnv_r3d_env_create_procedural_sky\b"],
    "post_particles": [r"r3d_post_particles", r"\b_?lnv_r3d_particles_create\b"],
}

EXPECTED_GPU_INTACT_PATTERNS = [
    r"\b_?lnv_gpu_device_create\b",
    r"\b_?lnv_context_create\b",
]

EXPECTED_RENDER3D_EXPORTS = [
    "lnv_r3d_create",
    "lnv_r3d_mesh_create",
    "lnv_r3d_material_create",
    "lnv_r3d_begin",
    "lnv_r3d_end",
    "lnv_r3d_env_create_procedural_sky",
    "lnv_r3d_particles_create",
    "lnv_r3d_mat4_look_at",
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
        for group, pats in EXPECTED_RENDER3D_ON_GROUPS.items():
            if not any(re.search(p, text) for p in pats):
                errors.append(f"counter-proof FAIL: expected Render3D group '{group}' not found in {label}")
    else:
        for pat in FORBIDDEN_RENDER3D_MAP_PATTERNS:
            m = re.search(pat, text)
            if m:
                errors.append(f"zero-link FAIL: forbidden Render3D pattern '{pat}' matched '{m.group(0)}' in {label}")
        for pat in EXPECTED_GPU_INTACT_PATTERNS:
            if not re.search(pat, text):
                errors.append(f"gpu-intact FAIL: expected GPU/Core symbol '{pat}' missing when RENDER3D=OFF in {label}")
    return errors


def check_exports_list(exports: list[str], expect_present: bool, label: str = "<binary>") -> list[str]:
    errors: list[str] = []
    if expect_present:
        for sym in EXPECTED_RENDER3D_EXPORTS:
            if sym not in exports:
                errors.append(f"counter-proof FAIL: expected export '{sym}' missing in {label}")
    else:
        r3d_exports = [s for s in exports if s.startswith("lnv_r3d_")]
        if r3d_exports:
            errors.append(
                f"zero-link FAIL: found {len(r3d_exports)} lnv_r3d_* exports in {label}: {r3d_exports[:5]}"
            )
        if "lnv_gpu_device_create" not in exports or "lnv_context_create" not in exports:
            errors.append(f"gpu-intact FAIL: lnv_gpu_device_create/lnv_context_create missing from {label} exports")
    return errors


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--map", type=pathlib.Path, required=True, help="Path to linker .map file")
    ap.add_argument("--binary", type=pathlib.Path, default=None, help="Optional shared library binary to inspect")
    ap.add_argument(
        "--expect-present",
        action="store_true",
        help="Counter-proof mode (LNV_ENABLE_RENDER3D=ON): verify Render3D symbols ARE present",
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

    mode = "RENDER3D=ON counter-proof" if args.expect_present else "RENDER3D=OFF zero-link (+ Core/GPU intact)"
    print(f"OK: {mode} passed ({args.map})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
