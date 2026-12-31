# Do we want to build extra SDK stuff or just the game binary?
option(RTS_BUILD_CORE_TOOLS "Build core tools" ON)
option(RTS_BUILD_CORE_EXTRAS "Build core extra tools/tests" OFF)
option(RTS_BUILD_ZEROHOUR "Build Zero Hour code." ON)
option(RTS_BUILD_GENERALS "Build Generals code." ON)
option(RTS_BUILD_OPTION_PROFILE "Build code with the \"Profile\" configuration." OFF)
option(RTS_BUILD_OPTION_PROFILE_TRACY "Build code with Tracy profiling enabled." OFF)
option(RTS_BUILD_OPTION_DEBUG "Build code with the \"Debug\" configuration." OFF)
option(RTS_BUILD_OPTION_ASAN "Build code with Address Sanitizer." OFF)
option(RTS_BUILD_OPTION_VC6_FULL_DEBUG "Build VC6 with full debug info." OFF)
option(RTS_BUILD_OPTION_FFMPEG "Enable FFmpeg support" OFF)
option(RTS_BUILD_OPTION_DEEP_CRC "Enable deep CRC snapshots on sync mismatch" ON)

# SDL3 platform layer: window, input, entry point (Core/Main/SDL3Main.cpp, SDL3GameEngine).
# Retro42 16/08/2026: the engine's platform layer on EVERY platform, Windows included, and ON by
# default everywhere. Vulkan + SDL3 + SDL3_mixer is the one stack this fork builds; the retail
# Win32/D3D8/Miles/Bink code is still in the tree behind `WIN32 AND NOT SAGE_USE_SDL3` only until
# it is deleted (a separate decision), no preset builds it, and it has not built for months. Every
# backend-selection gate in the source reads SAGE_USE_SDL3, not _WIN32.
option(SAGE_USE_SDL3 "SDL3 platform layer (window, input, entry point) -- the only one; OFF is the dead retail Win32 path" ON)
# Retro42 @feature 13/08/2026 SDL3_mixer is the audio backend. OpenAL and MiniAudio were
# removed on 13/08/2026; see the commit for why and for what was lost with them.
# Retro42 15/08/2026: it is the ONLY audio backend, so OFF was never a working configuration -- it
# does not build, it fails in SDL3GameEngine.cpp. Retro42 16/08/2026: ON by default on every
# platform, Windows included (Miles is retail-path code, see SAGE_USE_SDL3 above).
option(SAGE_USE_SDL3MIXER "SDL3_mixer audio backend -- the only one" ON)
if(SAGE_USE_SDL3 AND NOT SAGE_USE_SDL3MIXER)
    message(FATAL_ERROR "SAGE_USE_SDL3MIXER=OFF does not build: the SDL3 platform layer has no other audio backend (SDL3GameEngine.cpp).")
endif()
if(WIN32 AND SAGE_USE_SDL3 AND NOT RTS_BUILD_OPTION_FFMPEG)
    message(FATAL_ERROR "The Windows build requires RTS_BUILD_OPTION_FFMPEG=ON: the only other video player is the Bink SDK of the dead retail path.")
endif()

# GeneralsX @feature BenderAI 21/04/2026 In-game update checker via GitHub Releases API (SDL3+libcurl builds only)
# Retro42 31/12/2026: OFF by default. The checker asks for the releases of GeneralsX (UpdateChecker.cpp), which are
# not updates of this fork. An explicit -DSAGE_UPDATE_CHECK=ON on the cmake command line is respected.
if(NOT DEFINED CACHE{SAGE_UPDATE_CHECK})
    set(SAGE_UPDATE_CHECK OFF CACHE BOOL "Enable in-game update check via GitHub Releases API")
endif()

# macOS port option (Phase 5)
option(SAGE_USE_MOLTENVK "Use MoltenVK for Vulkan on macOS (Phase 5 macOS port)" OFF)

# Retro42 native Vulkan RHI backend — the engine's ONLY renderer, so this is ON by default and
# the build requires the Vulkan SDK. When ON, WW3D2/CMakeLists finds Vulkan, links Vulkan::Vulkan,
# and defines SAGE_HAS_VULKAN (guards rhi/vulkan/rhi_vulkan.cpp). Turning it OFF produces a binary
# with no renderer (headless/CI experiments only).
option(SAGE_USE_VULKAN "Use native Vulkan RHI backend (the only renderer)" ON)

# SagePatch — optional QoL features for casual play (screenshot, cursor lock,
# brightness, camera/scroll INI overrides). Compiles to a separate shared lib
# that is loaded via DYLD_INSERT_LIBRARIES (macOS) / LD_PRELOAD (Linux) at runtime.
option(RTS_BUILD_OPTION_SAGE_PATCH "Build SagePatch QoL extras (macOS/Linux, requires SDL3)" ON)

