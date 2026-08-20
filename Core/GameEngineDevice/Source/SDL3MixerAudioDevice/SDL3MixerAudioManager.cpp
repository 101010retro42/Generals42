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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

// FILE: SDL3MixerAudioManager.cpp 
/*---------------------------------------------------------------------------*/
/* EA Pacific                                                                */
/* Confidential Information	                                                 */
/* Copyright (C) 2001 - All Rights Reserved                                  */
/* DO NOT DISTRIBUTE                                                         */
/*---------------------------------------------------------------------------*/
/* Project:    RTS3                                                          */
/* File name:  SDL3MixerAudioManager.cpp                                         */
/* Created:    Stephan Vedder, 3/9/2025s                              */
/* Desc:       This is the implementation for the SDL3MixerAudioManager, which   */
/*						 interfaces with the Miles Sound System.                       */
/* Revision History:                                                         */
/*		3/9/2025 : Initial creation                                           */
/*---------------------------------------------------------------------------*/

#include "Lib/BaseType.h"
#include "SDL3MixerAudioDevice/SDL3MixerAudioManager.h"
#include "SDL3MixerAudioDevice/SDL3MixerAudioStream.h"
#include "SDL3MixerAudioCache.h"

#include "Common/AudioAffect.h"
#include "Common/AudioHandleSpecialValues.h"
#include "Common/AudioRequest.h"
#include "Common/AudioSettings.h"
#include "Common/AsciiString.h"
#include "Common/AudioEventInfo.h"
#include "Common/FileSystem.h"
#include "Common/GameCommon.h"
#include "Common/GameSounds.h"
#include "Common/CRCDebug.h"
#include "Common/GlobalData.h"

#include "GameClient/DebugDisplay.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameClient.h"
#include "GameClient/VideoPlayer.h"
#include "GameClient/View.h"

#include "GameLogic/GameLogic.h"
// Retro42 audio diagnostic - REMOVE
#include "Common/Retro42AudioProbe.h"
#include "GameLogic/TerrainLogic.h"
// GeneralsX @bugfix fbraz3 24/06/2026 Save and restore FPU precision mode when calling audio manager entrypoints.
#include "GameLogic/FPUControl.h"

#include "Common/file.h"

#include <SDL3/SDL.h>
#include <SDL3_mixer/SDL_mixer.h>

#ifdef _INTERNAL
//#pragma optimize("", off)
//#pragma MESSAGE("************************************** WARNING, optimization disabled for debugging purposes")
#endif

enum { INFINITE_LOOP_COUNT = 1000000 };

// Retro42: OpenAL reported "this sound has run out of data" through its source state; a mixer track
// reports it by no longer being in the playing state. Paused is deliberately NOT stopped, exactly as
// AL_PAUSED was not AL_STOPPED -- otherwise pausing the game would release every paused stream on
// the next update. A track that was never created counts as stopped: the sound never started.
static inline bool trackIsStopped(MIX_Track* track)
{
	return (track == NULL) || (!MIX_TrackPlaying(track) && !MIX_TrackPaused(track));
}

//-------------------------------------------------------------------------------------------------
SDL3MixerAudioManager::SDL3MixerAudioManager() :
	m_providerCount(1),
	m_selectedProvider(PROVIDER_ERROR),
	m_selectedSpeakerType(0),
	m_lastProvider(PROVIDER_ERROR),
	m_mixer(NULL),
	m_mixerInitialized(false),
	m_num2DSamples(0),
	m_num3DSamples(0),
	m_numStreams(0),
	m_binkAudio(NULL),
	m_pref3DProvider(AsciiString::TheEmptyString),
	m_prefSpeaker(AsciiString::TheEmptyString)
{
	m_audioCache = NEW SDL3MixerAudioFileCache;
	m_provider3D[0].name = "Miles Fast 2D Positional Audio";
	m_provider3D[0].m_isValid = true;
}

//-------------------------------------------------------------------------------------------------
SDL3MixerAudioManager::~SDL3MixerAudioManager()
{
	DEBUG_ASSERTCRASH(m_binkAudio == NULL, ("Leaked a Bink handle. Chuybregts"));
	releaseHandleForBink();
	closeDevice();
	delete m_audioCache;

	DEBUG_ASSERTCRASH(this == TheAudio, ("Umm...\n"));
	TheAudio = NULL;
}

//-------------------------------------------------------------------------------------------------
#if defined(_DEBUG) || defined(_INTERNAL)
AudioHandle SDL3MixerAudioManager::addAudioEvent(const AudioEventRTS* eventToAdd)
{
	ScopedFPUGuard fpuGuard;
	if (TheGlobalData->m_preloadReport) {
		if (!eventToAdd->getEventName().isEmpty()) {
			m_allEventsLoaded.insert(eventToAdd->getEventName());
		}
	}

	return AudioManager::addAudioEvent(eventToAdd);
}
#endif

#if defined(_DEBUG) || defined(_INTERNAL)
//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::audioDebugDisplay(DebugDisplayInterface* dd, void*, FILE* fp)
{
	std::list<PlayingAudio*>::iterator it;

	static char buffer[128] = { 0 };
	if (buffer[0] == 0) {
		const int ver = MIX_Version();
		snprintf(buffer, sizeof(buffer), "%d.%d.%d", ver / 1000000, (ver / 1000) % 1000, ver % 1000);
	}

	Coord3D lookPos;
	TheTacticalView->getPosition(&lookPos);
	lookPos.z = TheTerrainLogic->getGroundHeight(lookPos.x, lookPos.y);
	const Coord3D* mikePos = TheAudio->getListenerPosition();
	Coord3D distanceVector = TheTacticalView->get3DCameraPosition();
	distanceVector.sub(mikePos);

	Int now = TheGameLogic->getFrame();
	static Int lastCheck = now;
	//const Int frames = 60;
	static Int latency = 0;
	static Int worstLatency = 0;

	if (dd)
	{
		dd->printf("SDL_mixer version: %s    ", buffer);
		dd->printf("Memory Usage : %d/%d\n", m_audioCache->getCurrentlyUsedSize(), m_audioCache->getMaxSize());
		dd->printf("Sound: %s    ", (isOn(AudioAffect_Sound) ? "Yes" : "No"));
		dd->printf("3DSound: %s    ", (isOn(AudioAffect_Sound3D) ? "Yes" : "No"));
		dd->printf("Speech: %s    ", (isOn(AudioAffect_Speech) ? "Yes" : "No"));
		dd->printf("Music: %s\n", (isOn(AudioAffect_Music) ? "Yes" : "No"));
		dd->printf("Channels Available: ");
		dd->printf("%d Sounds    ", m_sound->getAvailableSamples());

		dd->printf("%d 3D Sounds\n", m_sound->getAvailable3DSamples());
		dd->printf("Volume: ");
		dd->printf("Sound: %d    ", REAL_TO_INT(m_soundVolume * 100.0f));
		dd->printf("3DSound: %d    ", REAL_TO_INT(m_sound3DVolume * 100.0f));
		dd->printf("Speech: %d    ", REAL_TO_INT(m_speechVolume * 100.0f));
		dd->printf("Music: %d\n", REAL_TO_INT(m_musicVolume * 100.0f));
		dd->printf("Current 3D Provider: %s    ",

			TheAudio->getProviderName(m_selectedProvider).str());
		dd->printf("Current Speaker Type: %s\n", TheAudio->translateUnsignedIntToSpeakerType(TheAudio->getSpeakerType()).str());

		dd->printf("Looking at: (%d,%d,%d) -- Microphone at: (%d,%d,%d)\n",
			(Int)lookPos.x, (Int)lookPos.y, (Int)lookPos.z, (Int)mikePos->x, (Int)mikePos->y, (Int)mikePos->z);
		dd->printf("Camera distance from microphone: %d -- Zoom Volume: %d%%\n",
			(Int)distanceVector.length(), (Int)(TheAudio->getZoomVolume() * 100.0f));
		dd->printf("Worst latency: %d -- Current latency: %d\n", worstLatency, latency);

		dd->printf("-----------------------------------------------------------\n");
		dd->printf("Playing Audio\n");
	}
	if (fp)
	{
		fprintf(fp, "Miles Sound System version: %s    ", buffer);
		fprintf(fp, "Memory Usage : %d/%d\n", m_audioCache->getCurrentlyUsedSize(), m_audioCache->getMaxSize());
		fprintf(fp, "Sound: %s    ", (isOn(AudioAffect_Sound) ? "Yes" : "No"));
		fprintf(fp, "3DSound: %s    ", (isOn(AudioAffect_Sound3D) ? "Yes" : "No"));
		fprintf(fp, "Speech: %s    ", (isOn(AudioAffect_Speech) ? "Yes" : "No"));
		fprintf(fp, "Music: %s\n", (isOn(AudioAffect_Music) ? "Yes" : "No"));
		fprintf(fp, "Channels Available: ");
		fprintf(fp, "%d Sounds    ", m_sound->getAvailableSamples());
		fprintf(fp, "%d 3D Sounds\n", m_sound->getAvailable3DSamples());
		fprintf(fp, "Volume: ");
		fprintf(fp, "Sound: %d    ", REAL_TO_INT(m_soundVolume * 100.0f));
		fprintf(fp, "3DSound: %d    ", REAL_TO_INT(m_sound3DVolume * 100.0f));
		fprintf(fp, "Speech: %d    ", REAL_TO_INT(m_speechVolume * 100.0f));
		fprintf(fp, "Music: %d\n", REAL_TO_INT(m_musicVolume * 100.0f));
		fprintf(fp, "Current 3D Provider: %s    ", TheAudio->getProviderName(m_selectedProvider).str());
		fprintf(fp, "Current Speaker Type: %s\n", TheAudio->translateUnsignedIntToSpeakerType(TheAudio->getSpeakerType()).str());

		fprintf(fp, "Looking at: (%d,%d,%d) -- Microphone at: (%d,%d,%d)\n",
			(Int)lookPos.x, (Int)lookPos.y, (Int)lookPos.z, (Int)mikePos->x, (Int)mikePos->y, (Int)mikePos->z);
		fprintf(fp, "Camera distance from microphone: %d -- Zoom Volume: %d%%\n",
			(Int)distanceVector.length(), (Int)(TheAudio->getZoomVolume() * 100.0f));

		fprintf(fp, "-----------------------------------------------------------\n");
		fprintf(fp, "Playing Audio\n");
	}

	PlayingAudio* playing = NULL;
	Int channel;
	Int channelCount;
	Real volume = 0.0f;
	AsciiString filenameNoSlashes;

	const Int maxChannels = 64;
	PlayingAudio* playingArray[maxChannels] = { NULL };

	// 2-D Sounds
	if (dd)
	{
		dd->printf("-----------------------------------------------------Sounds\n");
		channelCount = TheAudio->getNum2DSamples();
		channel = 1;
		for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it) {
			playing = *it;
			if (!playing) {
				continue;
			}

			playingArray[channel] = playing;
			channel++;
		}

		for (Int i = 1; i <= maxChannels && i <= channelCount; ++i) {
			playing = playingArray[i];
			if (!playing) {
				dd->printf("%d: Silence\n", i);
				continue;
			}

			filenameNoSlashes = playing->m_audioEventRTS->getFilename();
			filenameNoSlashes = filenameNoSlashes.reverseFind('\\') + 1;

			// Calculate Sample volume
			volume = 100.0f;
			volume *= getEffectiveVolume(playing->m_audioEventRTS);

			dd->printf("%2d: %-20s - (%s) Volume: %d (2D)\n", i, playing->m_audioEventRTS->getEventName().str(), filenameNoSlashes.str(), REAL_TO_INT(volume));
			playingArray[i] = NULL;
		}
	}
	if (fp)
	{
		fprintf(fp, "-----------------------------------------------------Sounds\n");
		channelCount = TheAudio->getNum2DSamples();
		channel = 1;
		for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it)
		{
			playing = *it;
			if (!playing)
			{
				continue;
			}
			filenameNoSlashes = playing->m_audioEventRTS->getFilename();
			filenameNoSlashes = filenameNoSlashes.reverseFind('\\') + 1;

			// Calculate Sample volume
			volume = 100.0f;
			volume *= getEffectiveVolume(playing->m_audioEventRTS);

			fprintf(fp, "%2d: %-20s - (%s) Volume: %d (2D)\n", channel++, playing->m_audioEventRTS->getEventName().str(), filenameNoSlashes.str(), REAL_TO_INT(volume));
		}
		for (int i = channel; i <= channelCount; ++i)
		{
			fprintf(fp, "%d: Silence\n", i);
		}
	}

	const Coord3D* microphonePos = TheAudio->getListenerPosition();

	// Now 3D Sounds
	if (dd)
	{
		dd->printf("--------------------------------------------------3D Sounds\n");
		channelCount = TheAudio->getNum3DSamples();
		channel = 1;
		for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it) {
			playing = *it;
			if (!playing) {
				continue;
			}

			playingArray[channel] = playing;
			channel++;
		}

		for (Int i = 1; i <= maxChannels && i <= channelCount; ++i)
		{
			playing = playingArray[i];
			if (!playing)
			{
				dd->printf("%d: Silence\n", i);
				continue;
			}

			filenameNoSlashes = playing->m_audioEventRTS->getFilename();
			filenameNoSlashes = filenameNoSlashes.reverseFind('\\') + 1;

			// Calculate Sample volume
			volume = 100.0f;
			volume *= getEffectiveVolume(playing->m_audioEventRTS);
			Real dist = -1.0f;
			const Coord3D* pos = playing->m_audioEventRTS->getPosition();
			char distStr[32];
			if (pos)
			{
				Coord3D vector = *microphonePos;
				vector.sub(pos);
				dist = vector.length();
				sprintf(distStr, "%d", REAL_TO_INT(dist));
			}
			else
			{
				sprintf(distStr, "???");
			}
			char str[32];
			switch (playing->m_audioEventRTS->getOwnerType())
			{
			case OT_Positional:
				sprintf(str, "(3D)");
				break;
			case OT_Object:
				sprintf(str, "(3DObj)");
				break;
			case OT_Drawable:
				sprintf(str, "(3DDraw)");
				break;
			case OT_Dead:
				sprintf(str, "(3DDead)");
				break;

			}

			dd->printf("%2d: %-20s - (%s) Volume: %d, Dist: %s, %s\n",
				i, playing->m_audioEventRTS->getEventName().str(), filenameNoSlashes.str(), REAL_TO_INT(volume), distStr, str);
			playingArray[i] = NULL;
		}
	}
	if (fp)
	{
		fprintf(fp, "--------------------------------------------------3D Sounds\n");
		channelCount = TheAudio->getNum3DSamples();
		channel = 1;
		for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it)
		{
			playing = *it;
			if (!playing)
			{
				continue;
			}
			filenameNoSlashes = playing->m_audioEventRTS->getFilename();
			filenameNoSlashes = filenameNoSlashes.reverseFind('\\') + 1;

			// Calculate Sample volume
			volume = 100.0f;
			volume *= getEffectiveVolume(playing->m_audioEventRTS);
			fprintf(fp, "%2d: %-24s - (%s) Volume: %d \n", channel++, playing->m_audioEventRTS->getEventName().str(), filenameNoSlashes.str(), REAL_TO_INT(volume));
		}

		for (int i = channel; i <= channelCount; ++i)
		{
			fprintf(fp, "%2d: Silence\n", i);
		}
	}

	// Now Streams
	if (dd)
	{
		dd->printf("----------------------------------------------------Streams\n");
		channelCount = TheAudio->getNumStreams();
		channel = 1;
		for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it) {
			playing = *it;
			if (!playing) {
				continue;
			}
			filenameNoSlashes = playing->m_audioEventRTS->getFilename();
			filenameNoSlashes = filenameNoSlashes.reverseFind('\\') + 1;


			// Calculate Sample volume
			volume = 100.0f;
			volume *= getEffectiveVolume(playing->m_audioEventRTS);

			dd->printf("%2d: %-24s - (%s)  Volume: %d (Stream)\n", channel++, playing->m_audioEventRTS->getEventName().str(), filenameNoSlashes.str(), REAL_TO_INT(volume));
		}

		for (int i = channel; i <= channelCount; ++i) {
			dd->printf("%2d: Silence\n", i);
		}
		dd->printf("===========================================================\n");
	}
	if (fp)
	{
		fprintf(fp, "----------------------------------------------------Streams\n");
		channelCount = TheAudio->getNumStreams();
		channel = 1;
		for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it)
		{
			playing = *it;
			if (!playing)
			{
				continue;
			}
			filenameNoSlashes = playing->m_audioEventRTS->getFilename();
			filenameNoSlashes = filenameNoSlashes.reverseFind('\\') + 1;

			// Calculate Sample volume
			volume = 100.0f;
			volume *= getEffectiveVolume(playing->m_audioEventRTS);

			fprintf(fp, "%2d: %-24s - (%s)  Volume: %d (Stream)\n", channel++, playing->m_audioEventRTS->getEventName().str(), filenameNoSlashes.str(), REAL_TO_INT(volume));
		}

		for (int i = channel; i <= channelCount; ++i)
		{
			fprintf(fp, "%2d: Silence\n", i);
		}
		fprintf(fp, "===========================================================\n");
	}
}
#endif

