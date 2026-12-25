#!/usr/bin/env python3
"""Install the AddonLab engine integration into a wowdecomp checkout.

Usage:
    python3 scripts/install-engine.py [WOWDECOMP_DIR] [--dry-run] [--force]

What it does:
  1. Copies engine/HoT/AddonLab/{AddonLab.h,AddonLab.cpp} into <wowdecomp>/HoT/AddonLab/.
  2. Applies engine/wowdecomp-addonlab.patch to the 6 engine files it touches:
       - WoW/Source/Client.cpp
       - WoW/Source/Ui/GameUI.cpp
       - Engine/Source/FrameScript/FrameScript.cpp
       - Engine/Source/Base/Status.cpp
       - Engine/Source/Scrn/Scrn.h
       - Engine/Source/Scrn/Layer.cpp

The script is idempotent: running it twice is a no-op unless --force is passed.
It never commits or modifies anything in wowdecomp other than the files above.
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
ENGINE = REPO / "engine"
PATCH = ENGINE / "wowdecomp-addonlab.patch"
ADDONLAB_FILES = ["AddonLab.h", "AddonLab.cpp"]


def find_wowdecomp(explicit: str | None) -> Path:
    if explicit:
        path = Path(explicit).expanduser().resolve()
        if not path.is_dir():
            sys.exit(f"install-engine: wowdecomp directory not found: {path}")
        return path

    candidates = []
    if os.environ.get("WOWDECOMP_DIR"):
        candidates.append(Path(os.environ["WOWDECOMP_DIR"]).expanduser())
    candidates += [REPO / "wowdecomp", REPO.parent / "wowdecomp", Path.home() / "wowdecomp"]

    for candidate in candidates:
        if (candidate / "CMakeLists.txt").is_file() and (candidate / "WoW" / "Source" / "Client.cpp").is_file():
            return candidate.resolve()

    sys.exit(
        "install-engine: wowdecomp checkout not found.\n"
        "  The vendored source should be at ./wowdecomp (or pass its path explicitly / set WOWDECOMP_DIR)."
    )


def run(cmd: list[str], cwd: Path) -> subprocess.CompletedProcess[str]:
    return subprocess.run(cmd, cwd=str(cwd), text=True, capture_output=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("wowdecomp", nargs="?", help="path to your wowdecomp checkout")
    parser.add_argument("--dry-run", action="store_true", help="show what would change, change nothing")
    parser.add_argument("--force", action="store_true", help="overwrite copied files even if unchanged")
    args = parser.parse_args()

    wow = find_wowdecomp(args.wowdecomp)
    print(f"install-engine: wowdecomp = {wow}")

    # 1) Copy the new HoT/AddonLab sources.
    src_dir = ENGINE / "HoT" / "AddonLab"
    dst_dir = wow / "HoT" / "AddonLab"
    copies: list[tuple[Path, Path]] = [(src_dir / name, dst_dir / name) for name in ADDONLAB_FILES]

    # 2) Check / apply the patch for the existing engine files.
    has_git = (wow / ".git").exists()
    patch_applied = False
    patch_can_apply = False

    if has_git:
        patch_applied = run(["git", "apply", "--reverse", "--check", str(PATCH)], wow).returncode == 0
        patch_can_apply = run(["git", "apply", "--check", str(PATCH)], wow).returncode == 0
    else:
        # Without git metadata (the vendored source has no .git) use `patch`.
        # -N (--forward) keeps an already-applied patch from being reverse-applied.
        patch_applied = run(
            ["patch", "-p1", "-R", "--dry-run", "-N", "-i", str(PATCH)], wow
        ).returncode == 0
        patch_can_apply = run(
            ["patch", "-p1", "--dry-run", "-N", "-i", str(PATCH)], wow
        ).returncode == 0

    if args.dry_run:
        for src, dst in copies:
            if dst.exists() and dst.read_bytes() == src.read_bytes() and not args.force:
                state = "unchanged"
            else:
                state = "overwrite" if dst.exists() else "create"
            print(f"  [dry-run] {state} {dst.relative_to(wow)}")
        if patch_applied:
            print("  [dry-run] engine patch already applied")
        elif patch_can_apply:
            print("  [dry-run] apply engine/wowdecomp-addonlab.patch")
        else:
            print("  [dry-run] WARNING: patch does not apply cleanly (maybe a different wowdecomp revision)")
        return 0

    dst_dir.mkdir(parents=True, exist_ok=True)
    for src, dst in copies:
        same = dst.exists() and dst.read_bytes() == src.read_bytes()
        if same and not args.force:
            print(f"  unchanged {dst.relative_to(wow)}")
        else:
            shutil.copy2(src, dst)
            print(f"  copied    {dst.relative_to(wow)}")

    if patch_applied:
        print("  engine patch already applied")
    elif has_git:
        if not patch_can_apply:
            print(
                "install-engine: ERROR: engine/wowdecomp-addonlab.patch does not apply cleanly.\n"
                "  Your wowdecomp checkout is probably a different revision than the one this\n"
                "  patch was made against (commit 572c874). Resolve the 6 files manually or\n"
                "  rebase the patch with `git apply --3way`.",
                file=sys.stderr,
            )
            return 1
        result = run(["git", "apply", str(PATCH)], wow)
        if result.returncode != 0:
            print(result.stderr, file=sys.stderr)
            return 1
        print("  applied   engine/wowdecomp-addonlab.patch")
    else:
        if not patch_can_apply:
            print("install-engine: ERROR: patch does not apply cleanly (no .git folder, cannot use git apply).", file=sys.stderr)
            return 1
        result = run(["patch", "-p1", "-N", "-i", str(PATCH)], wow)
        if result.returncode != 0:
            print(result.stdout + result.stderr, file=sys.stderr)
            return 1
        print("  applied   engine/wowdecomp-addonlab.patch")

    print("install-engine: done. Rebuild the Wow target, then run: python3 addontest.py info")
    return 0


if __name__ == "__main__":
    sys.exit(main())
