<div align="center">

# WoTLK AddonLab

**Test World of Warcraft 3.3.5a (Wrath of the Lich King) add-ons offline — without launching WoW or connecting to a server.**

Boot the real 3.3.5a client UI · load your add-on · inject real clicks · capture GPU-rendered screenshots · get a JSON error report

[Quick start](#quick-start) · [How it works](#how-it-works) · [Writing tests](docs/LUA_API.md) · [Report format](#report-format) · [Agent guide](AGENTS.md) · [Troubleshooting](docs/TROUBLESHOOTING.md)

![DragonUI screenshot tour rendered by AddonLab](docs/screenshots/dragonui-tour.gif)

</div>

---

## What is this?

`wowdecomp` is a C++ decompilation of the World of Warcraft 3.3.5a (build 12340) client that actually builds and runs. **AddonLab** is a small engine integration (`-addonlab`) plus a Python test runner that turns it into an offline add-on test lab:

- **Boots straight into the in-game UI** in ~0.5 s — no login screen, no Glue, no network, no server.
- **Loads your add-on for real** alongside FrameXML and the stock Blizzard UI of 3.3.5a.
- **Fires real events** — `PLAYER_LOGIN`, `PLAYER_ENTERING_WORLD`, and anything else via `lab_event`.
- **Runs a Lua driver script** in the game's actual Lua 5.1 state with full access to frames, globals and your add-on.
- **Injects real clicks** through the OS input queue — so hit-testing, `OnMouseDown`, `OnClick`, `RegisterForClicks`, drag/up/down all follow the real code path.
- **Renders with the real GPU renderer** and saves screenshots of the actual framebuffer.
- **Catches errors** — Lua errors with `file:line: message`, `CStatus` errors, failed assertions and timeouts — and writes them to `report.json` with a non-zero exit code on failure.

It is built for add-on developers **and AI coding agents**: deterministic frame-based timing, machine-readable output, real screenshots to look at, and no GUI automation flakiness.

---

## Demo

Real add-on, zero modifications: **DragonUI 3.0 + DragonUI_Options** loaded and toured at level 80 with 0 Lua errors, 29 screenshots (17 options tabs + 12 in-game views). Script: [`examples/dragonui_tour.lua`](examples/dragonui_tour.lua).

![DragonUI feature tour](docs/screenshots/dragonui-feature-tour.png)

![DragonUI options tabs](docs/screenshots/dragonui-options-tabs.png)

| | |
|---|---|
| ![DragonUI main UI](docs/screenshots/dragonui-main.png) | ![DragonUI options panel](docs/screenshots/dragonui-options-general.png) |
| ![DragonUI editor mode](docs/screenshots/dragonui-editor-mode.png) | ![DragonUI talent window](docs/screenshots/dragonui-talents.png) |

The bundled sample add-on test (`examples/TestAddon`) clicks a button through the real input queue and checks the counter:

![TestAddon click test](docs/screenshots/test-addon-click.png)

### ElvUI

**ElvUI 6.09 + ElvUI_OptionsUI 1.06** loaded and toured at level 80 with 0 Lua errors: 6 screenshots — install window, main layout, options (General + UnitFrames), anchor/move mode and the skinned character panel. Script: [`examples/elvui_tour.lua`](examples/elvui_tour.lua).

| | |
|---|---|
| ![ElvUI install window](docs/screenshots/elvui-install.png) | ![ElvUI main UI](docs/screenshots/elvui-main.png) |
| ![ElvUI options: General](docs/screenshots/elvui-options-general.png) | ![ElvUI options: UnitFrames](docs/screenshots/elvui-options-unitframes.png) |
| ![ElvUI anchor / move mode](docs/screenshots/elvui-movers.png) | ![ElvUI character panel](docs/screenshots/elvui-character.png) |

---

## Features at a glance

| | |
|---|---|
| **Offline boot** | Skips Glue/servers; synthetic character (name, level 1–80, Human Warrior), realm, account and map 1 |
| **Real UI stack** | 3.3.5a FrameXML, all stock Blizzard add-ons, real events, real frame rendering |
| **Lua driver** | Frame-based timers, assertions, clicks by frame or pixel, simulated events, named screenshots |
| **Error capture** | Lua errors (`lua`), engine/status errors (`status`), assertions (`assert`), harness errors, timeouts — deduplicated with counts |
| **Screenshots** | Real GPU framebuffer → `Screenshots/lab_<name>.png`, listed in the report |
| **Report** | `report.json` (schema in [`docs/report.schema.json`](docs/report.schema.json)) + human-readable summary + exit code |
| **No rebuild per test** | Change add-ons or test scripts freely; only engine (`C++`) changes need a rebuild |
| **Built-in shims** | `UnitGUID("player")`, `IsLoggedIn()`, language APIs and more — installed before add-ons load so cached locals pick them up |

---

## How it works

```
addontest.py
  │  prepares an isolated workspace (lab/run):
  │    client bundle copy · Data symlink · Interface/AddOns/<addon> symlinks
  │    WTF/Config.wtf · launcher.json · AddonLab/test.lua
  ▼
HoTClient64 -addonlab -labscript=... -labout=... -labtimeout=...
  │  Client.cpp sees -addonlab and skips Glue -> AddonLab::Start()
  │    fake character / map / CVars -> InitializeAddOns() -> InitializeFrameXML()
  │      early Lua shims -> FrameXML + Blizzard UI + your add-ons load
  │    quiet error handler + optional --prelude -> PLAYER_LOGIN + PLAYER_ENTERING_WORLD -> test.lua
  ▼
Every frame (EVENT_ID_IDLE hook):
  │  1. lab_after(frames, fn) timers fire
  │  2. queued clicks are pushed through the real OS input queue
  │  3. screenshot requests capture the next painted frame (PNG, async writer)
  │  4. FrameScript + CStatus hooks record Lua/engine errors
  ▼
report.json + Screenshots/lab_*.png  ──►  addontest.py prints summary, returns exit code
```

Full internals: [`docs/HOW_IT_WORKS.md`](docs/HOW_IT_WORKS.md).

---

## Requirements

- **macOS arm64** (tested on Apple Silicon). The engine patch is portable C++ and `wowdecomp` also builds for Linux/Windows, but the runner has only been tested on macOS.
- **Python 3.10+** (standard library only).
- A **patched, built wowdecomp client** — one-time setup, see [Quick start](#quick-start) / [`docs/BUILD.md`](docs/BUILD.md).
- A **World of Warcraft 3.3.5a `Data/` folder** (not included in this repo).
- Building the client needs: Xcode Command Line Tools, CMake, Homebrew `llvm@22` (for `lld`), Homebrew `xvid`.

---

## Quick start

```sh
# 1. Place your local wowdecomp checkout next to this repo (../wowdecomp)
git clone https://github.com/tje3d/wotlk-addonlab.git
cd wotlk-addonlab

# 2. Add the AddonLab engine integration to the wowdecomp checkout (idempotent)
python3 scripts/install-engine.py ../wowdecomp

# 3. Build the patched client (macOS arm64; details in docs/BUILD.md)
brew install llvm@22 xvid cmake
export PATH="/opt/homebrew/opt/lld@22/bin:$PATH"
cmake -S ../wowdecomp -B ../wowdecomp/build/mac -G "Unix Makefiles" \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_C_COMPILER=/usr/bin/clang -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
  -DWOW_OUTPUT_OVERRIDE=HoTClient64 -DWOWDECOMP_DISABLE_SIGNATURE_CHECKS=ON
cmake --build ../wowdecomp/build/mac --target Wow -j 12

# 4. Point the runner at your 3.3.5a Data folder
export WOW_DATA_DIR=/path/to/Wotlk/data
python3 addontest.py info

# 5. Run the sample test
python3 addontest.py run --addon examples/TestAddon --script examples/test_addon.lua
```

Expected tail of the output:

```
RESULT: PASS  (reason=exit, ... ms, 57 ticks)
addons: 4 loaded of 26 scanned
  + TestAddon v1.0.0
  ...
errors: none
screenshots:
  ok: .../lab/run/Screenshots/lab_after_click.png
```

### Path auto-detection

`addontest.py` finds things without configuration:

| What | Order |
|---|---|
| Client | `--client PATH` → `ADDONTEST_CLIENT` → `HoTClient64.app` in repo → `WOWDECOMP_DIR` → `./wowdecomp` → `../wowdecomp` → `~/wowdecomp` |
| Game data | `--data DIR` → `WOW_DATA_DIR` / `WOTLK_DATA` / `WOW_DATA` → `./data` → `./Wotlk/data` → `../Wotlk/data` → `../../Wotlk/data` → `~/Desktop/Wotlk/data` → `~/Wotlk/data` |

---

## Usage

```sh
python3 addontest.py run --addon PATH [--addon PATH ...] [options]
python3 addontest.py info
```

### `run` options

| Option | Default | Description |
|---|---|---|
| `--addon DIR` | — | Add-on folder to load (repeatable). The folder must contain `<FolderName>.toc`; symlinked into the workspace's `Interface/AddOns/`. |
| `--script FILE` | built-in smoke script | Lua driver script. Use `-` to read from stdin. |
| `--prelude FILE` | — | Extra Lua executed after the built-in shims and before login events / the test script. |
| `--timeout SEC` | `60` | Test timeout (2–3600). Hitting it records a `timeout` error and fails the run. |
| `--level N` | `1` | Character level 1–80 (`UnitLevel("player")`). Some UI unlocks at higher levels. |
| `--account` / `--character` / `--realm` | `ADDONLAB` / `Tester` / `TestRealm` | Synthetic identity and WTF folder names. |
| `--width` / `--height` | `1024` / `768` | Window/client resolution written to `Config.wtf`. |
| `--wtf DIR` | — | Copy an existing WTF account folder into the workspace before the run (SavedVariables etc.). |
| `--results DIR` | — | Copy `report.json`, `client.log` and `Screenshots/` to `DIR` after the run. |
| `--workspace DIR` | `lab/run` | Isolated run directory (wiped at the start of every run). |
| `--client PATH` | auto | Client `.app` bundle or executable. |
| `--data DIR` | auto | WoW 3.3.5a `Data` folder. |

**Exit code:** `0` when `report.json.ok == true`, `1` otherwise.

### What happens in one run

1. `lab/run/` is recreated: the client bundle is copied in (the client looks for `Data` next to itself), `Data` and your add-ons are symlinked, `WTF/Config.wtf` and `launcher.json` are written, and your test script becomes `AddonLab/test.lua`.
2. The client starts with `-addonlab -labscript=... -labout=... -labtimeout=... -labaccount=... -labchar=... -labrealm=... -lablevel=...`.
3. It boots into the game UI, loads FrameXML + Blizzard UI + your add-ons, then fires `PLAYER_LOGIN` and `PLAYER_ENTERING_WORLD`.
4. Your script runs on the next frame. Callbacks scheduled with `lab_after` / clicks / screenshots run on the frames that follow.
5. When the script has called `lab_exit()` (or no timers/actions remain), the client writes `report.json`, shuts down, and `addontest.py` prints the summary.

> If `--script` is omitted, a built-in smoke script runs: it logs add-ons, draws an "AddonLab OK" frame, takes a `final` screenshot and reports.

---

## Writing a test

A test script is plain Lua 5.1 running inside the game. By the time it executes, your add-on is already loaded and `PLAYER_LOGIN` / `PLAYER_ENTERING_WORLD` have fired.

```lua
-- examples/test_addon.lua (shortened)
lab_assert(IsAddOnLoaded("TestAddon"), "TestAddon should be loaded")
lab_assert(TestAddon.hits == 0, "initial hit counter should be 0")

-- schedule things on future frames (absolute tick, since all lab_after delays are relative)
local t = 0
local function at(frames, fn) t = t + frames; lab_after(t, fn) end

at(10, function() lab_click(TestAddon.button) end)             -- real left click via OS input queue
at(20, function() lab_assert(TestAddon.hits == 1, "first click") end)
at(1,  function() lab_screenshot("after_click") end)           -- captures next painted frame
at(5,  function() lab_click(TestAddon.button, "RightButton") end)
at(20, function()
    lab_assert(TestAddon.hits == 2, "right click")
    lab_log("final hits:", TestAddon.hits)
    lab_exit()
end)
```

Or inline the script from stdin:

```sh
python3 addontest.py run --addon examples/TestAddon --script - <<'LUA'
    local f = CreateFrame("Button", "MyBtn", UIParent)
    f:SetPoint("CENTER"); f:SetSize(120, 40)
    f:SetScript("OnClick", function() lab_log("CLICKED!") end)
    lab_after(10, function() lab_click(f) end)
    lab_after(25, function() lab_screenshot("after_click") end)
    lab_after(40, function() lab_exit() end)
LUA
```

### Timing model

- Every `lab_after(frames, fn)` is **relative to the current tick** — when called from inside another callback, it is relative to that callback's frame. A top-level `at()` helper (accumulating delays) is the simplest way to write linear sequences.
- `lab_click*` enqueues a mouse-down and mouse-up action, processed one action per frame.
- `lab_screenshot(name)` enqueues a capture for the **next painted frame**. The PNG is written asynchronously and its report entry appears when done. Do not hide the frame in the same callback as `lab_screenshot` — schedule the close a few frames later instead.
- `lab_exit()` stops remaining timers and finishes as soon as queued actions and pending screenshots are done. When a script ends without `lab_exit()`, the run finishes automatically once nothing is scheduled (a `final` screenshot is taken if the script took none).

### Lua API

| Function | Description |
|---|---|
| `lab_log(...)` | Append a line to `report.json.logs`. `print` is redirected here too. |
| `lab_error(msg)` | Record a `script` error (fails the run). |
| `lab_assert(cond, msg)` | Record an `assert` error when `cond` is falsy; returns `cond`. |
| `lab_after(frames, fn)` | Run `fn` after `frames` client frames. |
| `lab_click(frame \| "GlobalName" [, button])` | Real click at the center of a visible frame. `button`: `"LeftButton"` (default), `"RightButton"`, `"MiddleButton"` (numbers accepted). |
| `lab_click_at(x, y [, button])` | Real click at UI coordinates (same space as `frame:GetRect()`). |
| `lab_click_pixel(px, py [, button])` | Real click at window pixel coordinates (origin top-left). |
| `lab_screenshot(name)` | Capture `Screenshots/lab_<name>.png` on the next paint. Name is sanitized (`[A-Za-z0-9_-]`, max 64 chars); duplicates get `_2`, `_3`, ... |
| `lab_window_size()` | Returns `width, height` of the client window in pixels. |
| `lab_event(name [, arg])` | Fire a real game/FrameXML event (optional single string argument). |
| `lab_exit()` | Finish the test now (after queued work completes) with reason `exit`. |

Complete reference, built-in shims and patterns: [`docs/LUA_API.md`](docs/LUA_API.md).

---

## Report format

`report.json` is written to `<workspace>/AddonLab/report.json` (and copied to `--results DIR`). Schema: [`docs/report.schema.json`](docs/report.schema.json).

```json
{
  "ok": true,
  "mode": "addonlab",
  "reason": "exit",
  "startedAt": "2026-12-25T14:08:00",
  "durationMs": 3218,
  "ticks": 419,
  "account": "ADDONLAB",
  "character": "Tester",
  "realm": "TestRealm",
  "script": "/path/to/lab/run/AddonLab/test.lua",
  "window": { "width": 1024, "height": 768 },
  "addons": [
    { "name": "DragonUI", "title": "DragonUI", "version": "3.0", "enabled": true, "loaded": true, "loadOnDemand": false }
  ],
  "errors": [
    { "kind": "lua", "phase": "run", "count": 1, "message": "Interface\\AddOns\\Broken\\Broken.lua:6: attempt to index local 't' (a nil value)" }
  ],
  "warnings": [
    "Error loading WTF\\Account\\ADDONLAB\\SavedVariables.lua",
    "1066 missing-texture probes ignored (Add-ons probe optional texture paths with SetTexture)"
  ],
  "logs": [ "TestAddon: clicked button=LeftButton" ],
  "screenshots": [
    { "name": "after_click", "file": "Screenshots/lab_after_click.png", "success": true }
  ],
  "stats": { "luaErrors": 0, "statusErrors": 0, "assertErrors": 0, "screenshots": 1 }
}
```

- **`ok`** is `true` only when `errors` is empty.
- **`reason`**: `exit` (`lab_exit()`), `done` (ran out of work), `timeout`.
- **`errors[].kind`**: `lua` (runtime/compile errors from `FrameScript_HandleError`), `status` (CStatus errors), `assert` (`lab_assert`), `script` (`lab_error`), `timeout`, `harness`. **`errors[].phase`**: `boot`, `script`, `run`.
- **`addons[]`**: every add-on found on disk; `loaded` tells whether it loaded.
- **`warnings[]`**: non-fatal issues (missing `SavedVariables.lua` for a fresh account, ignored texture probes, `STATUS_WARNING` messages).

---

## Real-add-on examples

### DragonUI

```sh
python3 addontest.py run \
  --addon /path/to/Interface/AddOns/DragonUI \
  --addon /path/to/Interface/AddOns/DragonUI_Options \
  --level 80 --script examples/dragonui_tour.lua --timeout 90 --results lab/dragonui
```

- Opens all 17 DragonUI options tabs and takes 12 in-game screenshots: main UI, Editor Mode, character panel, spellbook, talents, world map, collections, bags, quest log, game menu, add-on manager and tooltip.
- `--level 80` matters: DragonUI's retail-style talent window only opens at level ≥ 10 (at level 1 it shows the red "This feature becomes available at level 10." notification).
- Result: **PASS**, 0 Lua errors, 29 unique screenshots. The screenshots in this README come from this exact run.

### ElvUI

```sh
python3 addontest.py run \
  --addon /path/to/Interface/AddOns/ElvUI \
  --addon /path/to/Interface/AddOns/ElvUI_OptionsUI \
  --level 80 --script examples/elvui_tour.lua --timeout 90 --results lab/elvui
```

- Fresh profile: ElvUI opens its installation window on login (`elvui_install`). The tour dismisses it by setting `E.private.install_complete = E.version` and hiding `ElvUIInstallFrame` — it does **not** click "Skip Process", because that calls `ReloadUI()`.
- Opens the AceConfig options (`E:ToggleOptionsUI()`, which loads `ElvUI_OptionsUI` on demand), switches to the UnitFrames page (`SelectGroup("ElvUI", "unitframe")`), toggles anchor/move mode (`E:ToggleMoveMode()`), and opens the ElvUI-skinned character panel (`ToggleCharacter("PaperDollFrame")`).
- Result: **PASS**, 0 Lua errors, 6 screenshots: install, main UI, options (General + UnitFrames), anchors, character panel.
- No world/player object is simulated, so oUF-based unit frames stay hidden offline (`UnitExists("player")` is false); the main-UI shot shows ElvUI's action bars, chat, minimap and data panels. `--level 80` makes the character panel show a max-level character.

---

## For AI agents

This repo is designed to be driven by coding agents. **Read [`AGENTS.md`](AGENTS.md) first** — it contains the compact operating manual. The loop is:

```sh
python3 addontest.py info                                                # 1. verify setup
python3 addontest.py run --addon /path/to/MyAddon \
    --script my_test.lua --results lab/results                           # 2. run (no rebuild)
cat lab/results/report.json                                              # 3. parse JSON: ok, errors, warnings, screenshots
# 4. inspect lab/results/Screenshots/lab_*.png (multimodal)
# 5. edit add-on / test script and repeat steps 2-4
```

Key points for agents:

- **Only C++ engine changes need a rebuild.** Add-ons, test scripts and driver scripts are pure Lua.
- Use **`lab_click`** (real input queue) when testing hit-testing/click behaviour; do not call `frame:Click()` unless you explicitly want to bypass mouse handling.
- Always check **`report.json`** rather than guessing from stdout, and **look at the screenshots** to verify layout/rendering.
- A failed run exits with code `1` and lists every error in `report.json.errors`.
- `AGENTS.md` lists the engine source files to touch for new lab features.

---

## Limitations & notes

- **No world / server / player object.** Combat, items, quests, currency, nameplates, auras and network are not simulated. Gold, bags and inventories are empty.
- **Default character** is a Human Warrior named `Tester`; change name with `--character`, level with `--level`.
- **3.3.5a API differences**: there is no `ToggleWorldMap`/`ToggleQuestLog` — use `ShowUIPanel(WorldMapFrame)` / `ShowUIPanel(QuestLogFrame)`. `OpenAllBags()` does nothing because `GetContainerNumSlots(0)` returns 0 offline; `examples/dragonui_tour.lua` shims it to 16 slots for the screenshot.
- **DragonUI specifics**: its spellbook is `DragonUI_SpellbookFrame` (close with `DragonUI.SpellbookModule.CloseBook()`); its add-on manager window is the global `DragonUI_AddonList` (`AddonListFrame` is local to its file).
- **ElvUI specifics**: unit frames (oUF) stay hidden offline because `UnitExists("player")` is false; don't click ElvUI's "Skip Process" install button (it calls `ReloadUI()`) — dismiss the installer as `examples/elvui_tour.lua` does.
- **Texture probes are not errors.** Add-ons probing optional textures via `SetTexture` produce `Error loading texture file ...` status events that the real client ignores silently; AddonLab counts them into one summary warning instead of failing. Missing `SavedVariables.lua` files are also warnings.
- **Need a logged-in macOS GUI session** (WindowServer + Metal). There is no headless rendering mode.
- One client runs per workspace; don't run two tests against the same `--workspace` at the same time.

---

## Repository layout

```
.
├── README.md                     ← you are here
├── AGENTS.md                     ← compact guide for AI agents
├── addontest.py                  ← CLI runner (Python 3.10+, stdlib only)
├── engine/
│   ├── HoT/AddonLab/             ← engine-side test harness (new C++ sources)
│   │   ├── AddonLab.h
│   │   └── AddonLab.cpp
│   └── wowdecomp-addonlab.patch  ← patch for 6 existing engine files
├── scripts/
│   └── install-engine.py         ← copies + applies engine/ into a wowdecomp checkout
├── examples/
│   ├── TestAddon/                ← tiny sample add-on
│   ├── test_addon.lua            ← click + assert + screenshot sample test
│   ├── dragonui_tour.lua         ← 29-screenshot tour of DragonUI 3.0
│   └── elvui_tour.lua            ← 6-screenshot tour of ElvUI 6.09
├── docs/
│   ├── BUILD.md                  ← building the patched client
│   ├── HOW_IT_WORKS.md           ← internals (boot path, hooks, screenshots, report)
│   ├── LUA_API.md                ← Lua API, shims, patterns
│   ├── TROUBLESHOOTING.md        ← common failures and fixes
│   ├── report.schema.json        ← JSON Schema for report.json
│   └── screenshots/              ← demo images used in this README
└── lab/                          ← generated run output (gitignored)
```

### What the engine integration changes in wowdecomp

| File | Change |
|---|---|
| `HoT/AddonLab/AddonLab.{h,cpp}` | **New.** Command-line args, offline boot, fake state, Lua bridge (`lab_*`), timers, click queue, screenshot queue, error collection, report writer |
| `WoW/Source/Client.cpp` | Registers lab args; when `-addonlab` is set, skips Glue and calls `HoT::AddonLab::Start()` |
| `WoW/Source/Ui/GameUI.cpp` | Calls `HoT::AddonLab::SetupEarlyShims()` right after `HoT::OnGameScriptsLoaded`, installing Lua shims before FrameXML and add-on files load |
| `Engine/Source/FrameScript/FrameScript.cpp` | Forwards every Lua error to `NotifyLuaError` |
| `Engine/Source/Base/Status.cpp` | Forwards every `CStatus::Add` message to `NotifyStatus` |
| `Engine/Source/Scrn/Layer.cpp`, `Scrn.h` | Adds `ScrnScreenshotTo(path, callback)` so screenshots get lab-chosen names |

Apply it with `python3 scripts/install-engine.py path/to/wowdecomp` (already applied is a no-op).

---

## Credits & license

- Built on `wowdecomp`, the decompiled WoW 3.3.5a client. All credit for the client goes to its authors.
- World of Warcraft is a trademark of Blizzard Entertainment. Game data and Blizzard UI files are **not** included in this repository; supply your own 3.3.5a installation.
- The AddonLab harness, runner, docs and examples in this repository are released under the [MIT License](LICENSE).
