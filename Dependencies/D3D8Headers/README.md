# Direct3D 8 headers

The engine keeps its D3D8-shaped internal API (`DX8Wrapper`, `DX8VertexBufferClass`,
`D3DLOCK_*`, the `D3DCAPS8` capability struct), so it needs the Direct3D 8 type
declarations to compile. It does **not** need a Direct3D 8 *runtime*: rendering goes
through the native Vulkan backend in `Core/Libraries/Source/WWVegas/WW3D2/rhi/`, no
D3D8 device is ever created, and nothing links against a D3D8 library.

Every platform uses the three D3D8 headers in `include/`, Windows included: they only
depend on `windows.h`, `objbase.h`, `pshpack4.h` and `poppack.h`, which the real Windows
SDK provides. Where there is no Windows SDK (Linux, macOS) the six substitutes in
`include/winbase/` are put on the include path too; on Windows they must NOT be, or
they would shadow the SDK's `windows.h`. That split is why `winbase/` is a sub-directory
(Retro42, 16/08/2026 — the Windows SDL3/Vulkan build). This directory exists because the
build used to download the 32 MB DXVK native release on every fresh configure to read
nine header files out of it.

## Provenance

Copied verbatim from the DXVK native release `dxvk-native-2.6-steamrt-sniper`
(`include/dxvk/`), which in turn takes them from the MinGW-w64 runtime and Wine:

    include/         d3d8.h  d3d8types.h  d3d8caps.h
    include/winbase/ windows_base.h  windows.h  unknwn.h  objbase.h  pshpack4.h  poppack.h

`COPYING.MinGW-w64.txt` is that release's license file, kept alongside them.

`windows_base.h` supplies the core Windows types (`DWORD`, `BOOL`, `LARGE_INTEGER`,
`PALETTEENTRY`, ...) that the CompatLib shims in `<game>/Code/CompatLib/Include/`
build on; see `windows_compat.h` there, which includes it directly. (The CompatLib shims
now live in `Core/CompatLib/Include/`.)

To move to a newer upstream, replace the files with that release's copies — they are
unmodified, so any local diff is a mistake.
