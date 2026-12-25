# Troubleshooting

## Setup problems

### `addontest: client not found`
- The patched client has not been built yet → follow [`BUILD.md`](BUILD.md).
- Or it lives elsewhere:
  ```sh
  python3 addontest.py run --client /path/to/HoTClient64.app ...
  # or
  export ADDONTEST_CLIENT=/path/to/HoTClient64.app
  export WOWDECOMP_DIR=/path/to/wowdecomp
  ```
- Check with `python3 addontest.py info`.

### `addontest: game Data folder not found`
- Pass the 3.3.5a data directory: `--data /path/to/Wotlk/data` or `export WOW_DATA_DIR=...`.
- The folder must contain the 3.3.5a MPQ archives (`common.MPQ`, `wow-update-*.MPQ`, `enus/...` etc.) — it is the `Data` folder of a 3.3.5a (build 12340) installation, not the whole game folder.

### Build fails on macOS
- Use `/usr/bin/clang` and `/usr/bin/clang++` (Apple clang). Homebrew clang fails with libc++ header mismatches (`<cstddef> tried including <stddef.h> but didn't find libc++'s <stddef.h> header`).
- Make sure `PATH="/opt/homebrew/opt/lld@22/bin:$PATH"` is set for both the `cmake` configure and build commands.
- `xvid` must be installed (`brew install xvid`) — the client links `libxvidcore.4.dylib`.
- Patch fails to apply: the checkout is not at the expected revision. `engine/wowdecomp-addonlab.patch` was made against `572c874` (the vendored `wowdecomp/` tree, already patched); apply changes by hand if you swapped in a different revision — it touches only 6 files, see `docs/HOW_IT_WORKS.md`.

## Run problems

### `FAIL: no report written`
The client crashed or hung before finishing. `addontest.py` prints the tail of `lab/run/AddonLab/client.log` and points at crash logs. Look at:
- `lab/run/AddonLab/client.log`
- `lab/run/Errors/*.txt` (crash stack traces in a `wowdecomp` style dump)
- `lab/run/Errors/<date> Crash.txt`

A crash usually means the add-on / script touched engine data that does not exist offline (a world object, a player spell, an item). Work around it by not calling that code path offline, by using a prelude shim (`--prelude overrides.lua`), or by adding the missing fake state in `PrepareFakeState()` (`engine/HoT/AddonLab/AddonLab.cpp`).

### Test fails with `timeout`
- The script scheduled a timer that never fires, an add-on stuck in a modal `StaticPopup`/dialog, or the script didn't call `lab_exit()` while timers keep being re-armed.
- Always end with `lab_exit()` once assertions are done.
- Increase `--timeout` for slow loads (boot is ~0.5 s; add-on heavy scripts may need 30–90 s).

### A screenshot is empty / missing a window
- `lab_screenshot("x")` captures the **next painted frame**. If you hide/close the window in the same callback, the capture happens after it's gone. Schedule the close ≥ 3 frames later.
- Windows with opening animations need a few frames (6–10) before they are fully drawn.
- If the screenshot PNG failed (`screenshots[].success == false`), the GPU readback failed — check the log; the client needs a real GUI/Metal session.

### Add-on UI is present but looks broken / missing textures
- Missing Blizzard UI files? The client reads `Data/.../interface` from your 3.3.5a data folder; make sure it's a complete 3.3.5a install.
- Textures inside add-ons are loaded with their relative path `Interface\AddOns\<Addon>\...`; the workspace symlinks your add-on folder under `Interface/AddOns/` with the same folder name. The `.toc` file must be named `<FolderName>.toc`.

### Lua errors with `file.lua:line: ...`
- `report.json.errors[]` has `kind: "lua"` and the real message. Typical offline causes:
  - add-on expects a world/player API value that is `nil` offline (map/zone, items, money, talents...). Provide a shim via `--prelude` or guard it in the add-on.
  - add-on calls an API that doesn't exist in 3.3.5a (e.g. `C_Map`, retail APIs).
  - add-on requires a global that another add-on normally loads first — pass all required `--addon` folders.
  - ElvUI on a fresh profile shows the `ElvUIInstallFrame` installer: dismiss it with `E.private.install_complete = E.version` + `ElvUIInstallFrame:Hide()`; clicking "Skip Process" calls `ReloadUI()`. Its oUF unit frames stay hidden offline because `UnitExists("player")` is false — that is expected.

### `GetNumAddOns()` / add-on list looks odd
- `addontest.py` symlinks each `--addon` folder into `Interface/AddOns/`. The scan count includes every folder present there (add-ons may be loaded, disabled by dependency, or load-on-demand). Check `report.json.addons[]` for `loaded` / `loadOnDemand`.

### Errors flood: `Error loading texture file ...`
- These are **not** errors (see `NotifyStatus`): they are counted and summarised as one warning. Add-ons that probe optional texture paths (e.g. Blizzard add-on icon scanning) trigger many.

### Add-on needs a specific level / name
- `--level 80` for max level (talents/features unlock at 10+, 20+, ...); `--character`, `--realm`, `--account` to change names used by SavedVariables and realm checks.

### SavedVariables state
- Each run starts with a fresh `WTF/` unless you pass `--wtf <folder>` with prepared `SavedVariables/` files.
- The `Error loading WTF \Account\...\SavedVariables.lua` warning at boot is expected for a fresh account; the add-on's SavedVariables get written at logout/exit if the add-on does so.

## Engine development

### I changed `AddonLab.cpp` but the change isn't active
- You rebuilt only? Make sure the copy in the vendored `wowdecomp/` tree is up to date, then rebuild:
  ```sh
  python3 scripts/install-engine.py
  python3 scripts/build-client.py
  # or: PATH="/opt/homebrew/opt/lld@22/bin:$PATH" cmake --build wowdecomp/build/mac --target Wow -j 12
  ```
- After rebuilding, `addontest.py` copies the fresh bundle into the workspace on each run.
- If your new `lab_*` function is not visible in Lua: it must be registered in `RegisterLuaFunctions()` (called before `RunBoot()`).

### Where do I look for a crash in the engine?
- `lab/run/Errors/` — crash dump files and `.dSYM` info; the built binary includes debug info (`RelWithDebInfo`). Use `atos -o HoTClient64 <address>` with the crash log's load address, or `dsymutil` on the app binary, as usual on macOS.
