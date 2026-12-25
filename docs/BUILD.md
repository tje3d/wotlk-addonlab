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

The decompiled `wowdecomp` client source is **vendored inside this repository** at [`wowdecomp/`](../wowdecomp) (from <https://github.com/Terrorblade/wowdecomp> at commit `572c874`, including the required `ThirdParty/SDL` and `ThirdParty/sse2neon` sources — see [`wowdecomp/VENDORED.md`](../wowdecomp/VENDORED.md)). The AddonLab engine integration is already applied to this tree, so a clone of this repo is all you need:

```sh
git clone https://github.com/tje3d/wotlk-addonlab.git
cd wotlk-addonlab
```

The only thing not included is the World of Warcraft 3.3.5a `Data/` folder (see Prerequisites).

## 2. Install/update the AddonLab engine integration

Already applied to the vendored `wowdecomp/` tree. Rerun this only after changing `engine/HoT/AddonLab/` or the patch:

```sh
python3 scripts/install-engine.py
```

It defaults to the vendored `./wowdecomp` checkout (a path can be passed explicitly: `python3 scripts/install-engine.py /path/to/wowdecomp`). This does two things:

1. Copies `engine/HoT/AddonLab/{AddonLab.h,AddonLab.cpp}` to `wowdecomp/HoT/AddonLab/`.
2. Applies `engine/wowdecomp-addonlab.patch` to:
   - `WoW/Source/Client.cpp`
   - `WoW/Source/Ui/GameUI.cpp`
   - `Engine/Source/FrameScript/FrameScript.cpp`
   - `Engine/Source/Base/Status.cpp`
   - `Engine/Source/Scrn/Scrn.h`
   - `Engine/Source/Scrn/Layer.cpp`

Useful flags: `--dry-run` (show what would happen), `--force` (recopy files). The script is idempotent — an already-applied patch is left untouched.

## 3. Configure and build (macOS arm64)

One-shot helper (runs steps 2 + 3):

```sh
brew install cmake llvm@22 xvid
python3 scripts/build-client.py          # add --fresh to reconfigure from scratch
```

Or run CMake manually:

```sh
export PATH="/opt/homebrew/opt/lld@22/bin:$PATH"

cmake -S wowdecomp -B wowdecomp/build/mac -G "Unix Makefiles" \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_C_COMPILER=/usr/bin/clang \
  -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
  -DWOW_OUTPUT_OVERRIDE=HoTClient64 \
  -DWOWDECOMP_DISABLE_SIGNATURE_CHECKS=ON

cmake --build wowdecomp/build/mac --target Wow -j 12
```

Notes:

- **Use `/usr/bin/clang` / `/usr/bin/clang++` (Apple clang)**, not Homebrew clang: Homebrew's libc++ headers mismatch Apple SDK headers in this codebase when used as the compiler driver.
- `lld` from `llvm@22` must be on `PATH` during configure/build (the project links with `-fuse-ld=lld`).
- `-DWOW_OUTPUT_OVERRIDE=HoTClient64` names the executable `HoTClient64` and produces `bin/Mac-/HoTClient64.app` (the exact output folder name depends on CMake's architecture detection; `addontest.py` searches `bin/Mac-`, `bin/Mac-arm64`, `bin/Mac` and `build/...`).
- `-DWOWDECOMP_DISABLE_SIGNATURE_CHECKS=ON` skips MPQ / `.toc.sig` signature checks so the lab can run modified/loose interface files.
- On a different machine the build tree can be rebuilt from scratch; only the resulting app bundle matters.

Result:

```
wowdecomp/bin/Mac-/HoTClient64.app/Contents/MacOS/HoTClient64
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

If you edit C++ (in `engine/HoT/AddonLab/` or the vendored `wowdecomp/` tree):

```sh
python3 scripts/install-engine.py
python3 scripts/build-client.py
# or manually:
# export PATH="/opt/homebrew/opt/lld@22/bin:$PATH"
# cmake --build wowdecomp/build/mac --target Wow -j 12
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

- **Linux / Windows**: the vendored `wowdecomp` source builds natively there too (see `wowdecomp/README.md`), and the AddonLab engine files include `_WIN32` compatibility for `mkdir`/`strcasecmp`. Note that `ThirdParty/curl` (Windows-only) and `ThirdParty/macos-sdk` (only for Windows cross-compilation) are not vendored; the native macOS/Linux builds use the system SDK and libcurl. `addontest.py` already looks for `bin/Linux/HoTClient64`, `bin/Win/Wow64.exe`, etc., and copies a plain executable into the workspace, but these setups have not been tested by the maintainer — expect to adjust build flags and possibly binary-copy behaviour (shared libraries, `Data` lookup).
