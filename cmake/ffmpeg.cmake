# FFmpeg (video playback: FFmpegVideoPlayer). Provides ONE target, PkgConfig::FFMPEG, whatever the
# platform, and sets FFMPEG_FOUND. Self-guarded on RTS_BUILD_OPTION_FFMPEG; safe to include twice.
#
# Retro42 16/08/2026: away from Windows this is the pkg-config lookup the three GameEngineDevice
# CMakeLists used to do each on their own (unchanged). On Windows there is no pkg-config; the
# in-repo cmake/FindFFmpeg.cmake module locates vcpkg's headers and import libs through
# CMAKE_PREFIX_PATH instead, and the same target name is built from what it finds so nothing
# downstream needs to know the difference. The FFmpeg DLLs reach the exe directory through
# vcpkg's applocal step (VCPKG_APPLOCAL_DEPS, on by default).

if(RTS_BUILD_OPTION_FFMPEG AND NOT TARGET PkgConfig::FFMPEG)
    if(WIN32)
        find_package(FFmpeg REQUIRED COMPONENTS AVCODEC AVFORMAT AVUTIL SWSCALE)
        add_library(PkgConfig::FFMPEG INTERFACE IMPORTED)
        target_include_directories(PkgConfig::FFMPEG INTERFACE ${FFMPEG_INCLUDE_DIRS})
        target_link_libraries(PkgConfig::FFMPEG INTERFACE ${FFMPEG_LIBRARIES})
        set(FFMPEG_FOUND TRUE)
        message(STATUS "FFmpeg (Windows, FindFFmpeg module): ${FFMPEG_LIBRARIES}")
    else()
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavcodec libavformat libavutil libswscale)
    endif()
endif()
