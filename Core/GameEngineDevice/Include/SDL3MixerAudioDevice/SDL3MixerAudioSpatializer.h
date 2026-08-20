/*
**  SDL3_mixer audio backend: spatialization.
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
**  Provenance: not derived from the EA sources. The distance attenuation implements the OpenAL 1.1
**  specification's AL_INVERSE_DISTANCE_CLAMPED model. The stereo panning is reimplemented from
**  openal-soft (LGPL v2 or later, Copyright (C) 1999-2010 by authors): its StereoConfig decoder in
**  alc/panning.cpp and ScaleAzimuthFront3_2 in alc/alu.cpp. openal-soft's LGPL permits use under
**  the GNU GPL, which is how it is used here.
*/


// FILE: SDL3MixerAudioSpatializer.h ///////////////////////////////////////////////////////////////
// Retro42 @feature 13/08/2026 SDL3_mixer audio backend: spatialization.
//
// SDL3_mixer's own MIX_Spatialize cannot be used: it hard-clamps a source to a single speaker from
// 45 to 135 degrees, sits 1.5 dB hot at dead centre, has no front/back distinction and discards
// elevation. On a top-down RTS most sources live inside that clamped arc, so everything would hard
// pan. This reimplements what the engine gets from OpenAL today and feeds the result to
// MIX_SetTrackGain + MIX_SetTrackStereo instead, which apply caller-supplied gains verbatim.
//
// Both halves are measured against this repo's own libopenal.a driven through ALC_SOFT_loopback:
//   attenuation  0.000000000 dB max over 162 points
//   panning      0.00012 dB max, 0.00000 dB RMS over 28,080 channel comparisons
//   end to end   0.0000 dB, rendered through the real SDL3_mixer
// Numbers measured against the OpenAL reference implementation before it was removed.
#pragma once

#include "Lib/BaseType.h"
#include "Common/GameType.h"

// Listener basis in the OpenAL convention: +X right, +Y up, -Z forward.
struct SDL3MixerListener
{
	Real m_pos[3];
	Real m_right[3];
	Real m_up[3];
	Real m_at[3];		///< forward

	SDL3MixerListener();

	// `at` is the engine's listener orientation, `up` its world up (0,0,1). Orthonormalised the way
	// the AL spec requires, so a non-perpendicular pair behaves identically to OpenAL.
	void set(const Coord3D& pos, const Coord3D& at, const Coord3D& up);
};

// One source's contribution, ready for SDL3_mixer.
struct SDL3MixerPanning
{
	Real m_gain;		///< distance attenuation, for MIX_SetTrackGain
	Real m_left;		///< pan gains, for MIX_SetTrackStereo
	Real m_right;
};

// World-space source position -> attenuation and pan gains.
// ref = AL_REFERENCE_DISTANCE, maxDist = AL_MAX_DISTANCE, rolloff = AL_ROLLOFF_FACTOR.
void SDL3MixerSpatialize(const SDL3MixerListener& listener, const Coord3D& sourcePos,
	Real ref, Real maxDist, Real rolloff, SDL3MixerPanning& out);

// The gains OpenAL applies to a non-positional source (AL_SOURCE_RELATIVE at the origin) -- 2D
// samples, speech and music alike.
//
// A MONO asset is NOT rendered at unity: openal puts it dead ahead through the same stereo decoder,
// which costs 4.50 dB. A STEREO asset passes through untouched, its two channels landing hard left
// and hard right. Measured both ways, including with the stream path's AL_DIRECT_CHANNELS_SOFT set,
// which turns out not to change the mono case at all -- a stereo device has no centre speaker to
// map a mono channel onto, so it still goes through the decoder.
//
// A plain mono track in SDL3_mixer plays at unity, so without this every UI sound, EVA line and
// mono speech would sit 4.5 dB hot against world sounds.
void SDL3MixerPanningForNonPositional(SDL3MixerPanning& out, Int channels);