# Retro42: in-engine test hooks. These are env-var driven blocks that DRIVE the simulation for
# automated testing: spawning unit groups and issuing orders mid-game, injecting synthetic mouse
# and keyboard events, starting an AI-vs-AI match without touching the menus, saving/restarting on
# a chosen frame. They are development tooling, not player features, so a release build leaves them
# out entirely. OFF by default; turn it ON for a development build.
option(SAGE_TEST_HOOKS "Compile the headless test hooks (scenario spawning, input injection, AI-match driver)" OFF)

if(NOT RTS_BUILD_ZEROHOUR AND NOT RTS_BUILD_GENERALS)
    set(RTS_BUILD_ZEROHOUR TRUE)
    message("You must select one project to build, building Zero Hour by default.")
endif()

add_feature_info(CoreTools RTS_BUILD_CORE_TOOLS "Build Core Mod Tools")
add_feature_info(CoreExtras RTS_BUILD_CORE_EXTRAS "Build Core Extra Tools/Tests")
add_feature_info(ZeroHourStuff RTS_BUILD_ZEROHOUR "Build Zero Hour code")
add_feature_info(GeneralsStuff RTS_BUILD_GENERALS "Build Generals code")
add_feature_info(ProfileBuild RTS_BUILD_OPTION_PROFILE "Building as a \"Profile\" build")
add_feature_info(DebugBuild RTS_BUILD_OPTION_DEBUG "Building as a \"Debug\" build")
add_feature_info(AddressSanitizer RTS_BUILD_OPTION_ASAN "Building with address sanitizer")
add_feature_info(Vc6FullDebug RTS_BUILD_OPTION_VC6_FULL_DEBUG "Building VC6 with full debug info")
add_feature_info(FFmpegSupport RTS_BUILD_OPTION_FFMPEG "Building with FFmpeg support")
add_feature_info(DeepCRC RTS_BUILD_OPTION_DEEP_CRC "Enable deep CRC snapshots on sync mismatch")
add_feature_info(SDL3Windowing SAGE_USE_SDL3 "Using SDL3 for windowing (Linux)")
add_feature_info(SDL3MixerAudio SAGE_USE_SDL3MIXER "Using SDL3_mixer for audio (Linux)")
add_feature_info(UpdateCheck SAGE_UPDATE_CHECK "In-game update check via GitHub Releases API")
add_feature_info(SagePatch RTS_BUILD_OPTION_SAGE_PATCH "Build SagePatch QoL extras (macOS)")
add_feature_info(TestHooks SAGE_TEST_HOOKS "Compile the headless test hooks")

set(RTS_BUILD_OUTPUT_SUFFIX "" CACHE STRING "Suffix appended to output names of installable targets")

if(RTS_BUILD_ZEROHOUR)
    option(RTS_BUILD_ZEROHOUR_TOOLS "Build tools for Zero Hour" ON)
    option(RTS_BUILD_ZEROHOUR_EXTRAS "Build extra tools/tests for Zero Hour" OFF)
    option(RTS_BUILD_ZEROHOUR_DOCS "Build documentation for Zero Hour" OFF)

    add_feature_info(ZeroHourTools RTS_BUILD_ZEROHOUR_TOOLS "Build Zero Hour Mod Tools")
    add_feature_info(ZeroHourExtras RTS_BUILD_ZEROHOUR_EXTRAS "Build Zero Hour Extra Tools/Tests")
    add_feature_info(ZeroHourDocs RTS_BUILD_ZEROHOUR_DOCS "Build Zero Hour Documentation")
endif()

if(RTS_BUILD_GENERALS)
    option(RTS_BUILD_GENERALS_TOOLS "Build tools for Generals" ON)
    option(RTS_BUILD_GENERALS_EXTRAS "Build extra tools/tests for Generals" OFF)
    option(RTS_BUILD_GENERALS_DOCS "Build documentation for Generals" OFF)

    add_feature_info(GeneralsTools RTS_BUILD_GENERALS_TOOLS "Build Generals Mod Tools")
    add_feature_info(GeneralsExtras RTS_BUILD_GENERALS_EXTRAS "Build Generals Extra Tools/Tests")
    add_feature_info(GeneralsDocs RTS_BUILD_GENERALS_DOCS "Build Generals Documentation")
endif()

if(NOT IS_VS6_BUILD)
    # Because we set CMAKE_CXX_STANDARD_REQUIRED and CMAKE_CXX_EXTENSIONS in the compilers.cmake this should be enforced.
    target_compile_features(core_config INTERFACE cxx_std_20)
endif()

if(IS_VS6_BUILD AND RTS_BUILD_OPTION_VC6_FULL_DEBUG)
    target_compile_options(core_config INTERFACE ${RTS_FLAGS} /Zi)
