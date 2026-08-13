# Retro42 @feature 13/08/2026
# SDL3_mixer audio library (alternative to OpenAL).
#
# Deliberately NOT taken from vcpkg: SDL3 itself comes from the system install here (see
# cmake/sdl3.cmake, which prefers find_package before falling back to FetchContent), and vcpkg's
# sdl3-mixer would drag in vcpkg's own SDL3 as well. Two SDL3 libraries in one process is a bad
# time. So this follows the same shape as cmake/sdl3.cmake: use a system SDL3_mixer if one is
# installed, otherwise build the pinned release against whichever SDL3 the rest of the build uses.
#
# 3.2.4 is the new MIX_Mixer/MIX_Track API, not the SDL2-era one. The engine needs MIX_SetTrackStereo
# (caller-supplied pan gains), which is what lets SDL3MixerAudioSpatializer reproduce openal-soft's
# stereo panning instead of MIX_Spatialize's -- see harness/sdl3mixer-spike/README.md.
#
# FetchContent_MakeAvailable is idempotent: safe to include from multiple CMakeLists.

if(SAGE_USE_SDL3MIXER)
    set(SDL3_mixer_FOUND FALSE)

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        find_package(SDL3_mixer 3.2.4 QUIET CONFIG)
    endif()

    if(SDL3_mixer_FOUND)
        message(STATUS "✓ Found system SDL3_mixer. Using it.")
    else()
        message(STATUS "Configuring SDL3_mixer (release-3.2.4) with FetchContent...")

        include(FetchContent)

        # Only the decoders the game's own assets need. Every audio asset in the shipped BIGs is
        # PCM16, IMA-ADPCM or MP3, all covered by the built-in WAV and dr_mp3 decoders -- surveyed
        # over 1081 sound effects plus the speech and music banks. The rest are dependencies we
        # would otherwise have to carry for nothing.
        set(SDLMIXER_INSTALL OFF CACHE BOOL "" FORCE)
        set(SDLMIXER_TESTS OFF CACHE BOOL "" FORCE)
        set(SDLMIXER_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(SDLMIXER_VENDORED OFF CACHE BOOL "" FORCE)
        set(SDLMIXER_WAVE ON CACHE BOOL "" FORCE)
        set(SDLMIXER_MP3 ON CACHE BOOL "" FORCE)
        set(SDLMIXER_MP3_DRMP3 ON CACHE BOOL "" FORCE)
        set(SDLMIXER_MP3_MPG123 OFF CACHE BOOL "" FORCE)
        set(SDLMIXER_FLAC OFF CACHE BOOL "" FORCE)
        set(SDLMIXER_VORBIS OFF CACHE BOOL "" FORCE)
        set(SDLMIXER_OPUS OFF CACHE BOOL "" FORCE)
        set(SDLMIXER_WAVPACK OFF CACHE BOOL "" FORCE)
        set(SDLMIXER_MOD OFF CACHE BOOL "" FORCE)
        set(SDLMIXER_MIDI OFF CACHE BOOL "" FORCE)
        set(SDLMIXER_GME OFF CACHE BOOL "" FORCE)
        set(SDLMIXER_AIFF ON CACHE BOOL "" FORCE)
        set(SDLMIXER_VOC ON CACHE BOOL "" FORCE)
        set(SDLMIXER_AU ON CACHE BOOL "" FORCE)

        FetchContent_Declare(
            SDL3_mixer
            GIT_REPOSITORY https://github.com/libsdl-org/SDL_mixer.git
            GIT_TAG release-3.2.4
            GIT_SHALLOW TRUE
        )

        FetchContent_MakeAvailable(SDL3_mixer)

        message(STATUS "✓ SDL3_mixer configured via FetchContent")
    endif()
endif()
