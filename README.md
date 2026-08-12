# Generals42

A native Linux source port of **Command & Conquer: Generals — Zero Hour**, with reworked
unit AI. Built on the community source release maintained by
[TheSuperHackers](https://github.com/TheSuperHackers/GeneralsGameCode), with the
cross-platform foundation from [GeneralsX](https://github.com/fbraz3/GeneralsX).

## What this fork is

- **Native Linux, Vulkan-only rendering.** The engine's fixed-function renderer runs on a
  purpose-built Vulkan backend (`Core/Libraries/Source/WWVegas/WW3D2/rhi/`). All shaders ship
  as precompiled SPIR-V; there is no runtime shader compiler. SDL3 provides windowing and
  input, MiniAudio provides sound, FFmpeg plays the videos.
- **Reworked unit behavior.** Units keep themselves alive (harvesters and dozers flee lethal
  attacks, infantry sidesteps crushers), pick targets cooperatively without overkill, hold
  per-unit stances (badges on the unit cameo), travel as proper formations that fan out and
  converge at chokepoints, patrol along routes, and answer artillery fire that lands inside a
  guarded area. Every behavior was play-tested for feel, defaults to the tested configuration,
  and can be switched off individually (`GENERALS42_*` environment switches; in multiplayer
  the defaults always apply so peers stay in sync).
- **A first run that just works.** Fresh installs pick the panel's native resolution and the
  highest quality preset; the 2003 hardware detection is gone.

## What you need

The game's original assets (the `.big` archives from a retail or EA-app install of Zero Hour
and base Generals). This repository contains no game content — `tools/assetpatch/` generates
the few extra data files this fork needs from your own installation.

## Building (Linux)

```
cmake --preset linux64-deploy
cmake --build build/linux64-deploy --target GeneralsXZH
scripts/build/linux/deploy-linux-zh.sh
```

Requires a Vulkan-capable GPU and driver, CMake, Ninja and vcpkg (fetched dependencies:
SDL3, FFmpeg, freetype, fontconfig among others). Windows and macOS build presets from the
upstream projects are not carried in this fork; it builds and is tested on Linux only.

## Lineage and licenses

This project stands on the shoulders of EA's 2025 GPLv3 source release of Generals/Zero Hour,
[TheSuperHackers](https://github.com/TheSuperHackers/GeneralsGameCode)' restoration and
maintenance of that release, and [fbraz3's GeneralsX](https://github.com/fbraz3/GeneralsX)
cross-platform port. All code is GPLv3; files record their origin in headers and tagged
comments (`TheSuperHackers @`, `GeneralsX @`, `Retro42 @`). Vendored third-party components
(AMD Vulkan Memory Allocator, shaderc headers) keep their own licenses.