// Retro42: the video player describes its PCM in bits per sample; SDL wants a format enum. Channel
// count travels separately here, unlike the AL enum this replaces.
SDL_AudioFormat SDL3MixerAudioManager::getSDLAudioFormat(uint8_t bitsPerSample)
{
	if (bitsPerSample == 8)
		return SDL_AUDIO_U8;
	if (bitsPerSample == 16)
		return SDL_AUDIO_S16;
	if (bitsPerSample == 32)
		return SDL_AUDIO_F32;

	DEBUG_LOG(("Unknown audio format: %i bits per sample", bitsPerSample));
	return SDL_AUDIO_S16;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::init()
{
	ScopedFPUGuard fpuGuard;
	AudioManager::init();
#ifdef INTENSE_DEBUG
	DEBUG_LOG(("Sound has temporarily been disabled in debug builds only. jkmcd\n"));
	// for now, _DEBUG builds only should have no sound. ask jkmcd or srj about this.
	return;
#endif

	// We should now know how many samples we want to load
	openDevice();
	m_audioCache->setMaxSize(getAudioSettings()->m_maxCacheSize);
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::postProcessLoad()
{
	AudioManager::postProcessLoad();
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::reset()
{
#if defined(_DEBUG) || defined(_INTERNAL)
	dumpAllAssetsUsed();
	m_allEventsLoaded.clear();
#endif

	AudioManager::reset();
	stopAllAudioImmediately();
	removeAllAudioRequests();
	// This must come after stopAllAudioImmediately() and removeAllAudioRequests(), to ensure that
	// sounds pointing to the temporary AudioEventInfo handles are deleted before their info is deleted
	removeLevelSpecificAudioEventInfos();
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::update()
{
	ScopedFPUGuard fpuGuard;
	AudioManager::update();
	setDeviceListenerPosition();
	processRequestList();
	processPlayingList();
	processFadingList();
	processStoppedList();
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::stopAudio(AudioAffect which)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
		RETRO42_AUDIOLOG("stopAudio which=0x%x streams=%d", (unsigned int)which, (int)m_playingStreams.size());
	
	// All we really need to do is:
	// 1) Remove the EOS callback.
	// 2) Stop the sample, (so that when we later unload it, bad stuff doesn't happen)
	// 3) Set the status to stopped, so that when we next process the playing list, we will 
	//		correctly clean up the sample.


	std::list<PlayingAudio*>::iterator it;

	PlayingAudio* playing = NULL;
	if (BitIsSet(which, AudioAffect_Sound)) {
		for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it) {
			playing = *it;
			if (playing && playing->m_track) {
				MIX_StopTrack(playing->m_track, 0);
			}
		}
	}

	if (BitIsSet(which, AudioAffect_Sound3D)) {
		for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it) {
			playing = *it;
			if (playing && playing->m_track) {
				MIX_StopTrack(playing->m_track, 0);
			}
		}
	}

	if (BitIsSet(which, AudioAffect_Speech | AudioAffect_Music)) {
		for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it) {
			playing = *it;
			// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null audioEventRTS/info
			if (playing && playing->m_audioEventRTS && playing->m_audioEventRTS->getAudioEventInfo()) {
				if (playing->m_audioEventRTS->getAudioEventInfo()->m_soundType == AT_Music) {
					if (!BitIsSet(which, AudioAffect_Music)) {
						continue;
					}
				}
				else {
					if (!BitIsSet(which, AudioAffect_Speech)) {
						continue;
					}
				}
				// GeneralsX @bugfix BenderAI 11/03/2026 - streams carry their track inside m_stream, so go
				// through it rather than through PlayingAudio::m_track, which a stream never sets.
				if (playing->m_stream) {
					playing->m_stream->stop();
				}
			}
		}
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::pauseAudio(AudioAffect which)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
		RETRO42_AUDIOLOG("pauseAudio which=0x%x streams=%d", (unsigned int)which, (int)m_playingStreams.size());
	
	std::list<PlayingAudio*>::iterator it;

	PlayingAudio* playing = NULL;
	// Retro42 @bugfix 20/08/2026 Pause the tracks, do not stop them. Miles' AIL_stop_sample was a
	// PAUSE (AIL_end_sample was the stop), so retail kept the samples latent and resumed them.
	// MIX_StopTrack ends the track and fires the completion callback, whose AC_LOOP handling then
	// RESTARTED every looping sound (a dragon tank's fire stream kept hissing through the pause).
	if (BitIsSet(which, AudioAffect_Sound)) {
		for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it) {
			playing = *it;
			if (playing && playing->m_track) {
				MIX_PauseTrack(playing->m_track);
			}
		}
	}

	if (BitIsSet(which, AudioAffect_Sound3D)) {
		for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it) {
			playing = *it;
			if (playing && playing->m_track) {
				MIX_PauseTrack(playing->m_track);
			}
		}
	}

	if (BitIsSet(which, AudioAffect_Speech | AudioAffect_Music)) {
		for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it) {
			playing = *it;
			// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null audioEventRTS/info
			if (playing && playing->m_audioEventRTS && playing->m_audioEventRTS->getAudioEventInfo()) {
				if (playing->m_audioEventRTS->getAudioEventInfo()->m_soundType == AT_Music) {
					if (!BitIsSet(which, AudioAffect_Music)) {
						continue;
					}
				}
				else {
					if (!BitIsSet(which, AudioAffect_Speech)) {
						continue;
					}
				}

				// GeneralsX @bugfix BenderAI 11/03/2026 - streams carry their track inside m_stream.
				if (playing->m_stream) {
					playing->m_stream->pause();
				}
			}
		}
	}

	//Get rid of PLAY audio requests when pausing audio.
	std::list<AudioRequest*>::iterator ait;
	for (ait = m_audioRequests.begin(); ait != m_audioRequests.end(); /* empty */)
	{
		AudioRequest* req = (*ait);
		if (req && req->m_request == AR_Play)
		{
			deleteInstance(req);
			ait = m_audioRequests.erase(ait);
		}
		else
		{
			ait++;
		}
	}
}


