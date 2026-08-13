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

// FILE: SDL3MixerAudioCache.cpp ///////////////////////////////////////////////////////////////////
// Retro42 @feature 13/08/2026 SDL3_mixer audio backend: file cache.

#include "SDL3MixerAudioCache.h"

#include "Common/AudioEventInfo.h"
#include "Common/AudioEventRTS.h"
#include "Common/file.h"
#include "Common/FileSystem.h"

#include <SDL3/SDL_iostream.h>

#include <cstring>
#include <limits>

//-------------------------------------------------------------------------------------------------
SDL3MixerAudioFileCache::SDL3MixerAudioFileCache() :
	m_maxSize(14*1024*1024),
	m_currentlyUsedSize(0),
	m_mixer(NULL)
{
}

//-------------------------------------------------------------------------------------------------
SDL3MixerAudioFileCache::~SDL3MixerAudioFileCache()
{
	// Free all the samples that are open.
	SDL3MixerOpenFilesHashIt it;
	for (it = m_openFiles.begin(); it != m_openFiles.end(); ++it) {
		if (it->second.m_openCount > 0) {
			DEBUG_CRASH(("Sample '%s' is still playing, and we're trying to quit.\n",
				it->second.m_eventInfo ? it->second.m_eventInfo->m_audioName.str() : "<unnamed>"));
		}

		releaseOpenAudioFile(&it->second);
		// Don't erase it from the map, cause it makes this whole process way more complicated, and
		// we're about to go away anyways.
	}
}

//-------------------------------------------------------------------------------------------------
// Retro42: whether SDL_mixer should decode this file up front or keep it compressed and decode
// during playback. Measured trade-off (harness/sdl3mixer-spike): predecoding a 3 minute music track
// costs about 31 MB against about 3 MB compressed, and the whole speech bank would be roughly 1 GB
// predecoded against 254 MB on disk. Sound effects are short and play often, so decoding them once
// is the cheapest per voice; speech and music are long and play one at a time, so they stream.
// Streaming here does NOT mean reading from disk during playback: SDL_mixer holds the compressed
// bytes in RAM and every track decodes from that shared buffer, so a stalled game loop cannot
// starve a stream the way the OpenAL queue could.
static Bool shouldPredecode(const AudioEventRTS* event)
{
	if (!event) {
		// A bare filename lookup, which is getFileLengthMS asking how long something is. It only
		// needs the duration, so never pay for a decode.
		return FALSE;
	}

	const AudioEventInfo* info = event->getAudioEventInfo();
	if (!info) {
		return TRUE;
	}

	return (info->m_soundType != AT_Streaming) && (info->m_soundType != AT_Music);
}

