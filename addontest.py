#!/usr/bin/env python3
"""Offline add-on test runner for the wowdecomp / HoT client.

Boots the client straight into the game UI (-addonlab, no server, no glue screens), loads a
user add-on from an isolated workspace, runs a Lua test script against the real game Lua state
and returns the JSON report, screenshots and exit status.

Examples:
  python3 addontest.py info
  python3 addontest.py run --addon examples/TestAddon --script examples/test_addon.lua
  python3 addontest.py run --addon /path/to/MyAddon - <<'LUA'
      local f = CreateFrame("Button", "MyBtn", UIParent)
      f:SetPoint("CENTER"); f:SetSize(120, 40)
      f:SetScript("OnClick", function() lab_log("CLICKED!") end)
      lab_after(10, function() lab_click(f) end)
      lab_after(25, function() lab_screenshot("after_click") end)
  LUA

Path resolution:
  client  --client PATH > ADDONTEST_CLIENT > candidates under WOWDECOMP_DIR / ./wowdecomp / ../wowdecomp (source is vendored in ./wowdecomp)
  data    --data DIR    > WOW_DATA_DIR      > ./data / ./Wotlk/data / ../Wotlk/data / ~/Desktop/Wotlk/data / ~/Wotlk/data
"""

import argparse
import json
import os
import shutil
import signal
import subprocess
import sys
import tarfile
import time
from pathlib import Path

REPO = Path(__file__).resolve().parent
DEFAULT_WORKSPACE = REPO / "lab" / "run"


def _wowdecomp_roots() -> list[Path]:
    roots: list[Path] = []
    env = os.environ.get("WOWDECOMP_DIR")
    if env:
        roots.append(Path(env).expanduser())
    roots += [
        REPO / "wowdecomp",
        REPO.parent / "wowdecomp",
        Path.cwd() / "wowdecomp",
        Path.home() / "wowdecomp",
    ]
    seen: set[Path] = set()
    unique: list[Path] = []
    for root in roots:
        key = root.resolve() if root.exists() else root
        if key not in seen:
            seen.add(key)
            unique.append(root)
    return unique


CLIENT_RELATIVE_CANDIDATES = [
    Path("bin") / "Mac-" / "HoTClient64.app",
    Path("bin") / "Mac-arm64" / "HoTClient64.app",
    Path("bin") / "Mac-x86_64" / "HoTClient64.app",
    Path("bin") / "Mac" / "HoTClient64.app",
    Path("bin") / "Linux" / "HoTClient64",
    Path("bin") / "Linux" / "Wow64",
    Path("bin") / "Win" / "Wow64.exe",
    Path("bin") / "Win" / "WowClient64.exe",
    Path("build") / "mac" / "bin" / "Mac-arm64" / "HoTClient64.app",
    Path("build") / "mac" / "bin" / "Mac" / "HoTClient64.app",
    Path("build") / "mac" / "bin" / "Mac-" / "HoTClient64.app",
]


def client_candidates() -> list[Path]:
    candidates: list[Path] = [
        REPO / "HoTClient64" / "HoTClient64.app",
        REPO / "HoTClient64.app",
        REPO / "HoTClient64",
    ]
    for root in _wowdecomp_roots():
        for rel in CLIENT_RELATIVE_CANDIDATES:
            candidates.append(root / rel)
    return candidates


def _data_candidates() -> list[Path]:
    candidates: list[Path] = []
    for key in ("WOW_DATA_DIR", "WOTLK_DATA", "WOW_DATA"):
        value = os.environ.get(key)
        if value:
            candidates.append(Path(value).expanduser())
    candidates += [
        REPO / "data",
        REPO / "Wotlk" / "data",
        REPO.parent / "Wotlk" / "data",
        REPO.parent.parent / "Wotlk" / "data",
        Path.home() / "Desktop" / "Wotlk" / "data",
        Path.home() / "Wotlk" / "data",
    ]
    return candidates


def default_data() -> Path:
    candidates = _data_candidates()
    for candidate in candidates:
        if candidate.is_dir():
            return candidate.resolve()
    return candidates[-1]

