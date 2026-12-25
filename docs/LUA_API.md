# Lua API reference

Test scripts and add-ons run inside the real World of Warcraft 3.3.5a Lua 5.1 state. Everything the stock client exposes is available, plus the `lab_*` functions below.

## Lifecycle

1. **Boot** (`AddonLab::Start` → `RunBoot`): the engine skips Glue, creates the synthetic character/map/CVars, loads FrameXML, Blizzard UI and the add-ons in `Interface/AddOns/`.
2. **Early shims**: as soon as the game Lua state exists (inside `InitializeFrameXML`, before FrameXML and add-on files load) the built-in shims execute, so add-ons that cache local aliases (`local UnitGUID = UnitGUID`) at load time see the shimmed versions. After `InitializeGame` the quiet `seterrorhandler` is installed and any `--prelude` file runs.
3. **Login events**: `PLAYER_LOGIN` and `PLAYER_ENTERING_WORLD` are dispatched with real `FrameScript_SignalEvent`.
4. **Test script**: your `--script` (or the built-in smoke script) is executed in the same Lua state.
5. **Frame loop**: on every idle tick the lab runs due `lab_after` timers, processes one queued click/screenshot action, waits for async screenshot writes, and detects completion.
6. **Finish**: `lab_exit()`, or no timers/actions left → `report.json` is written and the client shuts down. If the script never requested a screenshot, a `final` screenshot is taken automatically. A timeout records a `timeout` error and fails the run.

By the time the script runs, add-ons are already loaded and their `PLAYER_LOGIN` handlers have already run.

## Functions

### `lab_log(...)`

Appends one `logs[]` line to the report. Arguments are joined with tabs (`\t`). Strings, numbers, booleans and `nil` are printed directly; other values go through `tostring`.

```lua
lab_log("hits:", TestAddon.hits, "loaded:", IsAddOnLoaded("TestAddon"))
```

`print(...)` is redirected to `lab_log` as well (and still prints to the client stdout/log).

### `lab_error(message)`

Records an error with `kind = "script"`, `phase = "run"`. The test fails (`ok: false`), but execution continues.

### `lab_assert(condition, message)`

If `condition` is falsy, records an error with `kind = "assert"`, `phase = "run"` and message `assertion failed: <message>`. Returns the condition as a boolean so it can be used in expressions.

```lua
lab_assert(TestAddon.hits == 1, "hits after first click = " .. tostring(TestAddon.hits))
```

### `lab_after(frames, fn)`

Schedules `fn` (a Lua function) to run after `frames` idle ticks. **Relative to the current tick**: if called from inside a callback, it counts from that callback's frame; if called at top level from the script, it counts from the script's frame.

Because it is relative, a linear sequence needs an accumulator helper:

```lua
local t = 0
local function at(frames, fn)
    t = t + frames
    lab_after(t, fn)
end

at(5, function() lab_click(TestAddon.button) end)
at(10, function() lab_assert(TestAddon.hits == 1) end)
at(1, function() lab_screenshot("clicked") end)
at(5, function() lab_exit() end)
```

`frames = 0` (or negative) schedules the callback for the next tick.

### `lab_click(target [, button])`

Injects a **real click** (mouse down followed by mouse up on consecutive frames) at the center of `target`'s visible rectangle.

- `target`: a frame object or the global name of a frame (`"TestAddonButton"`). The frame must have a valid rect (`GetRect()`); it does not need to be visible for the call itself, but hit-testing will only reach frames actually on screen at that point — so make sure it is shown and unobstructed.
- `button`: `"LeftButton"` (default), `"RightButton"`, `"MiddleButton"`; case-insensitive and short forms `"left"`, `"right"`, `"middle"` work; mouse button numeric constants are accepted too.
- Coordinates are converted from UI space (`GetRect`) to window pixels internally using `GetScreenWidth()`/`GetScreenHeight()` and `lab_window_size()`.
- Buttons only receive clicks they registered for (`RegisterForClicks`) — same as the real client; e.g. a new `Button` only gets `LeftButtonUp` unless you register `RightButtonUp`.

