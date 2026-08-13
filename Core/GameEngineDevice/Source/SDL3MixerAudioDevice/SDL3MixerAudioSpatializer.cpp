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


// FILE: SDL3MixerAudioSpatializer.cpp /////////////////////////////////////////////////////////////
// Retro42 @feature 13/08/2026 SDL3_mixer audio backend: spatialization.

#include "SDL3MixerAudioDevice/SDL3MixerAudioSpatializer.h"

#include <math.h>

// openal-soft 1.24.3, alc/panning.cpp:519 StereoConfig -- the decoder rows for Front Left and
// Front Right over the 2D first-order ambisonic channels (W, Y, X), N3D scaled.
//
// This decoder is SINGLE band, and that is the whole reason this port is possible at all: the
// Quad/5.1/7.1 configs are dual band, splitting the signal into two frequency ranges with
// different decode matrices, which no pair of scalar gains could reproduce. Stereo is one band,
// so a caller-supplied left/right pair carries it exactly.
static const Real DECODER_W = 5.00000000e-1f;
static const Real DECODER_Y = 2.88675135e-1f;
static const Real DECODER_X = 5.52305643e-2f;
static const Real SQRT3 = 1.73205080756887719f;		// al::numbers::sqrt3_v<float>

//-------------------------------------------------------------------------------------------------
static Real dot(const Real a[3], const Real b[3])
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

//-------------------------------------------------------------------------------------------------
static void cross(const Real a[3], const Real b[3], Real out[3])
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

//-------------------------------------------------------------------------------------------------
static void normalize(Real v[3])
{
	const Real len = sqrtf(dot(v, v));
	if (len > 0.0f) {
		const Real inv = 1.0f / len;
		v[0] *= inv; v[1] *= inv; v[2] *= inv;
	}
}