//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::resumeAudio(AudioAffect which)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
		RETRO42_AUDIOLOG("resumeAudio which=0x%x streams=%d", (unsigned int)which, (int)m_playingStreams.size());
	
	std::list<PlayingAudio*>::iterator it;

	PlayingAudio* playing = NULL;
	// Retro42 @bugfix 20/08/2026 Resume the paused tracks (pauseAudio pauses them now); MIX_PlayTrack
	// restarted every sound from its beginning.
	if (BitIsSet(which, AudioAffect_Sound)) {
		for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it) {
			playing = *it;
			if (playing && playing->m_track && MIX_TrackPaused(playing->m_track)) {
				MIX_ResumeTrack(playing->m_track);
			}
		}
	}

	if (BitIsSet(which, AudioAffect_Sound3D)) {
		for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it) {
			playing = *it;
			if (playing && playing->m_track && MIX_TrackPaused(playing->m_track)) {
				MIX_ResumeTrack(playing->m_track);
			}
		}
	}

	if (BitIsSet(which, AudioAffect_Speech | AudioAffect_Music)) {
		for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it) {
			playing = *it;
			// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null audioEventRTS/info
			if (playing && playing->m_audioEventRTS && playing->m_audioEventRTS->getAudioEventInfo()) {
				if (playing->m_audioEventRTS->getAudioEventInfo()->m_soundType == AT_Music) {
					if (!BitIsSet(which, AudioAffect_Music)) {
						continue;
					}
				}
				else {
					if (!BitIsSet(which, AudioAffect_Speech)) {
						continue;
					}
				}
				// Retro42: go through the stream so it resumes rather than restarts. A paused mixer
				// track has to be resumed; playing it again would start the line from the top.
				if (playing->m_stream) {
					playing->m_stream->play();
				}
			}
		}
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::pauseAmbient(Bool shouldPause)
{

}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::playAudioEvent(const RefCountPtr<DynamicAudioEventRTS>& eventPtr)
{
	DEBUG_ASSERTCRASH(eventPtr != nullptr, ("playAudioEvent called without an event"));
	AudioEventRTS* event = eventPtr.Peek();
#ifdef INTENSIVE_AUDIO_DEBUG
	DEBUG_LOG(("OPENAL (%d) - Processing play request: %d (%s)", TheGameLogic->getFrame(), event->getPlayingHandle(), event->getEventName().str()));
#endif
	const AudioEventInfo* info = event->getAudioEventInfo();
	if (!info) {
		return;
	}

	std::list<PlayingAudio*>::iterator it;
	PlayingAudio* playing = NULL;

	AudioHandle handleToKill = event->getHandleToKill();

	AsciiString fileToPlay = event->getFilename();
		RETRO42_AUDIOLOG_LVL((info->m_soundType == AT_SoundEffect) ? 2 : 1,
		"playAudioEvent name='%s' type=%s handle=%d file='%s'",
		event->getEventName().str(),
		(info->m_soundType == AT_Music) ? "music" : (info->m_soundType == AT_Streaming) ? "speech" : "sfx",
		(int)event->getPlayingHandle(), fileToPlay.str());
		PlayingAudio* audio = allocatePlayingAudio();
	switch (info->m_soundType)
	{
	case AT_Music:
	case AT_Streaming:
	{
#ifdef INTENSIVE_AUDIO_DEBUG
		DEBUG_LOG(("- Stream\n"));
#endif

		if ((info->m_soundType == AT_Streaming) && event->getUninterruptible()) {
			stopAllSpeech();
		}

		Real curVolume = 1.0;
		if (info->m_soundType == AT_Music) {
			curVolume = m_musicVolume;
		}
		else {
			curVolume = m_speechVolume;
		}
		curVolume *= event->getVolume();

		Bool foundSoundToReplace = false;
		if (handleToKill) {
			for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it) {
				playing = (*it);
				if (!playing) {
					continue;
				}

				if (playing->m_audioEventRTS && playing->m_audioEventRTS->getPlayingHandle() == handleToKill)
				{
					//Release this streaming channel immediately because we are going to play another sound in it's place.
					releasePlayingAudio(playing);
					m_playingStreams.erase(it);
					foundSoundToReplace = true;
					break;
				}
			}
		}

		// Retro42: SDL_mixer is handed the whole file and decodes it on its own thread while it mixes.
		// The OpenAL backend decoded here with FFmpeg and refilled a buffer queue from the game loop,
		// which is why a long map load could cut a taunt off part way through.
		MIX_Audio* streamAudio = loadBufferForRead(event);
		if (!streamAudio) {
			DEBUG_LOG(("Failed to load stream: %s\n", fileToPlay.str()));
				RETRO42_AUDIOLOG("  BAILED name='%s' reason=file-will-not-load file='%s'",
				event->getEventName().str(), fileToPlay.str());
				releasePlayingAudio(audio);
			return;
		}

		SDL3MixerAudioStream* stream;
		if (!handleToKill || foundSoundToReplace) {
			stream = NEW SDL3MixerAudioStream(m_mixer);
			if (!stream->setAudio(streamAudio)) {
				delete stream;
				stream = NULL;
			}
		}
		else {
			stream = NULL;
		}

		if (!stream) {
			// Nothing is going to play it, so give the cache its reference back.
			closeBuffer(streamAudio);
		}

		// Put this on here, so that the audio event RTS will be cleaned up regardless.
		audio->m_audioEventRTS = eventPtr;
		audio->m_stream = stream;
		audio->m_bufferHandle = stream ? streamAudio : NULL;
		audio->m_type = PAT_Stream;

		if (stream) {
			if ((info->m_soundType == AT_Streaming) && event->getUninterruptible()) {
					RETRO42_AUDIOLOG("  LATCH set reason=uninterruptible-speech-start name='%s'",
					event->getEventName().str());
					setDisallowSpeech(TRUE);
			}
			// AIL_set_stream_volume_pan(stream, curVolume, 0.5f);
			playStream(event, stream);
				RETRO42_AUDIOLOG("  STARTED name='%s' kind=stream source=%u",
				event->getEventName().str(), (unsigned int)stream->getSource());
				m_playingStreams.push_back(audio);
			audio = NULL;
		}
			else {
			RETRO42_AUDIOLOG("  BAILED name='%s' reason=no-stream-object handleToKill=%d",
				event->getEventName().str(), (int)handleToKill);
		}
			break;
	}

	case AT_SoundEffect:
	{
#ifdef INTENSIVE_AUDIO_DEBUG
		DEBUG_LOG(("- Sound"));
#endif


		if (event->isPositionalAudio()) {
			// Sounds that are non-global are positional 3-D sounds. Deal with them accordingly
#ifdef INTENSIVE_AUDIO_DEBUG
			DEBUG_LOG((" Positional"));
#endif
			Bool foundSoundToReplace = false;
			if (handleToKill)
			{
				for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it) {
					playing = (*it);
					if (!playing) {
						continue;
					}

					if (playing->m_audioEventRTS && playing->m_audioEventRTS->getPlayingHandle() == handleToKill)
					{
						//Release this 3D sound channel immediately because we are going to play another sound in it's place.
						releasePlayingAudio(playing);
						m_playing3DSounds.erase(it);
						foundSoundToReplace = true;
						break;
					}
				}
			}

			UnsignedInt source = 0;
			if (!handleToKill || foundSoundToReplace)
			{
				audio->m_track = m_mixer ? MIX_CreateTrack(m_mixer) : NULL;
				source = audio->m_track ? allocateSourceId() : 0;
			}
			// Push it onto the list of playing things
			audio->m_audioEventRTS = eventPtr;
			audio->m_source = source;
			audio->m_bufferHandle = NULL;
			audio->m_type = PAT_3DSample;
			m_playing3DSounds.push_back(audio);

			if (source) {
				audio->m_bufferHandle = playSample3D(event, audio);

			}

			if (!audio->m_bufferHandle)
			{
				m_playing3DSounds.pop_back();
#ifdef INTENSIVE_AUDIO_DEBUG
				DEBUG_LOG((" Killed (no handles available)\n"));
#endif
			}
			else
			{
				audio = NULL;
#ifdef INTENSIVE_AUDIO_DEBUG
				DEBUG_LOG((" Playing.\n"));
#endif
			}
		}
		else
		{
			// UI sounds are always 2-D. All other sounds should be Positional
			// Unit acknowledgement, etc, falls into the UI category of sound.
			Bool foundSoundToReplace = false;
			if (handleToKill) {
				for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it) {
					playing = (*it);
					if (!playing) {
						continue;
					}

					if (playing->m_audioEventRTS && playing->m_audioEventRTS->getPlayingHandle() == handleToKill)
					{
						//Release this 2D sound channel immediately because we are going to play another sound in it's place.
						releasePlayingAudio(playing);
						m_playingSounds.erase(it);
						foundSoundToReplace = true;
						break;
					}
				}
			}

			UnsignedInt source = 0;
			if (!handleToKill || foundSoundToReplace)
			{
				audio->m_track = m_mixer ? MIX_CreateTrack(m_mixer) : NULL;
				source = audio->m_track ? allocateSourceId() : 0;
			}

			// Push it onto the list of playing things
			audio->m_audioEventRTS = eventPtr;
			audio->m_source = source;
			audio->m_bufferHandle = NULL;
			audio->m_type = PAT_Sample;
			m_playingSounds.push_back(audio);

			if (source) {
				audio->m_bufferHandle = playSample(event, audio);

			}

			if (!audio->m_bufferHandle) {
#ifdef INTENSIVE_AUDIO_DEBUG
				DEBUG_LOG((" Killed (no handles available)\n"));
#endif
				m_playingSounds.pop_back();
			}
			else {
				audio = NULL;
			}

#ifdef INTENSIVE_AUDIO_DEBUG
			DEBUG_LOG((" Playing.\n"));
#endif
		}
		break;
	}
	}

	// If we were able to successfully play audio, then we set it to NULL above. (And it will be freed
	// later. However, if audio is non-NULL at this point, then it must be freed.
	if (audio) {
		releasePlayingAudio(audio);
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::stopAudioEvent(AudioHandle handle)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
#ifdef INTENSIVE_AUDIO_DEBUG
	DEBUG_LOG(("OPENAL (%d) - Processing stop request: %d\n", TheGameLogic->getFrame(), handle));
#endif

		RETRO42_AUDIOLOG_LVL(2, "stopAudioEvent handle=%d", (int)handle);
		std::list<PlayingAudio*>::iterator it;
	if (handle == AHSV_StopTheMusic || handle == AHSV_StopTheMusicFade) {
		// for music, just find the currently playing music stream and kill it.
		for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it) {
			PlayingAudio* audio = (*it);
			if (!audio) {
				continue;
			}

			// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null audioEventRTS/info
			const AudioEventInfo* stopInfo = (audio->m_audioEventRTS ? audio->m_audioEventRTS->getAudioEventInfo() : nullptr);
			if (stopInfo && stopInfo->m_soundType == AT_Music)
			{
				if (handle == AHSV_StopTheMusicFade)
				{
					m_fadingAudio.push_back(audio);
				}
				else
				{
					//m_stoppedAudio.push_back(audio);
					releasePlayingAudio(audio);
				}
				m_playingStreams.erase(it);
				break;
			}
		}
	}

	for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it) {
		PlayingAudio* audio = (*it);
		if (!audio || !audio->m_audioEventRTS) {
			continue;
		}

		if (audio->m_audioEventRTS->getPlayingHandle() == handle) {
			// found it
			audio->m_requestStop = true;
			// Retro42: hand over this stream's real OpenAL source. m_source is 0 on a streaming entry,
			// and findPlayingAudioFrom() would have matched a different stream than the one asked for.
			if (audio->m_stream) {
				RETRO42_AUDIOLOG("stopAudioEvent MATCHED stream name='%s' handle=%d source=%u", // Retro42 PROBE
					audio->m_audioEventRTS->getEventName().str(), (int)handle,
					(unsigned int)audio->m_stream->getSource());
				notifyOfAudioCompletion((UnsignedInt)(audio->m_stream->getSource()), PAT_Stream);
			}
			break;
		}
	}

	for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it) {
		PlayingAudio* audio = (*it);
		if (!audio || !audio->m_audioEventRTS) {
			continue;
		}

		if (audio->m_audioEventRTS->getPlayingHandle() == handle) {
			audio->m_requestStop = true;
			break;
		}
	}

	for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it) {
		PlayingAudio* audio = (*it);
		if (!audio || !audio->m_audioEventRTS) {
			continue;
		}

		if (audio->m_audioEventRTS->getPlayingHandle() == handle) {
#ifdef INTENSIVE_AUDIO_DEBUG
			DEBUG_LOG((" (%s)\n", audio->m_audioEventRTS->getEventName()));
#endif
			audio->m_requestStop = true;
			break;
		}
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::killAudioEventImmediately(AudioHandle audioEvent)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
	//First look for it in the request list.
	std::list<AudioRequest*>::iterator ait;
	for (ait = m_audioRequests.begin(); ait != m_audioRequests.end(); ait++)
	{
		AudioRequest* req = (*ait);
		if (req && req->m_request == AR_Play && req->m_handleToInteractOn == audioEvent)
		{
			deleteInstance(req);
			ait = m_audioRequests.erase(ait);
			return;
		}
	}

	//Look for matching 3D sound to kill
	std::list<PlayingAudio*>::iterator it;
	for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); it++)
	{
		PlayingAudio* audio = (*it);
		if (!audio)
		{
			continue;
		}

		if (audio->m_audioEventRTS && audio->m_audioEventRTS->getPlayingHandle() == audioEvent)
		{
			releasePlayingAudio(audio);
			m_playing3DSounds.erase(it);
			return;
		}
	}

	//Look for matching 2D sound to kill
	for (it = m_playingSounds.begin(); it != m_playingSounds.end(); it++)
	{
		PlayingAudio* audio = (*it);
		if (!audio)
		{
			continue;
		}

		if (audio->m_audioEventRTS && audio->m_audioEventRTS->getPlayingHandle() == audioEvent)
		{
			releasePlayingAudio(audio);
			m_playingSounds.erase(it);
			return;
		}
	}

	//Look for matching steaming sound to kill
	for (it = m_playingStreams.begin(); it != m_playingStreams.end(); it++)
	{
		PlayingAudio* audio = (*it);
		if (!audio)
		{
			continue;
		}

		if (audio->m_audioEventRTS && audio->m_audioEventRTS->getPlayingHandle() == audioEvent)
		{
			releasePlayingAudio(audio);
			m_playingStreams.erase(it);
			return;
		}
	}

}


//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::pauseAudioEvent(AudioHandle handle)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
	// pause audio
}

//-------------------------------------------------------------------------------------------------
MIX_Audio* SDL3MixerAudioManager::loadBufferForRead(AudioEventRTS* eventToLoadFrom)
{
	return m_audioCache->getBufferForFile(OpenFileInfo(eventToLoadFrom));
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::closeBuffer(MIX_Audio* bufferToClose)
{
	m_audioCache->closeBuffer(bufferToClose);
}


//-------------------------------------------------------------------------------------------------
PlayingAudio* SDL3MixerAudioManager::allocatePlayingAudio(void)
{
	PlayingAudio* aud = NEW PlayingAudio;	// poolify
	return aud;
}

//-------------------------------------------------------------------------------------------------
UnsignedInt SDL3MixerAudioManager::allocateSourceId(void)
{
	// Never hand out 0: the manager reads that as "this sound got no channel".
	if (m_nextSourceId == 0) {
		m_nextSourceId = 1;
	}
	return m_nextSourceId++;
}


//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::releaseMixerHandles(PlayingAudio* release)
{
	if (release->m_track)
	{
		MIX_StopTrack(release->m_track, 0);
		MIX_DestroyTrack(release->m_track);
		release->m_track = NULL;
	}
	release->m_source = 0;
	if (release->m_stream)
	{
		delete release->m_stream;
		release->m_stream = NULL;
	}

	release->m_type = PAT_INVALID;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::releasePlayingAudio(PlayingAudio* release)
{
	// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null getAudioEventInfo() return
	const AudioEventInfo* releaseInfo = (release->m_audioEventRTS ? release->m_audioEventRTS->getAudioEventInfo() : nullptr);
	if (releaseInfo && releaseInfo->m_soundType == AT_SoundEffect) {
		if (release->m_type == PAT_Sample) {
			if (release->m_source) {

			}
		}
		else {
			if (release->m_source) {

			}
		}
	}
		if (release && release->m_type == PAT_Stream) {
		RETRO42_AUDIOLOG("releasePlayingAudio kind=stream name='%s' source=%u",
			(release->m_audioEventRTS ? release->m_audioEventRTS->getEventName().str() : "?"),
			(unsigned int)(release->m_stream ? release->m_stream->getSource() : 0));
	}
		releaseMixerHandles(release);	// forces stop of this audio
	closeBuffer(release->m_bufferHandle);
	// Retro42 @port 20/08/2026 the event is reference counted now; deleting the entry drops our share.
	delete release;
	release = NULL;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::stopAllAudioImmediately(void)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
		RETRO42_AUDIOLOG("stopAllAudioImmediately streams=%d sounds=%d",
		(int)m_playingStreams.size(), (int)m_playingSounds.size());
	
	std::list<PlayingAudio*>::iterator it;
	PlayingAudio* playing;

	for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ) {
		playing = (*it);
		if (!playing) {
			// Retro42 @bugfix 20/08/2026 a null entry looped forever here; erase it and move on
			it = m_playingSounds.erase(it);
			continue;
		}

		releasePlayingAudio(playing);
		it = m_playingSounds.erase(it);
	}

	for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ) {
		playing = (*it);
		if (!playing) {
			// Retro42 @bugfix 20/08/2026 a null entry looped forever here; erase it and move on
			it = m_playing3DSounds.erase(it);
			continue;
		}

		releasePlayingAudio(playing);
		it = m_playing3DSounds.erase(it);
	}

	for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ) {
		playing = (*it);
		if (!playing) {
			// Retro42 @bugfix 20/08/2026 a null entry looped forever here; erase it and move on
			it = m_playingStreams.erase(it);
			continue;
		}

		releasePlayingAudio(playing);
		it = m_playingStreams.erase(it);
	}

	for (it = m_fadingAudio.begin(); it != m_fadingAudio.end(); ) {
		playing = (*it);
		if (!playing) {
			// Retro42 @bugfix 20/08/2026 a null entry looped forever here; erase it and move on
			it = m_fadingAudio.erase(it);
			continue;
		}

		releasePlayingAudio(playing);
		it = m_fadingAudio.erase(it);
	}

	//std::list<HAUDIO>::iterator hit;
	//for (hit = m_audioForcePlayed.begin(); hit != m_audioForcePlayed.end(); ++hit) {
	//	if (*hit) {
	//		AIL_quick_unload(*hit);
	//	}
	//}

	//m_audioForcePlayed.clear();
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::freeAllMixerHandles(void)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
	// First, we need to ensure that we don't have any sample handles open. To that end, we must stop
	// all of our currently playing audio.
	stopAllAudioImmediately();

	m_num2DSamples = 0;
	m_num3DSamples = 0;
	m_numStreams = 0;
}