CONFIG_WTF = """SET locale "enUS"
SET hwDetect "0"
SET gxRefresh "60"
SET gxMultisample "0"
SET gxMultisampleQuality "0.000000"
SET gxFixLag "0"
SET gxVSync "0"
SET gxWindow "1"
SET gxMaximize "0"
SET gxResolution "{width}x{height}"
SET videoOptionsVersion "3"
SET movie "0"
SET gxCursor "1"
SET farclip "400"
SET groundEffectDensity "16"
SET groundEffectDist "70"
SET shadowLevel "0"
SET projectedTextures "1"
SET specular "0"
SET weatherDensity "0"
SET textureFilteringMode "3"
SET Sound_MasterVolume "0"
SET Sound_MusicVolume "0"
SET Sound_AmbienceVolume "0"
SET Sound_SFXVolume "0"
SET Sound_ZoneMusicNoDelay "1"
SET Sound_EnablePetSounds "0"
SET Sound_EnableErrorSpeech "0"
SET Sound_OutputDriverName "System Default"
SET Sound_NumChannels "16"
SET portal "en"
SET realmList "127.0.0.1"
SET realmName "TestRealm"
SET accounttype "LK"
SET readTOS "1"
SET readEULA "1"
SET screenshotQuality "10"
SET uiScale "1"
SET useUiScale "1"
SET checkAddonVersion "1"
SET scriptErrors "1"
SET MouseSpeed "1"
SET lastCharacterIndex "0"
"""

LAUNCHER_JSON = '{"manifestUrl":"http://127.0.0.1:1/manifest.json","patchBaseUrl":"http://127.0.0.1:1"}\n'

AUTO_SCRIPT = """lab_log("AddonLab auto test")
local n = GetNumAddOns and GetNumAddOns() or 0
lab_log("addon folders: " .. n)
for i = 1, n do
    local name = GetAddOnInfo(i)
    if name and IsAddOnLoaded(name) then
        lab_log("loaded addon: " .. name)
    end
end
if CreateFrame then
    local f = CreateFrame("Frame", "LabProbeFrame", UIParent)
    f:SetPoint("CENTER", UIParent, "CENTER", 0, 0)
    f:SetSize(220, 48)
    local bg = f:CreateTexture(nil, "BACKGROUND")
    bg:SetAllPoints(f)
    bg:SetTexture(1, 0.82, 0, 1)
    local text = f:CreateFontString(nil, "OVERLAY", "GameFontNormalLarge")
    text:SetAllPoints(f)
    text:SetText("AddonLab OK")
    text:SetTextColor(0, 0, 0, 1)
    lab_log("probe frame created")
end
"""


def find_client(explicit: str | None) -> Path:
    if explicit:
        p = Path(explicit).expanduser().resolve()
        return p
    env = os.environ.get("ADDONTEST_CLIENT")
    if env:
        return Path(env).expanduser().resolve()
    for candidate in client_candidates():
        if candidate.exists():
            return candidate.resolve()
    raise SystemExit(
        "addontest: client not found.\n"
        "  Build the patched wowdecomp client, or pass --client PATH (app bundle or binary),\n"
        "  or set ADDONTEST_CLIENT / WOWDECOMP_DIR. See docs/BUILD.md."
    )


def resolve_binary(client: Path) -> Path:
    if client.is_dir() and client.suffix == ".app":
        macos = client / "Contents" / "MacOS"
        binaries = [p for p in macos.iterdir() if p.is_file() and os.access(p, os.X_OK)] if macos.is_dir() else []
        if not binaries:
            raise SystemExit(f"addontest: no executable inside {client}")
        return binaries[0]
    return client


def resolve_addon(path: Path) -> tuple[str, Path]:
    """Returns (folder name, addon directory)."""
    path = path.expanduser().resolve()
    if path.is_file() and path.suffix == ".zip":
        raise SystemExit(f"addontest: unzip {path} first, pass the add-on directory")
    if path.is_file() and path.suffix in (".toc", ".lua"):
        folder = path.parent
        name = folder.name
        return name, folder
    if not path.is_dir():
        raise SystemExit(f"addontest: addon path not found: {path}")
    return path.name, path


def prepare_workspace(workspace: Path, addons: list[tuple[str, Path]], data: Path, args) -> None:
    if workspace.exists():
        shutil.rmtree(workspace)
    workspace.mkdir(parents=True)

    data_link = workspace / "Data"
    data_link.symlink_to(data, target_is_directory=True)

    addons_dir = workspace / "Interface" / "AddOns"
    addons_dir.mkdir(parents=True)
    for name, folder in addons:
        target = addons_dir / name
        target.symlink_to(folder, target_is_directory=True)
        toc = target / f"{name}.toc"
        if not toc.exists():
            print(f"addontest: warning: {folder} has no {name}.toc (expected {toc.name} inside the folder)", file=sys.stderr)

    wtf = workspace / "WTF"
    wtf.mkdir()
    (wtf / "Config.wtf").write_text(CONFIG_WTF.format(width=args.width, height=args.height))

    account_dir = wtf / "Account" / args.account
    account_dir.mkdir(parents=True)
    # Optional pre-existing WTF files the user wants the add-on to see.
    if args.wtf and Path(args.wtf).is_dir():
        for item in Path(args.wtf).iterdir():
            dst = account_dir / item.name
            if item.is_dir():
                shutil.copytree(item, dst, dirs_exist_ok=True)
            else:
                shutil.copy2(item, dst)

    (workspace / "launcher.json").write_text(LAUNCHER_JSON)
    (workspace / "AddonLab").mkdir()
    (workspace / "Screenshots").mkdir()


