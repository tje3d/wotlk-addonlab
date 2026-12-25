# How AddonLab works

This document describes what the engine patch does and how a test run flows end to end.

## Components

| Component | Location | Role |
|---|---|---|
| Runner | `addontest.py` (Python) | Creates the workspace, launches the client, parses and prints the report, copies results |
| Engine harness | `engine/HoT/AddonLab/AddonLab.{h,cpp}` | Everything inside the client: CLI flags, offline boot, Lua bridge, timers, clicks, screenshots, errors, report |
| Engine hooks | `Client.cpp`, `GameUI.cpp`, `FrameScript.cpp`, `Status.cpp`, `Layer.cpp`, `Scrn.h` | Small integration points (see below) |

## Boot path inside the client

Normal client start goes `InitializeGlobal()` → `InitializeClient()` → `CGlueMgr::Initialize()` (login/character-select screens).

With `-addonlab` on the command line:

1. `InitializeGlobal()` calls `HoT::AddonLab::RegisterArgs()` before `CmdLineProcess()`, registering:
   - `-addonlab` (bool, enables the lab)
   - `-labscript=<path>` (Lua driver; optional)
   - `-labout=<path>` (report path; default `AddonLab/report.json`)
   - `-labtimeout=<seconds>` (default 60; clamped 2–3600)
   - `-labaccount=<name>`, `-labchar=<name>`, `-labrealm=<name>`, `-lablevel=<1-80>`
   - `-labprelude=<path>` (extra Lua run after the built-in shims)

   > Storm's command-line parser does not consume a separate token for string flags: string options must be written as `-key=value` (what `addontest.py` does).

2. In `InitializeClient()`, after input/controller init and **before** `CGlueMgr::Initialize()`:

   ```cpp
   if (HoT::AddonLab::Enabled()) {
       SpellVisualsInitialize();
       EventRegister(EVENT_ID_POLL, PollNet);
       HoT::OnInitializeClient();
       HoT::AddonLab::Start();
       return;
   }
   ```

3. `AddonLab::Start()`:
   - parses the `-lab*` arguments;
   - calls `RegisterLuaFunctions()` — the `lab_*` C functions must be registered **before** `InitializeFrameXML` because `Lua::LoadGame` copies the registered function list into the Lua state;
   - calls `RunBoot()`:
     - `PrepareFakeState()`: creates a synthetic `CHARACTER_INFO` (GUID 1, name from `-labchar`, level from `-lablevel`, Human Warrior, map 1), gives it to `ClientServices::SetCharacterInfo`; picks a valid map ID from the DBC map table (`s_mapId`) and initializes `DayNight::LoadMap` + a `CMap` direct light so world rendering does not dereference null; sets CVars `showGameTips=0`, `scriptErrors=1`; sets account/realm names.
     - `InitializeAddOns(account)` — scans and registers add-ons from `Interface/AddOns` (the workspace symlinks).
     - `SetAddOnInfoRequest` with an empty message so `GetNumAddOns()` / `GetAddOnInfo()` return the scanned list (normally filled by a server packet).
     - `AccountDataInitialize(false)`, `ClntObjMgrInitializeShared()`, `ClntObjMgrInitializeStd(1)`, `CGGameUI::InitializeGame()` — the real "entered world" initialization: loads FrameXML + Blizzard UI, hooks events, creates frames.
   - during `InitializeGame()` → `InitializeFrameXML()`, right after `HoT::OnGameScriptsLoaded()` (which registers the `lab_*` Lua functions), the `GameUI.cpp` hook calls `AddonLab::SetupEarlyShims()`, which runs the built-in Lua shims (`s_preludeLua`) **before** FrameXML and add-on files load;
   - after `InitializeGame()` returns, calls `SetupLuaEnvironment()`: installs a quiet `seterrorhandler` and runs the optional `--prelude` file;
   - logs `boot complete in Nms` and registers `OnIdle` for `EVENT_ID_IDLE` (called by the engine every frame).