//-------------------------------------------------------------------------------------------------
//HSAMPLE SDL3MixerAudioManager::getFirst2DSample(AudioEventRTS* event)
//{
//	if (m_availableSamples.begin() != m_availableSamples.end()) {
//		HSAMPLE retSample = *m_availableSamples.begin();
//		m_availableSamples.erase(m_availableSamples.begin());
//		return (retSample);
//	}
//
//	// Find the first sample of lower priority than my augmented priority that is interruptable and take its handle
//
//	return NULL;
//}
//
////-------------------------------------------------------------------------------------------------
//PlayingAudio* SDL3MixerAudioManager::getFirst3DSample(AudioEventRTS* event)
//{
//	if (m_available3DSamples.begin() != m_available3DSamples.end()) {
//		H3DSAMPLE retSample = *m_available3DSamples.begin();
//		m_available3DSamples.erase(m_available3DSamples.begin());
//		return (retSample);
//	}
//
//	// Find the first sample of lower priority than my augmented priority that is interruptable and take its handle
//	return NULL;
//}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::adjustPlayingVolume(PlayingAudio* audio)
{
	// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null m_audioEventRTS
	if (!audio->m_audioEventRTS)
		return;
	Real desiredVolume = audio->m_audioEventRTS->getVolume() * audio->m_audioEventRTS->getVolumeShift();
	if (audio->m_type == PAT_Sample) {
		if (audio->m_track)
			MIX_SetTrackGain(audio->m_track, m_soundVolume * desiredVolume);
	}
	else if (audio->m_type == PAT_3DSample) {
		// Retro42: distance attenuation was the driver's job under OpenAL, so AL_GAIN only ever
		// carried the event volume. Here the track gain has to carry both.
		if (audio->m_track)
			MIX_SetTrackGain(audio->m_track, m_sound3DVolume * desiredVolume * audio->m_spatialGain);
	}
	else if (audio->m_type == PAT_Stream) {
		// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null audioEventRTS/info
		const AudioEventInfo* info = (audio->m_audioEventRTS ? audio->m_audioEventRTS->getAudioEventInfo() : nullptr);
		if (audio->m_stream) {
			if (info && info->m_soundType == AT_Music) {
				audio->m_stream->setVolume(m_musicVolume * desiredVolume);
			}
			else {
				audio->m_stream->setVolume(m_speechVolume * desiredVolume);
			}
		}
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::stopAllSpeech(void)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
		RETRO42_AUDIOLOG("stopAllSpeech streams=%d", (int)m_playingStreams.size());
		std::list<PlayingAudio*>::iterator it;
	PlayingAudio* playing;
	for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ) {
		playing = (*it);
		if (!playing) {
			++it;
			continue;
		}

		// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null audioEventRTS/info
		const AudioEventInfo* info = (playing->m_audioEventRTS ? playing->m_audioEventRTS->getAudioEventInfo() : nullptr);
		if (info && info->m_soundType == AT_Streaming) {
			releasePlayingAudio(playing);
			it = m_playingStreams.erase(it);
		}
		else {
			++it;
		}
	}

	// Retro42: no speech is playing any more, so the flag that suppresses new speech while an
	// uninterruptible line is in progress must not stay set. It is set when such a line starts and is
	// otherwise only cleared when that line is seen finishing, but this function releases the line
	// without going through either of those places. A caller that stops the speech here and then
	// fails to start its replacement, for example because the sound file does not open, would
	// otherwise leave the flag set and every later speech event would be dropped without a sound.
		RETRO42_AUDIOLOG("  LATCH clear reason=stopAllSpeech");
		setDisallowSpeech(FALSE);
}

//-------------------------------------------------------------------------------------------------
//void SDL3MixerAudioManager::initFilters(HSAMPLE sample, const AudioEventRTS* event)
//{
//	// set the sample volume
//	Real volume = event->getVolume() * event->getVolumeShift() * m_soundVolume;
//	AIL_set_sample_volume_pan(sample, volume, 0.5f);
//
//	// pitch shift
//	Real pitchShift = event->getPitchShift();
//	if (pitchShift == 0.0f) {
//		DEBUG_CRASH(("Invalid Pitch shift in sound: '%s'", event->getEventName().str()));
//	}
//	else {
//		AIL_set_sample_playback_rate(sample, REAL_TO_INT(AIL_sample_playback_rate(sample) * pitchShift));
//	}
//
//	// set up delay filter, if applicable
//	if (event->getDelay() > 0.0f) {
//		Real value;
//		value = event->getDelay();
//		AIL_set_sample_processor(sample, DP_FILTER, m_delayFilter);
//		AIL_set_filter_sample_preference(sample, "Mono Delay Time", &value);
//
//		value = 0.0;
//		AIL_set_filter_sample_preference(sample, "Mono Delay", &value);
//		AIL_set_filter_sample_preference(sample, "Mono Delay Mix", &value);
//	}
//}

//-------------------------------------------------------------------------------------------------
//void SDL3MixerAudioManager::initFilters3D(H3DSAMPLE sample, const AudioEventRTS* event, const Coord3D* pos)
//{
//	// set the sample volume
//	Real volume = event->getVolume() * event->getVolumeShift() * m_sound3DVolume;
//	AIL_set_3D_sample_volume(sample, volume);
//
//	// pitch shift
//	Real pitchShift = event->getPitchShift();
//	if (pitchShift == 0.0f) {
//		DEBUG_CRASH(("Invalid Pitch shift in sound: '%s'", event->getEventName().str()));
//	}
//	else {
//		AIL_set_3D_sample_playback_rate(sample, REAL_TO_INT(AIL_3D_sample_playback_rate(sample) * pitchShift));
//	}
//
//	// Low pass filter
//	if (event->getAudioEventInfo()->m_lowPassFreq > 0 && !isOnScreen(pos)) {
//		AIL_set_3D_sample_occlusion(sample, 1.0f - event->getAudioEventInfo()->m_lowPassFreq);
//	}
//}

//-------------------------------------------------------------------------------------------------
AsciiString SDL3MixerAudioManager::nextMusicTrack(void)
{
	AsciiString trackName;
	std::list<PlayingAudio*>::iterator it;
	PlayingAudio* playing;
	for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it) {
		playing = *it;
		// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null audioEventRTS/info
		const AudioEventInfo* info = (playing && playing->m_audioEventRTS) ? playing->m_audioEventRTS->getAudioEventInfo() : nullptr;
		if (info && info->m_soundType == AT_Music) {
			trackName = playing->m_audioEventRTS->getEventName();
		}
	}

	// Stop currently playing music
	TheAudio->removeAudioEvent(AHSV_StopTheMusic);

	trackName = nextTrackName(trackName);
	AudioEventRTS newTrack(trackName);
	TheAudio->addAudioEvent(&newTrack);

	return trackName;
}

//-------------------------------------------------------------------------------------------------
AsciiString SDL3MixerAudioManager::prevMusicTrack(void)
{
	AsciiString trackName;
	std::list<PlayingAudio*>::iterator it;
	PlayingAudio* playing;
	for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it) {
		playing = *it;
		// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null audioEventRTS/info
		const AudioEventInfo* info = (playing && playing->m_audioEventRTS) ? playing->m_audioEventRTS->getAudioEventInfo() : nullptr;
		if (info && info->m_soundType == AT_Music) {
			trackName = playing->m_audioEventRTS->getEventName();
		}
	}

	// Stop currently playing music
	TheAudio->removeAudioEvent(AHSV_StopTheMusic);

	trackName = prevTrackName(trackName);
	AudioEventRTS newTrack(trackName);
	TheAudio->addAudioEvent(&newTrack);

	return trackName;
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioManager::isMusicPlaying(void) const
{
	std::list<PlayingAudio*>::const_iterator it;
	PlayingAudio* playing;
	for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it) {
		playing = *it;
		// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null audioEventRTS/info
		const AudioEventInfo* info = (playing && playing->m_audioEventRTS) ? playing->m_audioEventRTS->getAudioEventInfo() : nullptr;
		if (info && info->m_soundType == AT_Music) {
			return TRUE;
		}
	}

	return FALSE;
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioManager::hasMusicTrackCompleted(const AsciiString& trackName, Int numberOfTimes) const
{
	std::list<PlayingAudio*>::const_iterator it;
	PlayingAudio* playing;
	for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it) {
		playing = *it;
		// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null audioEventRTS/info
		const AudioEventInfo* info = (playing && playing->m_audioEventRTS) ? playing->m_audioEventRTS->getAudioEventInfo() : nullptr;
		if (info && info->m_soundType == AT_Music) {
			if (playing->m_audioEventRTS->getEventName() == trackName) {
				//if (INFINITE_LOOP_COUNT - AIL_stream_loop_count(playing->m_stream) >= numberOfTimes) {
				// return TRUE;
				//}
			}
		}
	}

	return FALSE;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::openDevice(void)
{
	if (!TheGlobalData->m_audioOn) {
		return;
	}

	const AudioSettings* audioSettings = getAudioSettings();
	m_selectedSpeakerType = TheAudio->translateSpeakerTypeToUnsignedInt(m_prefSpeaker);

	enumerateDevices();

	if (!MIX_Init()) {
		DEBUG_LOG(("Failed to initialise SDL_mixer: %s\n", SDL_GetError()));
		// if we couldn't initialize any devices, turn sound off (fail silently)
		setOn(false, AudioAffect_All);
		return;
	}
	m_mixerInitialized = true;

	// Ask for the engine's configured output rate. Stereo, because that is the layout the
	// spatialization here reproduces: MIX_SetTrackStereo only ever reaches Front Left and Front
	// Right, so asking for more channels would leave the rest of a surround layout silent.
	SDL_AudioSpec spec;
	spec.format = SDL_AUDIO_F32;
	spec.channels = 2;
	spec.freq = audioSettings->m_outputRate;

	m_mixer = MIX_CreateMixerDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec);
	if (m_mixer == nullptr) {
		DEBUG_LOG(("Failed to open the audio device: %s\n", SDL_GetError()));
		setOn(false, AudioAffect_All);
		return;
	}

	SDL_AudioSpec actual;
	if (MIX_GetMixerFormat(m_mixer, &actual)) {
		DEBUG_LOG(("SDL_mixer output: %d Hz, %d channels\n", actual.freq, actual.channels));
	}

	m_audioCache->setMixer(m_mixer);

	selectProvider(TheAudio->getProviderIndex(m_pref3DProvider));

	// Now that we're all done, update the cached variables so that everything is in sync.
	TheAudio->refreshCachedVariables();

	if (!isValidProvider()) {
		return;
	}

	initDelayFilter();
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::closeDevice(void)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
	unselectProvider();

	if (m_mixer) {
		MIX_DestroyMixer(m_mixer);
		m_mixer = nullptr;
	}
	if (m_audioCache) {
		m_audioCache->setMixer(nullptr);
	}
	if (m_mixerInitialized) {
		MIX_Quit();
		m_mixerInitialized = false;
	}
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioManager::isCurrentlyPlaying(AudioHandle handle)
{
	std::list<PlayingAudio*>::iterator it;
	PlayingAudio* playing;

	for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it) {
		playing = *it;
		if (playing && playing->m_audioEventRTS && playing->m_audioEventRTS->getPlayingHandle() == handle) {
			return true;
		}
	}

	for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it) {
		playing = *it;
		if (playing && playing->m_audioEventRTS && playing->m_audioEventRTS->getPlayingHandle() == handle) {
			return true;
		}
	}

	for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it) {
		playing = *it;
		if (playing && playing->m_audioEventRTS && playing->m_audioEventRTS->getPlayingHandle() == handle) {
			return true;
		}
	}

	// if something is requested, it is also considered playing
	std::list<AudioRequest*>::iterator ait;
	AudioRequest* req = NULL;
	for (ait = m_audioRequests.begin(); ait != m_audioRequests.end(); ++ait) {
		req = *ait;
		if (req && req->m_pendingEvent != nullptr && req->m_pendingEvent->getPlayingHandle() == handle) {
			return true;
		}
	}

	return false;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::notifyOfAudioCompletion(UnsignedInt audioCompleted, UnsignedInt flags)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
	PlayingAudio* playing = findPlayingAudioFrom(audioCompleted, flags);
	if (!playing) {
		DEBUG_CRASH(("Audio has completed playing, but we can't seem to find it. - jkmcd"));
		return;
	}

	// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null audioEventRTS/info
	if (!playing->m_audioEventRTS)
		return;
	const AudioEventInfo* completionInfo = playing->m_audioEventRTS->getAudioEventInfo();
	if (!completionInfo)
		return;

	if (getDisallowSpeech() && completionInfo->m_soundType == AT_Streaming) {
			RETRO42_AUDIOLOG("  LATCH clear reason=stream-completed");
			setDisallowSpeech(FALSE);
	}

	if (completionInfo->m_control & AC_LOOP) {
		if (playing->m_audioEventRTS->getNextPlayPortion() == PP_Attack) {
			playing->m_audioEventRTS->setNextPlayPortion(PP_Sound);
		}
		if (playing->m_audioEventRTS->getNextPlayPortion() == PP_Sound) {
			// First, decrease the loop count.
			playing->m_audioEventRTS->decreaseLoopCount();

			// Now, try to start the next loop
			if (startNextLoop(playing)) {
				return;
			}
		}
	}

	playing->m_audioEventRTS->advanceNextPlayPortion();
	if (playing->m_audioEventRTS->getNextPlayPortion() != PP_Done) {
		if (playing->m_type == PAT_Sample) {
			closeBuffer(playing->m_bufferHandle);	// close it so as not to leak it.
			playing->m_bufferHandle = playSample(playing->m_audioEventRTS.Peek(), playing);

			// If we don't have a file now, then we should drop to the stopped status so that 
			// We correctly close this handle.
			if (playing->m_bufferHandle) {
				return;
			}
		}
		else if (playing->m_type == PAT_3DSample) {
			closeBuffer(playing->m_bufferHandle);	// close it so as not to leak it.
			playing->m_bufferHandle = playSample3D(playing->m_audioEventRTS.Peek(), playing);

			// If we don't have a file now, then we should drop to the stopped status so that 
			// We correctly close this handle.
			if (playing->m_bufferHandle) {
				return;
			}
		}
	}

	if (playing->m_type == PAT_Stream) {
		// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null audioEventRTS/info
		const AudioEventInfo* info = (playing->m_audioEventRTS ? playing->m_audioEventRTS->getAudioEventInfo() : nullptr);
		if (info && info->m_soundType == AT_Music) {
			playStream(playing->m_audioEventRTS.Peek(), playing->m_stream);

			return;
		}
	}
}

