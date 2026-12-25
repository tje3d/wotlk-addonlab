# AGENTS.md — Operating manual for AI agents

This repository is an offline test harness for World of Warcraft **3.3.5a (build 12340)** add-ons, built on the decompiled `wowdecomp` client. Use it to load an add-on, drive its UI with real clicks, capture GPU-rendered screenshots, and read a JSON report of every Lua/engine error.

## TL;DR — run a test

```sh
python3 addontest.py info                      # verify client + Data folder are found

python3 addontest.py run \
  --addon /path/to/MyAddon \
  --addon /path/to/MyAddon_Options \
  --script /path/to/test.lua \
  --level 80 \
  --timeout 90 \
  --results lab/results
```

- Exit code `0` = PASS, `1` = FAIL.
- `lab/results/report.json` → check `ok`, `errors[]`, `warnings[]`, `logs[]`, `screenshots[]`, `addons[]`.
- `lab/results/Screenshots/lab_<name>.png` → open them (multimodal) to verify rendering/layout.
- Full summary is printed to stdout; workspace is `lab/run/` (wiped each run).
- **No rebuild is needed** for add-on, Lua or script changes. Only C++ engine changes require rebuilding the client (see [Rebuilding the engine](#rebuilding-the-engine)).

## Repo map

| Path | Purpose |
|---|---|
| `addontest.py` | Python 3.10+ runner (stdlib only). Prepares workspace, launches client, prints summary. |
| `engine/HoT/AddonLab/AddonLab.{h,cpp}` | Engine-side harness: `-addonlab` boot, fake player/map, Lua `lab_*` API, timers, click queue, screenshot queue, report writer. |
| `engine/wowdecomp-addonlab.patch` | Patch for `Client.cpp`, `GameUI.cpp`, `FrameScript.cpp`, `Status.cpp`, `Scrn.h`, `Layer.cpp`. |
| `wowdecomp/` | Vendored decompiled WoW 3.3.5a client source (commit `572c874`) with the AddonLab patch already applied; build output `wowdecomp/bin/Mac-/HoTClient64.app`. |
| `scripts/install-engine.py` | Copies `engine/HoT/AddonLab/` into the vendored `wowdecomp/` tree and applies the patch (idempotent). |
| `scripts/build-client.py` | One-shot engine sync + CMake configure/build of the `Wow` target (add `--fresh` to reconfigure). |
| `examples/TestAddon/` + `examples/test_addon.lua` | Minimal add-on + click/assert/screenshot test. Copy as a starting point. |
| `examples/dragonui_tour.lua` | Real-world example: 29-screenshot tour of DragonUI 3.0 (needs `--level 80`). |
| `examples/elvui_tour.lua` | Real-world example: 6-screenshot tour of ElvUI 6.09 + ElvUI_OptionsUI (needs `--level 80`). |
| `docs/` | `LUA_API.md` (full API, shims, patterns), `HOW_IT_WORKS.md` (internals), `BUILD.md`, `TROUBLESHOOTING.md`, `report.schema.json`. |

## Agent workflow (add-on development / debugging)

1. **Verify environment**: `python3 addontest.py info`. Missing client → see `docs/BUILD.md`; missing data → pass `--data /path/to/Wotlk/data` or set `WOW_DATA_DIR`.
2. **Write a driver script** (`.lua`) or start from `examples/test_addon.lua` / `examples/dragonui_tour.lua` / `examples/elvui_tour.lua`.
   - Add-on `PLAYER_LOGIN` and `PLAYER_ENTERING_WORLD` already fired before your script runs.
   - Add-ons that register earlier events can be triggered with `lab_event("EVENT_NAME", "arg")`.
3. **Run** with `--addon`, `--script`, `--results lab/results`.
4. **Parse `report.json`**:
   - `ok: true` and `errors: []` → pass.
   - `errors[i].kind` ∈ `lua | status | assert | script | timeout | harness`; `message` has the real `Interface\AddOns\...:line: message` for Lua errors.
   - `logs` contains `lab_log`/`print` output; `warnings` holds non-fatal notes (missing SavedVariables, ignored texture probes).
5. **Inspect screenshots** (`lab/results/Screenshots/lab_*.png`). If a screen is empty or wrong, check timing (see below) or add `lab_log` diagnostics.
6. **Iterate**: edit add-on/script, rerun step 3. No rebuild.
7. **If a test fails**, read `errors[].message`, fix the add-on or driver script, rerun.

## Driver script rules (most common mistakes)

- **Time is measured in frames.** `lab_after(frames, fn)` is *relative to the current tick* (now + frames). For a linear sequence define an accumulator:
  ```lua
  local t = 0
  local function at(frames, fn) t = t + frames; lab_after(t, fn) end
  ```
  Do not call `lab_after(5, f); lab_after(5, g)` expecting `g` after `f` — both fire at the same tick.
- **`lab_screenshot("name")` captures the next painted frame.** Don't hide/move the frame in the same callback; schedule the close ≥ 3 frames later. The PNG is written asynchronously; pending shots delay the exit automatically.
- **Use real clicks**: `lab_click(frameOrGlobalName [, "LeftButton"|"RightButton"|"MiddleButton"])`, `lab_click_at(x, y, button)` (UI coords, same space as `frame:GetRect()`), or `lab_click_pixel(px, py, button)` (window pixels, origin top-left). `frame:Click()` bypasses mouse handling — only use it if you intentionally want that.
- **Finish with `lab_exit()`** after assertions (or just let timers run dry; a `final` screenshot is taken if none were requested).
- **Errors**: `lab_assert(cond, msg)` records an `assert` error; `lab_error(msg)` records a `script` error; uncaught Lua errors are captured automatically as `lua` errors; `print(...)` goes to `logs`.
- **Screenshots are real GPU output** at `--width x --height` (default 1024×768). Override with e.g. `--width 1280 --height 720`.
- **Level matters**: `--level 80` unlocks level-gated UI (e.g. DragonUI's talent window needs level ≥ 10). Default is 1.
- **Character** is a synthetic Human Warrior (`UnitName("player")` = `--character`, default `Tester`); `UnitGUID("player")` returns `0x0000000000000001`, `IsLoggedIn()` returns 1.
- **3.3.5a quirks** (stock client, not lab bugs):
  - no `ToggleWorldMap` / `ToggleQuestLog` → `ShowUIPanel(WorldMapFrame)` / `ShowUIPanel(QuestLogFrame)` (close with `HideUIPanel(...)`).
  - `OpenAllBags()` needs `GetContainerNumSlots(0) > 0`; offline it returns 0. Shim it (see `examples/dragonui_tour.lua`) or call `ContainerFrame_GenerateFrame(ContainerFrame_GetOpenFrame(), 16, 0)`.
  - DragonUI: spellbook frame is `DragonUI_SpellbookFrame` (`DragonUI.SpellbookModule.CloseBook()`), add-on manager window is `_G["DragonUI_AddonList"]` (`AddonListFrame` is file-local there), options panel via `DragonUI:ToggleOptionsUI()` + `DragonUI.OptionsPanel:SelectTab(key)`.
  - ElvUI: fresh profile opens `ElvUIInstallFrame`; dismiss it with `E.private.install_complete = E.version` + `ElvUIInstallFrame:Hide()` (don't click "Skip Process" — it calls `ReloadUI()`). Options via `E:ToggleOptionsUI()` (loads `ElvUI_OptionsUI`), pages via `E.Libs.AceConfigDialog:SelectGroup("ElvUI", "unitframe")`, anchors via `E:ToggleMoveMode()`. oUF unit frames stay hidden offline (`UnitExists` is false).
- **No world exists**: combat, items, quests, gold, auras, nameplates, network are not available. Texture probes (`Error loading texture file ...`) are counted into one warning, not errors; missing `SavedVariables.lua` is a warning.

## Lua API (quick reference — full docs in `docs/LUA_API.md`)

`lab_log(...)`, `lab_error(msg)`, `lab_assert(cond, msg)`, `lab_after(frames, fn)`, `lab_click(target [, button])`, `lab_click_at(x, y [, button])`, `lab_click_pixel(px, py [, button])`, `lab_screenshot(name)`, `lab_window_size()`, `lab_event(name [, arg])`, `lab_exit()`.

Built-in shims (installed **before** FrameXML/add-on files load so locals cached by add-ons pick them up): `UnitGUID("player")`, `IsLoggedIn()`, `GetNumLanguages`, `GetLanguageByIndex`, `GetRestState`, `print` → logs; a quiet `seterrorhandler` (so ScriptErrorsFrame never pops) is set right after boot. Extra Lua setup can be injected with `--prelude file.lua`.

## Rebuilding the engine

Only needed after editing C++ (`engine/HoT/AddonLab/*` or other wowdecomp sources).

```sh
python3 scripts/install-engine.py      # sync engine files + patch into ./wowdecomp (no-op if applied)
python3 scripts/build-client.py        # configure (if needed) + build Wow
# or manually:
# export PATH="/opt/homebrew/opt/lld@22/bin:$PATH"
# cmake --build wowdecomp/build/mac --target Wow -j 12
```

First-time configure (macOS arm64) and all build details: `docs/BUILD.md`. After rebuilding, the binary is at `wowdecomp/bin/Mac-/HoTClient64.app` (auto-detected by `addontest.py`).

## Where to change the engine harness

| Need | File / function (`engine/HoT/AddonLab/AddonLab.cpp`) |
|---|---|
| New CLI flag | `enum ArgId`, `s_args[]`, parse in `Start()` |
| New Lua `lab_*` function | implement `Script_LabX`, register in `RegisterLuaFunctions()` **before** `RunBoot()` (Lua::LoadGame copies the list) |
| Pure-Lua helper on top of primitives | `s_preludeLua` (e.g. `lab_click`, `lab_click_at`) |
| Fake player / map / CVars / shims | `PrepareFakeState()`, `RunBoot()`, `s_preludeLua` (run early by `SetupEarlyShims()`) |
| Test lifecycle / finish logic | `OnIdle()` |
| Error filtering (status/lua) | `NotifyStatus()`, `NotifyLuaError()` |
| Report fields | `WriteReport()` (keep `docs/report.schema.json` in sync) |
| Screenshot naming/queue | `EnqueueScreenshot()`, `OnScrnScreenshotDone()` |
| Engine hooks | `WoW/Source/Client.cpp`, `WoW/Source/Ui/GameUI.cpp`, `Engine/Source/FrameScript/FrameScript.cpp`, `Engine/Source/Base/Status.cpp`, `Engine/Source/Scrn/Layer.cpp` + `Scrn.h` |

## Definition of done for an add-on test task

- `report.json` has `ok: true` and `errors: []` (warnings acceptable and explained).
- Requested screenshots exist, are non-empty, and were visually inspected.
- The test exercises real behaviour (events fired, clicks injected, assertions on state), not just "add-on loaded".
