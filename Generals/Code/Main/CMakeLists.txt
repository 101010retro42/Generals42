add_executable(g_generals WIN32)

# Use a binary name that doesn't conflict with original game.
# GeneralsX @build BenderAI 15/02/2026 Linux branding update
if("${CMAKE_SYSTEM}" MATCHES "Windows")
    set_target_properties(g_generals PROPERTIES OUTPUT_NAME "generalsv${RTS_BUILD_OUTPUT_SUFFIX}")
else()
    # GeneralsX @build BenderAI 15/02/2026 Linux branding update
    set_target_properties(g_generals PROPERTIES OUTPUT_NAME Generals42)
endif()

# GeneralsX @build BenderAI 10/03/2026 Windows-specific libraries
# Retro42 16/08/2026 Split in two: the OS-level libraries every Windows build needs (winmm for
# timeBeginPeriod/timeGetTime, imm32/comctl32, vfw32 for the AVI capture in ww3d.cpp), and the
# retail-path SDKs (D3D8, DirectInput, Miles, Bink) that the SDL3/Vulkan build replaces with
# SDL3, the Vulkan RHI, SDL3_mixer and FFmpeg.
if(WIN32)
    target_link_libraries(g_generals PRIVATE
        comctl32
        imm32
        vfw32
        winmm
        # Retro42 19/08/2026 winsock: the network code (LANAPI/udp/FTP/GameSpy) uses the
        # winsock 1.1 names (gethostbyname, inet_addr); wsock32 forwards them to ws2_32.
        ws2_32
        wsock32
    )
endif()
if(WIN32 AND NOT SAGE_USE_SDL3)
    target_link_libraries(g_generals PRIVATE
        binkstub
        d3d8
        dinput8
        dxguid
        milesstub
    )
endif()

# Cross-platform core libraries
target_link_libraries(g_generals PRIVATE
    d3dx8
    g_gameengine
    g_gameenginedevice
    gi_always
)

# Linux SDL3 windowing/input
# GeneralsX @build BenderAI 11/02/2026
if(SAGE_USE_SDL3)
    target_link_libraries(g_generals PRIVATE sdl3lib)
endif()

# TODO Originally referred to build host and user, replace with git info perhaps?
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/GeneratedVersion.h
"#pragma once

#define VERSION_LOCALBUILDNUM 0
#define VERSION_BUILDUSER \"\"
#define VERSION_BUILDLOC \"\"
"
)

# Based on original binary values for these variables.
if (IS_VS6_BUILD)
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/BuildVersion.h
"#pragma once

#define VERSION_MAJOR 1
#define VERSION_MINOR 7
#define VERSION_BUILDNUM 601
"
)
else()
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/BuildVersion.h
"#pragma once

#define VERSION_MAJOR 1
#define VERSION_MINOR 8
#define VERSION_BUILDNUM 601
"
)
endif()

if(MSVC)
    target_link_options(g_generals PRIVATE "/NODEFAULTLIB:libci.lib")
endif()

# Retro42 16/08/2026 Windows SDL3/Vulkan build: SDL3, SDL3_image and SDL3_mixer are built in-tree
# as DLLs (cmake/sdl3.cmake, cmake/sdl3mixer.cmake); put them next to the exe after every link.
# vcpkg's own DLLs (ffmpeg, zlib, libpng) get there through its applocal step.
if(WIN32 AND SAGE_USE_SDL3)
    add_custom_command(TARGET g_generals POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:g_generals> $<TARGET_FILE_DIR:g_generals>
        COMMAND_EXPAND_LISTS
        COMMENT "Copying runtime DLLs next to $<TARGET_FILE_NAME:g_generals>"
    )
endif()

target_include_directories(g_generals PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}
    ${CMAKE_BINARY_DIR}/Code/Libraries
)

target_sources(g_generals PRIVATE
    # Retro42 16/08/2026 WinMain is the RETAIL Windows entry point; with SAGE_USE_SDL3 the shared
    # SDL3Main.cpp is the entry point on Windows too (SDL_main.h supplies the WinMain shim there).
    $<$<AND:$<BOOL:${WIN32}>,$<NOT:$<BOOL:${SAGE_USE_SDL3}>>>:WinMain.cpp>
    $<$<AND:$<BOOL:${WIN32}>,$<NOT:$<BOOL:${SAGE_USE_SDL3}>>>:WinMain.h>
    # Linux SDL3 entry point
    # Retro42 @build 13/08/2026 Shared by both games — see the note at the top of the file.
    $<$<BOOL:${SAGE_USE_SDL3}>:${CMAKE_SOURCE_DIR}/Core/Main/SDL3Main.cpp>
    # Linux stubs
    $<$<BOOL:${SAGE_USE_SDL3}>:${CMAKE_SOURCE_DIR}/Core/Main/LinuxStubs.cpp>
)

# RC files are optional for MinGW builds
# Icon: LoadIcon() handles missing resource gracefully (uses default system icon)
# Manifest: DPI awareness metadata (nice to have but not essential)
# TYPELIB: Broken (0 bytes) and causes windres memory exhaustion errors
if(MSVC)
    # VS2005 and later adds default manifest, we need to turn it off to prevent conflict with custom manifest
    if(NOT IS_VS6_BUILD)
        target_link_options(g_generals PRIVATE
            "/MANIFEST:NO"
        )
    endif()

    target_sources(g_generals PRIVATE
        RTS.RC
    )
endif()

# Strip debug symbols to separate file for MinGW Release builds
# This creates generalsv${RTS_BUILD_OUTPUT_SUFFIX}.exe.debug (similar to MSVC .pdb files)
if(MINGW AND COMMAND add_debug_strip_target)
    add_debug_strip_target(g_generals)
endif()
