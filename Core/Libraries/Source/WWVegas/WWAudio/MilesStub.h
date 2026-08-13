/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/*
** MilesStub.h
**
** Stub definitions for Miles Sound System types when compiling on Linux with OpenAL or MiniAudio.
**
** TheSuperHackers @build 15/12/2024
** GeneralsX @feature fbraz 11/06/2026 Updated to also work with MiniAudio backend
** This header provides minimal type definitions to allow WWAudio.h and related
** files to compile without the Miles SDK headers. These are only used when
** SAGE_USE_OPENAL or SAGE_USE_MINIAUDIO is defined (Linux/macOS builds).
*/

#pragma once

// GeneralsX @feature Retro42 13/08/2026 SDL3_mixer takes the stub too
#if (defined(SAGE_USE_OPENAL) || defined(SAGE_USE_MINIAUDIO) || defined(SAGE_USE_SDL3MIXER)) && !defined(_MILES_STUB_H)
#define _MILES_STUB_H

#if !defined(_WIN32)
    #include <windows_compat.h>
    #include <threads_compat.h>
#endif

// VC++ calling convention stubs
#if !defined(_WIN32)
    #define __stdcall
    #define __cdecl
    #define AILCALLBACK
#else
    #define AILCALLBACK
#endif

// Windows type stubs
#if !defined(_WIN32)
    typedef unsigned char  U8;
    typedef signed char    S8;
    typedef unsigned short U16;
    typedef signed short   S16;
    typedef unsigned int   U32;
    typedef signed int     S32;
    typedef float          F32;
    typedef double         F64;
#endif

// Miles Sound System type stubs (not including callback typedefs - those are defined in AudioEvents.h)
struct DIGDRIVER_STUB {
    int emulated_ds;
};
typedef DIGDRIVER_STUB* HDIGDRIVER;
typedef void* HPROVIDER;
typedef void* HSAMPLE;
typedef void* HSTREAM;
typedef void* H3DSAMPLE;
typedef void* H3DPOBJECT;
typedef S32 HTIMER;

// Wave format stub
typedef struct {
    U16 wFormatTag;
    U16 nChannels;
    U32 nSamplesPerSec;
    U32 nAvgBytesPerSec;
    U16 nBlockAlign;
} WAVEFORMAT;
typedef WAVEFORMAT* LPWAVEFORMAT;

// Driver info stub
struct DRIVER_INFO_STRUCT {
    char name[256];
    int capabilities;
    void* handle;
};

// No-op functions for AIL
inline void AIL_set_sample_processor(HSAMPLE sample, int processor, void* filter) {}
inline void AIL_set_filter_sample_preference(HSAMPLE sample, const char* pref, void* value) {}
inline HSAMPLE AIL_allocate_sample_handle(HDIGDRIVER driver) { return nullptr; }
inline void AIL_release_sample_handle(HSAMPLE sample) {}
inline void AIL_set_3D_position(H3DPOBJECT obj, F32 x, F32 y, F32 z) {}
inline void AIL_set_3D_orientation(H3DPOBJECT obj, F32 fx, F32 fy, F32 fz, F32 ux, F32 uy, F32 uz) {}
inline void AIL_lock() {}
inline void AIL_unlock() {}

#define WAVE_FORMAT_IMA_ADPCM 0x0011

struct AILSOUNDINFO {
    int format;
    int data_len;
    int rate;
    int bits;
    int channels;
    int samples;
    int block_size;
    const void* initial_ptr;
};

#define DP_FILTER 0
template<typename... Args> inline U32 AIL_WAV_info(Args...) { return 0; }
template<typename... Args> inline void AIL_set_3D_velocity_vector(Args...) {}
template<typename... Args> inline void AIL_set_3D_sample_distances(Args...) {}
template<typename... Args> inline void AIL_set_3D_sample_effects_level(Args...) {}
template<typename... Args> inline HSAMPLE AIL_init_sample(Args...) { return nullptr; }
template<typename... Args> inline U32 AIL_set_named_sample_file(Args...) { return 1; }
template<typename... Args> inline void AIL_start_sample(Args...) {}
template<typename... Args> inline void AIL_stop_sample(Args...) {}
template<typename... Args> inline void AIL_resume_sample(Args...) {}
template<typename... Args> inline void AIL_end_sample(Args...) {}
template<typename... Args> inline void AIL_sample_volume_pan(Args...) {}
template<typename... Args> inline void AIL_set_sample_volume_pan(Args...) {}
template<typename... Args> inline void AIL_set_sample_loop_count(Args...) {}
template<typename... Args> inline S32 AIL_sample_loop_count(Args...) { return 0; }
template<typename... Args> inline void AIL_set_sample_ms_position(Args...) {}
template<typename... Args> inline void AIL_sample_ms_position(Args...) {}
template<typename... Args> inline void AIL_set_sample_user_data(Args...) {}
template<typename... Args> inline void* AIL_sample_user_data(Args...) { return nullptr; }
template<typename... Args> inline S32 AIL_sample_playback_rate(Args...) { return 0; }
template<typename... Args> inline void AIL_set_sample_playback_rate(Args...) {}
template<typename... Args> inline U32 AIL_set_3D_sample_file(Args...) { return 1; }
template<typename... Args> inline void AIL_start_3D_sample(Args...) {}
template<typename... Args> inline void AIL_stop_3D_sample(Args...) {}
template<typename... Args> inline void AIL_resume_3D_sample(Args...) {}
template<typename... Args> inline void AIL_end_3D_sample(Args...) {}
template<typename... Args> inline void AIL_set_3D_sample_volume(Args...) {}
template<typename... Args> inline S32 AIL_3D_sample_volume(Args...) { return 0; }
template<typename... Args> inline void AIL_set_3D_sample_loop_count(Args...) {}
template<typename... Args> inline S32 AIL_3D_sample_loop_count(Args...) { return 0; }
template<typename... Args> inline void AIL_set_3D_sample_offset(Args...) {}
template<typename... Args> inline U32 AIL_3D_sample_offset(Args...) { return 0; }
template<typename... Args> inline U32 AIL_3D_sample_length(Args...) { return 0; }
template<typename... Args> inline void AIL_set_3D_object_user_data(Args...) {}
template<typename... Args> inline void* AIL_3D_object_user_data(Args...) { return nullptr; }
template<typename... Args> inline S32 AIL_3D_sample_playback_rate(Args...) { return 0; }
template<typename... Args> inline void AIL_set_3D_sample_playback_rate(Args...) {}

