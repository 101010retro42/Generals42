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

// Retro42 audio diagnostics.
//
// Silent unless GENERALS42_AUDIOLOG is set. Level 1 logs what a listener would notice:
// speech and music starting, stopping and how long each lived, why an event was refused,
// the uninterruptible-speech latch, streams running dry, and the load-screen audio pump.
// Level 2 adds every sound effect event, which is a firehose in a real battle.
//
// Every line is "[AUDIOLOG] t=<ms since first log> f=<logic frame> <text>", so a capture
// reads with:  grep '\[AUDIOLOG\]' <logfile>
//
// Both audio backends carry the same probe points, which is what makes them comparable:
// a backend swap is validated by diffing speech lifetimes and script frames between two
// runs of harness/gcbench.sh rather than by listening. See harness/sdl3mixer-spike/README.md.

#pragma once

#include <cstdio>
#include <cstdlib>
#include <chrono>

#include "GameLogic/GameLogic.h"

// Level 1 (GENERALS42_AUDIOLOG=1): speech and music events, stream starts and stops, the
// disallow-speech latch, the load-screen pump, and video. Quiet enough to read.
// Level 2 (GENERALS42_AUDIOLOG=2): adds every sound effect event and every per-effect denial.
// That is a few million lines in a long run, so only use it when chasing a specific effect.
inline int retro42AudioLogLevel()
{
	static int level = -1;
	if (level < 0)
	{
		const char *env = getenv("GENERALS42_AUDIOLOG");
		level = (env == nullptr) ? 0 : (atoi(env) > 0 ? atoi(env) : 1);
	}
	return level;
}

inline bool retro42AudioLogOn()
{
	return retro42AudioLogLevel() >= 1;
}

inline unsigned long retro42AudioLogMs()
{
	static const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
	return (unsigned long)std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now() - start).count();
}

inline int retro42AudioLogFrame()
{
	return TheGameLogic ? (int)TheGameLogic->getFrame() : -1;
}

#define RETRO42_AUDIOLOG_LVL(level, ...)                                            \
	do {                                                                            \
		if (retro42AudioLogLevel() >= (level)) {                                    \
			fprintf(stderr, "[AUDIOLOG] t=%lu f=%d ",                               \
				retro42AudioLogMs(), retro42AudioLogFrame());                       \
			fprintf(stderr, __VA_ARGS__);                                           \
			fprintf(stderr, "\n");                                                  \
			fflush(stderr);                                                         \
		}                                                                           \
	} while (0)

#define RETRO42_AUDIOLOG(...) RETRO42_AUDIOLOG_LVL(1, __VA_ARGS__)