4. First ticks of `OnIdle`:
   - tick 1: `DoLogin()` → `FrameScript_SignalEvent(PLAYER_LOGIN)` then `PLAYER_ENTERING_WORLD`;
   - tick 2: `RunScript()` → executes `-labscript` (or the built-in smoke script) in the game Lua state with `FrameScript_Execute`.

## Frame loop (`OnIdle`)

Every idle tick increments `s_tick` and then:

1. **Timeout**: `OsGetAsyncTimeMs() - startMs > timeout` → records a `timeout` error and finishes.
2. **Timers** (`ProcessTimers`): every `lab_after` entry whose `dueTick <= s_tick` is popped and invoked. Lua errors inside callbacks are caught by `lua_pcall` and recorded as `lua` errors.
3. **Exit cleanup**: if `lab_exit()` was called, remaining timers are dropped and their registry refs released.
4. **Actions** (`ProcessActions`): processes **one** queued action per tick, in FIFO order:
   - `ClickDown` / `ClickUp` → `OsQueuePut(OS_INPUT_MOUSE_MOVE, ...)` then `OsQueuePut(OS_INPUT_MOUSE_DOWN/UP, ...)` with the mouse-button flag. This is the same queue the OS window procedures feed, so clicks go through the real input handler, hit testing, mouse capture, drag logic, `OnMouseDown`/`OnMouseUp`/`OnClick` and `RegisterForClicks`.
   - `Screenshot` → calls `ScrnScreenshotTo(file, OnScrnScreenshotDone)` once no other shot is pending; the actual capture happens in the next paint.
5. **Draining / completion**:
   - `drained = actions empty && (exitRequested || timers empty)`.
   - When drained (and at least 2 ticks after the script ran, or `lab_exit()` was called):
     - if a screenshot is pending, wait for it (asynchronous file write + callback);
     - if no screenshot was ever taken, enqueue a `final` one and wait;
     - call `FinishNow(reason)` with `"exit"` or `"done"`: writes `report.json` and calls `EventInitiateShutdown()`.

## Error capture

Two tiny hooks in the engine forward messages to the harness:

