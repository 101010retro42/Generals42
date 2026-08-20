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

// FILE: SDL3MixerAudioCache.h /////////////////////////////////////////////////////////////////////
// Retro42 @feature 13/08/2026 SDL3_mixer audio backend: file cache.
// Structure, reference counting and eviction policy are the OpenAL cache's, so the two behave the
// same under memory pressure. What changes is the payload: an AL buffer of decoded PCM becomes a
// MIX_Audio, and FFmpeg leaves the audio path entirely (it stays for video).
#pragma once

#include "SDL3MixerAudioDevice/SDL3MixerAudioManager.h"

#include <unordered_map>

struct PlayingAudio
{
	// Retro42: a synthetic id, not a device handle. The engine's AudioManager interface identifies a
	// playing sound by UnsignedInt (notifyOfAudioCompletion, findPlayingAudioFrom) and OpenAL could
	// pass its source name straight through; a MIX_Track is a pointer and does not fit. Keeping an id
	// alongside the track leaves every call site in the manager shaped exactly as upstream's.
	UnsignedInt m_source = 0;
	MIX_Track* m_track = NULL;
	SDL3MixerAudioStream* m_stream = NULL;

	PlayingAudioType m_type;
	// Retro42 @port 20/08/2026 TheSuperHackers made request events reference counted
	// (RefCountPtr<DynamicAudioEventRTS>, PR #2774); the playing entry now shares ownership with the
	// request instead of tracking a m_cleanupAudioEventRTS flag by hand.
	RefCountPtr<DynamicAudioEventRTS> m_audioEventRTS;

	// The MIX_Audio holding this file's audio data.
	MIX_Audio* m_bufferHandle = NULL;
	Bool m_requestStop;
	Int m_framesFaded;

	// Retro42: distance attenuation, which OpenAL applied inside the driver and this backend folds
	// into the track gain by hand. 1.0 for everything that is not positional.
	Real m_spatialGain = 1.0f;

	PlayingAudio() :
		m_type(PAT_INVALID),
		m_requestStop(false),
		m_source(0),
		m_framesFaded(0)
	{ }
};

struct SDL3MixerOpenAudioFile
{
	MIX_Audio* m_audio = NULL;
	UnsignedInt m_openCount = 0;
	UnsignedInt m_fileSize = 0;
	UnsignedInt m_channels = 0;
	UnsignedInt m_freq = 0;

	// Note: does not own this m_eventInfo, and should not delete it.
	const AudioEventInfo* m_eventInfo = NULL;
	Real m_duration = 0.0f;						///< milliseconds
};

struct OpenFileInfo
{
	AsciiString* filename;
	AudioEventRTS* event;

	OpenFileInfo(AsciiString *filename) : filename(filename),
																				event(NULL)
	{
	}

	OpenFileInfo(AudioEventRTS *event) : filename(NULL),
																			 event(event)
	{
	}
};

typedef std::unordered_map< AsciiString, SDL3MixerOpenAudioFile, rts::hash<AsciiString>, rts::equal_to<AsciiString> > SDL3MixerOpenFilesHash;
typedef SDL3MixerOpenFilesHash::iterator SDL3MixerOpenFilesHashIt;

class SDL3MixerAudioFileCache
{
public:
	SDL3MixerAudioFileCache();
	virtual ~SDL3MixerAudioFileCache();

	// The mixer decides what format predecoded audio is converted to, so the cache needs it before
	// anything is loaded.
	void setMixer(MIX_Mixer* mixer) { m_mixer = mixer; }

	MIX_Audio* getBufferForFile(const OpenFileInfo& fileToOpenFrom);
	void closeBuffer(MIX_Audio* bufferToClose);
	void setMaxSize(UnsignedInt size);
	Real getBufferLength(MIX_Audio* handle);

	// Note: These functions should be used for informational purposes only. For speed reasons,
	// they are not protected by the mutex, so they are not guarenteed to be valid if called from
	// outside the audio cache. They should be used as a rough estimate only.
	UnsignedInt getCurrentlyUsedSize() const { return m_currentlyUsedSize; }
	UnsignedInt getMaxSize() const { return m_maxSize; }

protected:
	void releaseOpenAudioFile(SDL3MixerOpenAudioFile* fileToRelease);

	// This function will return TRUE if it was able to free enough space, and FALSE otherwise.
	Bool freeEnoughSpaceForSample(const SDL3MixerOpenAudioFile& sampleThatNeedsSpace);

	SDL3MixerOpenFilesHash m_openFiles;
	UnsignedInt m_currentlyUsedSize;
	UnsignedInt m_maxSize;
	MIX_Mixer* m_mixer;
};
