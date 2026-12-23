// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Sound for fheroes2 on the badge: the functions of src/engine/audio.h,
// in place of upstream's src/engine/audio.cpp (SDL_mixer).
//
// Effects: the engine hands over a WAV file in memory for each sound
// (the game's 82M sounds are mono, 22050 Hz, 8 bit; a film's track can be
// anything). A channel keeps a copy of the samples and the audio task mixes
// the channels into 44100 Hz stereo, with a gain for each side from the
// direction and the distance of the sound.
//
// Music: the OGG files of the GOG release, decoded with stb_vorbis by a task
// of its own into a ring that the audio task reads. MIDI (the XMI tracks in
// the AGG file) is not played: with the OGG files on the card the engine
// never asks for it.

#include "audio.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "fh_tanmatsu.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tpk_audio.h"

extern "C" {
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
}

namespace
{
    const char TAG[] = "fh-audio";

    const int outputRate = 44100;
    const int maxChannels = 32;

    struct Channel
    {
        uint8_t * data{ nullptr }; // a copy of the samples
        uint32_t frames{ 0 };
        uint32_t step{ 0 }; // source frames for each output frame, 16.16
        uint64_t pos{ 0 }; // 16.16
        int16_t left{ 256 }, right{ 256 }; // gain, 256 = 1.0
        uint8_t bytes{ 1 }; // 1: unsigned 8 bit, 2: signed 16 bit
        uint8_t sides{ 1 };
        bool loop{ false };
        bool active{ false };
    };

    // Guards the channels and the music ring. The audio task holds it for
    // one block at a time.
    std::mutex mixLock;
    Channel channels[maxChannels];
    int channelCount = 8;
    int soundVolume = 256; // 256 = 1.0
    int musicVolume = 256;
    bool muted = false;
    bool started = false;

    // The music ring: stereo frames at 44100 Hz, written by the music task.
    const uint32_t ringFrames = 16384;
    int16_t * ring = nullptr;
    uint32_t ringRead = 0, ringCount = 0;
    int32_t fadeLeft = 0, fadeTotal = 0; // frames of the fade-in still to play

    // Guards the decoder. Taken before mixLock, never after.
    std::mutex musicLock;
    struct Track
    {
        std::string file;
        uint32_t resumeFrame{ 0 };
    };
    std::map<uint64_t, Track> tracks;
    stb_vorbis * decoder = nullptr;
    uint64_t currentUID = 0;
    bool currentLoops = false;
    bool currentRemembers = false;
    int decoderSides = 2;
    int decoderRate = outputRate;
    std::atomic<bool> musicPlaying{ false };
    std::atomic<bool> decoderAtEnd{ false };
    int fadeInMs = 0;
    TaskHandle_t musicTask = nullptr;

    std::atomic<uint32_t> mixMicros{ 0 };
    std::atomic<uint32_t> decodeMicros{ 0 };

    inline int16_t clamp16( const int32_t v )
    {
        return static_cast<int16_t>( v > 32767 ? 32767 : ( v < -32768 ? -32768 : v ) );
    }