def write_script(workspace: Path, script_text: str) -> Path:
    path = workspace / "AddonLab" / "test.lua"
    path.write_text(script_text)
    return path


def copy_results(report_path: Path, workspace: Path, results_dir: Path) -> None:
    results_dir.mkdir(parents=True, exist_ok=True)
    if report_path.exists():
        shutil.copy2(report_path, results_dir / "report.json")
    shots = workspace / "Screenshots"
    if shots.is_dir():
        dst = results_dir / "Screenshots"
        dst.mkdir(parents=True, exist_ok=True)
        for png in shots.glob("*.png"):
            shutil.copy2(png, dst / png.name)
    log = workspace / "AddonLab" / "client.log"
    if log.exists():
        shutil.copy2(log, results_dir / "client.log")


def print_summary(report: dict, report_path: Path, workspace: Path, log_path: Path) -> None:
    print()
    print("=" * 70)
    print(f"RESULT: {'PASS' if report.get('ok') else 'FAIL'}  (reason={report.get('reason')}, "
          f"{report.get('durationMs', 0)} ms, {report.get('ticks', 0)} ticks)")
    print(f"report: {report_path}")
    print(f"window: {report.get('window')}")
    print("-" * 70)

    addons = report.get("addons", [])
    loaded = [a for a in addons if a.get("loaded")]
    print(f"addons: {len(loaded)} loaded of {len(addons)} scanned")
    for a in loaded:
        ver = f" v{a['version']}" if a.get("version") else ""
        print(f"  + {a['name']}{ver}")

    errors = report.get("errors", [])
    if errors:
        print(f"errors ({len(errors)} unique):")
        for e in errors:
            count = f" x{e['count']}" if e.get("count", 1) > 1 else ""
            print(f"  [{e['kind']}/{e['phase']}]{count} {e['message']}")
    else:
        print("errors: none")

    warnings = report.get("warnings", [])
    if warnings:
        print(f"warnings: {len(warnings)} (see report)")

    logs = report.get("logs", [])
    if logs:
        print(f"logs ({len(logs)}):")
        for line in logs[-60:]:
            print(f"  | {line}")
        if len(logs) > 60:
            print(f"  | ... {len(logs) - 60} earlier lines in report")

    shots = report.get("screenshots", [])
    if shots:
        print("screenshots:")
        for s in shots:
            status = "ok" if s.get("success") else "FAILED"
            print(f"  {status}: {workspace / s['file']}")

    if errors or report.get("reason") != "done":
        print("-" * 70)
        print(f"client log: {log_path}")
    print("=" * 70)


