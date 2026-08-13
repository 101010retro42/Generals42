---
applyTo: 'cmake/**,CMakeLists.txt,CMakePresets.json'
---

## Build Presets

### Legacy (Maintenance Only)
- **`vc6`** — Visual Studio 6 (C++98), 32-bit, DirectX 8 + Miles
- **`win32`** — MSVC 2022 (C++20), experimental upstream path

### Cross-Platform (SDL3 + Vulkan + SDL3_mixer) — Active Targets
- **`linux64-deploy`** — GCC/Clang x86_64, Release — **PRIMARY LINUX**
- **`linux64-testing`** — Linux debug variant
- **`macos-vulkan`** — macOS ARM64, RelWithDebInfo — **PRIMARY MACOS**
- **`mingw-w64-i686`** — exploratory MinGW-w64 cross-compile for Windows
- **`windows64-deploy`** — planned MinGW-w64 x86_64 (issue #29, not active)

## Build Workflow

```bash
# Linux (Docker)
./scripts/build/linux/docker-configure-linux.sh linux64-deploy
./scripts/build/linux/docker-build-linux-zh.sh linux64-deploy

# Linux (native)
cmake --preset linux64-deploy
cmake --build build/linux64-deploy --target z_generals

# macOS
cmake --preset macos-vulkan
cmake --build build/macos-vulkan --target z_generals

# Windows cross-build (exploratory)
cmake --preset mingw-w64-i686
cmake --build build/mingw-w64-i686 --target z_generals
```

## Direct3D 8 headers

The engine compiles against D3D8 type declarations but creates no D3D8 device — rendering
goes through the native Vulkan backend. Windows uses `min-dx8-sdk`; every other platform uses
the headers vendored in `Dependencies/D3D8Headers` (see the README there before changing them).

## Testing Strategy

1. Per-platform smoke tests: launch game, reach main menu, load skirmish map.
2. Replay compatibility: VC6 optimized builds with `RTS_BUILD_OPTION_DEBUG=OFF`.
3. Cross-platform validation: same replays valid across platforms.