Returns nothing. Errors (Lua error) if `target` is not a frame or has no rect.

### `lab_click_at(x, y [, button])`

Same as `lab_click` but takes coordinates in UI space — the same coordinate system returned by `frame:GetRect()` (`left, bottom, width, height` from the bottom-left of the screen).

### `lab_click_pixel(px, py [, button])`

Low-level click at window pixel coordinates (origin top-left, `px` right, `py` down).

### `lab_screenshot(name)`

Requests a screenshot of the **next painted frame**. The file is written to `<workspace>/Screenshots/lab_<name>.png` (also listed in `report.json.screenshots` as `{name, file, success}`).

- `name` is sanitized: characters outside `[A-Za-z0-9_-]` become `_`, max 64 chars. Empty/nil name → `shot_<n>`.
- Duplicate names get `_2`, `_3`, … appended.
- Capture happens during the next paint, so a frame hidden in the same callback will be missing from the image. Schedule the change at least 2–3 frames later.
- The PNG is written asynchronously (worker thread). The lab waits for pending screenshots before finishing, so `lab_exit()` right after a screenshot is safe.
- The capture is the real GPU framebuffer output at the current window size (`--width` × `--height`, default 1024×768).

### `lab_window_size()`

Returns `width, height` of the client window in pixels (two numbers).

### `lab_event(name [, arg])`

Fires a real FrameXML/game event by name, optionally with a single string argument.

```lua
lab_event("PLAYER_REGEN_DISABLED")          -- combat start (no combat state is simulated)
lab_event("CHAT_MSG_SAY", "hello world")
```

Unknown event names are logged (`lab_event: unknown event <name>`) and ignored. Note: `lab_event` dispatches event handlers; it does not magically create the world state an add-on may query afterwards — register handlers that read args/globals you set yourself if you need synthetic data.

### `lab_exit()`