//-------------------------------------------------------------------------------------------------
PlayingAudio* SDL3MixerAudioManager::findPlayingAudioFrom(UnsignedInt source, UnsignedInt flags)
{
	std::list<PlayingAudio*>::iterator it;
	PlayingAudio* playing;

	if (flags == PAT_Sample) {
		for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it) {
			playing = *it;
			if (playing && playing->m_source == source) {
				return playing;
			}
		}
	}

	if (flags == PAT_3DSample) {
		for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it) {
			playing = *it;
			if (playing && playing->m_source == source) {
				return playing;
			}
		}
	}

	if (flags == PAT_Stream) {
		// Retro42: a streaming entry keeps its id inside its SDL3MixerAudioStream and leaves
		// PlayingAudio::m_source at 0, so matching on m_source matched every stream and returned
		// whichever one happened to be first in the list. Stopping one speech event could then act on
		// the music stream instead, which restarts the music track from notifyOfAudioCompletion().
		for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it) {
			playing = *it;
			if (playing && playing->m_stream && playing->m_stream->getSource() == source) {
				return playing;
			}
		}
	}

	return NULL;
}


//-------------------------------------------------------------------------------------------------
UnsignedInt SDL3MixerAudioManager::getProviderCount(void) const
{
	return m_providerCount;
}

//-------------------------------------------------------------------------------------------------
AsciiString SDL3MixerAudioManager::getProviderName(UnsignedInt providerNum) const
{
	if (isOn(AudioAffect_Sound3D) && providerNum < m_providerCount) {
		return m_provider3D[providerNum].name;
	}

	return AsciiString::TheEmptyString;
}

//-------------------------------------------------------------------------------------------------
UnsignedInt SDL3MixerAudioManager::getProviderIndex(AsciiString providerName) const
{
	for (UnsignedInt i = 0; i < m_providerCount; ++i) {
		if (providerName == m_provider3D[i].name) {
			return i;
		}
	}

	return PROVIDER_ERROR;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::selectProvider(UnsignedInt providerNdx)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
	if (!isOn(AudioAffect_Sound3D))
	{
		return;
	}

	if (providerNdx == m_selectedProvider)
	{
		return;
	}

	if (isValidProvider())
	{
		freeAllMixerHandles();
		unselectProvider();
	}

	/*LPDIRECTSOUND lpDirectSoundInfo;
	AIL_get_DirectSound_info(NULL, (void**)&lpDirectSoundInfo, NULL);
	Bool useDolby = FALSE;
	if (lpDirectSoundInfo)
	{
		DWORD speakerConfig;
		lpDirectSoundInfo->GetSpeakerConfig(&speakerConfig);
		switch (DSSPEAKER_CONFIG(speakerConfig))
		{
		case DSSPEAKER_DIRECTOUT:
			m_selectedSpeakerType = AIL_3D_2_SPEAKER;
			break;
		case DSSPEAKER_MONO:
			m_selectedSpeakerType = AIL_3D_2_SPEAKER;
			break;
		case DSSPEAKER_STEREO:
			m_selectedSpeakerType = AIL_3D_2_SPEAKER;
			break;
		case DSSPEAKER_HEADPHONE:
			m_selectedSpeakerType = AIL_3D_HEADPHONE;
			useDolby = TRUE;
			break;
		case DSSPEAKER_QUAD:
			m_selectedSpeakerType = AIL_3D_4_SPEAKER;
			useDolby = TRUE;
			break;
		case DSSPEAKER_SURROUND:
			m_selectedSpeakerType = AIL_3D_SURROUND;
			useDolby = TRUE;
			break;
		case DSSPEAKER_5POINT1:
			m_selectedSpeakerType = AIL_3D_51_SPEAKER;
			useDolby = TRUE;
			break;
		case DSSPEAKER_7POINT1:
			m_selectedSpeakerType = AIL_3D_71_SPEAKER;
			useDolby = TRUE;
			break;
		}
	}

	if (useDolby)
	{
		providerNdx = getProviderIndex("Dolby Surround");
	}
	else
	{
		providerNdx = getProviderIndex("Miles Fast 2D Positional Audio");
	}
	success = AIL_open_3D_provider(m_provider3D[providerNdx].id) == 0;*/

	//if (providerNdx < m_providerCount) 
	//{
	//	failed = AIL_open_3D_provider(m_provider3D[providerNdx].id);
	//}

	Bool success = FALSE;

	if (!success)
	{
		m_selectedProvider = PROVIDER_ERROR;
		// try to select a failsafe
		providerNdx = getProviderIndex("Miles Fast 2D Positional Audio");
		success = TRUE;
	}

	if (success)
	{
		m_selectedProvider = providerNdx;

		initSamplePools();

		createListener();
		setSpeakerType(m_selectedSpeakerType);
		if (TheVideoPlayer)
		{
			TheVideoPlayer->notifyVideoPlayerOfNewProvider(TRUE);
		}
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::unselectProvider(void)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
	if (!(isOn(AudioAffect_Sound3D) && isValidProvider())) {
		return;
	}

	if (TheVideoPlayer) {
		TheVideoPlayer->notifyVideoPlayerOfNewProvider(FALSE);
	}
	//AIL_close_3D_listener(m_listener);
	//m_listener = NULL;

	//AIL_close_3D_provider(m_provider3D[m_selectedProvider].id);
	m_lastProvider = m_selectedProvider;

	m_selectedProvider = PROVIDER_ERROR;
}

//-------------------------------------------------------------------------------------------------
UnsignedInt SDL3MixerAudioManager::getSelectedProvider(void) const
{
	return m_selectedProvider;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::setSpeakerType(UnsignedInt speakerType)
{
	if (!isValidProvider()) {
		return;
	}

	//AIL_set_3D_speaker_type(m_provider3D[m_selectedProvider].id, speakerType);
	m_selectedSpeakerType = speakerType;
}

//-------------------------------------------------------------------------------------------------
UnsignedInt SDL3MixerAudioManager::getSpeakerType(void)
{
	if (!isValidProvider()) {
		return 0;
	}

	return m_selectedSpeakerType;
}

//-------------------------------------------------------------------------------------------------
UnsignedInt SDL3MixerAudioManager::getNum2DSamples(void) const
{
	return m_num2DSamples;
}

//-------------------------------------------------------------------------------------------------
UnsignedInt SDL3MixerAudioManager::getNum3DSamples(void) const
{
	return m_num3DSamples;
}

//-------------------------------------------------------------------------------------------------
UnsignedInt SDL3MixerAudioManager::getNumStreams(void) const
{
	return m_numStreams;
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioManager::doesViolateLimit(AudioEventRTS* event) const
{
	Int limit = event->getAudioEventInfo()->m_limit;
	if (limit == 0) {
		return false;
	}

	Int totalCount = 0;
	Int totalRequestCount = 0;

	std::list<PlayingAudio*>::const_iterator it;
	if (!event->isPositionalAudio()) {
		// 2-D
		for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it) {
			if (!(*it)->m_audioEventRTS) continue; // GeneralsX @bugfix BenderAI 11/03/2026
			if ((*it)->m_audioEventRTS->getEventName() == event->getEventName()) {
				if (totalCount == 0) {
					// This is the oldest audio of this type playing.
					event->setHandleToKill((*it)->m_audioEventRTS->getPlayingHandle());
				}
				++totalCount;
			}
		}
	}
	else {
		// 3-D
		for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it) {
			if (!(*it)->m_audioEventRTS) continue; // GeneralsX @bugfix BenderAI 11/03/2026
			if ((*it)->m_audioEventRTS->getEventName() == event->getEventName()) {
				if (totalCount == 0) {
					// This is the oldest audio of this type playing.
					event->setHandleToKill((*it)->m_audioEventRTS->getPlayingHandle());
				}
				++totalCount;
			}
		}
	}

	// Also check the request list in case we've requested to play this sound.
	std::list<AudioRequest*>::const_iterator arIt;
	for (arIt = m_audioRequests.begin(); arIt != m_audioRequests.end(); ++arIt) {
		AudioRequest* req = (*arIt);
		if (req == NULL) {
			continue;
		}
		if (req->m_pendingEvent != nullptr)
		{
			if (req->m_pendingEvent->getEventName() == event->getEventName())
			{
				totalRequestCount++;
				totalCount++;
			}
		}
	}

	//If our event is an interrupting type, then normally we would always add it. The exception is when we have requested
	//multiple sounds in the same frame and those requests violate the limit. Because we don't have any "old" sounds to
	//remove in the case of an interrupt, we need to catch it early and prevent the sound from being added if we already
	//reached the limit
	if (event->getAudioEventInfo()->m_control & AC_INTERRUPT)
	{
		if (totalRequestCount < limit)
		{
			Int totalPlayingCount = totalCount - totalRequestCount;
			if (totalRequestCount + totalPlayingCount < limit)
			{
				//We aren't exceeding the actual limit, then clear the kill handle.
				event->setHandleToKill(0);
				return false;
			}

			//We are exceeding the limit - the kill handle will kill the
			//oldest playing sound to enforce the actual limit.
			return false;
		}
	}

	if (totalCount < limit)
	{
		event->setHandleToKill(0);
		return false;
	}

	return true;
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioManager::isPlayingAlready(AudioEventRTS* event) const
{
	std::list<PlayingAudio*>::const_iterator it;
	if (!event->isPositionalAudio()) {
		// 2-D
		for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it) {
			if (!(*it)->m_audioEventRTS) continue; // GeneralsX @bugfix BenderAI 11/03/2026
			if ((*it)->m_audioEventRTS->getEventName() == event->getEventName()) {
				return true;
			}
		}
	}
	else {
		// 3-D
		for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it) {
			if (!(*it)->m_audioEventRTS) continue; // GeneralsX @bugfix BenderAI 11/03/2026
			if ((*it)->m_audioEventRTS->getEventName() == event->getEventName()) {
				return true;
			}
		}
	}

	return false;
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioManager::isObjectPlayingVoice(UnsignedInt objID) const
{
	if (objID == 0) {
		return false;
	}

	std::list<PlayingAudio*>::const_iterator it;
	// 2-D
	for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it) {
		if (!(*it)->m_audioEventRTS) continue; // GeneralsX @bugfix BenderAI 11/03/2026
		const AudioEventInfo* info = (*it)->m_audioEventRTS->getAudioEventInfo();
		if (info && (*it)->m_audioEventRTS->getObjectID() == objID && (info->m_type & ST_VOICE)) {
			return true;
		}
	}

	// 3-D
	for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it) {
		if (!(*it)->m_audioEventRTS) continue; // GeneralsX @bugfix BenderAI 11/03/2026
		const AudioEventInfo* info = (*it)->m_audioEventRTS->getAudioEventInfo();
		if (info && (*it)->m_audioEventRTS->getObjectID() == objID && (info->m_type & ST_VOICE)) {
			return true;
		}
	}

	return false;
}

