# Direct3D 8 headers.
#
# The engine keeps its D3D8-shaped internal API, so it needs the D3D8 type declarations to
# compile. It does not need a D3D8 runtime: rendering goes through the native Vulkan backend,
# no D3D8 device is ever created, and nothing links a D3D8 library.
#
# On Windows: min-dx8-sdk (headers + import libs).
# Everywhere else: the headers vendored in Dependencies/D3D8Headers -- see the README there.
# This build used to download the 32 MB DXVK native release on Linux, and build DXVK from
# source with Meson on macOS, to read nine header files out of it.
#
# CRITICAL: use one or the other, never both. The two header sets declare the same types and
# the compiler takes whichever include path comes first.

if(SAGE_USE_DX8)
  # Windows: Fetch min-dx8-sdk for native DirectX 8
  FetchContent_Declare(
    dx8
    GIT_REPOSITORY https://github.com/TheSuperHackers/min-dx8-sdk.git
    GIT_TAG        7bddff8c01f5fb931c3cb73d4aa8e66d303d97bc
  )
  FetchContent_MakeAvailable(dx8)
  message(STATUS "Using DirectX 8 SDK (Windows native)")
else()
  set(D3D8_HEADERS_INCLUDE_DIR "${CMAKE_SOURCE_DIR}/Dependencies/D3D8Headers/include"
      CACHE PATH "Direct3D 8 headers (vendored)")
  if(NOT EXISTS "${D3D8_HEADERS_INCLUDE_DIR}/d3d8.h")
    message(FATAL_ERROR "Direct3D 8 headers missing at ${D3D8_HEADERS_INCLUDE_DIR}")
  endif()
  message(STATUS "Using vendored Direct3D 8 headers: ${D3D8_HEADERS_INCLUDE_DIR}")
endif()
