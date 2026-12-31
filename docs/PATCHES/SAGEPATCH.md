# SagePatch — Casual QoL Extras for Generals42

SagePatch is an optional, drop-in patch that adds quality-of-life features to
Generals42 without modifying the game source. Inspired by the casual subset of
GenTool, it ships as a separate shared library that is loaded via the platform's
preload mechanism. For how to use it, see
[SAGEPATCH_CONFIGURATION.md](../HOWTO/SAGEPATCH_CONFIGURATION.md).

## Platform support

| Platform | Mechanism | Status |
|---|---|---|
| **macOS** | `DYLD_INSERT_LIBRARIES` + `__DATA,__interpose` | ✅ Phase 1 |
| **Linux** | `LD_PRELOAD` + `dlsym(RTLD_NEXT, …)` | ✅ Phase 1 (X11 only for brightness) |
| **Windows** | proxy DLL pattern (deferred) | ⚠️ stubs build but no-op at runtime |

Windows is deferred because Win32 has no native preload mechanism — it would
need either a proxy `d3d8.dll` (the original GenTool's pattern) or in-process
inline hooking via Detours/MinHook. Both are larger than the macOS/Linux
implementations and were skipped to ship the rest. Windows users still have
the original GenTool available.

## Features

| Feature | Trigger | Notes |
|---|---|---|
| Screenshot | `F11` | PNG saved to `~/Pictures/Generals42/`. macOS: `screencapture`. Linux: ImageMagick `import` (X11) or `gnome-screenshot`. |
| Cursor lock toggle | `Scroll Lock` | Confines mouse to the game window. SDL3 — works on every platform. |
| Brightness up | `Ctrl + Page Up` | +8 step on the gamma curve, range −128…+128. |
| Brightness down | `Ctrl + Page Down` | −8 step. macOS: CoreGraphics. Linux: XF86VidMode (X11 only — no-op under Wayland). |
| Window snap: center | `Ctrl + Alt + 1` | SDL3 `SDL_SetWindowPosition` to display center. |
| Window snap: top-left | `Ctrl + Alt + 2` | |
| Window snap: top-right | `Ctrl + Alt + 3` | |
| Window snap: bottom-left | `Ctrl + Alt + 4` | |
| Window snap: bottom-right | `Ctrl + Alt + 5` | |

Hot-key collisions: SagePatch eats the events it handles, so they do not
also reach the game.

## How to enable

### Linux

```bash
cmake --preset linux64-deploy
cmake --build build/linux64-deploy --target z_generals -j$(nproc)
./scripts/build/linux/deploy-linux-zh.sh
~/Generals42/GeneralsZH/run.sh
```

SagePatch is built by default; `-DRTS_BUILD_OPTION_SAGE_PATCH=OFF` leaves it out. Only the Zero Hour
install script installs it, and only `run.sh` loads it.

### Disabling at runtime (no rebuild)

```bash
SAGE_PATCH_DISABLED=1 ~/Generals42/GeneralsZH/run.sh
```

This skips the preload step.

## Architecture

```
Game process (Generals42ZH)
    │
    └── DYLD_INSERT_LIBRARIES (macOS) / LD_PRELOAD (Linux) → libsage_patch.{dylib,so}
            │
            └── SDL_PollEvent gets replaced (interpose table on macOS,
                symbol override + dlsym RTLD_NEXT on Linux)
                   │
                   └── F11, Scroll Lock, Ctrl+PgUp/Dn, Ctrl+Alt+1..5 → SagePatch handlers
                           │
                           └── Per-platform: screencapture / ImageMagick,
                               CoreGraphics gamma / XF86VidMode, SDL_SetWindowPosition
```

No D3D8 proxy, no Vulkan layer, no engine source modifications.

## Why this approach

The original GenTool had to be a `d3d8.dll` proxy because Windows games of that
era exposed no other plugin surface. On macOS and Linux we have:

- **Symbol override at load time** — `__DATA,__interpose` (macOS) and
  `LD_PRELOAD` (Linux) replace `SDL_PollEvent` with our version without
  touching the host SDL3 library.
- **OS-native window capture** — both platforms expose tools that snapshot
  a single window without graphics-pipeline hooks.

This keeps SagePatch ~600 lines instead of the ~3000-line full COM proxy
that a Windows-style implementation would require.

## Already in the engine — no patch needed

These GenTool-era options are already command-line flags of the engine (see `Common/CommandLine.cpp`). Use them
directly with `run.sh`:

| Flag | Effect |
|---|---|
| `-nologo` | Skip the EA / Westwood intro |
| `-noShellAnim` | Skip the animated main-menu camera |
| `-noshellmap` | Skip the animated background map |
| `-quickstart` | Combined fast-boot |
| `-forcefullviewport` | Full viewport on UI mods like Control Bar Pro |
| `-win` / `-fullscreen` | Window mode |

Game-engine bug fixes from the GenTool changelog (Scud bug, Tunnel bug,
Building bug, multiplayer movement crash, etc.) are handled **upstream by
TheSuperHackers/GeneralsGameCode**, which Generals42 is built on; GenTool's author (xezon) works on it. The codebase
already carries 170+ `@bugfix` annotations including the Tunnel System
fixes by xezon. SagePatch does **not** duplicate those — duplicating fixes
would only create merge conflicts when Generals42 next syncs with upstream.

## Limits / what's *not* in scope

By design, SagePatch sticks to **casual** QoL only:

- No replay tools (frame stepping, fog-of-war replay, controls bar)
- No competitive features (Money Display, Player Table, Random Balance)
- No anti-cheat (MDS, Game File Validator, version validation)
- No external server integrations (CNC Online, GameRanger, Upload Mode, ticker,
  ranked maps, ladder, GenTool updater)
- No engine bug fixes — those live in core source, gated by the existing
  `@bugfix` annotation system, contributed upstream where possible
- No in-game text overlay (clock, match timer, in-game settings menu) — these
  need a graphics-pipeline hook

## File layout

```
Patches/SagePatch/
    CMakeLists.txt
    include/SagePatch/{Hooks.h, Features.h, Logger.h}
    src/
      common/                          # SDL3 — works on every platform
        Init.cpp
        KeyHandler.cpp
        CursorLock.cpp
        WindowPosition.cpp
      macos/                           # macOS-only: __DATA,__interpose, screencapture, CoreGraphics
        interposers_macos.cpp
        Screenshot_macos.cpp
        Brightness_macos.cpp
      linux/                           # Linux-only: LD_PRELOAD, ImageMagick, XF86VidMode
        interposers_linux.cpp
        Screenshot_linux.cpp
        Brightness_linux.cpp
      windows/                         # Windows: stubs only (Phase 2)
        Stubs_windows.cpp
docs/PATCHES/SAGEPATCH.md              # this file
```