//-------------------------------------------------------------------------------------------------
AudioEventRTS* SDL3MixerAudioManager::findLowestPrioritySound(AudioEventRTS* event)
{
	AudioPriority priority = event->getAudioEventInfo()->m_priority;
	if (priority == AP_LOWEST)
	{
		//If the event we pass in is the lowest priority, don't bother checking because
		//there is nothing lower priority than lowest.
		return NULL;
	}
	AudioEventRTS* lowestPriorityEvent = NULL;
	AudioPriority lowestPriority;

	std::list<PlayingAudio*>::const_iterator it;
	if (event->isPositionalAudio())
	{
		//3D
		for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it)
		{
			AudioEventRTS* itEvent = (*it)->m_audioEventRTS.Peek();
			if (!itEvent) continue; // GeneralsX @bugfix BenderAI 11/03/2026
			const AudioEventInfo* itInfo = itEvent->getAudioEventInfo();
			if (!itInfo) continue;
			AudioPriority itPriority = itInfo->m_priority;
			if (itPriority < priority)
			{
				if (!lowestPriorityEvent || lowestPriority > itPriority)
				{
					lowestPriorityEvent = itEvent;
					lowestPriority = itPriority;
					if (lowestPriority == AP_LOWEST)
					{
						return lowestPriorityEvent;
					}
				}
			}
		}
	}
	else
	{
		//2D
		for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it)
		{
			AudioEventRTS* itEvent = (*it)->m_audioEventRTS.Peek();
			if (!itEvent) continue; // GeneralsX @bugfix BenderAI 11/03/2026
			const AudioEventInfo* itInfo = itEvent->getAudioEventInfo();
			if (!itInfo) continue;
			AudioPriority itPriority = itInfo->m_priority;
			if (itPriority < priority)
			{
				if (!lowestPriorityEvent || lowestPriority > itPriority)
				{
					lowestPriorityEvent = itEvent;
					lowestPriority = itPriority;
					if (lowestPriority == AP_LOWEST)
					{
						return lowestPriorityEvent;
					}
				}
			}
		}
	}
	return lowestPriorityEvent;
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioManager::isPlayingLowerPriority(AudioEventRTS* event) const
{
	//We don't actually want to do anything to this CONST function. Remember, we're
	//just checking to see if there is a lower priority sound.
	AudioPriority priority = event->getAudioEventInfo()->m_priority;
	if (priority == AP_LOWEST)
	{
		//If the event we pass in is the lowest priority, don't bother checking because
		//there is nothing lower priority than lowest.
		return false;
	}
	std::list<PlayingAudio*>::const_iterator it;
	if (!event->isPositionalAudio()) {
		// 2-D
		for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it) {
			if (!(*it)->m_audioEventRTS) continue; // GeneralsX @bugfix BenderAI 11/03/2026
			const AudioEventInfo* info = (*it)->m_audioEventRTS->getAudioEventInfo();
			if (info && info->m_priority < priority) {
				event->setHandleToKill((*it)->m_audioEventRTS->getPlayingHandle());
				return true;
			}
		}
	}
	else {
		// 3-D
		for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it) {
			if (!(*it)->m_audioEventRTS) continue; // GeneralsX @bugfix BenderAI 11/03/2026
			const AudioEventInfo* info = (*it)->m_audioEventRTS->getAudioEventInfo();
			if (info && info->m_priority < priority) {
				event->setHandleToKill((*it)->m_audioEventRTS->getPlayingHandle());
				return true;
			}
		}
	}

	return false;
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioManager::killLowestPrioritySoundImmediately(AudioEventRTS* event)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
	//Actually, we want to kill the LOWEST PRIORITY SOUND, not the first "lower" priority
	//sound we find, because it could easily be 
	AudioEventRTS* lowestPriorityEvent = findLowestPrioritySound(event);
	if (lowestPriorityEvent)
	{
		std::list<PlayingAudio*>::iterator it;
		if (event->isPositionalAudio())
		{
			for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it)
			{
				PlayingAudio* playing = (*it);
				if (!playing)
				{
					continue;
				}

				if (playing->m_audioEventRTS && playing->m_audioEventRTS.Peek() == lowestPriorityEvent)
				{
					// Release this 2D sound channel immediately because we are going to play another sound in its place.
					// Retro42 @bugfix 20/08/2026 this branch iterates m_playingSounds but erased from
					// m_playing3DSounds -- an iterator of one list erased from another, and the released
					// entry stayed behind as a dangling pointer.
					releasePlayingAudio(playing);
					m_playingSounds.erase(it);
					return TRUE;
				}
			}
		}
		else
		{
			for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it)
			{
				PlayingAudio* playing = (*it);
				if (!playing)
				{
					continue;
				}

				if (playing->m_audioEventRTS && playing->m_audioEventRTS.Peek() == lowestPriorityEvent)
				{
					// Release this 2D sound channel immediately because we are going to play another sound in its place.
					// Retro42 @bugfix 20/08/2026 this branch iterates m_playingSounds but erased from
					// m_playing3DSounds -- an iterator of one list erased from another, and the released
					// entry stayed behind as a dangling pointer.
					releasePlayingAudio(playing);
					m_playingSounds.erase(it);
					return TRUE;
				}
			}
		}
	}
	return FALSE;
}


//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::adjustVolumeOfPlayingAudio(AsciiString eventName, Real newVolume)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
	std::list<PlayingAudio*>::iterator it;

	PlayingAudio* playing = NULL;
	for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ++it) {
		playing = *it;
		if (playing && playing->m_audioEventRTS && playing->m_audioEventRTS->getEventName() == eventName) {
			// Adjust it
			playing->m_audioEventRTS->setVolume(newVolume);
			Real desiredVolume = playing->m_audioEventRTS->getVolume() * playing->m_audioEventRTS->getVolumeShift();
			if (playing->m_track)
				MIX_SetTrackGain(playing->m_track, desiredVolume);
		}
	}

	for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ++it) {
		playing = *it;
		if (playing && playing->m_audioEventRTS && playing->m_audioEventRTS->getEventName() == eventName) {
			// Adjust it
			playing->m_audioEventRTS->setVolume(newVolume);
			Real desiredVolume = playing->m_audioEventRTS->getVolume() * playing->m_audioEventRTS->getVolumeShift();
			if (playing->m_track)
				MIX_SetTrackGain(playing->m_track, desiredVolume * playing->m_spatialGain);
		}
	}

	for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it) {
		playing = *it;
		if (playing && playing->m_audioEventRTS && playing->m_audioEventRTS->getEventName() == eventName) {
			// Adjust it
			playing->m_audioEventRTS->setVolume(newVolume);
			Real desiredVolume = playing->m_audioEventRTS->getVolume() * playing->m_audioEventRTS->getVolumeShift();
			if (playing->m_stream)
				playing->m_stream->setVolume(desiredVolume);
		}
	}
}


