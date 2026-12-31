---
applyTo: 'cmake/**,CMakeLists.txt,CMakePresets.json'
---

## Build Presets

- **`linux64-deploy`** — GCC/Clang x86_64, Release
- **`windows-vulkan`** — MSVC 2022 x64, RelWithDebInfo
- **`macos-vulkan`** — macOS ARM64 (not tried)

All of them use SDL3 + Vulkan + SDL3_mixer.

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

# Windows (VS 2022 developer prompt)
cmake --preset windows-vulkan
cmake --build build/windows-vulkan --target z_generals
```

## Direct3D 8 headers

The engine compiles against D3D8 type declarations but creates no D3D8 device — rendering
goes through the native Vulkan backend. Every platform uses the headers vendored in `Dependencies/D3D8Headers` (see the README there before changing them).

## Testing Strategy

1. Per-platform smoke tests: launch game, reach main menu, load skirmish map.
2. Replays: only ones recorded with the same build play back correctly.
