# Building the patched client

AddonLab lives inside the `wowdecomp` client as a small C++ integration (`-addonlab`). You build the patched client **once**, then run add-on tests with [`addontest.py`](../addontest.py) without rebuilding.

## Prerequisites

- **macOS arm64** (Apple Silicon) — the tested platform.
- **Xcode Command Line Tools** (`xcode-select --install`) — Apple `clang`/`clang++`.
- **CMake** 3.20+ and **Homebrew** packages:
  ```sh
  brew install cmake llvm@22 xvid
  ```
  - `llvm@22` provides the `lld` linker used by the engine build (`/opt/homebrew/opt/lld@22/bin`).
  - `xvid` provides `libxvidcore` used by the client's video decoder.
- **Python 3.10+** — for the installer and runner.
- A **World of Warcraft 3.3.5a (12340)** installation. Only its `Data/` folder is needed at runtime.

> `wowdecomp` itself also supports Windows (MSVC) and native Linux (see its README); the engine patch is portable, but `addontest.py` and the build steps below are only tested on macOS.

## 1. Get the sources

Place your `wowdecomp` checkout next to this repo (any location works; `addontest.py` also accepts `--client` / `--data` / env vars):

```sh
# ../wowdecomp is your checkout of the decompiled WoW 3.3.5a client source
git clone https://github.com/tje3d/wotlk-addonlab.git
cd wotlk-addonlab
```

The patch in this repo was generated against `wowdecomp` commit `572c874` (December 2026). A newer checkout may need `git apply --3way` or a small manual merge of the 6 touched files (all changes are listed in `engine/wowdecomp-addonlab.patch`).

## 2. Install the AddonLab engine integration

```sh
python3 scripts/install-engine.py ../wowdecomp
```

This does two things:

1. Copies `engine/HoT/AddonLab/{AddonLab.h,AddonLab.cpp}` to `../wowdecomp/HoT/AddonLab/`.
2. Applies `engine/wowdecomp-addonlab.patch` to:
   - `WoW/Source/Client.cpp`
   - `WoW/Source/Ui/GameUI.cpp`
   - `Engine/Source/FrameScript/FrameScript.cpp`
   - `Engine/Source/Base/Status.cpp`
   - `Engine/Source/Scrn/Scrn.h`
   - `Engine/Source/Scrn/Layer.cpp`

Useful flags: `--dry-run` (show what would happen), `--force` (recopy files), or pass the path explicitly: `python3 scripts/install-engine.py /path/to/wowdecomp`. The script is idempotent — rerun it whenever you pull a newer `engine/` from this repo.

## 3. Configure and build (macOS arm64)

```sh
export PATH="/opt/homebrew/opt/lld@22/bin:$PATH"

cmake -S ../wowdecomp -B ../wowdecomp/build/mac -G "Unix Makefiles" \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_C_COMPILER=/usr/bin/clang \
  -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
  -DWOW_OUTPUT_OVERRIDE=HoTClient64 \
  -DWOWDECOMP_DISABLE_SIGNATURE_CHECKS=ON

cmake --build ../wowdecomp/build/mac --target Wow -j 12
```

Notes:

- **Use `/usr/bin/clang` / `/usr/bin/clang++` (Apple clang)**, not Homebrew clang: Homebrew's libc++ headers mismatch Apple SDK headers in this codebase when used as the compiler driver.
- `lld` from `llvm@22` must be on `PATH` during configure/build (the project links with `-fuse-ld=lld`).
- `-DWOW_OUTPUT_OVERRIDE=HoTClient64` names the executable `HoTClient64` and produces `bin/Mac-/HoTClient64.app` (the exact output folder name depends on CMake's architecture detection; `addontest.py` searches `bin/Mac-`, `bin/Mac-arm64`, `bin/Mac` and `build/...`).
- `-DWOWDECOMP_DISABLE_SIGNATURE_CHECKS=ON` skips MPQ / `.toc.sig` signature checks so the lab can run modified/loose interface files.
- On a different machine the build tree can be rebuilt from scratch; only the resulting app bundle matters.

Result:

```
../wowdecomp/bin/Mac-/HoTClient64.app/Contents/MacOS/HoTClient64
```

## 4. Verify

```sh
export WOW_DATA_DIR=/path/to/Wotlk/data
python3 addontest.py info
python3 addontest.py run --addon examples/TestAddon --script examples/test_addon.lua
```

Expected: `RESULT: PASS`, a `lab_after_click.png` screenshot, and `report.json` with `"ok": true`.

If the client is somewhere else:

```sh
python3 addontest.py run --client /path/to/HoTClient64.app --data /path/to/Data \
  --addon examples/TestAddon --script examples/test_addon.lua
```

## Rebuilding after engine changes

If you edit C++ (in `engine/HoT/AddonLab/` or your `wowdecomp` tree):

```sh
python3 scripts/install-engine.py ../wowdecomp
export PATH="/opt/homebrew/opt/lld@22/bin:$PATH"
cmake --build ../wowdecomp/build/mac --target Wow -j 12
```

Incremental builds take a few seconds. Add-on code and test scripts never need a rebuild.

## How the app bundle finds game data

The client resolves `Data/` relative to the executable bundle, so `addontest.py` copies `HoTClient64.app` into the run workspace and symlinks `Data/` next to it:

```
lab/run/
├── HoTClient64.app/        (copy)
├── Data -> /path/to/Wotlk/data
├── Interface/AddOns/<name> -> /path/to/your/addon
├── WTF/Config.wtf
├── launcher.json
├── AddonLab/test.lua
└── Screenshots/
```

Run `python3 addontest.py run ...` from this repository or anywhere; the runner locates everything itself.

## Other platforms

- **Linux / Windows**: `wowdecomp` builds natively there (see the upstream README), and the AddonLab engine files include `_WIN32` compatibility for `mkdir`/`strcasecmp`. `addontest.py` already looks for `bin/Linux/HoTClient64`, `bin/Win/Wow64.exe`, etc., and copies a plain executable into the workspace, but these setups have not been tested by the maintainer — expect to adjust build flags and possibly binary-copy behaviour (shared libraries, `Data` lookup).
