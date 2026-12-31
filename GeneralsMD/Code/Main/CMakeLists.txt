add_executable(z_generals WIN32)

# Use a binary name that doesn't conflict with original game.
# GeneralsX @build BenderAI 15/02/2026 Linux branding update
if("${CMAKE_SYSTEM}" MATCHES "Windows")
    set_target_properties(z_generals PROPERTIES OUTPUT_NAME "generalszh${RTS_BUILD_OUTPUT_SUFFIX}")
else()
    # GeneralsX @build BenderAI 15/02/2026 Linux branding update
    set_target_properties(z_generals PROPERTIES OUTPUT_NAME Generals42ZH)
endif()

# GeneralsX @build BenderAI 13/02/2026 Windows-specific libraries
# Retro42 16/08/2026 Split in two: the OS-level libraries every Windows build needs (winmm for
# timeBeginPeriod/timeGetTime, imm32/comctl32, vfw32 for the AVI capture in ww3d.cpp), and the
# retail-path SDKs (D3D8, DirectInput, Miles, Bink) that the SDL3/Vulkan build replaces with
# SDL3, the Vulkan RHI, SDL3_mixer and FFmpeg.
if(WIN32)
    target_link_libraries(z_generals PRIVATE
        comctl32
        core_debug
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
    target_link_libraries(z_generals PRIVATE
        binkstub
        d3d8
        dinput8
        dxguid
        milesstub
    )
endif()

# Cross-platform core libraries
target_link_libraries(z_generals PRIVATE
    core_profile_legacy
    d3dx8
    z_gameengine
    z_gameenginedevice
    zi_always
)

# Linux SDL3 windowing/input (Phase 1)
# GeneralsX @build BenderAI 11/02/2026
if(SAGE_USE_SDL3)
    target_link_libraries(z_generals PRIVATE sdl3lib)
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
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/BuildVersion.h
"#pragma once

#define VERSION_MAJOR 1
#define VERSION_MINOR 4
#define VERSION_BUILDNUM 601
"
)

if(MSVC)
    target_link_options(z_generals PRIVATE "/NODEFAULTLIB:libci.lib")
endif()

# Retro42 16/08/2026 Windows SDL3/Vulkan build: SDL3, SDL3_image and SDL3_mixer are built in-tree
# as DLLs (cmake/sdl3.cmake, cmake/sdl3mixer.cmake); put them next to the exe after every link.
# vcpkg's own DLLs (ffmpeg, zlib, libpng) get there through its applocal step.
if(WIN32 AND SAGE_USE_SDL3)
    add_custom_command(TARGET z_generals POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:z_generals> $<TARGET_FILE_DIR:z_generals>
        COMMAND_EXPAND_LISTS
        COMMENT "Copying runtime DLLs next to $<TARGET_FILE_NAME:z_generals>"
    )
endif()

target_include_directories(z_generals PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}
)

target_sources(z_generals PRIVATE
    # Retro42 16/08/2026 WinMain is the RETAIL Windows entry point; with SAGE_USE_SDL3 the shared
    # SDL3Main.cpp is the entry point on Windows too (SDL_main.h supplies the WinMain shim there).
    $<$<AND:$<BOOL:${WIN32}>,$<NOT:$<BOOL:${SAGE_USE_SDL3}>>>:WinMain.cpp>
    $<$<AND:$<BOOL:${WIN32}>,$<NOT:$<BOOL:${SAGE_USE_SDL3}>>>:WinMain.h>
    # Linux SDL3 entry point (Phase 1.5 - TheSuperHackers @build 10/02/2026)
    # Retro42 @build 13/08/2026 Shared by both games — see the note at the top of the file.
    $<$<BOOL:${SAGE_USE_SDL3}>:${CMAKE_SOURCE_DIR}/Core/Main/SDL3Main.cpp>
    # Linux stubs for P2-P3 platform functions (P2-P3 - TheSuperHackers @build 13/02/2026 BenderAI Session 37)
    $<$<BOOL:${SAGE_USE_SDL3}>:${CMAKE_SOURCE_DIR}/Core/Main/LinuxStubs.cpp>
)

# RC files optional for MinGW builds
# Icon: LoadIcon() handles missing resource gracefully (uses default system icon)
# Manifest: DPI awareness metadata (nice to have but not essential)
if(MSVC)
    # VS2005 and later adds default manifest, we need to turn it off to prevent conflict with custom manifest
    if(NOT IS_VS6_BUILD)
        target_link_options(z_generals PRIVATE
            "/MANIFEST:NO"
        )
    endif()

    target_sources(z_generals PRIVATE
        RTS.RC
    )
endif()

# Strip debug symbols to separate file for MinGW Release builds
# This creates generalszh${RTS_BUILD_OUTPUT_SUFFIX}.exe.debug (similar to MSVC .pdb files)
if(MINGW AND COMMAND add_debug_strip_target)
    add_debug_strip_target(z_generals)
endif()