    // Called from the audio task for every block.
    void fill( int16_t * samples, int frames )
    {
        const int64_t t0 = esp_timer_get_time();
        static int32_t acc[2 * 1024];
        if ( frames > 1024 ) {
            frames = 1024;
        }
        std::memset( acc, 0, sizeof( int32_t ) * 2 * frames );

        {
            const std::scoped_lock<std::mutex> lock( mixLock );

            if ( !muted ) {
                // Music first.
                if ( ring != nullptr && ringCount > 0 ) {
                    const int n = static_cast<int>( ringCount < static_cast<uint32_t>( frames ) ? ringCount : frames );
                    for ( int i = 0; i < n; ++i ) {
                        const int16_t * src = ring + 2 * ( ( ringRead + i ) % ringFrames );
                        int32_t gain = musicVolume;
                        if ( fadeLeft > 0 ) {
                            gain = gain * ( fadeTotal - fadeLeft ) / fadeTotal;
                            --fadeLeft;
                        }
                        acc[2 * i] = ( src[0] * gain ) >> 8;
                        acc[2 * i + 1] = ( src[1] * gain ) >> 8;
                    }
                    ringRead = ( ringRead + n ) % ringFrames;
                    ringCount -= n;
                }

                for ( int c = 0; c < maxChannels; ++c ) {
                    Channel & ch = channels[c];
                    if ( !ch.active ) {
                        continue;
                    }
                    const int32_t gl = ( ch.left * soundVolume ) >> 8;
                    const int32_t gr = ( ch.right * soundVolume ) >> 8;
                    const uint64_t end = static_cast<uint64_t>( ch.frames ) << 16;
                    for ( int i = 0; i < frames; ++i ) {
                        if ( ch.pos >= end ) {
                            if ( !ch.loop || end == 0 ) {
                                ch.active = false;
                                break;
                            }
                            ch.pos -= end;
                        }
                        const uint32_t f = static_cast<uint32_t>( ch.pos >> 16 );
                        int32_t l, r;
                        if ( ch.bytes == 1 ) {
                            const uint8_t * p = ch.data + f * ch.sides;
                            l = ( static_cast<int32_t>( p[0] ) - 128 ) << 8;
                            r = ch.sides == 2 ? ( static_cast<int32_t>( p[1] ) - 128 ) << 8 : l;
                        }
                        else {
                            const uint8_t * p = ch.data + f * ch.sides * 2;
                            l = static_cast<int16_t>( p[0] | ( p[1] << 8 ) );
                            r = ch.sides == 2 ? static_cast<int16_t>( p[2] | ( p[3] << 8 ) ) : l;
                        }
                        acc[2 * i] += ( l * gl ) >> 8;
                        acc[2 * i + 1] += ( r * gr ) >> 8;
                        ch.pos += ch.step;
                    }
                }
            }
        }

        for ( int i = 0; i < 2 * frames; ++i ) {
            samples[i] = clamp16( acc[i] );
        }
        mixMicros += static_cast<uint32_t>( esp_timer_get_time() - t0 );
    }

    void closeDecoder()
    {
        // musicLock is held.
        if ( decoder != nullptr ) {
            if ( currentRemembers ) {
                // What the player heard last: the decoder's place less what waits in the ring.
                uint32_t waiting;
                {
                    const std::scoped_lock<std::mutex> lock( mixLock );
                    waiting = ringCount;
                }
                const uint32_t at = static_cast<uint32_t>( stb_vorbis_get_sample_offset( decoder ) );
                const auto iter = tracks.find( currentUID );
                if ( iter != tracks.end() ) {
                    iter->second.resumeFrame = at > waiting ? at - waiting : 0;
                }
            }
            stb_vorbis_close( decoder );
            decoder = nullptr;
        }
        musicPlaying = false;
        decoderAtEnd = false;
        const std::scoped_lock<std::mutex> lock( mixLock );
        ringRead = 0;
        ringCount = 0;
        fadeLeft = 0;
    }

