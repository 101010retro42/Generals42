#include "OpenALAudioDevice/OpenALAudioStream.h"
#include "OpenALAudioDevice/OpenALAudioManager.h"
#include <AL/alext.h>
// Retro42 audio diagnostic - REMOVE
#include "Common/Retro42AudioProbe.h"

OpenALAudioStream::OpenALAudioStream()
{ 
    alGenSources(1, &m_source);
    alGenBuffers(AL_STREAM_BUFFER_COUNT, m_buffers);

    // GeneralsX @bugfix BenderAI 22/04/2026 Force video stream source to non-positional direct playback.
    alSourcei(m_source, AL_SOURCE_RELATIVE, AL_TRUE);
    alSource3f(m_source, AL_POSITION, 0.0f, 0.0f, 0.0f);
    alSource3f(m_source, AL_VELOCITY, 0.0f, 0.0f, 0.0f);
    alSourcef(m_source, AL_ROLLOFF_FACTOR, 0.0f);
    alSourcef(m_source, AL_GAIN, 1.0f);
    alSourcei(m_source, AL_LOOPING, AL_FALSE);
#ifdef AL_DIRECT_CHANNELS_SOFT
    alSourcei(m_source, AL_DIRECT_CHANNELS_SOFT, AL_TRUE);
#endif
#ifdef AL_SOURCE_SPATIALIZE_SOFT
    alSourcei(m_source, AL_SOURCE_SPATIALIZE_SOFT, AL_FALSE);
#endif

    DEBUG_LOG(("OpenALAudioStream created: %i\n", m_source));
}

OpenALAudioStream::~OpenALAudioStream()
{
    DEBUG_LOG(("OpenALAudioStream freed: %i\n", m_source));
    // Unbind the buffers first
    alSourceStop(m_source);
    alSourcei(m_source, AL_BUFFER, 0);
    alDeleteSources(1, &m_source);
    // Now delete the buffers
    alDeleteBuffers(AL_STREAM_BUFFER_COUNT, m_buffers);
}

bool OpenALAudioStream::bufferData(uint8_t *data, size_t data_size, ALenum format, int samplerate)
{
    DEBUG_LOG(("Buffering %zu bytes of data (samplerate: %i, format: %i)\n", data_size, samplerate, format));
    ALint num_queued;
    alGetSourcei(m_source, AL_BUFFERS_QUEUED, &num_queued);
    if (num_queued >= AL_STREAM_BUFFER_COUNT) {
        DEBUG_LOG(("Having too many buffers already queued: %i", num_queued));
        return false;
    }

    ALuint &current_buffer = m_buffers[m_current_buffer_idx];
    // GeneralsX @bugfix BenderAI 22/04/2026 Detect and reject invalid OpenAL buffer/queue operations.
    while (alGetError() != AL_NO_ERROR) {}
    alBufferData(current_buffer, format, data, data_size, samplerate);
    ALenum err = alGetError();
    if (err != AL_NO_ERROR) {
        DEBUG_LOG(("OpenALAudioStream::bufferData alBufferData failed: err=0x%x format=0x%x size=%zu rate=%d\n",
            (unsigned int)err, (unsigned int)format, data_size, samplerate));
        return false;
    }

    alSourceQueueBuffers(m_source, 1, &current_buffer);
    err = alGetError();
    if (err != AL_NO_ERROR) {
        DEBUG_LOG(("OpenALAudioStream::bufferData alSourceQueueBuffers failed: err=0x%x source=%u buffer=%u\n",
            (unsigned int)err, (unsigned int)m_source, (unsigned int)current_buffer));
        return false;
    }

    // Retro42: count it as unrendered until the next update() decides what the source has consumed.
    m_buffersQueuedSinceUpdate++;

    m_current_buffer_idx++;

    if (m_current_buffer_idx >= AL_STREAM_BUFFER_COUNT)
        m_current_buffer_idx = 0;

    return true;
}

