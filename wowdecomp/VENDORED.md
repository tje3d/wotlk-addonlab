# Vendored wowdecomp source

This directory contains the decompiled World of Warcraft 3.3.5a client source
vendored from <https://github.com/Terrorblade/wowdecomp> at commit
`572c87405b718c34227c6d600122a20fa83f8aa8` (the revision the AddonLab engine
patch in `../engine/wowdecomp-addonlab.patch` targets).

Changes relative to upstream:

- The AddonLab engine integration from `../engine/` is applied
  (`HoT/AddonLab/AddonLab.{h,cpp}` plus the patch to the 6 engine files).
  Re-apply with `python3 ../scripts/install-engine.py .`.
- The required submodules are materialized as regular files (their `.git`
  metadata is removed):
  - `ThirdParty/SDL` at `829a65d769d935c4852f8159e964312c0957260a` (SDL3, static
    build for gamepad support on macOS/Windows)
  - `ThirdParty/sse2neon` at `92f6de174717aef09033ad21568d5bb9e5470404`
    (SSE intrinsics on Apple Silicon arm64)
- `ThirdParty/macos-sdk` (only used by the Windows cross-compile helper) and
  `ThirdParty/curl` (Windows only) are not included; native macOS/Linux builds
  use the system SDK and libcurl.

See `../docs/BUILD.md` for build instructions.