- **`Engine/Source/FrameScript/FrameScript.cpp` → `FrameScript_HandleError`**: calls `HoT::AddonLab::NotifyLuaError(message)` with the full Lua error string (`Interface\AddOns\MyAddon\File.lua:12: attempt to ...`). The harness stores it as `kind: "lua"`, `phase: "run"` (or `"script"` during initial execution), merging consecutive identical messages into a `count`.
- **`Engine/Source/Base/Status.cpp` → `CStatus::Add`**: forwards every status message with its severity to `HoT::AddonLab::NotifyStatus(severity, text)`:
  - `STATUS_ERROR`: stored as `kind: "status"` error, **except**:
    - messages matching `Error loading WTF ... SavedVariables.lua` → stored as a warning (a fresh lab account has no SavedVariables file yet — normal);
    - messages starting with `Error loading texture file` → only counted; at report time a single warning `"N missing-texture probes ignored (Add-ons probe optional texture paths with SetTexture)"` is emitted. Real add-ons (e.g. DragonUI's add-on manager) probe optional texture paths with `SetTexture`; the stock client silently ignores missing textures, so failing on them would be wrong.
  - `STATUS_WARNING` → stored as a warning (capped at 200 entries).

`lab_assert` failures are stored as `kind: "assert"`; `lab_error` as `kind: "script"`; timeouts as `kind: "timeout"`.

The quiet error handler prevents FrameXML's `ScriptErrorsFrame` from popping up and recursively erroring when the error itself happens inside an error handler (a problem observed with real add-ons offline).

## Screenshots

Original engine (reconstructed from the binary): `ScrnScreenshot(callback)` sets a callback and `CaptureScreen()` (during paint) reads the GPU backbuffer via `g_theGxDevicePtr->DeviceReadScreenShot(width, height, pixels)`, creates `Screenshots\WoWScrnShot_<timestamp>.png`, and writes it with `PngWriteBgra` on a worker thread.

Patch (`Engine/Source/Scrn/Layer.cpp` + `Scrn.h`):

- adds `static char s_screenshotPath[260]` and `void ScrnScreenshotTo(const char* path, callback)`; when `s_screenshotPath` is non-empty, `CaptureScreen()` uses that path instead of the timestamped default;
- `ScrnScreenshot(callback)` still works unchanged (clears the custom path);
- `OnScrnScreenshotDone(success)` in the harness records `{name, file, success}` in the report and clears the pending flag; before finishing, the harness waits for `s_pendingShotActive` to clear so every requested PNG is in `report.json`.

Screenshots are real rendered frames produced by the client's Gx renderer (Metal on macOS). The lab needs a normal GUI session/window server; there is no headless mode.

## Shims (prelude Lua)

Executed by `SetupEarlyShims()` from `InitializeFrameXML` as soon as the game Lua state and the `lab_*` functions exist — **before** FrameXML and add-on Lua files load and before `PLAYER_LOGIN`. Running early matters: add-ons cache globals as locals at file load (`local UnitGUID = UnitGUID` in LibHealComm-4.0, used by ElvUI's oUF HealComm plugin), so a shim installed after add-ons load would be invisible to them and `guidToUnit[nil]` would error at login.

- `GetNumLanguages`, `GetLanguageByIndex`, `GetRestState` — minimal safe fallbacks for stock UI code that queries player race/language data.
- `UnitGUID` — returns `"0x0000000000000001"` for `"player"` when the engine has no GUID (add-ons key tables by player GUID; LibHealComm-4.0 crashed on a nil key in ElvUI).
- `IsLoggedIn` — returns `1` when the engine says otherwise (the lab fires `PLAYER_LOGIN`; add-ons gate systems on it, e.g. DragonUI's talent module).
- `print` → `lab_log`.
- Lua helpers `lab_click`, `lab_click_at` built on the C `lab_click_pixel` primitive and coordinate conversion (`GetScreenWidth/Height` ↔ window pixels).

## Report writer

`WriteReport(reason)` emits JSON by hand (no dependencies): `ok` (`s_errors.empty()`), `mode`, `reason`, `startedAt`, `durationMs`, `ticks`, `account`, `character`, `realm`, `script`, `window`, `addons[]`, `errors[]`, `warnings[]`, `logs[]`, `screenshots[]`, `stats`. Schema: [`report.schema.json`](report.schema.json).

## Engine files touched by the patch

| File | Change |
|---|---|
| `HoT/AddonLab/AddonLab.h` / `.cpp` | New: the whole harness (portable C++17; `_WIN32` shims for `mkdir`/`strcasecmp`). Picked up automatically by the CMake `GLOB_RECURSE` of `HoT/` sources. |
| `WoW/Source/Client.cpp` | Include + `RegisterArgs()` in `InitializeGlobal()` + `-addonlab` branch in `InitializeClient()` |
| `WoW/Source/Ui/GameUI.cpp` | Calls `HoT::AddonLab::SetupEarlyShims()` after `HoT::OnGameScriptsLoaded()` in `InitializeFrameXML()`, before FrameXML and add-on files load |
| `Engine/Source/FrameScript/FrameScript.cpp` | `NotifyLuaError` call in `FrameScript_HandleError` |
| `Engine/Source/Base/Status.cpp` | `NotifyStatus` call at the top of `CStatus::Add` |
| `Engine/Source/Scrn/Scrn.h` | Declaration of `ScrnScreenshotTo` |
| `Engine/Source/Scrn/Layer.cpp` | `s_screenshotPath`, `ScrnScreenshotTo`, custom path in `CaptureScreen` |