    void startTrack( const uint64_t uid, const Music::PlaybackMode mode )
    {
        // musicLock is held.
        closeDecoder();
        const auto iter = tracks.find( uid );
        if ( iter == tracks.end() || iter->second.file.empty() || ring == nullptr ) {
            return;
        }
        int error = 0;
        decoder = stb_vorbis_open_filename( iter->second.file.c_str(), &error, nullptr );
        if ( decoder == nullptr ) {
            ESP_LOGW( TAG, "Could not open %s as Ogg Vorbis (error %d)", iter->second.file.c_str(), error );
            return;
        }
        const stb_vorbis_info info = stb_vorbis_get_info( decoder );
        decoderSides = info.channels;
        decoderRate = static_cast<int>( info.sample_rate );
        currentUID = uid;
        currentLoops = ( mode != Music::PlaybackMode::PLAY_ONCE );
        currentRemembers = ( mode == Music::PlaybackMode::RESUME_AND_PLAY_INFINITE );
        // As upstream: go on only from more than a second into the track.
        if ( currentRemembers && iter->second.resumeFrame > static_cast<uint32_t>( decoderRate ) ) {
            stb_vorbis_seek( decoder, iter->second.resumeFrame );
        }
        if ( !currentRemembers ) {
            iter->second.resumeFrame = 0;
        }
        {
            const std::scoped_lock<std::mutex> lock( mixLock );
            fadeTotal = fadeLeft = fadeInMs > 0 ? fadeInMs * outputRate / 1000 : 0;
        }
        musicPlaying = true;
        if ( musicTask != nullptr ) {
            xTaskNotifyGive( musicTask );
        }
    }

    // Decodes ahead into the ring.
    void musicTaskMain( void * )
    {
        static int16_t block[2 * 1024];
        for ( ;; ) {
            bool wait = true;
            {
                const std::scoped_lock<std::mutex> lock( musicLock );
                if ( decoder != nullptr && musicPlaying && !decoderAtEnd ) {
                    uint32_t room;
                    {
                        const std::scoped_lock<std::mutex> mix( mixLock );
                        room = ringFrames - ringCount;
                    }
                    // A track at half the rate takes two ring frames for each of its own.
                    const int repeat = decoderRate <= outputRate / 2 ? 2 : 1;
                    if ( room >= 1024u * repeat ) {
                        const int64_t t0 = esp_timer_get_time();
                        int n = stb_vorbis_get_samples_short_interleaved( decoder, 2, block, 2 * 1024 );
                        decodeMicros += static_cast<uint32_t>( esp_timer_get_time() - t0 );
                        if ( n == 0 ) {
                            if ( currentLoops ) {
                                stb_vorbis_seek_start( decoder );
                            }
                            else {
                                decoderAtEnd = true;
                            }
                        }
                        else {
                            const std::scoped_lock<std::mutex> mix( mixLock );
                            uint32_t w = ( ringRead + ringCount ) % ringFrames;
                            for ( int i = 0; i < n; ++i ) {
                                for ( int k = 0; k < repeat; ++k ) {
                                    ring[2 * w] = block[2 * i];
                                    ring[2 * w + 1] = block[2 * i + 1];
                                    w = ( w + 1 ) % ringFrames;
                                }
                            }
                            ringCount += n * repeat;
                        }
                        // A file that gives nothing must not spin this task.
                        wait = n == 0;
                    }
                }
                else if ( decoder != nullptr && decoderAtEnd ) {
                    // A track that plays once is over when the ring is empty.
                    const std::scoped_lock<std::mutex> mix( mixLock );
                    if ( ringCount == 0 ) {
                        musicPlaying = false;
                    }
                }
            }
            if ( wait ) {
                ulTaskNotifyTake( pdTRUE, pdMS_TO_TICKS( 20 ) );
            }
        }
    }

    uint32_t readLE32( const uint8_t * p )
    {
        return p[0] | ( p[1] << 8 ) | ( p[2] << 16 ) | ( static_cast<uint32_t>( p[3] ) << 24 );
    }

    void setGains( Channel & ch, const int16_t angle, const uint8_t distance )
    {
        // As SDL_mixer's Mix_SetPosition(): distance 0 is near, 255 far;
        // angle 0 is ahead, 90 to the right.
        const float near = static_cast<float>( 255 - distance ) / 255.0f;
        const float side = sinf( static_cast<float>( angle ) * 3.14159265f / 180.0f );
        const float l = side > 0 ? 1.0f - 0.75f * side : 1.0f;
        const float r = side < 0 ? 1.0f + 0.75f * side : 1.0f;
        ch.left = static_cast<int16_t>( 256.0f * near * l );
        ch.right = static_cast<int16_t>( 256.0f * near * r );
    }
}

