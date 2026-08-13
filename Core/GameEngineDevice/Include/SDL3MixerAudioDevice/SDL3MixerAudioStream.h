/*
**  SDL3_mixer audio backend: streaming voice.
**  Part of Generals42, a GPL source port of Command & Conquer: Generals — Zero Hour.
**  Copyright 2026 Retro42
**
**  This program is free software: you can redistribute it and/or modify
**  it under the terms of the GNU General Public License as published by
**  the Free Software Foundation, either version 3 of the License, or
**  (at your option) any later version.
**
**  This program is distributed in the hope that it will be useful,
**  but WITHOUT ANY WARRANTY; without even the implied warranty of
**  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**  GNU General Public License for more details.
**
**  You should have received a copy of the GNU General Public License
**  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/*
**  Provenance: written for this backend. It keeps the method names of the OpenAL stream it replaces
**  (Stephan Vedder, 2025) so the manager and the video player read the same either way, but none of
**  that implementation survives here.
*/


// FILE: SDL3MixerAudioStream.h ////////////////////////////////////////////////////////////////////
// Retro42 @feature 13/08/2026 SDL3_mixer audio backend: streaming voice.
//
// One MIX_Track, fed one of two ways:
//   file  -- speech and music, handed a MIX_Audio the cache loaded without predecoding. SDL_mixer
//            holds the compressed bytes and decodes on its own thread as it mixes.
//   push  -- video, handed decoded PCM frame by frame as FFmpeg produces it.
//
// The OpenAL stream this replaces had to hand-manage a ring of queued buffers, refill it from the
// game loop and recover a source that had run dry. None of that exists here: a file-backed track
// cannot starve because SDL_mixer pulls what it needs, and a push-backed track is told not to halt
// when its input runs dry, so a late video frame leaves a gap instead of ending playback.
#pragma once

#include "always.h"
#include <SDL3_mixer/SDL_mixer.h>
#include <stdint.h>
#include <functional>

class SDL3MixerAudioStream final
{
public:
	SDL3MixerAudioStream(MIX_Mixer* mixer);
	~SDL3MixerAudioStream();

	// Retro42: kept so the manager and the video player read the same as they do against the OpenAL
	// backend. Nothing has to pull data on this backend, so nothing calls it.
	void setRequireDataCallback(std::function<void()> callback) { m_requireDataCallback = callback; }

	// Identifies this stream in AudioManager::findPlayingAudioFrom, which speaks UnsignedInt.
	UnsignedInt getSource() const { return m_sourceId; }
	MIX_Track* getTrack() const { return m_track; }

	// File-backed: play audio owned by the cache. The stream does not own it.
	Bool setAudio(MIX_Audio* audio);

	// Push-backed: hand over decoded PCM. `format` is an SDL_AudioFormat.
	Bool bufferData(uint8_t* data, size_t dataSize, SDL_AudioFormat format, int sampleRate, int channels);

	Bool isPlaying();
	void update();
	void reset();

	void play();
	void pause();
	void stop();

	void setVolume(Real vol);
	void setPanning(Real left, Real right);

protected:
	Bool ensureTrack();
	Bool ensurePushStream(SDL_AudioFormat format, int sampleRate, int channels);

	std::function<void()> m_requireDataCallback = nullptr;
	MIX_Mixer* m_mixer = NULL;
	MIX_Track* m_track = NULL;
	SDL_AudioStream* m_pushStream = NULL;		///< push path only
	SDL_AudioSpec m_pushSpec = {};
	UnsignedInt m_sourceId = 0;
	Bool m_wantPlaying = false;
	Bool m_isPushStream = false;
};