Marks the run finished: remaining timers are cancelled, queued actions and pending screenshots complete, then `report.json` is written with `reason: "exit"`. Without `lab_exit()`, the lab finishes automatically with `reason: "done"` once no timers are left (after the script's frame + 2 ticks) and takes a `final` screenshot if none was requested.

## Built-in shims (prelude)

The lab boots without a world/player object, so a few stock functions are wrapped to keep FrameXML and typical add-ons working. They are installed before FrameXML and add-on files load (via `SetupEarlyShims()`), and again in time for `PLAYER_LOGIN`:

| Function | Behaviour in AddonLab |
|---|---|
| `GetNumLanguages()` | Returns at least `1` |
| `GetLanguageByIndex(i)` | Falls back to `"Common"` |
| `GetRestState()` | Falls back to `0, "normal", 1.0` |
| `UnitGUID(unit)` | For `"player"` (or no argument): if the engine has no GUID, returns `"0x0000000000000001"` |
| `IsLoggedIn()` | Returns `1` (the lab fires `PLAYER_LOGIN`, so from Lua's view you are logged in) |
| `seterrorhandler(...)` | Replaced by a quiet handler (`function(msg) return msg end`) so `ScriptErrorsFrame` does not open and recurse; errors are captured by the engine hook instead |
| `print(...)` | Forwarded to `lab_log` |

Extra setup can be injected with `--prelude file.lua` (it runs after the shims, before login events and the test script). Example uses: predefine SavedVariables tables, set CVars, stub a missing global, override `GetContainerNumSlots`.

Synthetic player facts available offline:

- `UnitName("player")` → `--character` (default `Tester`); `GetRealmName()` → `--realm`; `GetAccountName()` → `--account`.
- `UnitLevel("player")` → `--level` (1–80).
- `UnitClass("player")` → `"Warrior", "WARRIOR"`; `UnitFactionGroup("player")` → `"Alliance", "Alliance"`; race Human.
- Map 1, zone 0, position (0, 0, 0), level 1 unless `--level` is set.
- CVars set at boot: `showGameTips=0`, `scriptErrors=1`.
- `GetLocale()` → `enUS`.

Not available: inventory/items, money, quests, talents data, spells, combat, auras, nameplates, world/pathfinding, network, real character models, real talent trees.

## Screenshot timing patterns

```lua
-- Good: capture, then close later
at(5, function() ShowUIPanel(SomeFrame) end)
at(3, function() lab_screenshot("some_frame") end)
at(4, function() HideUIPanel(SomeFrame) end)

-- Bad: frame hidden before the paint that captures the screenshot
at(5, function()
    ShowUIPanel(SomeFrame)
    lab_screenshot("some_frame")   -- this captures the next paint, AFTER this callback
    HideUIPanel(SomeFrame)         -- frame already gone -> screenshot shows nothing
end)
```

When a window opens with an intro animation, give it a few frames (e.g. 6–10) before capturing.

## Common recipes

### Click something inside a panel

```lua
-- DragonUI options tabs
DragonUI.OptionsPanel:SelectTab("unitframes")

-- ElvUI options (loads ElvUI_OptionsUI on demand), then switch page
local E = unpack(ElvUI)
E:ToggleOptionsUI()
E.Libs.AceConfigDialog:SelectGroup("ElvUI", "unitframe")
```

```lua
-- normal Blizzard buttons: real click via its global name
local btn = _G["SomeButtonName"]
at(5, function() lab_click(btn) end)
```

### Click at UI coordinates

```lua
local left, bottom, width, height = frame:GetRect()
at(5, function() lab_click_at(left + width / 2, bottom + height / 2) end)
```

### Wait for an async add-on callback

```lua
local waited = 0
local function waitUntil(cond, timeout, done)
    local function poll()
        waited = waited + 1
        if cond() then return done() end
        if waited >= timeout then
            lab_error("condition not met within " .. timeout .. " frames")
            return done()
        end
        lab_after(1, poll)
    end
    lab_after(1, poll)
end
```

### Check events fired by an add-on

```lua
local fired = 0
local f = CreateFrame("Frame")
f:RegisterEvent("ADDON_LOADED")
f:SetScript("OnEvent", function(_, event, name) fired = fired + 1; lab_log("event", event, name) end)

at(2, function() lab_event("ADDON_LOADED", "SomeAddon") end)
at(3, function() lab_assert(fired == 1, "event handler ran") end)
```

### Multiple add-ons

Pass `--addon` once per folder; each folder name must match `<Name>.toc`:

```sh
python3 addontest.py run --addon /path/MyAddon --addon /path/MyAddon_Options --script test.lua
```

Load-on-demand add-ons can be loaded in the script with `LoadAddOn("MyAddon_Options")` (or let the add-on's dependency loading handle it).

## Report reference

`report.json` fields (see [`report.schema.json`](report.schema.json)):

| Field | Type | Notes |
|---|---|---|
| `ok` | bool | `true` iff `errors` is empty |
| `mode` | string | always `"addonlab"` |
| `reason` | `"exit" \| "done" \| "timeout"` | how the run ended |
| `startedAt`, `durationMs`, `ticks` | string/number | wall time and idle ticks |
| `account`, `character`, `realm`, `script` | strings | run configuration |
| `window` | `{width,height}` | client window size in pixels |
| `addons[]` | objects | `{name, title, version, enabled, loaded, loadOnDemand}` for every add-on found on disk |
| `errors[]` | objects | `{kind, phase, count, message}`; identical messages are merged with `count` |
| `warnings[]` | strings | SavedVariables misses, `STATUS_WARNING`s, summary of ignored texture probes |
| `logs[]` | strings | `lab_log`/`print` output + `[lab]` harness lines (boot, addons loaded, screenshots) |
| `screenshots[]` | objects | `{name, file, success}` for every requested screenshot |
| `stats` | object | `{luaErrors, statusErrors, assertErrors, screenshots}` |

Error kinds: `lua` (uncaught Lua error), `status` (`CStatus::Add` error), `assert` (`lab_assert`), `script` (`lab_error`), `timeout`, `harness`. Phases: `boot`, `script`, `run`.