extern "C" void fh_audio_take_stats( uint32_t * mix_us, uint32_t * decode_us )
{
    *mix_us = mixMicros.exchange( 0 );
    *decode_us = decodeMicros.exchange( 0 );
}

extern "C" void fh_audio_shutdown( void )
{
    if ( started ) {
        started = false;
        tpk_audio_stop();
    }
}

void Audio::Init()
{
    if ( started ) {
        return;
    }
    ring = static_cast<int16_t *>( heap_caps_malloc( ringFrames * 2 * sizeof( int16_t ), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT ) );
    if ( ring == nullptr ) {
        ESP_LOGW( TAG, "No memory for the music ring: no music" );
    }
    else if ( musicTask == nullptr ) {
        // stb_vorbis decodes on this stack.
        xTaskCreatePinnedToCore( musicTaskMain, "fh-music", 16384, nullptr, 4, &musicTask, 1 );
    }
    tpk_audio_set_volume( FH_START_VOLUME );
    if ( tpk_audio_start( fill ) != ESP_OK ) {
        ESP_LOGW( TAG, "The audio task did not start: no sound" );
        return;
    }
    started = true;
}

void Audio::Quit()
{
    Music::Stop();
    Mixer::Stop( -1 );
}

void Audio::Mute()
{
    const std::scoped_lock<std::mutex> lock( mixLock );
    muted = true;
}

void Audio::Unmute()
{
    const std::scoped_lock<std::mutex> lock( mixLock );
    muted = false;
}

bool Audio::isValid()
{
    return started;
}

void Mixer::SetChannels( const int num )
{
    const std::scoped_lock<std::mutex> lock( mixLock );
    channelCount = num < 1 ? 1 : ( num > maxChannels ? maxChannels : num );
}

int Mixer::getChannelCount()
{
    return channelCount;
}

int Mixer::Play( const uint8_t * ptr, const uint32_t size, const bool loop, const std::optional<std::pair<int16_t, uint8_t>> position /* = {} */ )
{
    if ( !started || ptr == nullptr || size < 44 || std::memcmp( ptr, "RIFF", 4 ) != 0 || std::memcmp( ptr + 8, "WAVE", 4 ) != 0 ) {
        return -1;
    }
    // The chunks of the WAV file.
    uint32_t rate = 22050, sides = 1, bits = 8, dataSize = 0;
    const uint8_t * data = nullptr;
    for ( uint32_t at = 12; at + 8 <= size; ) {
        const uint32_t length = readLE32( ptr + at + 4 );
        const uint8_t * body = ptr + at + 8;
        if ( std::memcmp( ptr + at, "fmt ", 4 ) == 0 && length >= 16 && at + 8 + 16 <= size ) {
            sides = body[2] | ( body[3] << 8 );
            rate = readLE32( body + 4 );
            bits = body[14] | ( body[15] << 8 );
        }
        else if ( std::memcmp( ptr + at, "data", 4 ) == 0 ) {
            data = body;
            dataSize = length <= size - at - 8 ? length : size - at - 8;
            break;
        }
        at += 8 + length + ( length & 1 );
    }
    if ( data == nullptr || dataSize == 0 || ( bits != 8 && bits != 16 ) || ( sides != 1 && sides != 2 ) || rate == 0 ) {
        return -1;
    }
    uint8_t * copy = static_cast<uint8_t *>( heap_caps_malloc( dataSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT ) );
    if ( copy == nullptr ) {
        return -1;
    }
    std::memcpy( copy, data, dataSize );

    uint8_t * old = nullptr;
    int id = -1;
    {
        const std::scoped_lock<std::mutex> lock( mixLock );
        for ( int c = 0; c < channelCount; ++c ) {
            if ( !channels[c].active ) {
                id = c;
                break;
            }
        }
        if ( id >= 0 ) {
            Channel & ch = channels[id];
            old = ch.data;
            ch.data = copy;
            ch.bytes = static_cast<uint8_t>( bits / 8 );
            ch.sides = static_cast<uint8_t>( sides );
            ch.frames = dataSize / ( ch.bytes * ch.sides );
            ch.step = static_cast<uint32_t>( ( static_cast<uint64_t>( rate ) << 16 ) / outputRate );
            ch.pos = 0;
            ch.loop = loop;
            ch.left = ch.right = 256;
            if ( position ) {
                setGains( ch, position->first, position->second );
            }
            ch.active = true;
        }
    }
    if ( id < 0 ) {
        heap_caps_free( copy );
        return -1;
    }
    heap_caps_free( old );
    return id;
}

