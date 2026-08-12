# Direct3D 8 headers

The engine keeps its D3D8-shaped internal API (`DX8Wrapper`, `DX8VertexBufferClass`,
`D3DLOCK_*`, the `D3DCAPS8` capability struct), so it needs the Direct3D 8 type
declarations to compile. It does **not** need a Direct3D 8 *runtime*: rendering goes
through the native Vulkan backend in `Core/Libraries/Source/WWVegas/WW3D2/rhi/`, no
D3D8 device is ever created, and nothing links against a D3D8 library.

On Windows the build uses TheSuperHackers' `min-dx8-sdk`. Everywhere else it uses the
headers in `include/`, which is the reason this directory exists: the build used to
download the 32 MB DXVK native release on every fresh configure to read nine header
files out of it.

## Provenance

Copied verbatim from the DXVK native release `dxvk-native-2.6-steamrt-sniper`
(`include/dxvk/`), which in turn takes them from the MinGW-w64 runtime and Wine:

    d3d8.h  d3d8types.h  d3d8caps.h
    windows_base.h  windows.h  unknwn.h  objbase.h  pshpack4.h  poppack.h

`COPYING.MinGW-w64.txt` is that release's license file, kept alongside them.

`windows_base.h` supplies the core Windows types (`DWORD`, `BOOL`, `LARGE_INTEGER`,
`PALETTEENTRY`, ...) that the CompatLib shims in `<game>/Code/CompatLib/Include/`
build on; see `windows_compat.h` there, which includes it directly.

To move to a newer upstream, replace the files with that release's copies — they are
unmodified, so any local diff is a mistake.
