# GeneralsX - Windows Build (Vulkan + SDL3 + SDL3_mixer)

Status (16/08/2026): **landed, not yet compiled on Windows.** The preset, the CMake changes and the
source changes are in the tree and were verified NOT to change the Linux build (both games rebuilt,
both boot to their main menus). The first Windows compile has not happened yet; expect compiler
fallout in the code that only ever met GCC (the SDL3 layer, the Vulkan RHI, SDL3_mixer, CompatLib's
D3DX). This file will be updated when it does.

This is the **same stack as Linux, and the only one this fork builds**: the SDL3 platform layer
(`Core/Main/SDL3Main.cpp`, `SDL3GameEngine`, `SDL3Mouse`, `SDL3Keyboard`), the native Vulkan RHI as
the only renderer, SDL3_mixer as the only audio backend (with the fork's own spatialization), FFmpeg
for video. The retail Win32/D3D8/Miles/Bink code is still in the tree, but it is dead: nothing
selects it by default on any platform and no preset builds it (see "The retail path" below).

## Toolchain

| Component | Why |
|---|---|
| Visual Studio 2022 Build Tools (or VS Community): **MSVC v143 x64**, **Windows 11 SDK**, **C++ CMake tools for Windows** (cmake + ninja) | No ATL, no MFC: the WOL/COM browser and the MFC tools are retail-path only. |
| Git for Windows | vcpkg and FetchContent. |
| vcpkg (`git clone https://github.com/microsoft/vcpkg` + `bootstrap-vcpkg.bat`), `VCPKG_ROOT` set | zlib, glm, gli, ffmpeg, libpng, stb (see `vcpkg.json`; `x64-windows` triplet, dynamic). |
| Vulkan SDK (LunarG, x64) | Headers + `vulkan-1.dll` loader. |
| A Vulkan driver | A GPU driver on real hardware. In a VM without one: Mesa's Windows build (`mesa-dist-win`) provides the lavapipe software ICD (`lvp_icd.x86_64.json`). |

SDL3 3.4.2, SDL3_image 3.4.0 and SDL3_mixer 3.2.4 are **built in-tree by FetchContent** (`cmake/sdl3.cmake`,
`cmake/sdl3mixer.cmake`) -- the engine needs SDL 3.4 API and vcpkg's pinned baseline only has 3.2.8. Their
DLLs are copied next to the exe after each link.

## Configure and build

Ninja takes `cl.exe` from the environment, so open an **x64 Native Tools Command Prompt for VS 2022**
(or run `VsDevCmd.bat -arch=x64`) first:

```bat
set VCPKG_ROOT=C:\vcpkg
cmake --preset windows-vulkan
cmake --build --preset windows-vulkan
```

Outputs: `build\windows-vulkan\GeneralsMD\generalszh.exe` and `build\windows-vulkan\Generals\generalsv.exe`
(the exe names of the retail-compatible layout; the same binaries are called `GeneralsXZH` / `GeneralsX`
on Linux). Both need the game's `Data\` and `.big` files next to them, exactly like the retail exe.

What the preset pins (`CMakePresets.json`, `windows-vulkan`): `SAGE_USE_VULKAN=ON`, `SAGE_USE_GLM=ON`,
`RTS_BUILD_OPTION_FFMPEG=ON`, `SAGE_UPDATE_CHECK=OFF` (curl is not in the Windows manifest yet), tools
OFF (WorldBuilder & co. are MFC + retail D3D8), `SAGE_TEST_HOOKS` at its default, OFF. `SAGE_USE_SDL3`
and `SAGE_USE_SDL3MIXER` are ON by default on every platform, so the preset does not mention them;
configure refuses `SAGE_USE_SDL3MIXER=OFF` (nothing else plays audio) and, on Windows, FFmpeg OFF.

## How the build is wired (for whoever touches it next)

`SAGE_USE_SDL3` is the one switch and it is ON by default everywhere. Every backend-selection `#if`
in the source reads it, not `_WIN32`; OFF selects the dead retail path and is not a supported build:

- Retail-Windows-only code is `#if defined(_WIN32) && !defined(SAGE_USE_SDL3)`; SDL3-build code is
  `#ifdef SAGE_USE_SDL3` (or `#if !defined(_WIN32) || defined(SAGE_USE_SDL3)` where the non-Windows
  branch was the SDL one). Real OS-API differences (registry, winsock, `QueryPerformanceCounter`,
  `SHGetFolderPath`, `io.h`, dbghelp, ATL, path separators...) stay `_WIN32`.
- `ApplicationHWnd` is the `SDL_Window*` on every SDL3 build, Windows included -- the Vulkan surface
  callback depends on it (`dx8wrapper.cpp` `Create_Device`). The few `_WIN32` sites that handed it to
  Win32 (window title, `IsIconic`, the crash dialog's `ShowWindow`, the Win32 IME manager) are retail-only now.
- Window sizing goes through `Generals42_SDL_ResizeWindow` (a thunk in `SDL3Main.cpp`, WW3D2 cannot
  call SDL), which does what CompatLib's `SetWindowPos` shim did on Linux.
- D3D8 headers: every platform uses the vendored MinGW/Wine `d3d8*.h` in `Dependencies/D3D8Headers/include`;
  its `winbase/` sub-directory (fake `windows.h` etc.) is on the path only where there is no Windows SDK.
- D3DX: every platform uses CompatLib's GLM implementation; its headers live in `Core/CompatLib/D3DX/`,
  the POSIX shims in `Core/CompatLib/Include/` are never on a Windows include path (their `windows.h`
  would shadow the SDK's).
- Fonts: Windows rasterizes glyphs with GDI (retail's way) into the same RHI textures; Linux/macOS use
  FreeType + fontconfig. Screenshots take the RHI PNG path on every SDL3 build (libpng from vcpkg on Windows).

## The retail path

`WinMain.cpp`, `Win32Device/`, `MilesAudioDevice/`, `Bink`, DirectInput, the WOL/COM browser and the
`min-dx8-sdk` (`SAGE_USE_DX8=ON`) are still in the tree, compiled only when `WIN32 AND NOT SAGE_USE_SDL3`
-- a configuration nothing selects. They have not built in this fork for a while independently of this
work (CompatLib's shim `windows.h` was on the include path, `SAGE_USE_DX8` had no option, `d3d8lib` got
no include dir on Windows). Deleting them is a separate decision (step 4), deliberately not taken here.
