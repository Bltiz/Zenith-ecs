// zsound_pack.cpp — Asset pre-processor: converts WAV/OGG/MP3 → .zsound
//
// Usage:
//   zsound_pack <input_audio> [output.zsound]
//
// If [output.zsound] is omitted the output path is derived from the input
// by replacing its extension with ".zsound".
//
// .zsound binary format:
//   [u32  magic       = 0x5A534E44 "ZSND"]
//   [u32  version     = 1                ]
//   [u32  sampleRate                     ]
//   [u32  sampleCount  (per channel)     ]
//   [u8   channels                       ]
//   [u8   sampleSize   (bits = 16)       ]
//   [u8[] raw PCM samples, interleaved   ]
//
// Implementation notes:
//   • LoadWave / WaveFormat / UnloadWave are CPU-only Raylib functions.
//     No window / OpenGL / audio context is required.
//   • WIN32_LEAN_AND_MEAN is defined to suppress Win32 macro conflicts.
//   • We normalise all input to 16-bit signed PCM at the original sample
//     rate and channel count, keeping the file simple and universal.

#define WIN32_LEAN_AND_MEAN
#include <raylib.h>

#include <cstdio>
#include <cstdint>
#include <fstream>
#include <string>
#include <filesystem>

namespace fs = std::filesystem;

static constexpr uint32_t ZSND_MAGIC   = 0x5A534E44u;   // 'ZSND'
static constexpr uint32_t ZSND_VERSION = 1u;

static std::string deriveOutputPath(const std::string& input) {
    fs::path p(input);
    p.replace_extension(".zsound");
    return p.string();
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr,
            "Usage: zsound_pack <input_audio> [output.zsound]\n"
            "  Converts WAV/OGG/MP3 \u2192 .zsound (binary 16-bit PCM asset).\n");
        return 1;
    }

    const std::string inputPath  = argv[1];
    const std::string outputPath = (argc >= 3) ? argv[2] : deriveOutputPath(inputPath);

    // --- Load source audio (CPU only, no audio device needed) ---------
    Wave wav = LoadWave(inputPath.c_str());
    if (wav.data == nullptr || wav.frameCount == 0) {
        std::fprintf(stderr, "zsound_pack: failed to load '%s'\n", inputPath.c_str());
        return 2;
    }

    // Normalise to 16-bit signed PCM (preserve original rate + channels)
    WaveFormat(&wav, (int)wav.sampleRate, 16, (int)wav.channels);

    const uint32_t sampleRate  = wav.sampleRate;
    const uint32_t frameCount   = wav.frameCount;   // frames (per-channel sample count)
    const uint8_t  channels    = (uint8_t)wav.channels;
    const uint8_t  sampleSize  = (uint8_t)wav.sampleSize;   // == 16

    const size_t dataBytes = (size_t)frameCount * channels * (sampleSize / 8u);

    // --- Write .zsound ------------------------------------------------
    std::ofstream ofs(outputPath, std::ios::binary);
    if (!ofs) {
        std::fprintf(stderr, "zsound_pack: cannot create '%s'\n", outputPath.c_str());
        UnloadWave(wav);
        return 3;
    }

    auto w32 = [&](uint32_t v) {
        ofs.write(reinterpret_cast<const char*>(&v), sizeof(v));
    };
    auto w8 = [&](uint8_t v) {
        ofs.write(reinterpret_cast<const char*>(&v), 1);
    };

    w32(ZSND_MAGIC);
    w32(ZSND_VERSION);
    w32(sampleRate);
    w32(frameCount);
    w8 (channels);
    w8 (sampleSize);

    ofs.write(reinterpret_cast<const char*>(wav.data), (std::streamsize)dataBytes);

    ofs.flush();
    if (!ofs) {
        std::fprintf(stderr, "zsound_pack: write error on '%s'\n", outputPath.c_str());
        UnloadWave(wav);
        return 4;
    }

    std::printf("zsound_pack: %s \u2192 %s (%u Hz, %u ch, %u frames, %zu bytes)\n",
                inputPath.c_str(), outputPath.c_str(),
                sampleRate, (unsigned)channels, frameCount, dataBytes + 14);

    UnloadWave(wav);
    return 0;
}