void Mixer::setVolume( const int volumePercentage )
{
    const std::scoped_lock<std::mutex> lock( mixLock );
    const int v = volumePercentage < 0 ? 0 : ( volumePercentage > 100 ? 100 : volumePercentage );
    soundVolume = v * 256 / 100;
}

void Mixer::setPosition( const int channelId, const int16_t angle, const uint8_t distance )
{
    if ( channelId < 0 || channelId >= maxChannels ) {
        return;
    }
    const std::scoped_lock<std::mutex> lock( mixLock );
    setGains( channels[channelId], angle, distance );
}

void Mixer::Stop( const int channelId /* = -1 */ )
{
    const std::scoped_lock<std::mutex> lock( mixLock );
    for ( int c = 0; c < maxChannels; ++c ) {
        if ( channelId < 0 || channelId == c ) {
            channels[c].active = false;
        }
    }
}

bool Mixer::isPlaying( const int channelId )
{
    if ( channelId >= maxChannels ) {
        return false;
    }
    const std::scoped_lock<std::mutex> lock( mixLock );
    if ( channelId < 0 ) {
        // Any channel, as Mix_Playing( -1 ): battles wait for this.
        for ( int c = 0; c < maxChannels; ++c ) {
            if ( channels[c].active ) {
                return true;
            }
        }
        return false;
    }
    return channels[channelId].active;
}

bool Music::Play( const uint64_t musicUID, const PlaybackMode playbackMode )
{
    const std::scoped_lock<std::mutex> lock( musicLock );
    if ( tracks.find( musicUID ) == tracks.end() ) {
        return false;
    }
    startTrack( musicUID, playbackMode );
    return true;
}

void Music::Play( const uint64_t musicUID, const std::vector<uint8_t> & v, const PlaybackMode playbackMode )
{
    // MIDI from the AGG file: known, never heard.
    (void)v;
    (void)playbackMode;
    const std::scoped_lock<std::mutex> lock( musicLock );
    tracks.try_emplace( musicUID );
    closeDecoder();
}

void Music::Play( const uint64_t musicUID, const std::string & file, const PlaybackMode playbackMode )
{
    const std::scoped_lock<std::mutex> lock( musicLock );
    tracks.try_emplace( musicUID ).first->second.file = file;
    startTrack( musicUID, playbackMode );
}

void Music::setVolume( const int volumePercentage )
{
    const std::scoped_lock<std::mutex> lock( mixLock );
    const int v = volumePercentage < 0 ? 0 : ( volumePercentage > 100 ? 100 : volumePercentage );
    musicVolume = v * 256 / 100;
}

void Music::SetFadeInMs( const int timeMs )
{
    const std::scoped_lock<std::mutex> lock( musicLock );
    fadeInMs = timeMs;
}

void Music::Stop()
{
    const std::scoped_lock<std::mutex> lock( musicLock );
    closeDecoder();
}

bool Music::isPlaying()
{
    return musicPlaying;
}

void Music::setMidiSoundFonts( const ListFiles & files )
{
    (void)files;
}

void Music::setMidiTimidityCfg( const std::string & path )
{
    (void)path;
}
