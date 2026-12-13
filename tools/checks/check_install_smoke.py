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
        prefix / "share" / "doc" / "lunivect" / "TRADEMARK.md",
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
    elif mode == "shared":
        # Shared Lunivect::Lunivect consumers must not require Fontconfig dev files (PR #196 review).
        cmd.append("-DCMAKE_DISABLE_FIND_PACKAGE_Fontconfig=ON")
    run(cmd)
    run(["cmake", "--build", str(bdir)])
    exe = bdir / ("lnv_install_smoke.exe" if os.name == "nt" else "lnv_install_smoke")
    run([exe])


def run_negative_config_checks(prefix, cfg_path, work_dir, cache):
    """Verify LunivectConfig.cmake guards: SDL3 version mismatch & missing Fontconfig for static Text."""
    cfg_text = cfg_path.read_text(encoding="utf-8")
    extra_args = ["-G", "Ninja"]
    c_compiler = cache.get("CMAKE_C_COMPILER")
    if c_compiler:
        extra_args.append(f"-DCMAKE_C_COMPILER={c_compiler}")

    # 1. Pre-existing SDL3::SDL3-static with wrong version must FATAL_ERROR.
    if "find_dependency(SDL3 3.4.22 EXACT" in cfg_text and "if(ON)\n    if(NOT TARGET SDL3::SDL3-static)" in cfg_text.replace("\r\n", "\n"):
        src_dir = work_dir / "neg-sdl3-src"
        bld_dir = work_dir / "neg-sdl3-bld"
        src_dir.mkdir(parents=True, exist_ok=True)
        (src_dir / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.25)\n"
            "project(NegSdl3 LANGUAGES C)\n"
            "add_library(SDL3::SDL3-static STATIC IMPORTED)\n"
            "set_target_properties(SDL3::SDL3-static PROPERTIES VERSION \"3.2.0\")\n"
            "find_package(Lunivect CONFIG REQUIRED COMPONENTS Platform)\n",
            encoding="utf-8",
        )
        res = subprocess.run(
            ["cmake", "-S", str(src_dir), "-B", str(bld_dir), *extra_args, f"-DCMAKE_PREFIX_PATH={prefix}"],
            capture_output=True, text=True,
        )
        combined = res.stdout + res.stderr
        norm = " ".join(combined.split())
        if res.returncode == 0 or "3.4.22" not in norm or "Lunivect::Lunivect" not in norm:
            raise RuntimeError(
                f"expected SDL3 version mismatch to FATAL_ERROR mentioning 3.4.22 and Lunivect::Lunivect; "
                f"rc={res.returncode}\n{combined}"
            )
        print("install smoke: SDL3::SDL3-static version mismatch guard PASS")

    # 2. When built with Fontconfig (Linux), missing Fontconfig must fail static Text/App with helpful message.
    if "if(ON)\n    find_package(Fontconfig QUIET)" in cfg_text.replace("\r\n", "\n"):
        src_dir = work_dir / "neg-fc-src"
        bld_dir = work_dir / "neg-fc-bld"
        src_dir.mkdir(parents=True, exist_ok=True)
        (src_dir / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.25)\n"
            "project(NegFc LANGUAGES C)\n"
            "find_package(Lunivect CONFIG REQUIRED COMPONENTS App)\n",
            encoding="utf-8",
        )
        res = subprocess.run(
            [
                "cmake", "-S", str(src_dir), "-B", str(bld_dir),
                *extra_args,
                f"-DCMAKE_PREFIX_PATH={prefix}",
                "-DCMAKE_DISABLE_FIND_PACKAGE_Fontconfig=ON",
            ],
            capture_output=True, text=True,
        )
        combined = res.stdout + res.stderr
        norm = " ".join(combined.split())
        expected_msg = " ".join(
            "static Lunivect::Text needs fontconfig development files; install them or link Lunivect::Lunivect".split()
        )
        if res.returncode == 0 or expected_msg not in norm:
            raise RuntimeError(
                f"expected missing Fontconfig for static App to fail with '{expected_msg}'; "
                f"rc={res.returncode}\n{combined}"
            )
        print("install smoke: missing Fontconfig static Text/App guard PASS")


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

        # Negative config guards (SDL3 version mismatch, Linux Fontconfig missing for static Text).
        run_negative_config_checks(prefix, cfg, work_dir, cache)

        # Reproducible SDK release archive + SBOM + SHA256SUMS verification (T4S-SDK-01, ADR-0018 §4.2-4.3).
        sdk_out = work_dir / "sdk-archive"
        run([
            sys.executable,
            str(ROOT / "tools" / "sdk" / "package_sdk.py"),
            "--prefix", str(prefix),
            "--out", str(sdk_out),
            "--check-reproducible",
        ])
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
