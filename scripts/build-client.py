#!/usr/bin/env python3
"""Build the patched HoTClient64 client from the vendored wowdecomp source.

Usage:
    python3 scripts/build-client.py [--fresh] [--jobs N] [--target Wow]

Steps:
  1. Sync engine/HoT/AddonLab and the engine patch into ./wowdecomp (via install-engine.py).
  2. Configure CMake into ./wowdecomp/build/mac if it is not configured yet (or --fresh was passed).
  3. Build the `Wow` target, producing HoTClient64.app.

The build uses Apple clang and the Homebrew lld@22 linker, matching docs/BUILD.md.
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent


def client_candidates(source: Path, build_dir: Path) -> list[Path]:
    return [
        source / "bin" / "Mac-" / "HoTClient64.app",
        source / "bin" / "Mac-arm64" / "HoTClient64.app",
        build_dir / "bin" / "Mac-" / "HoTClient64.app",
        build_dir / "bin" / "Mac-arm64" / "HoTClient64.app",
        build_dir / "bin" / "HoTClient64.app",
    ]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--source", help="wowdecomp source directory (default: ./wowdecomp)")
    parser.add_argument("--build-dir", help="CMake build directory (default: <source>/build/mac)")
    parser.add_argument("--fresh", action="store_true", help="wipe the CMake cache and configure from scratch")
    parser.add_argument("--target", default="Wow", help="CMake target to build (default: Wow)")
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4, help="parallel build jobs")
    args = parser.parse_args()

    if sys.platform != "darwin":
        print("build-client: this helper is for macOS; see docs/BUILD.md for Linux/Windows build notes.", file=sys.stderr)
        return 1

    source = (Path(args.source).expanduser() if args.source else REPO / "wowdecomp").resolve()
    if not (source / "CMakeLists.txt").is_file():
        print(f"build-client: wowdecomp source not found at {source}", file=sys.stderr)
        return 1
    build_dir = (Path(args.build_dir).expanduser() if args.build_dir else source / "build" / "mac").resolve()

    # 1) Keep the vendored tree in sync with engine/ (idempotent).
    sync = subprocess.run([sys.executable, str(REPO / "scripts" / "install-engine.py"), str(source)])
    if sync.returncode != 0:
        return sync.returncode

    env = os.environ.copy()
    lld_bin = Path("/opt/homebrew/opt/lld@22/bin")
    if lld_bin.is_dir():
        env["PATH"] = f"{lld_bin}:{env.get('PATH', '')}"
    if not shutil.which("ld64.lld", path=env.get("PATH")):
        print(
            "build-client: ld64.lld not found. Install it with `brew install llvm@22` "
            "(or add it to PATH). See docs/BUILD.md.",
            file=sys.stderr,
        )
        return 1

    cc = "/usr/bin/clang" if Path("/usr/bin/clang").is_file() else "clang"
    cxx = "/usr/bin/clang++" if Path("/usr/bin/clang++").is_file() else "clang++"

    # 2) Configure CMake if needed.
    cache = build_dir / "CMakeCache.txt"
    if args.fresh and build_dir.exists():
        shutil.rmtree(build_dir)
    if args.fresh or not cache.is_file():
        configure = [
            "cmake",
            "-S", str(source),
            "-B", str(build_dir),
            "-G", "Unix Makefiles",
            "-DCMAKE_BUILD_TYPE=RelWithDebInfo",
            f"-DCMAKE_C_COMPILER={cc}",
            f"-DCMAKE_CXX_COMPILER={cxx}",
            "-DWOW_OUTPUT_OVERRIDE=HoTClient64",
            "-DWOWDECOMP_DISABLE_SIGNATURE_CHECKS=ON",
        ]
        print(f"build-client: configure {' '.join(configure)}", flush=True)
        result = subprocess.run(configure, env=env)
        if result.returncode != 0:
            return result.returncode

    # 3) Build.
    build = ["cmake", "--build", str(build_dir), "--target", args.target, "-j", str(args.jobs)]
    print(f"build-client: build {' '.join(build)}", flush=True)
    result = subprocess.run(build, env=env)
    if result.returncode != 0:
        return result.returncode

    for candidate in client_candidates(source, build_dir):
        if candidate.exists():
            print(f"build-client: built {candidate}")
            break
    else:
        print("build-client: build succeeded but HoTClient64.app was not found in the usual output paths.")
    print("build-client: verify with `python3 addontest.py info`")
    return 0


if __name__ == "__main__":
    sys.exit(main())
