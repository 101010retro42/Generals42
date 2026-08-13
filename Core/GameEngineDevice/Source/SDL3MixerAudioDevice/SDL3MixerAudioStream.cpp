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


// FILE: SDL3MixerAudioStream.cpp //////////////////////////////////////////////////////////////////
// Retro42 @feature 13/08/2026 SDL3_mixer audio backend: streaming voice.

#include "SDL3MixerAudioDevice/SDL3MixerAudioStream.h"
#include "SDL3MixerAudioDevice/SDL3MixerAudioSpatializer.h"

#include "Common/Debug.h"

//-------------------------------------------------------------------------------------------------
// Retro42: ids for findPlayingAudioFrom. Never reuse 0, which the manager reads as "no stream".
static UnsignedInt s_nextStreamId = 1;

//-------------------------------------------------------------------------------------------------
SDL3MixerAudioStream::SDL3MixerAudioStream(MIX_Mixer* mixer) :
	m_mixer(mixer),
	m_track(NULL),
	m_pushStream(NULL),
	m_sourceId(s_nextStreamId++),
	m_wantPlaying(false),
	m_isPushStream(false)
{
	if (s_nextStreamId == 0) {
		s_nextStreamId = 1;
	}
	ensureTrack();
}

//-------------------------------------------------------------------------------------------------
SDL3MixerAudioStream::~SDL3MixerAudioStream()
{
	if (m_track) {
		MIX_StopTrack(m_track, 0);
		MIX_DestroyTrack(m_track);
		m_track = NULL;
	}
	if (m_pushStream) {
		SDL_DestroyAudioStream(m_pushStream);
		m_pushStream = NULL;
	}
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioStream::ensureTrack()
{
	if (m_track) {
		return TRUE;
	}
	if (!m_mixer) {
		return FALSE;
	}

	m_track = MIX_CreateTrack(m_mixer);
	if (!m_track) {
		DEBUG_LOG(("Failed to create a mixer track: %s\n", SDL_GetError()));
		return FALSE;
	}

	return TRUE;
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioStream::setAudio(MIX_Audio* audio)
{
	if (!ensureTrack() || !audio) {
		return FALSE;
	}

	m_isPushStream = FALSE;
	if (!MIX_SetTrackAudio(m_track, audio)) {
		DEBUG_LOG(("Failed to assign audio to a mixer track: %s\n", SDL_GetError()));
		return FALSE;
	}

	// Match the level OpenAL gives a non-positional source of this channel count.
	SDL_AudioSpec spec;
	const Int channels = MIX_GetAudioFormat(audio, &spec) ? (Int)spec.channels : 1;
	SDL3MixerPanning pan;
	SDL3MixerPanningForNonPositional(pan, channels);
	setPanning(pan.m_left, pan.m_right);

	return TRUE;
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioStream::ensurePushStream(SDL_AudioFormat format, int sampleRate, int channels)
{
	if (m_pushStream) {
		// The video's format can change between movies, and the same stream object is shared by all
		// of them, so retune the input side rather than rebuilding the track.
		if (m_pushSpec.format != format || m_pushSpec.freq != sampleRate || m_pushSpec.channels != channels) {
			SDL_AudioSpec spec;
			spec.format = format;
			spec.channels = channels;
			spec.freq = sampleRate;
			if (!SDL_SetAudioStreamFormat(m_pushStream, &spec, NULL)) {
				DEBUG_LOG(("Failed to retune the video audio stream: %s\n", SDL_GetError()));
				return FALSE;
			}
			m_pushSpec = spec;

			SDL3MixerPanning pan;
			SDL3MixerPanningForNonPositional(pan, (Int)channels);
			setPanning(pan.m_left, pan.m_right);
		}
		return TRUE;
	}

	if (!ensureTrack()) {
		return FALSE;
	}

	SDL_AudioSpec spec;
	spec.format = format;
	spec.channels = channels;
	spec.freq = sampleRate;

	m_pushStream = SDL_CreateAudioStream(&spec, NULL);
	if (!m_pushStream) {
		DEBUG_LOG(("Failed to create the video audio stream: %s\n", SDL_GetError()));
		return FALSE;
	}
	m_pushSpec = spec;
	m_isPushStream = TRUE;

	if (!MIX_SetTrackAudioStream(m_track, m_pushStream)) {
		DEBUG_LOG(("Failed to attach the video audio stream to a track: %s\n", SDL_GetError()));
		SDL_DestroyAudioStream(m_pushStream);
		m_pushStream = NULL;
		return FALSE;
	}

	// Same level rule as any other non-positional source.
	SDL3MixerPanning pan;
	SDL3MixerPanningForNonPositional(pan, (Int)channels);
	setPanning(pan.m_left, pan.m_right);

	return TRUE;
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioStream::bufferData(uint8_t* data, size_t dataSize, SDL_AudioFormat format,
	int sampleRate, int channels)
{
	if (!data || dataSize == 0 || channels <= 0 || sampleRate <= 0) {
		return FALSE;
	}

	if (!ensurePushStream(format, sampleRate, channels)) {
		return FALSE;
	}

	return SDL_PutAudioStreamData(m_pushStream, data, (int)dataSize) ? TRUE : FALSE;
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioStream::isPlaying()
{
	return (m_track && MIX_TrackPlaying(m_track)) ? TRUE : FALSE;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioStream::update()
{
	// Nothing to do. The OpenAL stream refilled its buffer queue and revived a source that had run
	// dry here; SDL_mixer pulls its own data on the audio thread, so there is no queue to service and
	// no underrun to recover from. Kept so the manager and the video player read the same either way.
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioStream::reset()
{
	m_wantPlaying = FALSE;

	if (m_track) {
		MIX_StopTrack(m_track, 0);
	}

	// GeneralsX @bugfix fbraz3 20/04/2026 Clear pending audio so video sound does not bleed into
	// gameplay after the loading screen closes the stream.
	// Issue: https://github.com/fbraz3/GeneralsX/issues/38
	if (m_pushStream) {
		SDL_ClearAudioStream(m_pushStream);
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioStream::play()
{
	if (!m_track) {
		return;
	}

	m_wantPlaying = TRUE;

	if (MIX_TrackPaused(m_track)) {
		MIX_ResumeTrack(m_track);
		return;
	}

	if (MIX_TrackPlaying(m_track)) {
		return;
	}

	SDL_PropertiesID options = SDL_CreateProperties();
	if (options && m_isPushStream) {
		// A push-backed track is fed as the video decodes, so it will run dry between frames. Halting
		// on an exhausted input would end the movie's audio at the first gap.
		SDL_SetBooleanProperty(options, MIX_PROP_PLAY_HALT_WHEN_EXHAUSTED_BOOLEAN, false);
	}

	if (!MIX_PlayTrack(m_track, options)) {
		DEBUG_LOG(("Failed to play a mixer track: %s\n", SDL_GetError()));
	}

	if (options) {
		SDL_DestroyProperties(options);
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioStream::pause()
{
	m_wantPlaying = FALSE;
	if (m_track) {
		MIX_PauseTrack(m_track);
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioStream::stop()
{
	m_wantPlaying = FALSE;
	if (m_track) {
		MIX_StopTrack(m_track, 0);
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioStream::setVolume(Real vol)
{
	if (m_track) {
		MIX_SetTrackGain(m_track, vol);
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioStream::setPanning(Real left, Real right)
{
	if (!m_track) {
		return;
	}

	MIX_StereoGains gains;
	gains.left = left;
	gains.right = right;
	MIX_SetTrackStereo(m_track, &gains);
}