void OpenALAudioStream::update()
{
    ALint sourceState;
    alGetSourcei(m_source, AL_SOURCE_STATE, &sourceState);

    ALint num_queued;
    alGetSourcei(m_source, AL_BUFFERS_QUEUED, &num_queued);

    ALint processed = 0;
    alGetSourcei(m_source, AL_BUFFERS_PROCESSED, &processed);
    DEBUG_LOG(("%i buffers have been processed\n", processed));

        const ALint entryState = sourceState;
    const ALint entryQueued = num_queued;
    ALint renderedForLog = 0;
    bool wantedRefill = false;
    ALint queuedAfterUnqueue = 0;
    
    // Retro42: work out how many queued buffers the source has really rendered, then unqueue exactly
    // those. Getting this count wrong in either direction is audible:
    //
    //  - While the source is playing or paused, AL_BUFFERS_PROCESSED is the honest answer.
    //  - A source that has STOPPED reports its ENTIRE queue as processed, whether or not it ever
    //    rendered those buffers. Buffers handed over after it stopped (the video path queues a
    //    decoded frame and then calls update()) are included in that count, so trusting it would
    //    throw away sound that has not been heard yet.
    //
    // So on a stopped source the rendered count is everything except what we queued since the last
    // update(). Unqueueing before the restart below is what keeps playback moving forward: calling
    // alSourcePlay() on a stopped source rewinds it to the head of whatever is still queued, so
    // restarting first would replay up to half a second of speech that already played.
    ALint rendered;
    if (sourceState == AL_PLAYING || sourceState == AL_PAUSED) {
        rendered = processed;
    }
    else {
        rendered = num_queued - (ALint)m_buffersQueuedSinceUpdate;
        if (rendered < 0) {
            rendered = 0;
        }
        if (rendered > processed) {
            rendered = processed;
        }
    }

        renderedForLog = rendered;
        while (rendered > 0) {
        ALuint buffer;
        alSourceUnqueueBuffers(m_source, 1, &buffer);
        rendered--;
    }

    alGetSourcei(m_source, AL_BUFFERS_QUEUED, &num_queued);
    DEBUG_LOG(("Having %i buffers queued\n", num_queued));
        queuedAfterUnqueue = num_queued;
    wantedRefill = (m_wantPlaying && num_queued < AL_STREAM_BUFFER_COUNT / 2 && m_requireDataCallback != nullptr);
    

    // Retro42: only pull more data while playback is wanted. A stream that was deliberately stopped
    // is on its way out and must not drag more of the file off disk.
    if (m_wantPlaying && num_queued < AL_STREAM_BUFFER_COUNT / 2 && m_requireDataCallback) {
        // GeneralsX @bugfix BenderAI 22/04/2026 Do not fake queue growth when callback fails to enqueue data.
        // Ask for more data to be buffered.
        // Only fill up to the half, because some formats can output
        // more than one buffer per decoded frame.
        while (num_queued < AL_STREAM_BUFFER_COUNT / 2) {
            m_requireDataCallback();

            ALint refreshedQueued = 0;
            alGetSourcei(m_source, AL_BUFFERS_QUEUED, &refreshedQueued);
            if (refreshedQueued <= num_queued) {
                break;
            }
            num_queued = refreshedQueued;
        }
    }

    // GeneralsX @bugfix fbraz3 27/04/2026 Restart after refill when a generic speech stream
    // began the frame with an empty queue; otherwise processPlayingList() can release it as
    // stopped before the newly buffered narrator audio ever starts playing.
    // Retro42: gated on m_wantPlaying so that a stream stopped or paused on purpose stays silent.
    // Leaving it stopped is also what lets processPlayingList() notice it and release it.
    alGetSourcei(m_source, AL_SOURCE_STATE, &sourceState);
    const bool restarting = (m_wantPlaying && sourceState != AL_PLAYING && num_queued > 0);
    if (restarting) {
        alSourcePlay(m_source);
    }

        // Only speak up when something notable happened, so a healthy stream stays silent in the log.
    {
        const bool ranDry = (entryState != AL_PLAYING && entryQueued > 0);
        // A playing stream that asks for more data and gets none is ordinary steady state (the queue
        // is already as full as the file allows), so only report an empty refill when the source had
        // actually stopped - that is the starvation case worth seeing.
        const bool refillGaveNothing = (m_wantPlaying && wantedRefill && num_queued <= queuedAfterUnqueue
            && entryState != AL_PLAYING);
        const bool leftStopped = (!m_wantPlaying && sourceState != AL_PLAYING && num_queued > 0);
        if (ranDry || restarting || refillGaveNothing || leftStopped) {
            RETRO42_AUDIOLOG("stream %u %s%s%s%s entryState=%s queued=%d->%d processed=%d rendered=%d want=%d",
                (unsigned int)m_source,
                ranDry ? "RANDRY " : "", restarting ? "RESTART " : "",
                refillGaveNothing ? "REFILL-EMPTY " : "", leftStopped ? "LEFT-STOPPED " : "",
                (entryState == AL_PLAYING) ? "playing" : (entryState == AL_STOPPED) ? "stopped"
                    : (entryState == AL_PAUSED) ? "paused" : "initial",
                (int)entryQueued, (int)num_queued, (int)processed, (int)renderedForLog, (int)m_wantPlaying);
        }
    }
    
    m_buffersQueuedSinceUpdate = 0;
}

void OpenALAudioStream::reset()
{
    DEBUG_LOG(("Resetting stream\n"));
    // alSourceStop() marks all queued buffers as processed so they can be
    // unqueued. alSourceRewind() transitions to AL_INITIAL but does NOT move
    // unprocessed buffers to processed state, so the subsequent
    // alSourcei(AL_BUFFER, 0) would fail with AL_INVALID_OPERATION if any
    // buffers were still pending.
    alSourceStop(m_source);
    ALint num_queued;
    alGetSourcei(m_source, AL_BUFFERS_QUEUED, &num_queued);
    while (num_queued > 0) {
        ALuint buf;
        alSourceUnqueueBuffers(m_source, 1, &buf);
        num_queued--;
    }
        RETRO42_AUDIOLOG("stream %u RESET (queue emptied, playback intent cleared)", (unsigned int)m_source);
        m_current_buffer_idx = 0;
    // Retro42: the queue is empty and nothing is meant to be playing, so a later update() must not
    // restart this source. The video path shares one stream between movies and resets it between
    // them, which is how video sound is kept from carrying on into the next screen.
    m_wantPlaying = false;
    m_buffersQueuedSinceUpdate = 0;
}

bool OpenALAudioStream::isPlaying()
{
    ALint state;
    alGetSourcei(m_source, AL_SOURCE_STATE, &state);
    return state == AL_PLAYING;
}