# Core/CompatLib: two things live here.
#   1. d3dx8      -- our D3DX replacement (math + texture helpers over GLM/GLI), used on every
#                    platform that has no D3DX library: Linux, macOS and 64-bit Windows. Its four
#                    headers live in D3DX/ so that ONLY they go on the include path; the POSIX
#                    shims in Include/ must never be visible to a Windows compile (Include/windows.h
#                    would shadow the SDK's).  Retro42 16/08/2026 (Windows SDL3/Vulkan build).
#   2. CompatLib  -- the POSIX shims for the Win32 API surface the engine still uses. UNIX only.
#   3. d3d8lib    -- the INTERFACE target that carries the D3D8 header include dirs (created early
#                    in Core/CMakeLists.txt, configured here).
#
# GeneralsX @build BenderAI 24/02/2026 Phase 5 - Skip d3dx8 on macOS/Linux due to GLI/GLM ambiguity
# GeneralsX @build felipebraz 20/06/2025 - Also build d3dx8 STATIC on macOS (D3DX math/texture stubs required for link)
# GeneralsX @bugfix felipebraz 02/03/2026 - Build real d3dx8 STATIC on Linux too (D3DXGetFVFVertexSize / D3DXLoadSurfaceFromSurface required for link)
if((WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8) OR APPLE OR (UNIX AND NOT APPLE))
list(APPEND SOURCE_D3DX_COMPAT
    d3dx8_compat.cpp
    d3dx8math.cpp
)

list(TRANSFORM SOURCE_D3DX_COMPAT PREPEND "Source/")

add_library(d3dx8 STATIC ${SOURCE_D3DX_COMPAT})

# GLI requires GLM_ENABLE_EXPERIMENTAL for internal extensions (like gli/core/coord.hpp)
target_compile_definitions(d3dx8 PRIVATE GLM_ENABLE_EXPERIMENTAL)

# TheSuperHackers @build 09/02/2025 Bender
# Use vcpkg find_package (like fighter19) instead of FetchContent
# This ensures compatible GLM/GLI versions via vcpkg baseline
if(NOT SAGE_USE_GLM)
    message(FATAL_ERROR "GLM is required for d3dx8 compatibility layer")
endif()

find_package(glm CONFIG REQUIRED)
target_link_libraries(d3dx8 PUBLIC glm::glm)

# GeneralsX @build felipebraz 20/06/2025 GLI causes make_vec4 ambiguity with Apple Clang - only link on Windows
if(NOT APPLE)
    find_package(gli CONFIG REQUIRED)
    target_link_libraries(d3dx8 PUBLIC gli)
endif()

# The D3DX headers (D3DX/) on every platform; the POSIX shims (Include/) only away from Windows.
# d3dx8 needs bittype.h from WWLib for Win32 types (DWORD, BYTE, UINT, etc.)
# Add only WWLib directory (not full core_wwcommon to avoid d3d8.h conflicts from WWAudio)
target_include_directories(d3dx8 PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/D3DX
    $<$<BOOL:${UNIX}>:${CMAKE_CURRENT_SOURCE_DIR}/Include>
    ${CMAKE_SOURCE_DIR}/Core/Libraries/Source/WWVegas/WWLib
)

# Link d3dx8 to d3d8lib to get the DirectX 8 headers
target_link_libraries(d3dx8 PUBLIC d3d8lib)

else()
# 32-bit Windows retail path: min-dx8-sdk carries the real d3dx8.lib, so d3dx8 is just an alias.
add_library(d3dx8 INTERFACE)
target_link_libraries(d3dx8 INTERFACE d3d8lib)
endif()

# Configure d3d8lib target globally (created early in Core/CMakeLists.txt)
# SAGE_USE_DX8 (retail Windows) uses min-dx8-sdk, everything else the vendored headers -- one or
# the other, never both (see cmake/dx8.cmake).
if(SAGE_USE_DX8)
    # Windows native: Use min-dx8-sdk headers and libs
    if(NOT dx8_SOURCE_DIR)
        message(FATAL_ERROR "DirectX 8 SDK (min-dx8-sdk) not fetched! Ensure cmake/dx8.cmake was included")
    endif()
    target_include_directories(d3d8lib INTERFACE
        ${dx8_SOURCE_DIR}/include
    )
    target_link_directories(d3d8lib INTERFACE
        ${dx8_SOURCE_DIR}/lib
    )
else()
    # The vendored Direct3D 8 headers (Dependencies/D3D8Headers). Away from Windows the winbase/
    # sub-directory supplies windows.h/objbase.h/unknwn.h and windows_base.h, the core Windows
    # types the CompatLib shims build on -- windows_compat.h includes it directly. On Windows
    # the real SDK provides those, and winbase/ stays OFF the path.
    target_include_directories(d3d8lib INTERFACE
        ${D3D8_HEADERS_INCLUDE_DIR}
    )
    if(D3D8_WINBASE_INCLUDE_DIR)
        target_include_directories(d3d8lib INTERFACE
            ${D3D8_WINBASE_INCLUDE_DIR}
        )
    endif()
endif()

if (UNIX)
set(SOURCE_COMPAT
    module_compat.cpp
    string_compat.cpp
    thread_compat.cpp
    time_compat.cpp
    wchar_compat.cpp
    wnd_compat.cpp
)

list(TRANSFORM SOURCE_COMPAT PREPEND "Source/")

add_library(CompatLib STATIC ${SOURCE_COMPAT})

# GeneralsX @build BenderAI 24/02/2026 Phase 5 - Require C++17 for std::filesystem in compat headers
set_property(TARGET CompatLib PROPERTY CXX_STANDARD 17)
set_property(TARGET d3dx8 PROPERTY CXX_STANDARD 17)

target_include_directories(CompatLib PUBLIC 
    ${CMAKE_CURRENT_SOURCE_DIR}/Include
)

# GeneralsX @build BenderAI 10/02/2026
# Fighter19 pattern: d3d8lib (INTERFACE) links TO CompatLib
# This makes CompatLib includes transitively available to all targets linking d3d8lib
# REVERSED from previous (CompatLib linking TO d3d8lib)
target_link_libraries(d3d8lib INTERFACE CompatLib)

# CompatLib needs d3dx8 for D3DX types
# SDL3 headers available via vcpkg but linking happens in GameEngineDevice/Main
target_link_libraries(CompatLib PUBLIC d3dx8)

endif()

# Retro42 @build 19/08/2026 Windows (SDL3/Vulkan) has no CompatLib STATIC and no POSIX shims, but
# everything that sees the d3d8 headers still needs the D3DX replacement (d3dx8math.h, glm) and the
# WWLib types dir that d3dx8 exports. Mirror the UNIX chain d3d8lib -> CompatLib -> d3dx8, without
# the shims.
if(WIN32)
    target_link_libraries(d3d8lib INTERFACE d3dx8)
endif()
