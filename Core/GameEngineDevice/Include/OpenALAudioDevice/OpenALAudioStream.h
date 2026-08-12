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

// FILE: OpenALAudioStream.h //////////////////////////////////////////////////////////////////////////
// OpenALAudioStream implementation
// Author: Stephan Vedder, March 2025
#pragma once

#include "always.h"
#include <AL/al.h>
#include <stdint.h>
#include <functional>

#define AL_STREAM_BUFFER_COUNT 32

class OpenALAudioStream final
{
public:
    OpenALAudioStream();
    ~OpenALAudioStream();

    void setRequireDataCallback(std::function<void()> callback) { m_requireDataCallback = callback; }
    ALuint getSource() const { return m_source; }

    bool bufferData(uint8_t *data, size_t data_size, ALenum format, int samplerate);
    bool isPlaying();
    void update();
    void reset();

    // Retro42: m_wantPlaying records whether the owner of this stream wants sound coming out of it.
    // update() restarts a source that has run dry, and without this flag it cannot tell a buffer
    // underrun (restart wanted) from a deliberate stop() or pause() (restart NOT wanted), so every
    // stop and pause was undone on the next update.
    void play() { m_wantPlaying = true; alSourcePlay(m_source); }
    void pause() { m_wantPlaying = false; alSourcePause(m_source); }
    void stop() { m_wantPlaying = false; alSourceStop(m_source); }

    void setVolume(float vol) { alSourcef(m_source, AL_GAIN, vol); }

protected:
    std::function<void()> m_requireDataCallback = nullptr;
    ALuint m_source = 0;
    ALuint m_buffers[AL_STREAM_BUFFER_COUNT] = {};
    unsigned int m_current_buffer_idx = 0;
    bool m_wantPlaying = false;
    // Retro42: buffers handed to OpenAL since the last update() call. A stopped source reports its
    // WHOLE queue as processed, including buffers queued after it stopped that have never been
    // rendered, so on a stopped source this count is what separates the already-played buffers from
    // the fresh ones. See the comment in update().
    unsigned int m_buffersQueuedSinceUpdate = 0;
};