//-------------------------------------------------------------------------------------------------
MIX_Audio* SDL3MixerAudioFileCache::getBufferForFile(const OpenFileInfo &fileInfo)
{
	AudioEventRTS *eventToOpenFrom = fileInfo.event;

	AsciiString strToFind;
	if (eventToOpenFrom)
	{
		switch (eventToOpenFrom->getNextPlayPortion())
		{
		case PP_Attack:
			strToFind = eventToOpenFrom->getAttackFilename();
			break;
		case PP_Sound:
			strToFind = eventToOpenFrom->getFilename();
			break;
		case PP_Decay:
			strToFind = eventToOpenFrom->getDecayFilename();
			break;
		case PP_Done:
			return NULL;
		}
	}
	else
	{
		if (fileInfo.filename)
		{
			strToFind = *fileInfo.filename;
		}
		else
		{
			DEBUG_CRASH(("No filename to open\n"));
			return NULL;
		}
	}

	auto it = m_openFiles.find(strToFind);

	if (it != m_openFiles.end()) {
		++it->second.m_openCount;
		return it->second.m_audio;
	}

	// Couldn't find the file, so actually open it.
	File* file = TheFileSystem->openFile(strToFind.str());
	if (!file) {
		DEBUG_ASSERTLOG(strToFind.isEmpty(), ("Missing Audio File: '%s'\n", strToFind.str()));
		return NULL;
	}

	const UnsignedInt fileSize = file->size();
	if (fileSize == 0) {
		file->close();
		DEBUG_LOG(("Empty audio file: '%s'\n", strToFind.str()));
		return NULL;
	}

	// readEntireAndClose hands us the bytes and closes the file; we own the buffer. SDL_mixer copies
	// what it needs into its own storage during the load (either the decoded PCM or the compressed
	// bytes), so the buffer can go as soon as the load returns.
	char* fileData = file->readEntireAndClose();
	if (!fileData) {
		DEBUG_LOG(("Failed to read audio file: '%s'\n", strToFind.str()));
		return NULL;
	}

	SDL_IOStream* io = SDL_IOFromConstMem(fileData, fileSize);
	if (!io) {
		delete[] fileData;
		DEBUG_LOG(("Failed to wrap audio file '%s': %s\n", strToFind.str(), SDL_GetError()));
		return NULL;
	}

	SDL3MixerOpenAudioFile openedAudioFile;
	openedAudioFile.m_eventInfo = eventToOpenFrom ? eventToOpenFrom->getAudioEventInfo() : NULL;
	// closeio: SDL_mixer closes the SDL_IOStream for us, including on failure.
	openedAudioFile.m_audio = MIX_LoadAudio_IO(m_mixer, io, shouldPredecode(eventToOpenFrom) == TRUE, true);

	delete[] fileData;

	if (!openedAudioFile.m_audio) {
		// Retro42: only ZH English was surveyed when this backend was written, and every asset in it
		// loads through SDL_mixer's own WAV and MP3 decoders. Another language pack or a mod could
		// still ship something unsupported, so a load failure has to be survivable: the sound is
		// dropped, exactly as a missing file is, and everything else keeps playing.
		DEBUG_LOG(("SDL_mixer could not load audio file '%s': %s\n", strToFind.str(), SDL_GetError()));
		return NULL;
	}

	SDL_AudioSpec spec;
	if (MIX_GetAudioFormat(openedAudioFile.m_audio, &spec)) {
		openedAudioFile.m_channels = (UnsignedInt)spec.channels;
		openedAudioFile.m_freq = (UnsignedInt)spec.freq;
	}

	const Sint64 durationFrames = MIX_GetAudioDuration(openedAudioFile.m_audio);
	if (durationFrames >= 0) {
		openedAudioFile.m_duration = (Real)MIX_AudioFramesToMS(openedAudioFile.m_audio, durationFrames);
	}
	else {
		// MIX_DURATION_UNKNOWN or MIX_DURATION_INFINITE. Report zero, which is what the engine gets
		// today for anything it cannot measure.
		openedAudioFile.m_duration = 0.0f;
		DEBUG_LOG(("Audio file '%s' reports no duration\n", strToFind.str()));
	}

	// Retro42: the budget counts file bytes, not decoded bytes, because that is what the OpenAL cache
	// counts and the 14 MiB ceiling was picked against it. Predecoded ADPCM really occupies several
	// times its file size in RAM under both backends, so this understates both equally.
	openedAudioFile.m_fileSize = fileSize;
	m_currentlyUsedSize += openedAudioFile.m_fileSize;
	if (m_currentlyUsedSize > m_maxSize) {
		DEBUG_LOG(("Audio Cache is full, trying to free some space\n"));
		// We need to free some samples, or we're not going to be able to play this sound.
		if (!freeEnoughSpaceForSample(openedAudioFile)) {
			DEBUG_LOG(("Couldn't free enough space for sample\n"));
			m_currentlyUsedSize -= openedAudioFile.m_fileSize;
			releaseOpenAudioFile(&openedAudioFile);
			return NULL;
		}
	}

	m_openFiles[strToFind] = openedAudioFile;
	return openedAudioFile.m_audio;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioFileCache::closeBuffer(MIX_Audio* bufferToClose)
{
	if (!bufferToClose) {
		return;
	}

	SDL3MixerOpenFilesHash::iterator it;
	for (it = m_openFiles.begin(); it != m_openFiles.end(); ++it) {
		if (it->second.m_audio == bufferToClose) {
			if (it->second.m_openCount > 0) {
				--it->second.m_openCount;
			}
			return;
		}
	}
}

//-------------------------------------------------------------------------------------------------
Real SDL3MixerAudioFileCache::getBufferLength(MIX_Audio* handle)
{
	if (!handle) {
		return 0.0f;
	}

	for (auto it = m_openFiles.begin(); it != m_openFiles.end(); ++it) {
		if (it->second.m_audio == handle) {
			return it->second.m_duration;
		}
	}

	return 0.0f;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioFileCache::setMaxSize(UnsignedInt size)
{
	// Protect the function, in case we're trying to use this value elsewhere.

	// Hardcoded to 14MiB for now, this is a workaround for the limit
	//  set by the default config files being 4MB and causing needless reloads.
	//m_maxSize = size;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioFileCache::releaseOpenAudioFile(SDL3MixerOpenAudioFile* fileToRelease)
{
	if (fileToRelease->m_openCount > 0) {
		// This thing needs to be terminated IMMEDIATELY.
		TheAudio->closeAnySamplesUsingFile((const void*)fileToRelease->m_audio);
	}

	if (fileToRelease->m_audio)
	{
		MIX_DestroyAudio(fileToRelease->m_audio);
	}
	fileToRelease->m_audio = NULL;
	fileToRelease->m_eventInfo = NULL;
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioFileCache::freeEnoughSpaceForSample(const SDL3MixerOpenAudioFile& sampleThatNeedsSpace)
{
	Int spaceRequired = m_currentlyUsedSize - m_maxSize;
	Int runningTotal = 0;
	// GeneralsX @bugfix fbraz3 16/04/2026 Handle cache entries without AudioEventInfo (filename-only loads).
	const Int requestedPriority = sampleThatNeedsSpace.m_eventInfo
		? sampleThatNeedsSpace.m_eventInfo->m_priority
		: std::numeric_limits<Int>::min();

	std::list<AsciiString> filesToClose;
	// First, search for any samples that have ref counts of 0. They are low-hanging fruit, and
	// should be considered immediately.
	SDL3MixerOpenFilesHashIt it;
	for (it = m_openFiles.begin(); it != m_openFiles.end(); ++it) {
		if (it->second.m_openCount == 0) {
			// This is said low-hanging fruit.
			filesToClose.push_back(it->first);

			runningTotal += it->second.m_fileSize;

			if (runningTotal >= spaceRequired) {
				break;
			}
		}
	}

	// If we don't have enough space yet, then search through the events who have a count of 1 or more
	// and who are lower priority than this sound.
	// Mical said that at this point, sounds shouldn't care if other sounds are interruptable or not.
	// Kill any files of lower priority necessary to clear our the buffer.
	if (runningTotal < spaceRequired) {
		for (it = m_openFiles.begin(); it != m_openFiles.end(); ++it) {
			if (it->second.m_openCount > 0) {
				const Int candidatePriority = it->second.m_eventInfo
					? it->second.m_eventInfo->m_priority
					: std::numeric_limits<Int>::min();
				if (candidatePriority < requestedPriority) {
					filesToClose.push_back(it->first);
					runningTotal += it->second.m_fileSize;

					if (runningTotal >= spaceRequired) {
						break;
					}
				}
			}
		}
	}

	// We weren't able to find enough sounds to truncate. Therefore, this sound is not going to play.
	if (runningTotal < spaceRequired) {
		return FALSE;
	}

	std::list<AsciiString>::iterator ait;
	for (ait = filesToClose.begin(); ait != filesToClose.end(); ++ait) {
		SDL3MixerOpenFilesHashIt itToErase = m_openFiles.find(*ait);
		if (itToErase != m_openFiles.end()) {
			releaseOpenAudioFile(&itToErase->second);
			m_currentlyUsedSize -= itToErase->second.m_fileSize;
			m_openFiles.erase(itToErase);
		}
	}

	return TRUE;
}
