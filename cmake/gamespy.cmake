set(GS_OPENSSL FALSE)
set(GAMESPY_SERVER_NAME "server.cnc-online.net")

FetchContent_Declare(
    gamespy
    GIT_REPOSITORY https://github.com/TheSuperHackers/GamespySDK.git
    GIT_TAG        07e3d15c500415abc281efb74322ab6d9c857eb8
)

# Retro42 19/08/2026 On Windows gamespy must be a STATIC library: the game references its data
# symbols (gcd_gamename, gcd_secret_key), and WINDOWS_EXPORT_ALL_SYMBOLS only exports functions
# from a DLL. (BUILD_SHARED_LIBS is flipped ON globally by an earlier dependency, so it is saved
# and restored around this one.)
if(WIN32)
    set(_saved_build_shared ${BUILD_SHARED_LIBS})
    set(BUILD_SHARED_LIBS OFF)
endif()
FetchContent_MakeAvailable(gamespy)
if(WIN32)
    set(BUILD_SHARED_LIBS ${_saved_build_shared})
endif()
