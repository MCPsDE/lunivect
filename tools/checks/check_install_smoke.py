#!/usr/bin/env python3
"""Out-of-tree installed SDK smoke check (T4S-SDK-01, ADR-0018, KI-024).

Installs a built Lunivect tree to a fresh temporary prefix, verifies the installed layout
(headers, CMake config, CLI tools, notices), and configures/builds/runs tests/install/ in
both static (module targets + private lunivect-deps closure) and shared (Lunivect::Lunivect)
modes outside the source and build trees.

Usage:
  python tools/checks/check_install_smoke.py --build-dir build/win-msvc-release [--require-shared]
SPDX-License-Identifier: MIT
"""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
SMOKE_SRC = ROOT / "tests" / "install"


def run(cmd, cwd=None, env=None):
    print("+", " ".join(str(c) for c in cmd), flush=True)
    res = subprocess.run([str(c) for c in cmd], cwd=cwd, env=env)
    if res.returncode != 0:
        raise RuntimeError(f"command failed ({res.returncode}): {' '.join(str(c) for c in cmd)}")


def read_cmake_cache(build_dir):
    cache = {}
    p = build_dir / "CMakeCache.txt"
    if not p.is_file():
        return cache
    for line in p.read_text(encoding="utf-8", errors="replace").splitlines():
        if not line or line.startswith(("#", "//")) or "=" not in line:
            continue
        lhs, val = line.split("=", 1)
        key = lhs.split(":", 1)[0]
        cache[key] = val
    return cache


def verify_installed_files(prefix):
    exe = ".exe" if os.name == "nt" else ""
    required = [
        prefix / "include" / "lunivect" / "core.h",
        prefix / "include" / "lunivect.h",
        prefix / "bin" / f"layoutc{exe}",
        prefix / "bin" / f"lnvl-ls{exe}",
        prefix / "share" / "doc" / "lunivect" / "LICENSE",
        prefix / "share" / "doc" / "lunivect" / "THIRD_PARTY_NOTICES.txt",
    ]
    missing = [str(p.relative_to(prefix)) for p in required if not p.is_file()]
    # CMake config lives under lib/ or lib64/ depending on GNUInstallDirs.
    cfg = list(prefix.glob("lib*/cmake/Lunivect/LunivectConfig.cmake"))
    if not cfg:
        missing.append("lib*/cmake/Lunivect/LunivectConfig.cmake")
    if missing:
        raise RuntimeError(f"installed prefix missing expected files: {', '.join(missing)}")
    return cfg[0], prefix / "bin" / f"layoutc{exe}"


def run_consumer(mode, prefix, work_dir, cache, build_type):
    bdir = work_dir / f"consumer-{mode}"
    cmd = [
        "cmake",
        "-S", str(SMOKE_SRC),
        "-B", str(bdir),
        "-G", "Ninja",
        f"-DCMAKE_BUILD_TYPE={build_type}",
        f"-DCMAKE_PREFIX_PATH={prefix}",
        f"-DLNV_SMOKE_MODE={mode}",
    ]
    c_compiler = cache.get("CMAKE_C_COMPILER")
    if c_compiler:
        cmd.append(f"-DCMAKE_C_COMPILER={c_compiler}")
    if mode == "static":
        cxx_compiler = cache.get("CMAKE_CXX_COMPILER")
        if cxx_compiler:
            cmd.append(f"-DCMAKE_CXX_COMPILER={cxx_compiler}")
    run(cmd)
    run(["cmake", "--build", str(bdir)])
    exe = bdir / ("lnv_install_smoke.exe" if os.name == "nt" else "lnv_install_smoke")
    run([exe])


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--build-dir", required=True, type=pathlib.Path, help="existing Lunivect build directory")
    ap.add_argument("--require-shared", action="store_true",
                    help="fail if the installed prefix does not include Lunivect::Lunivect shared library")
    ap.add_argument("--work-dir", type=pathlib.Path, default=None,
                    help="optional persistent working directory (default: temporary directory)")
    args = ap.parse_args(argv)

    build_dir = args.build_dir.resolve()
    cache = read_cmake_cache(build_dir)
    build_type = cache.get("CMAKE_BUILD_TYPE") or "Release"
    has_shared = cache.get("LNV_BUILD_SHARED", "OFF").upper() in ("ON", "TRUE", "1")
    if args.require_shared and not has_shared:
        print("install smoke: error: --require-shared set, but LNV_BUILD_SHARED is OFF in build dir",
              file=sys.stderr)
        return 1

    tmp_ctx = None
    if args.work_dir is not None:
        work_dir = args.work_dir.resolve()
        if work_dir.exists():
            shutil.rmtree(work_dir)
        work_dir.mkdir(parents=True, exist_ok=True)
    else:
        tmp_ctx = tempfile.TemporaryDirectory(prefix="lnv_install_smoke_")
        work_dir = pathlib.Path(tmp_ctx.name)

    try:
        prefix = work_dir / "prefix"
        run(["cmake", "--install", str(build_dir), "--prefix", str(prefix)])
        cfg, layoutc = verify_installed_files(prefix)
        print(f"install smoke: verified installed SDK prefix ({cfg.relative_to(prefix)})")

        # Verify installed CLI tool runs standalone from prefix/bin.
        res = subprocess.run([str(layoutc), "--version"], capture_output=True, text=True)
        if res.returncode != 0:
            raise RuntimeError(f"installed layoutc --version failed ({res.returncode}): {res.stderr}")
        sample_lnvl = work_dir / "sample.lnvl"
        sample_lnvl.write_text('--! lnvl 1\n{ Column; { Text; text = "ok"; }; }\n', encoding="utf-8")
        res = subprocess.run([str(layoutc), "check", str(sample_lnvl)], capture_output=True, text=True)
        if res.returncode != 0:
            raise RuntimeError(f"installed layoutc check failed ({res.returncode}): {res.stdout}{res.stderr}")
        print(f"install smoke: installed layoutc PASS ({res.stdout.strip() or 'ok'})")

        # Out-of-tree static consumption (verifies KI-024 + all lunivect-deps closure).
        run_consumer("static", prefix, work_dir, cache, build_type)

        # Out-of-tree shared consumption (Lunivect::Lunivect).
        if has_shared:
            run_consumer("shared", prefix, work_dir, cache, build_type)
        else:
            print("install smoke: LNV_BUILD_SHARED=OFF in build dir; skipping shared mode")
    except RuntimeError as e:
        print(f"install smoke: ERROR: {e}", file=sys.stderr)
        return 1
    finally:
        if tmp_ctx is not None:
            tmp_ctx.cleanup()

    print("install smoke: ALL CHECKS PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