else()
    target_compile_options(core_config INTERFACE ${RTS_FLAGS})
endif()

# This disables a lot of warnings steering developers to use windows only functions/function names.
if(MSVC)
    target_compile_definitions(core_config INTERFACE _CRT_NONSTDC_NO_WARNINGS _CRT_SECURE_NO_WARNINGS $<$<CONFIG:DEBUG>:_DEBUG_CRT>)
endif()

if(UNIX)
    target_compile_definitions(core_config INTERFACE _UNIX)
    # Ubuntu 24.04+ and macOS have strlcpy/strlcat/wcslcpy/wcslcat in libc
    # GeneralsX @TheSuperHackers @build BenderAI 11/02/2026 Added guards for glibc 2.38+
    target_compile_definitions(core_config INTERFACE 
        HAVE_STRLCPY HAVE_STRLCAT HAVE_WCSLCPY HAVE_WCSLCAT)
endif()

if(RTS_BUILD_OPTION_DEBUG)
    target_compile_definitions(core_config INTERFACE RTS_DEBUG WWDEBUG DEBUG)
else()
    target_compile_definitions(core_config INTERFACE RTS_RELEASE NDEBUG)
endif()

if(RTS_BUILD_OPTION_PROFILE)
    target_compile_definitions(core_config INTERFACE RTS_PROFILE_LEGACY)
endif()

# Define a dummy Tracy target when the build option is disabled.
if(RTS_BUILD_OPTION_PROFILE_TRACY)
    include(cmake/tracy.cmake)
else()
    add_library(core_profile_tracy INTERFACE)
endif()
# Linux port options (Phase 1)
if(SAGE_USE_SDL3)
    target_compile_definitions(core_config INTERFACE SAGE_USE_SDL3)
    message(STATUS "SDL3 windowing backend enabled")
endif()

# Retro42 @feature 13/08/2026 SDL3_mixer audio backend
if(SAGE_USE_SDL3MIXER)
    target_compile_definitions(core_config INTERFACE SAGE_USE_SDL3MIXER)
    message(STATUS "SDL3_mixer audio backend enabled")
endif()

# GeneralsX @feature BenderAI 21/04/2026 Update check compile definition
if(SAGE_UPDATE_CHECK)
    target_compile_definitions(core_config INTERFACE SAGE_UPDATE_CHECK)
    message(STATUS "In-game update checker enabled")
endif()

if(SAGE_USE_GLM)
    target_compile_definitions(core_config INTERFACE SAGE_USE_GLM)
    message(STATUS "GLM math library enabled (DirectX 8 replacement)")
endif()

# Retro42: headless test hooks (see the option above).
if(SAGE_TEST_HOOKS)
    target_compile_definitions(core_config INTERFACE SAGE_TEST_HOOKS)
    message(STATUS "Headless test hooks enabled (SAGE_TEST_HOOKS)")
endif()

if(RTS_BUILD_OPTION_DEEP_CRC)
    target_compile_definitions(core_config INTERFACE DEEP_CRC_TO_MEMORY=1)
    message(STATUS "Deep CRC logging on sync mismatch enabled")
endif()

# macOS MoltenVK detection (Phase 5)
# GeneralsX @build BenderAI 24/02/2026 - Phase 5 macOS port
if(APPLE AND SAGE_USE_MOLTENVK)
    find_package(Vulkan REQUIRED COMPONENTS MoltenVK)
    if(NOT Vulkan_FOUND)
        message(FATAL_ERROR "MoltenVK not found. Install from https://vulkan.lunarg.com/sdk/home#mac (LunarG installer to ~/VulkanSDK/<version>/macOS)")
    endif()
    
    target_compile_definitions(core_config INTERFACE SAGE_USE_MOLTENVK)
    target_link_libraries(core_config INTERFACE Vulkan::Vulkan)
    message(STATUS "MoltenVK (Vulkan on macOS) detected and enabled")
    message(STATUS "  Vulkan SDK: ${Vulkan_INCLUDE_DIRS}")
    message(STATUS "  MoltenVK: Will translate Vulkan to Metal")
endif()

# Retro42 native Vulkan RHI backend — global via core_config so BOTH the backend
# (WW3D2/rhi/vulkan/rhi_vulkan.cpp) and the SDL surface/extension thunks (Main/SDL3Main.cpp)
# compile the Vulkan bits.
if(SAGE_USE_VULKAN)
    find_package(Vulkan REQUIRED)
    target_compile_definitions(core_config INTERFACE SAGE_HAS_VULKAN)
    target_link_libraries(core_config INTERFACE Vulkan::Vulkan)
    message(STATUS "Native Vulkan RHI backend enabled (SAGE_USE_VULKAN); Vulkan: ${Vulkan_INCLUDE_DIRS}")
endif()