//-------------------------------------------------------------------------------------------------
SDL3MixerListener::SDL3MixerListener()
{
	m_pos[0] = m_pos[1] = m_pos[2] = 0.0f;
	m_right[0] = 1.0f; m_right[1] = 0.0f; m_right[2] = 0.0f;
	m_up[0] = 0.0f; m_up[1] = 0.0f; m_up[2] = 1.0f;
	m_at[0] = 0.0f; m_at[1] = 1.0f; m_at[2] = 0.0f;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerListener::set(const Coord3D& pos, const Coord3D& at, const Coord3D& up)
{
	Real a[3] = { at.x, at.y, at.z };
	Real u[3] = { up.x, up.y, up.z };
	normalize(a);
	normalize(u);

	// Gram-Schmidt: make up perpendicular to at, exactly as the AL spec requires.
	const Real d = dot(u, a);
	u[0] -= d * a[0]; u[1] -= d * a[1]; u[2] -= d * a[2];
	normalize(u);

	cross(a, u, m_right);
	normalize(m_right);

	for (Int i = 0; i < 3; ++i) {
		m_pos[i] = (i == 0 ? pos.x : (i == 1 ? pos.y : pos.z));
		m_at[i] = a[i];
		m_up[i] = u[i];
	}
}

//-------------------------------------------------------------------------------------------------
// openal-soft alc/alu.cpp ScaleAzimuthFront3_2: widen the front by 3/2, so +/-60 degrees covers the
// whole front hemisphere and anything beyond clamps to the side. Stereo output runs in
// RenderMode::Pairwise (alc/panning.cpp:1239), which is what applies this.
static void scaleAzimuthFront3_2(Real pos[3])
{
	if (pos[2] >= 0.0f) {
		return;					// behind the listener; -Z is forward
	}

	const Real len2d = sqrtf(pos[0] * pos[0] + pos[2] * pos[2]);
	if (!(len2d > 0.0f)) {
		return;
	}

	Real x = pos[0] / len2d;
	Real z = -pos[2] / len2d;

	if (z > 0.5f) {
		// Halve the angle, then triple it.
		x = copysignf(sqrtf((1.0f - z) * 0.5f), x);
		z = sqrtf((1.0f + z) * 0.5f);
		const Real x3 = x * 3.0f - x * x * x * 4.0f;
		const Real z3 = z * z * z * 4.0f - z * 3.0f;
		pos[0] = x3 * len2d;
		pos[2] = -z3 * len2d;
	}
	else {
		pos[0] = copysignf(len2d, pos[0]);
		pos[2] = 0.0f;
	}
}

//-------------------------------------------------------------------------------------------------
// Unit direction in listener space -> the left/right gains openal's stereo output would apply.
static void panGains(const Real dir[3], Real& outLeft, Real& outRight)
{
	Real pos[3] = { dir[0], dir[1], dir[2] };
	scaleAzimuthFront3_2(pos);

	// core/mixer.h CalcDirectionCoeffs -> CalcAmbiCoeffs(-x, y, -z), keeping only the three channels
	// the 2D decoder reads (ACN 0, 1 and 3). Elevation lands in ACN 2, which a 2D decoder discards --
	// but it still shrinks these two, because the direction is a 3D unit vector. That is why passing
	// the raw 3D direction reproduces openal's elevation behaviour without any extra work.
	const Real w = 1.0f;
	const Real y = SQRT3 * -pos[0];
	const Real x = SQRT3 * -pos[2];

	outLeft = DECODER_W * w + DECODER_Y * y + DECODER_X * x;
	outRight = DECODER_W * w - DECODER_Y * y + DECODER_X * x;

	// Between roughly 100 and 115 degrees off centre openal's decoder produces a small negative
	// (phase inverted) gain on the quiet channel, worst case -0.0091 while the loud channel sits at
	// 0.93. MIX_SetTrackStereo clamps negatives to zero, so clamp here and stay in step with it.
	if (outLeft < 0.0f) outLeft = 0.0f;
	if (outRight < 0.0f) outRight = 0.0f;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerSpatialize(const SDL3MixerListener& listener, const Coord3D& sourcePos,
	Real ref, Real maxDist, Real rolloff, SDL3MixerPanning& out)
{
	const Real rel[3] = {
		sourcePos.x - listener.m_pos[0],
		sourcePos.y - listener.m_pos[1],
		sourcePos.z - listener.m_pos[2]
	};

	// World space -> listener space (right, up, backward); forward is -Z.
	Real lx = dot(listener.m_right, rel);
	Real ly = dot(listener.m_up, rel);
	Real lz = -dot(listener.m_at, rel);

	const Real dist = sqrtf(lx * lx + ly * ly + lz * lz);

	// AL_INVERSE_DISTANCE_CLAMPED. Measured against openal-soft: ref <= 0 plays unattenuated there,
	// and max < ref behaves as max == ref. Both are degenerate INI cases, both are reproduced.
	if (ref <= 0.0f) {
		ref = 1.0f;
		rolloff = 0.0f;
	}
	if (maxDist < ref) {
		maxDist = ref;
	}

	Real d = dist;
	if (d < ref) d = ref;
	if (d > maxDist) d = maxDist;

	const Real denom = ref + rolloff * (d - ref);
	out.m_gain = (denom > 0.0f) ? (ref / denom) : 1.0f;

	// A source sitting on the listener has no direction, so put it dead ahead. OpenAL does the same:
	// zero distance means no panning.
	if (dist > 0.0f) {
		const Real inv = 1.0f / dist;
		lx *= inv; ly *= inv; lz *= inv;
	}
	else {
		lx = 0.0f; ly = 0.0f; lz = -1.0f;
	}

	const Real dir[3] = { lx, ly, lz };
	panGains(dir, out.m_left, out.m_right);
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerPanningForNonPositional(SDL3MixerPanning& out, Int channels)
{
	out.m_gain = 1.0f;

	if (channels >= 2) {
		// Multichannel: openal hands the channels straight to the speakers.
		out.m_left = 1.0f;
		out.m_right = 1.0f;
		return;
	}

	const Real ahead[3] = { 0.0f, 0.0f, -1.0f };
	panGains(ahead, out.m_left, out.m_right);		// 0.595662 both channels
}