//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::removePlayingAudio(AsciiString eventName)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
	std::list<PlayingAudio*>::iterator it;

	PlayingAudio* playing = NULL;
	for (it = m_playingSounds.begin(); it != m_playingSounds.end(); )
	{
		playing = *it;
		if (playing && playing->m_audioEventRTS && playing->m_audioEventRTS->getEventName() == eventName)
		{
			releasePlayingAudio(playing);
			it = m_playingSounds.erase(it);
		}
		else
		{
			it++;
		}
	}

	for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); )
	{
		playing = *it;
		if (playing && playing->m_audioEventRTS && playing->m_audioEventRTS->getEventName() == eventName)
		{
			releasePlayingAudio(playing);
			it = m_playing3DSounds.erase(it);
		}
		else
		{
			it++;
		}
	}

	for (it = m_playingStreams.begin(); it != m_playingStreams.end(); )
	{
		playing = *it;
		if (playing && playing->m_audioEventRTS && playing->m_audioEventRTS->getEventName() == eventName)
		{
			releasePlayingAudio(playing);
			it = m_playingStreams.erase(it);
		}
		else
		{
			it++;
		}
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::removeAllDisabledAudio()
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
	std::list<PlayingAudio*>::iterator it;

	PlayingAudio* playing = NULL;
	for (it = m_playingSounds.begin(); it != m_playingSounds.end(); )
	{
		playing = *it;
		if (playing && playing->m_audioEventRTS && playing->m_audioEventRTS->getVolume() == 0.0f)
		{
			releasePlayingAudio(playing);
			it = m_playingSounds.erase(it);
		}
		else
		{
			it++;
		}
	}

	for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); )
	{
		playing = *it;
		if (playing && playing->m_audioEventRTS && playing->m_audioEventRTS->getVolume() == 0.0f)
		{
			releasePlayingAudio(playing);
			it = m_playing3DSounds.erase(it);
		}
		else
		{
			it++;
		}
	}

	for (it = m_playingStreams.begin(); it != m_playingStreams.end(); )
	{
		playing = *it;
		if (playing && playing->m_audioEventRTS && playing->m_audioEventRTS->getVolume() == 0.0f)
		{
			releasePlayingAudio(playing);
			it = m_playingStreams.erase(it);
		}
		else
		{
			it++;
		}
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::processRequestList(void)
{
	std::list<AudioRequest*>::iterator it;
	for (it = m_audioRequests.begin(); it != m_audioRequests.end(); /* empty */) {
		AudioRequest* req = (*it);
		if (req == NULL) {
			// Retro42 @bugfix 20/08/2026 a null entry looped forever here; erase it and move on
			it = m_audioRequests.erase(it);
			continue;
		}

		if (!shouldProcessRequestThisFrame(req)) {
			adjustRequest(req);
			++it;
			continue;
		}

		if (!req->m_requiresCheckForSample || checkForSample(req)) {
			processRequest(req);
		}
		deleteInstance(req);
		it = m_audioRequests.erase(it);
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::processPlayingList(void)
{
	// There are two types of processing we have to do here. 
	// 1. Move the item to the stopped list if it has become stopped.
	// 2. Update the position of the audio if it is positional
	std::list<PlayingAudio*>::iterator it;
	PlayingAudio* playing;

	for (it = m_playingSounds.begin(); it != m_playingSounds.end(); /* empty */) {
		playing = (*it);
		if (!playing)
		{
			it = m_playingSounds.erase(it);
			continue;
		}

		if (trackIsStopped(playing->m_track))
		{
			// GeneralsX @bugfix BenderAI 09/05/2026 - Advance through Attack/Sound/Decay portions.
			// Miles used EOS callbacks; OpenAL requires polling. Without this call the Attack
			// (static/intro) portion plays but Sound (voice) is never started.
			if (!playing->m_requestStop)
				notifyOfAudioCompletion(playing->m_source, PAT_Sample);
			// If notifyOfAudioCompletion started the next portion the source is now playing;
			// only erase when it is still stopped (done or failed to start next portion).
			if (trackIsStopped(playing->m_track))
			{
				//m_stoppedAudio.push_back(playing);
				releasePlayingAudio(playing);
				it = m_playingSounds.erase(it);
			}
			else
			{
				++it;
			}
		}
		else
		{
			if (m_volumeHasChanged)
			{
				adjustPlayingVolume(playing);
			}
			++it;
		}
	}

	for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); )
	{
		playing = (*it);
		if (!playing)
		{
			it = m_playing3DSounds.erase(it);
			continue;
		}

		if (trackIsStopped(playing->m_track))
		{
			// GeneralsX @bugfix BenderAI 09/05/2026 - Same fix as for 2D samples: advance
			// Attack→Sound→Decay before releasing. Miles used EOS callbacks; we must poll.
			if (!playing->m_requestStop)
				notifyOfAudioCompletion(playing->m_source, PAT_3DSample);
			if (trackIsStopped(playing->m_track))
			{
				//m_stoppedAudio.push_back(playing);
				releasePlayingAudio(playing);
				it = m_playing3DSounds.erase(it);
			}
			else
			{
				++it;
			}
		}
		else
		{
			if (m_volumeHasChanged)
			{
				adjustPlayingVolume(playing);
			}

			const Coord3D* pos = getCurrentPositionFromEvent(playing->m_audioEventRTS.Peek());
			if (pos)
			{
				if (playing->m_audioEventRTS->isDead())
				{
					stopAudioEvent(playing->m_audioEventRTS->getPlayingHandle());
					it++;
					continue;
				}
				else
				{
					Real volForConsideration = getEffectiveVolume(playing->m_audioEventRTS.Peek());
					volForConsideration /= (m_sound3DVolume > 0.0f ? m_soundVolume : 1.0f);
					// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null getAudioEventInfo()
				const AudioEventInfo* pai = (playing->m_audioEventRTS ? playing->m_audioEventRTS->getAudioEventInfo() : nullptr);
				Bool playAnyways = pai && (BitIsSet(pai->m_type, ST_GLOBAL) || pai->m_priority == AP_CRITICAL);
					if (volForConsideration < m_audioSettings->m_minVolume && !playAnyways)
					{
						// don't want to get an additional callback for this sample
						//AIL_register_3D_EOS_callback(playing->m_3DSample, NULL);
						//m_stoppedAudio.push_back(playing);
						releasePlayingAudio(playing);
						it = m_playing3DSounds.erase(it);
						continue;
					}
					else
					{
						applySpatialization(playing, pos);
						adjustPlayingVolume(playing);
						// DEBUG_LOG(("Updating 3D sound position for %s to %f, %f, %f\n", playing->m_audioEventRTS->getEventName().str(), x, y, z));
					}
				}
			}
			else
			{
				//AIL_register_3D_EOS_callback(playing->m_3DSample, NULL);
				//m_stoppedAudio.push_back(playing);
				releasePlayingAudio(playing);
				it = m_playing3DSounds.erase(it);
				continue;
			}

			++it;
		}
	}

	for (it = m_playingStreams.begin(); it != m_playingStreams.end(); ) {
		playing = (*it);
		if (!playing)
		{
			it = m_playingStreams.erase(it);
			continue;
		}

		// GeneralsX @bugfix BenderAI 11/03/2026 - streams use m_stream->getSource(), not m_source (which is always 0).
		// Call update() first so buffer-underrun recovery (play()) runs before we check stopped state.
		if (m_volumeHasChanged)
		{
			adjustPlayingVolume(playing);
		}
		playing->m_stream->update();

		// After update(), if stream source is still stopped there is no more data — release it.
		if (playing->m_stream && trackIsStopped(playing->m_stream->getTrack()))
		{
			// If this was an uninterruptible speech stream, clear the disallow flag.
			const AudioEventInfo* streamInfo = (playing->m_audioEventRTS ? playing->m_audioEventRTS->getAudioEventInfo() : nullptr);
			if (streamInfo && streamInfo->m_soundType == AT_Streaming && getDisallowSpeech())
			{
					RETRO42_AUDIOLOG("  LATCH clear reason=stream-seen-stopped");
					setDisallowSpeech(FALSE);
			}
			//m_stoppedAudio.push_back(playing);
			releasePlayingAudio(playing);
			it = m_playingStreams.erase(it);
		}
		else
		{
			++it;
		}
	}

	if (m_volumeHasChanged) {
		m_volumeHasChanged = false;
	}
}

//Patch for a rare bug (only on about 5% of in-studio machines suffer, and not all the time) .
//The actual mechanics of this problem are still elusive as of the date of this comment. 8/21/03
//but the cause is clear. Some cinematics do a radical change in the microphone position, which
//calls for a radical 3DSoundVolume adjustment. If this happens while a stereo stream is *ENDING*,
//low-level code gets caught in a tight loop. (Hangs) on some machines.
//To prevent this condition, we just suppress the updating of 3DSoundVolume while one of these
//is on the list. Since the music tracks play continuously, they never *END* during these cinematics.
//so we filter them out as, *NOT SENSITIVE*... we do want to update 3DSoundVolume during music, 
//which is almost all of the time.

Bool SDL3MixerAudioManager::has3DSensitiveStreamsPlaying(void) const
{
	if (m_playingStreams.empty())
		return FALSE;

	for (std::list< PlayingAudio* >::const_iterator it = m_playingStreams.begin(); it != m_playingStreams.end(); ++it)
	{
		const PlayingAudio* playing = (*it);

		if (!playing)
			continue;

		// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null audioEventRTS/info
		if (!playing->m_audioEventRTS)
			continue;

		const AudioEventInfo* info = playing->m_audioEventRTS->getAudioEventInfo();
		if (!info)
			continue;

		if (info->m_soundType != AT_Music)
		{
			return TRUE;
		}

		if (playing->m_audioEventRTS->getEventName().startsWith("Game_") == FALSE)
		{
			return TRUE;
		}
	}

	return FALSE;

}


//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::processFadingList(void)
{
	std::list<PlayingAudio*>::iterator it;
	PlayingAudio* playing;

	for (it = m_fadingAudio.begin(); it != m_fadingAudio.end(); /* empty */) {
		playing = *it;
		if (!playing) {
			// Retro42 @bugfix 20/08/2026 a null entry looped forever here; erase it and move on
			it = m_fadingAudio.erase(it);
			continue;
		}

		if (playing->m_framesFaded >= getAudioSettings()->m_fadeAudioFrames) {
			playing->m_requestStop = true;
			//m_stoppedAudio.push_back(playing);
			releasePlayingAudio(playing);
			it = m_fadingAudio.erase(it);
			continue;
		}

		++playing->m_framesFaded;
		// GeneralsX @bugfix BenderAI 11/03/2026 pattern: guard the event before use
		if (playing->m_audioEventRTS == nullptr) {
			releasePlayingAudio(playing);
			it = m_fadingAudio.erase(it);
			continue;
		}
		Real volume = getEffectiveVolume(playing->m_audioEventRTS.Peek());
		volume *= (1.0f - 1.0f * playing->m_framesFaded / getAudioSettings()->m_fadeAudioFrames);

		switch (playing->m_type)
		{
		case PAT_Sample:
		{
			if (playing->m_track)
				MIX_SetTrackGain(playing->m_track, volume);
			break;
		}

		case PAT_3DSample:
		{
			if (playing->m_track)
				MIX_SetTrackGain(playing->m_track, volume * playing->m_spatialGain);
			break;
		}

		case PAT_Stream:
		{
			if (playing->m_stream)
				playing->m_stream->setVolume(volume);
			break;
		}

		}

		++it;
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::processStoppedList(void)
{
	std::list<PlayingAudio*>::iterator it;
	PlayingAudio* playing;

	for (it = m_stoppedAudio.begin(); it != m_stoppedAudio.end(); /* emtpy */) {
		playing = *it;
		if (playing) {
			releasePlayingAudio(playing);
		}
		it = m_stoppedAudio.erase(it);
	}
}


//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioManager::shouldProcessRequestThisFrame(AudioRequest* req) const
{
	if (req->m_pendingEvent == nullptr) {
		return true;
	}

	if (req->m_pendingEvent->getDelay() < MSEC_PER_LOGICFRAME_REAL) {
		return true;
	}

	return false;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::adjustRequest(AudioRequest* req)
{
	if (req->m_pendingEvent == nullptr) {
		return;
	}

	req->m_pendingEvent->decrementDelay(MSEC_PER_LOGICFRAME_REAL);
	req->m_requiresCheckForSample = true;
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioManager::checkForSample(AudioRequest* req)
{
	if (req->m_pendingEvent == nullptr) {
		return true;
	}

	if (req->m_pendingEvent->getAudioEventInfo() == NULL)
	{
		// Fill in event info
		getInfoForAudioEvent(req->m_pendingEvent.Peek());
	}

	if (req->m_pendingEvent->getAudioEventInfo()->m_type != AT_SoundEffect)
	{
		return true;
	}

	return m_sound->canPlayNow(req->m_pendingEvent.Peek());
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::setHardwareAccelerated(Bool accel)
{
	// Extends
	Bool retEarly = (accel == m_hardwareAccel);
	AudioManager::setHardwareAccelerated(accel);

	if (retEarly) {
		return;
	}

	if (m_hardwareAccel) {
		for (Int i = 0; i < MAX_HW_PROVIDERS; ++i) {
			UnsignedInt providerNdx = TheAudio->getProviderIndex(TheAudio->getAudioSettings()->m_preferred3DProvider[i]);
			TheAudio->selectProvider(providerNdx);
			if (getSelectedProvider() == providerNdx) {
				return;
			}
		}
	}

	// set it false
	AudioManager::setHardwareAccelerated(FALSE);
	UnsignedInt providerNdx = TheAudio->getProviderIndex(TheAudio->getAudioSettings()->m_preferred3DProvider[MAX_HW_PROVIDERS]);
	TheAudio->selectProvider(providerNdx);
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::setSpeakerSurround(Bool surround)
{
	// Extends
	Bool retEarly = (surround == m_surroundSpeakers);
	AudioManager::setSpeakerSurround(surround);

	if (retEarly) {
		return;
	}

	UnsignedInt speakerType;
	if (m_surroundSpeakers) {
		speakerType = TheAudio->getAudioSettings()->m_defaultSpeakerType3D;
	}
	else {
		speakerType = TheAudio->getAudioSettings()->m_defaultSpeakerType2D;
	}

	TheAudio->setSpeakerType(speakerType);
}

//-------------------------------------------------------------------------------------------------
Real SDL3MixerAudioManager::getFileLengthMS(AsciiString strToLoad) const
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
	if (strToLoad.isEmpty()) {
		return 0.0f;
	}
	// Retro42: this used to be wrapped in #ifdef SAGE_USE_FFMPEG, a macro nothing in the build ever
	// defined, so the whole body was compiled out and every sound reported a length of zero. That is
	// not cosmetic: ScriptEngine::isSpeechComplete turns this length into a deadline frame, so a
	// zero-length speech counts as finished on the frame it starts, and every map script gated on
	// "has finished speaking" fires immediately. On this backend the length comes from SDL_mixer's
	// own metadata rather than from decoding the file, which is cheaper than the OpenAL path: that
	// one had to decode a whole file through the 14 MiB cache just to measure it.
	MIX_Audio* handle = m_audioCache->getBufferForFile(OpenFileInfo(&strToLoad));
	const Real length = m_audioCache->getBufferLength(handle);
	m_audioCache->closeBuffer(handle);
	return length;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::closeAnySamplesUsingFile(const void* fileToClose)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
	MIX_Audio* bufferHandle = (MIX_Audio*)fileToClose;
	if (!bufferHandle) {
		return;
	}

	std::list<PlayingAudio*>::iterator it;
	PlayingAudio* playing;

	for (it = m_playingSounds.begin(); it != m_playingSounds.end(); ) {
		playing = (*it);
		if (!playing) {
			// Retro42 @bugfix 20/08/2026 a null entry looped forever here; erase it and move on
			it = m_playingSounds.erase(it);
			continue;
		}

		if (playing->m_bufferHandle == bufferHandle) {
			releasePlayingAudio(playing);
			it = m_playingSounds.erase(it);
		}
		else {
			++it;
		}
	}

	for (it = m_playing3DSounds.begin(); it != m_playing3DSounds.end(); ) {
		playing = (*it);
		if (!playing) {
			// Retro42 @bugfix 20/08/2026 a null entry looped forever here; erase it and move on
			it = m_playing3DSounds.erase(it);
			continue;
		}

		if (playing->m_bufferHandle == bufferHandle) {
			releasePlayingAudio(playing);
			it = m_playing3DSounds.erase(it);
		}
		else {
			++it;
		}
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::setDeviceListenerPosition(void)
{
	// The world is z-up, so up is (0,0,1) -- the same pair OpenAL was handed.
	Coord3D up;
	up.x = 0.0f; up.y = 0.0f; up.z = 1.0f;
	m_listener.set(m_listenerPosition, m_listenerOrientation, up);
	DEBUG_LOG(("Listener Position: %f, %f, %f\n", m_listenerPosition.x, m_listenerPosition.y, m_listenerPosition.z));
}

//-------------------------------------------------------------------------------------------------
const Coord3D* SDL3MixerAudioManager::getCurrentPositionFromEvent(AudioEventRTS* event)
{
	if (!event->isPositionalAudio()) {
		return NULL;
	}

	return event->getCurrentPosition();
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioManager::isOnScreen(const Coord3D* pos) const
{
	static ICoord2D dummy;
	// WorldToScreen will return True if the point is onscreen and false if it is offscreen.
	return TheTacticalView->worldToScreen(pos, &dummy);
}

//-------------------------------------------------------------------------------------------------
Real SDL3MixerAudioManager::getEffectiveVolume(AudioEventRTS* event) const
{
	// GeneralsX @bugfix BenderAI 11/03/2026 - guard against null event or getAudioEventInfo()
	if (!event)
		return 0.0f;
	Real volume = 1.0f;
	volume *= (event->getVolume() * event->getVolumeShift());
	const AudioEventInfo* evInfo = event->getAudioEventInfo();
	if (evInfo && evInfo->m_soundType == AT_Music)
	{
		volume *= m_musicVolume;
	}
	else if (evInfo && evInfo->m_soundType == AT_Streaming)
	{
		volume *= m_speechVolume;
	}
	else
	{
		if (event->isPositionalAudio())
		{
			volume *= m_sound3DVolume;
		}
		else
		{
			volume *= m_soundVolume;
		}
	}

	return volume;
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioManager::startNextLoop(PlayingAudio* looping)
{
	// Retro42 @diag 20/08/2026 one line per loop restart: paired with the GENERALS42_PAUSEAT test
	// hook this proves the pause behaviour -- the old stop-based pause fired the completion
	// callback and every looping sound restarted DURING the pause.
	RETRO42_AUDIOLOG("startNextLoop name='%s'",
		(looping && looping->m_audioEventRTS) ? looping->m_audioEventRTS->getEventName().str() : "?");
	closeBuffer(looping->m_bufferHandle);
	looping->m_bufferHandle = 0;

	if (looping->m_requestStop) {
		return false;
	}

	if (looping->m_audioEventRTS->hasMoreLoops()) {
		// generate a new filename, and test to see whether we can play with it now
		looping->m_audioEventRTS->generateFilename();

		if (looping->m_audioEventRTS->getDelay() > MSEC_PER_LOGICFRAME_REAL) {
			// fake it out so that this sound appears done; the request takes its own reference
			// to the event, so nothing is deleted when this playing entry is released.
			looping->m_requestStop = true;

			AudioRequest* req = allocateAudioRequest();
			req->m_pendingEvent = looping->m_audioEventRTS;
			req->m_requiresCheckForSample = true;
			appendAudioRequest(req);
			return true;
		}

		if (looping->m_type == PAT_3DSample) {
			looping->m_bufferHandle = playSample3D(looping->m_audioEventRTS.Peek(), looping);
		}
		else {
			looping->m_bufferHandle = playSample(looping->m_audioEventRTS.Peek(), looping);
		}

		return looping->m_bufferHandle != 0;
	}
	return false;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::playStream(AudioEventRTS* event, SDL3MixerAudioStream* stream)
{
	if (!stream) {
		return;
	}

	// GeneralsX @bugfix Mr. Meeseeks 19/06/2026 - Initialize stream volume
	Real desiredVolume = event->getVolume() * event->getVolumeShift();
	if (event->getAudioEventInfo() && event->getAudioEventInfo()->m_soundType == AT_Music) {
		stream->setVolume(m_musicVolume * desiredVolume);
	}
	else {
		stream->setVolume(m_speechVolume * desiredVolume);
	}

	stream->play();
}

//-------------------------------------------------------------------------------------------------
MIX_Audio* SDL3MixerAudioManager::playSample(AudioEventRTS* event, PlayingAudio* audio)
{
	// Load the file in
	MIX_Audio* bufferHandle = loadBufferForRead(event);
	if (bufferHandle && audio->m_track) {
		if (!MIX_SetTrackAudio(audio->m_track, bufferHandle)) {
			DEBUG_LOG(("Failed to assign '%s' to a track: %s\n", event->getEventName().str(), SDL_GetError()));
			closeBuffer(bufferHandle);
			return NULL;
		}

		// A 2D sample is the non-positional case: mono comes out 4.50 dB below a plain copy under
		// OpenAL, stereo passes through. See SDL3MixerPanningForNonPositional.
		SDL_AudioSpec spec;
		const Int channels = MIX_GetAudioFormat(bufferHandle, &spec) ? (Int)spec.channels : 1;
		SDL3MixerPanning pan;
		SDL3MixerPanningForNonPositional(pan, channels);
		MIX_StereoGains gains = { pan.m_left, pan.m_right };
		MIX_SetTrackStereo(audio->m_track, &gains);

		// GeneralsX @bugfix Mr. Meeseeks 19/06/2026 - Initialize sample volume
		adjustPlayingVolume(audio);
		MIX_PlayTrack(audio->m_track, 0);
	}

	return bufferHandle;
}

//-------------------------------------------------------------------------------------------------
MIX_Audio* SDL3MixerAudioManager::playSample3D(AudioEventRTS* event, PlayingAudio* sample3D)
{
	const Coord3D* pos = getCurrentPositionFromEvent(event);
	if (pos) {
		MIX_Audio* handle = loadBufferForRead(event);
		if (handle && sample3D->m_track) {
			MIX_Track* track = sample3D->m_track;
			Real pitch = event->getPitchShift() != 0.0f ? event->getPitchShift() : 1.0f;

			if (!MIX_SetTrackAudio(track, handle)) {
				DEBUG_LOG(("Failed to assign '%s' to a track: %s\n", event->getEventName().str(), SDL_GetError()));
				closeBuffer(handle);
				return NULL;
			}

			// Before spatializing, not after: applySpatialization reads the asset's channel count
			// through m_bufferHandle to decide whether this is the multichannel bypass, and the
			// caller only assigns it from what we return.
			sample3D->m_bufferHandle = handle;

			MIX_SetTrackFrequencyRatio(track, pitch);
			applySpatialization(sample3D, pos);

			// GeneralsX @bugfix Mr. Meeseeks 19/06/2026 - Initialize 3D sample volume
			adjustPlayingVolume(sample3D);

			// Start playback
			MIX_PlayTrack(track, 0);
			DEBUG_LOG(("Playing 3D sample '%s' at %f, %f, %f\n", event->getEventName().str(), pos->x, pos->y, pos->z));
		}
		return handle;
	}

	return NULL;
}

//-------------------------------------------------------------------------------------------------
// Retro42: everything OpenAL did inside the driver from AL_POSITION, AL_REFERENCE_DISTANCE,
// AL_MAX_DISTANCE and AL_ROLLOFF_FACTOR. SDL3_mixer will not do it for us -- its own MIX_Spatialize
// hard-clamps a source to one speaker across most of the arc an RTS uses -- so the gains are
// computed here and applied verbatim. Verified against openal-soft to 0.00012 dB.
void SDL3MixerAudioManager::applySpatialization(PlayingAudio* audio, const Coord3D* pos)
{
	if (!audio || !audio->m_track || !pos) {
		return;
	}

	const AudioEventInfo* info = audio->m_audioEventRTS ? audio->m_audioEventRTS->getAudioEventInfo() : NULL;

	// GeneralsX @bugfix Bender 09/05/2026 Multichannel positional assets fall back to direct
	// playback instead of being dropped. Under SDL3_mixer that has to be a mode rather than a set of
	// parameters: a spatialized track is forced to one channel, which would silently downmix a
	// stereo asset. It is live -- Cin_TechnicalLeftRight01-04 are positional stereo WAVs.
	Int channels = 1;
	SDL_AudioSpec spec;
	if (audio->m_bufferHandle && MIX_GetAudioFormat(audio->m_bufferHandle, &spec)) {
		channels = (Int)spec.channels;
	}

	if (channels > 1) {
		SDL3MixerPanning pan;
		SDL3MixerPanningForNonPositional(pan, channels);
		audio->m_spatialGain = pan.m_gain;			// 1.0: the bypass does not attenuate
		MIX_StereoGains gains = { pan.m_left, pan.m_right };
		MIX_SetTrackStereo(audio->m_track, &gains);
		return;
	}

	const AudioSettings* audioSettings = getAudioSettings();
	Real minDistance = audioSettings->m_globalMinRange;
	Real maxDistance = audioSettings->m_globalMaxRange;
	if (info && !(info->m_type & ST_GLOBAL)) {
		minDistance = info->m_minDistance;
		maxDistance = info->m_maxDistance;
	}

	SDL3MixerPanning pan;
	SDL3MixerSpatialize(m_listener, *pos, minDistance, maxDistance, 0.5f, pan);

	audio->m_spatialGain = pan.m_gain;
	MIX_StereoGains gains = { pan.m_left, pan.m_right };
	MIX_SetTrackStereo(audio->m_track, &gains);
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::enumerateDevices(void)
{
	// Retro42: SDL owns device enumeration now, and it needs the audio subsystem up before it can
	// answer. openDevice calls this before creating the mixer, so initialise here.
	if (!SDL_WasInit(SDL_INIT_AUDIO)) {
		if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
			DEBUG_LOG(("Failed to initialise SDL audio: %s\n", SDL_GetError()));
			m_maxDevicesIndex = 0;
			return;
		}
	}

	int deviceCount = 0;
	SDL_AudioDeviceID* devices = SDL_GetAudioPlaybackDevices(&deviceCount);
	if (!devices) {
		DEBUG_LOG(("Enumerating audio playback devices is not supported: %s\n", SDL_GetError()));
		m_maxDevicesIndex = 0;
		return;
	}

	size_t idx = 0;
	for (int i = 0; i < deviceCount && idx < SDL3MIXER_MAX_PLAYBACK_DEVICES; ++i) {
		const char* name = SDL_GetAudioDeviceName(devices[i]);
		if (name && *name) {
			m_deviceList[idx++] = name;
		}
	}
	SDL_free(devices);

	m_maxDevicesIndex = idx;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::createListener(void)
{
	// There is one listener, and it lives in m_listener.
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::initDelayFilter(void)
{
}

//-------------------------------------------------------------------------------------------------
Bool SDL3MixerAudioManager::isValidProvider(void)
{
	return (m_selectedProvider < m_providerCount);
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::initSamplePools(void)
{
	if (!(isOn(AudioAffect_Sound3D) && isValidProvider()))
	{
		return;
	}

	m_num2DSamples = getAudioSettings()->m_sampleCount2D;
	m_num3DSamples = getAudioSettings()->m_sampleCount3D;

	// Streams are basically free, so we can just allocate the appropriate number
	m_numStreams = getAudioSettings()->m_streamCount;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::processRequest(AudioRequest* req)
{
	switch (req->m_request)
	{
	case AR_Play:
	{
		playAudioEvent(req->m_pendingEvent);
		break;
	}
	case AR_Pause:
	{
		pauseAudioEvent(req->m_handleToInteractOn);
		break;
	}
	case AR_Stop:
	{
		stopAudioEvent(req->m_handleToInteractOn);
		break;
	}
	}
}

//-------------------------------------------------------------------------------------------------
void* SDL3MixerAudioManager::getHandleForBink(void)
{
	if (!m_binkAudio) {
		DEBUG_LOG(("Creating Bink audio stream\n"));
		m_binkAudio = NEW SDL3MixerAudioStream(m_mixer);
			RETRO42_AUDIOLOG("video: bink stream CREATED source=%u", (unsigned int)m_binkAudio->getSource());
		}
	return m_binkAudio;
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::releaseHandleForBink(void)
{
	if (m_binkAudio) {
		DEBUG_LOG(("Releasing Bink audio stream\n"));
			RETRO42_AUDIOLOG("video: bink stream RELEASED source=%u", (unsigned int)m_binkAudio->getSource());
			delete m_binkAudio;
		m_binkAudio = NULL;
	}
}

//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::friend_forcePlayAudioEventRTS(const AudioEventRTS* eventToPlay)
{
	// GeneralsX @bugfix meerzulee 19/07/2026 FP env guard for audio entry point (see #215)
	ScopedFPUGuard fpuGuard;
	if (!eventToPlay->getAudioEventInfo()) {
		getInfoForAudioEvent(eventToPlay);
		if (!eventToPlay->getAudioEventInfo()) {
			DEBUG_CRASH(("No info for forced audio event '%s'\n", eventToPlay->getEventName().str()));
			return;
		}
	}

	switch (eventToPlay->getAudioEventInfo()->m_soundType)
	{
	case AT_Music:
		if (!isOn(AudioAffect_Music))
			return;
		break;
	case AT_SoundEffect:
		if (!isOn(AudioAffect_Sound) || !isOn(AudioAffect_Sound3D))
			return;
		break;
	case AT_Streaming:
		if (!isOn(AudioAffect_Speech))
			return;
		break;
	}

	// GeneralsX @bugfix BenderAI 11/03/2026 - heap-allocate so the playing entry can outlive this
	// call (a stack event crashed on release). Retro42 @port 20/08/2026 now a reference-counted
	// DynamicAudioEventRTS, same as events that arrive through the request list.
	RefCountPtr<DynamicAudioEventRTS> eventPtr;
	eventPtr.Assign_No_Add_Ref(newInstance(DynamicAudioEventRTS)(*eventToPlay));
	AudioEventRTS* event = eventPtr.Peek();

	event->generateFilename();
	event->generatePlayInfo();

	std::list<std::pair<AsciiString, Real> >::iterator it;
	for (it = m_adjustedVolumes.begin(); it != m_adjustedVolumes.end(); ++it) {
		if (it->first == event->getEventName()) {
			event->setVolume(it->second);
			break;
		}
	}

	playAudioEvent(eventPtr);
}

#if defined(_DEBUG) || defined(_INTERNAL)
//-------------------------------------------------------------------------------------------------
void SDL3MixerAudioManager::dumpAllAssetsUsed()
{
	if (!TheGlobalData->m_preloadReport) {
		return;
	}

	// Dump all the audio assets we've used.
	FILE* logfile = fopen("PreloadedAssets.txt", "a+");	//append to log
	if (!logfile)
		return;

	std::list<AsciiString> missingEvents;
	std::list<AsciiString> usedFiles;

	std::list<AsciiString>::iterator lit;

	fprintf(logfile, "\nAudio Asset Report - BEGIN\n");
	{
		SetAsciiStringIt it;
		std::vector<AsciiString>::iterator asIt;
		for (it = m_allEventsLoaded.begin(); it != m_allEventsLoaded.end(); ++it) {
			AsciiString astr = *it;
			AudioEventInfo* aei = findAudioEventInfo(astr);
			if (!aei) {
				missingEvents.push_back(astr);
				continue;
			}

			for (asIt = aei->m_attackSounds.begin(); asIt != aei->m_attackSounds.end(); ++asIt) {
				usedFiles.push_back(*asIt);
			}

			for (asIt = aei->m_sounds.begin(); asIt != aei->m_sounds.end(); ++asIt) {
				usedFiles.push_back(*asIt);
			}

			for (asIt = aei->m_decaySounds.begin(); asIt != aei->m_decaySounds.end(); ++asIt) {
				usedFiles.push_back(*asIt);
			}

			if (!aei->m_filename.isEmpty()) {
				usedFiles.push_back(aei->m_filename);
			}
		}

		fprintf(logfile, "\nEvents Requested that are missing information - BEGIN\n");
		for (lit = missingEvents.begin(); lit != missingEvents.end(); ++lit) {
			fprintf(logfile, "%s\n", (*lit).str());
		}
		fprintf(logfile, "\nEvents Requested that are missing information - END\n");

		fprintf(logfile, "\nFiles Used - BEGIN\n");
		for (lit = usedFiles.begin(); lit != usedFiles.end(); ++lit) {
			fprintf(logfile, "%s\n", (*lit).str());
		}
		fprintf(logfile, "\nFiles Used - END\n");
	}
	fprintf(logfile, "\nAudio Asset Report - END\n");
	fclose(logfile);
	logfile = NULL;
}
#endif

//-------------------------------------------------------------------------------------------------
UnsignedInt SDL3MixerAudioManager::getNumAvailable2DSamples() const
{
	// GeneralsX @bugfix Mr. Meeseeks 27/06/2026 Fix available samples calculation to prevent voicelines culling
	UnsignedInt playing = (UnsignedInt)m_playingSounds.size();
	return (m_num2DSamples > playing) ? (m_num2DSamples - playing) : 0;
}

//-------------------------------------------------------------------------------------------------
UnsignedInt SDL3MixerAudioManager::getNumAvailable3DSamples() const
{
	// GeneralsX @bugfix Mr. Meeseeks 27/06/2026 Fix available samples calculation to prevent voicelines culling
	UnsignedInt playing = (UnsignedInt)m_playing3DSounds.size();
	return (m_num3DSamples > playing) ? (m_num3DSamples - playing) : 0;
}