#define NO 0
#define DIG_USE_WAVEOUT 0
#define AIL_NO_ERROR 0
#define WAVE_FORMAT_PCM 1
#define M3D_NOERR 0
#define AIL_3D_2_SPEAKER 0
#define AIL_FILE_SEEK_BEGIN 0
#define AIL_FILE_SEEK_CURRENT 1
#define AIL_FILE_SEEK_END 2

#define AIL_LOCK_PROTECTION 0
#define ENVIRONMENT_GENERIC 0

#define HPROENUM_FIRST nullptr

typedef void* HPROENUM;
typedef struct {
    WAVEFORMAT wf;
    U16 wBitsPerSample;
} PCMWAVEFORMAT;

template<typename... Args> inline S32 AIL_set_preference(Args...) { return 0; }
template<typename... Args> inline U32 AIL_waveOutOpen(Args...) { return 0; }
template<typename... Args> inline void AIL_waveOutClose(Args...) {}
template<typename... Args> inline H3DPOBJECT AIL_3D_open_listener(Args...) { return nullptr; }
template<typename... Args> inline U32 AIL_enumerate_3D_providers(Args...) { return 0; }
template<typename... Args> inline U32 AIL_open_3D_provider(Args...) { return 0; }
template<typename... Args> inline void AIL_close_3D_provider(Args...) {}
template<typename... Args> inline char* AIL_last_error(Args...) { return (char*)""; }
template<typename... Args> inline void AIL_set_3D_speaker_type(Args...) {}
template<typename... Args> inline H3DSAMPLE AIL_allocate_3D_sample_handle(Args...) { return nullptr; }
template<typename... Args> inline void AIL_release_3D_sample_handle(Args...) {}
template<typename... Args> inline U32 AIL_enumerate_filters(Args...) { return 0; }
template<typename... Args> inline void AIL_set_file_callbacks(Args...) {}
template<typename... Args> inline void AIL_stop_timer(Args...) {}
template<typename... Args> inline void AIL_release_timer_handle(Args...) {}
template<typename... Args> inline void AIL_shutdown(Args...) {}

#ifndef _WIN32
template<typename... Args> inline void WaitForSingleObject(Args...) {}
template<typename... Args> inline void CloseHandle(Args...) {}
template<typename... Args> inline void* CreateEvent(Args...) { return nullptr; }
template<typename... Args> inline void SetEvent(Args...) {}
#endif

template<typename... Args> inline void AIL_startup(Args...) {}
template<typename... Args> inline HSTREAM AIL_open_stream(Args...) { return nullptr; }
template<typename... Args> inline void AIL_start_stream(Args...) {}
template<typename... Args> inline void AIL_pause_stream(Args...) {}
template<typename... Args> inline void AIL_close_stream(Args...) {}
template<typename... Args> inline void AIL_stream_volume_pan(Args...) {}
template<typename... Args> inline void AIL_set_stream_volume_pan(Args...) {}
template<typename... Args> inline void AIL_set_stream_loop_block(Args...) {}
template<typename... Args> inline void AIL_set_stream_loop_count(Args...) {}
template<typename... Args> inline S32 AIL_stream_loop_count(Args...) { return 0; }
template<typename... Args> inline void AIL_set_stream_ms_position(Args...) {}
template<typename... Args> inline void AIL_stream_ms_position(Args...) {}
template<typename... Args> inline S32 AIL_stream_playback_rate(Args...) { return 0; }
template<typename... Args> inline void AIL_set_stream_playback_rate(Args...) {}

#endif