def cmd_run(args) -> int:
    client = find_client(args.client)
    binary = resolve_binary(client)
    data = Path(args.data).expanduser().resolve() if args.data else default_data()
    if not data.is_dir():
        raise SystemExit(
            f"addontest: game Data folder not found: {data}\n"
            "  Pass --data /path/to/Wotlk/data or set WOW_DATA_DIR."
        )

    addons = [resolve_addon(Path(p)) for p in (args.addon or [])]
    workspace = Path(args.workspace).expanduser().resolve() if args.workspace else DEFAULT_WORKSPACE
    prepare_workspace(workspace, addons, data, args)

    # The client looks for Data/ next to its bundle, so the client lives inside the workspace.
    if client.suffix == ".app" and client.is_dir():
        local_client = workspace / client.name
        shutil.copytree(client, local_client, symlinks=True)
        client = local_client
        binary = resolve_binary(client)
    elif client.is_file():
        local_binary = workspace / binary.name
        shutil.copy2(binary, local_binary)
        binary = local_binary

    if args.script:
        if args.script == "-":
            script_text = sys.stdin.read()
        else:
            script_text = Path(args.script).expanduser().read_text()
    else:
        script_text = AUTO_SCRIPT

    script_path = write_script(workspace, script_text)
    report_path = workspace / "AddonLab" / "report.json"
    log_path = workspace / "AddonLab" / "client.log"

    # String options use -key=value: the Storm command line parser only takes the value from the
    # same token (a separate token is not consumed by a string flag).
    cmd = [
        str(binary),
        "-addonlab",
        f"-labscript={script_path}",
        f"-labout={report_path}",
        f"-labtimeout={args.timeout}",
        f"-labaccount={args.account}",
        f"-labchar={args.character}",
        f"-labrealm={args.realm}",
        f"-lablevel={args.level}",
    ]

    if args.prelude:
        prelude_path = Path(args.prelude).expanduser().resolve()
        cmd.append(f"-labprelude={prelude_path}")

    print(f"addontest: client   {binary}")
    print(f"addontest: workspace {workspace}")
    print(f"addontest: addons   {', '.join(name for name, _ in addons) or '(none)'}")
    print(f"addontest: running ...")

    env = os.environ.copy()
    env.setdefault("HOT_NO_UPDATE", "1")
    started = time.time()

    with open(log_path, "wb") as log_file:
        proc = subprocess.Popen(
            cmd,
            cwd=str(workspace),
            stdin=subprocess.DEVNULL,
            stdout=log_file,
            stderr=subprocess.STDOUT,
            env=env,
            start_new_session=True,
        )

        wait_for = args.timeout + 60
        timed_out = False
        try:
            proc.wait(timeout=wait_for)
        except subprocess.TimeoutExpired:
            timed_out = True
            try:
                os.killpg(proc.pid, signal.SIGTERM)
            except ProcessLookupError:
                pass
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(proc.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                proc.wait(timeout=5)

    # The lab may have written its report and triggered shutdown while the process lingers.
    deadline = time.time() + 5
    while not report_path.exists() and time.time() < deadline and proc.poll() is None:
        time.sleep(0.2)

    if proc.poll() is None:
        try:
            os.killpg(proc.pid, signal.SIGTERM)
        except ProcessLookupError:
            pass

    elapsed = time.time() - started

    if report_path.exists():
        try:
            report = json.loads(report_path.read_text())
        except json.JSONDecodeError as exc:
            print(f"addontest: report is not valid JSON: {exc}")
            print(log_path.read_text(errors="replace")[-4000:])
            return 1

        print_summary(report, report_path, workspace, log_path)
        if args.results:
            results = Path(args.results).expanduser().resolve()
            copy_results(report_path, workspace, results)
            print(f"addontest: results copied to {results}")

        if report.get("ok"):
            return 0
        return 1

    print("=" * 70)
    print(f"FAIL: no report written (exit={proc.returncode}, elapsed={elapsed:.1f}s, timed_out={timed_out})")
    print(f"client log: {log_path}")
    print("-" * 70)
    log_text = log_path.read_text(errors="replace") if log_path.exists() else ""
    print(log_text[-6000:])
    errors_dir = workspace / "Errors"
    if errors_dir.is_dir():
        for f in sorted(errors_dir.iterdir()):
            print(f"error log: {f}")
    print("=" * 70)
    return 1


def cmd_info(args) -> int:
    client = find_client(args.client)
    binary = resolve_binary(client)
    data = default_data()
    print(f"repo:          {REPO}")
    print(f"client bundle: {client}")
    print(f"binary:        {binary} ({binary.stat().st_size / 1e6:.1f} MB)")
    print(f"data:          {data} ({'ok' if data.is_dir() else 'MISSING'})")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description="Offline add-on test runner for the wowdecomp client")
    sub = parser.add_subparsers(dest="command", required=True)

    run = sub.add_parser("run", help="run an add-on test offline")
    run.add_argument("--addon", action="append", help="add-on folder (repeatable)")
    run.add_argument("--script", help="Lua test script file, or - for stdin")
    run.add_argument("--timeout", type=int, default=60, help="test timeout in seconds (default 60)")
    run.add_argument("--account", default="ADDONLAB")
    run.add_argument("--character", default="Tester")
    run.add_argument("--realm", default="TestRealm")
    run.add_argument("--level", type=int, default=1, help="character level 1-80 (default 1)")
    run.add_argument("--width", type=int, default=1024)
    run.add_argument("--height", type=int, default=768)
    run.add_argument("--client", help="HoTClient64.app bundle or binary")
    run.add_argument("--data", help="game Data folder (default: Wotlk data)")
    run.add_argument("--workspace", help="workspace directory (default: lab/run)")
    run.add_argument("--wtf", help="optional folder with WTF account files to copy in")
    run.add_argument("--prelude", help="optional Lua file executed before the test script (lab shims / setup)")
    run.add_argument("--results", help="copy report.json, screenshots and log to this folder")
    run.set_defaults(func=cmd_run)

    info = sub.add_parser("info", help="show detected client paths")
    info.add_argument("--client")
    info.set_defaults(func=cmd_info)

    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
