// ztex_pack.cpp — Asset pre-processor: converts PNG/JPG/BMP → .ztex
//
// Usage:
//   ztex_pack <input_image> [output.ztex]
//
// If [output.ztex] is omitted the output path is derived from the input
// by replacing its extension with ".ztex".
//
// .ztex binary format:
//   [u32  magic   = 0x5A544558 "ZTEX"]
//   [u32  version = 1                ]
//   [u32  width                      ]
//   [u32  height                     ]
//   [u32  channels = 4               ]
//   [u8[] RGBA pixel data, row-major ]
//
// Implementation notes:
//   • LoadImage / ImageFormat / UnloadImage are CPU-only Raylib functions.
//     No window / OpenGL context is required.
//   • We define WIN32_LEAN_AND_MEAN before <raylib.h> to suppress the Win32
//     macro "LoadImage" that otherwise conflicts with the Raylib function.

#define WIN32_LEAN_AND_MEAN
#include <raylib.h>

#include <cstdio>
#include <cstdint>
#include <fstream>
#include <string>
#include <filesystem>

namespace fs = std::filesystem;

static constexpr uint32_t ZTEX_MAGIC   = 0x5A544558u;  // 'ZTEX'
static constexpr uint32_t ZTEX_VERSION = 1u;

static std::string deriveOutputPath(const std::string& input) {
    fs::path p(input);
    p.replace_extension(".ztex");
    return p.string();
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr,
            "Usage: ztex_pack <input_image> [output.ztex]\n"
            "  Converts PNG/JPG/BMP → .ztex (binary RGBA asset).\n");
        return 1;
    }

    const std::string inputPath  = argv[1];
    const std::string outputPath = (argc >= 3) ? argv[2] : deriveOutputPath(inputPath);

    // --- Load source image (CPU only, no window needed) ---------------
    Image img = LoadImage(inputPath.c_str());
    if (img.data == nullptr || img.width <= 0 || img.height <= 0) {
        std::fprintf(stderr, "ztex_pack: failed to load '%s'\n", inputPath.c_str());
        return 2;
    }

    // Convert to 32-bit RGBA regardless of source format
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);

    const uint32_t w  = (uint32_t)img.width;
    const uint32_t h  = (uint32_t)img.height;
    const uint32_t ch = 4u;

    // --- Write .ztex --------------------------------------------------
    std::ofstream ofs(outputPath, std::ios::binary);
    if (!ofs) {
        std::fprintf(stderr, "ztex_pack: cannot create '%s'\n", outputPath.c_str());
        UnloadImage(img);
        return 3;
    }

    auto w32 = [&](uint32_t v) {
        ofs.write(reinterpret_cast<const char*>(&v), sizeof(v));
    };

    w32(ZTEX_MAGIC);
    w32(ZTEX_VERSION);
    w32(w);
    w32(h);
    w32(ch);

    const size_t dataBytes = (size_t)w * h * ch;
    ofs.write(reinterpret_cast<const char*>(img.data), (std::streamsize)dataBytes);

    ofs.flush();
    if (!ofs) {
        std::fprintf(stderr, "ztex_pack: write error on '%s'\n", outputPath.c_str());
        UnloadImage(img);
        return 4;
    }

    std::printf("ztex_pack: %s → %s (%ux%u, %zu bytes)\n",
                inputPath.c_str(), outputPath.c_str(), w, h, dataBytes + 20);

    UnloadImage(img);
    return 0;
}
