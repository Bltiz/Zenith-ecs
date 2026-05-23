#pragma once
// zenith_audio.hpp — Runtime loader for .zsound asset files
//
// Usage (requires active OpenGL+audio context — call after InitAudioDevice):
//   Sound snd = zenith::audio::LoadZsound("explosion.zsound");
//   PlaySound(snd);
//   // When done: UnloadSound(snd);
//
// .zsound binary format (written by zsound_pack):
//   [u32 magic   = 0x5A534E44 "ZSND"]
//   [u32 version = 1               ]
//   [u32 sampleRate                ]
//   [u32 sampleCount               ]
//   [u8  channels                  ]
//   [u8  sampleSize  (bits: 16)    ]
//   [u8[] raw PCM samples          ]

#ifndef ZENITH_AUDIO_HPP
#define ZENITH_AUDIO_HPP

#define WIN32_LEAN_AND_MEAN
#include <raylib.h>
#include <fstream>
#include <vector>
#include <string>
#include <cstdint>
#include <cstdio>

namespace zenith::audio {

static constexpr uint32_t ZSND_MAGIC   = 0x5A534E44u;   // 'ZSND'
static constexpr uint32_t ZSND_VERSION = 1u;

// Load a .zsound file and return a Raylib Sound.
// Requires InitAudioDevice() to have been called.
// Returns an uninitialized Sound (data == nullptr) on failure.
inline Sound LoadZsound(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        TraceLog(LOG_WARNING, "LoadZsound: cannot open '%s'", path.c_str());
        return {};
    }

    auto r32 = [&]() -> uint32_t {
        uint32_t v = 0;
        ifs.read(reinterpret_cast<char*>(&v), 4);
        return v;
    };
    auto r8 = [&]() -> uint8_t {
        uint8_t v = 0;
        ifs.read(reinterpret_cast<char*>(&v), 1);
        return v;
    };

    if (r32() != ZSND_MAGIC) {
        TraceLog(LOG_WARNING, "LoadZsound: bad magic in '%s'", path.c_str());
        return {};
    }
    if (r32() != ZSND_VERSION) {
        TraceLog(LOG_WARNING, "LoadZsound: unsupported version in '%s'", path.c_str());
        return {};
    }

    uint32_t sampleRate  = r32();
    uint32_t frameCount  = r32();   // frames (per-channel)
    uint8_t  channels    = r8();
    uint8_t  sampleSize  = r8();   // in bits

    const size_t bytesPerSample = (size_t)sampleSize / 8u;
    const size_t dataBytes      = (size_t)frameCount * channels * bytesPerSample;

    std::vector<uint8_t> buf(dataBytes);
    ifs.read(reinterpret_cast<char*>(buf.data()), (std::streamsize)dataBytes);

    if (!ifs) {
        TraceLog(LOG_WARNING, "LoadZsound: truncated data in '%s'", path.c_str());
        return {};
    }

    // Build a Raylib Wave struct pointing at the buffer.
    // LoadSoundFromWave copies the data onto the audio hardware, so the
    // vector is safe to destroy afterwards.
    Wave wav;
    wav.sampleRate  = sampleRate;
    wav.frameCount  = frameCount;
    wav.channels    = (uint32_t)channels;
    wav.sampleSize  = (uint32_t)sampleSize;
    wav.data        = buf.data();

    Sound snd = LoadSoundFromWave(wav);
    // buf goes out of scope here — data is already in the audio subsystem
    return snd;
}

} // namespace zenith::audio

#endif // ZENITH_AUDIO_HPP
