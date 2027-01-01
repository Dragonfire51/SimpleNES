// Reference recorder: drives the snes9x libretro core the same way
// tools/record.cpp drives this core, so the two recordings can be diffed frame
// by frame with tools/refcmp.py.
//
//   refrec <core.so> <rom> <outdir> <frames>
//
// INPUT_SCRIPT / INPUT_HOLD use this core's mask layout (bit 15 B, 12 Start).
// FRAME_STRIDE keeps every Nth frame of that window.
// FRAMES_FROM / FRAMES_TO limit frames565.raw, REG_FRAME dumps VRAM, CGRAM,
// OAM, WRAM and FillRAM, RAW_FRAME dumps one raw buffer.
//
// The core has to export seven debug hooks, which stock snes9x does not; append
// them to ppu.cpp and add their names to the global list in libretro/link.T:
//
//   extern "C" const unsigned char *snes_dbg_vram()    { return (const unsigned char *) Memory.VRAM; }
//   extern "C" const unsigned char *snes_dbg_cgram()   { return (const unsigned char *) PPU.CGDATA; }
//   extern "C" const unsigned char *snes_dbg_oam()     { return (const unsigned char *) PPU.OAMData; }
//   extern "C" const unsigned char *snes_dbg_fillram() { return (const unsigned char *) Memory.FillRAM; }
//   extern "C" const unsigned char *snes_dbg_wram()    { return (const unsigned char *) Memory.RAM; }
//   extern "C" unsigned int snes_dbg_pc() { return Registers.PC.xPBPC; }
//   extern "C" unsigned int snes_dbg_sp() { return Registers.S.W; }
//
// marks.txt holds one line per frame: frame, INIDISP, PB:PC and S. The PC is
// what tells a boot-phase difference apart from a rendering one.
//
// snes9x misdetects some carts: Doraemon scores as HiROM because its header
// carries an $E5 region byte and a $00 map mode, and the core then deinterleaves
// the image, so every read in banks $C1-$CF comes from another ROM offset and
// the recording is of a game this core is not running. Set FORCE_LOROM=1 in the
// environment and patch retro_load_game to honour it (Settings.ForceLoROM before
// Memory.LoadROM) when the cart is a LoROM and the reference comes out wrong.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <utility>
#include <vector>

namespace {

int gFormat = 0;
int gW = 0;
int gH = 0;
int gFrameNo = 0;
int gRawFrame = -1;
int gRegFrame = -1;
int gStateFrom = -1;
int gStateTo = -1;
int gHold = 2;
uint16_t gButtons = 0;
FILE* gFrames = nullptr;
FILE* gHalf = nullptr;
FILE* gOamFrames = nullptr;  // OAM_FRAMES=1: 544 bytes of OAM per recorded frame
FILE* gAudio = nullptr;
FILE* gMarks = nullptr;
int gFrom = 0;
int gTo = 1 << 30;
int gStride = 1;
std::string gDir;
std::vector<uint8_t> gRow;

using VideoFn = void (*)(const void*, unsigned, unsigned, size_t);
using AudioFn = void (*)(int16_t, int16_t);
using AudioBatchFn = size_t (*)(const int16_t*, size_t);
using InputPollFn = void (*)(void);
using InputStateFn = int16_t (*)(unsigned, unsigned, unsigned, unsigned);
using EnvFn = bool (*)(unsigned, void*);

const unsigned char* (*snes_dbg_vram)() = nullptr;
const unsigned char* (*snes_dbg_cgram)() = nullptr;
const unsigned char* (*snes_dbg_oam)() = nullptr;
const unsigned char* (*snes_dbg_fillram)() = nullptr;
const unsigned char* (*snes_dbg_wram)() = nullptr;
unsigned int (*snes_dbg_pc)() = nullptr;
unsigned int (*snes_dbg_sp)() = nullptr;

uint16_t To565(uint32_t p) {
    unsigned r, g, b;
    if (gFormat == 1) {
        r = (p >> 16) & 0xFF;
        g = (p >> 8) & 0xFF;
        b = p & 0xFF;
    } else if (gFormat == 2) {
        return uint16_t(p);
    } else {
        r = ((p >> 10) & 0x1F) * 255 / 31;
        g = ((p >> 5) & 0x1F) * 255 / 31;
        b = (p & 0x1F) * 255 / 31;
    }
    return uint16_t(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

void Dump(const char* name, const unsigned char* (*hook)(), size_t size) {
    if (!hook) return;
    const std::string path = gDir + "/" + name;
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    std::fwrite(hook(), 1, size, f);
    std::fclose(f);
}

void video(const void* data, unsigned w, unsigned h, size_t stride) {
    static bool first = true;
    if (first) {
        first = false;
        std::printf("video: w=%u h=%u stride=%zu format=%d\n", w, h, stride, gFormat);
    }
    gW = int(w);
    gH = int(h);
    // snes9x hands over 16-bit pixels on rows that are 512 pixels wide even
    // when only 256 are visible, so the pitch is stride/2, not stride/4. Taking
    // every other pixel here once made this core look twice too wide.
    const bool wide = gFormat == 1;
    const uint16_t* src16 = static_cast<const uint16_t*>(data);
    const uint32_t* src32 = static_cast<const uint32_t*>(data);
    const int pitch = int(wide ? stride / 4 : stride / 2);
    auto pixel = [&](unsigned y, unsigned x) -> uint32_t {
        return wide ? src32[y * pitch + x] : uint16_t(src16[y * pitch + x]);
    };
    if (gFrameNo == gRawFrame) {
        const std::string path = gDir + "/raw.bin";
        FILE* f = std::fopen(path.c_str(), "wb");
        if (f) {
            std::fwrite(data, 1, stride * h, f);
            std::fclose(f);
        }
    }
    if (gFrameNo == gRegFrame) {
        Dump("vram.bin", snes_dbg_vram, 0x10000);
        Dump("cgram.bin", snes_dbg_cgram, 0x200);
        Dump("oam.bin", snes_dbg_oam, 0x220);
        Dump("fillram.bin", snes_dbg_fillram, 0x8000);
        Dump("ram.bin", snes_dbg_wram, 0x20000);
        std::printf("state dumped at frame %d\n", gFrameNo);
    }
    if (gFrames && gFrameNo >= gFrom && gFrameNo < gTo && gFrameNo % gStride == 0) {
        std::vector<uint16_t> line(w);
        for (unsigned y = 0; y < h; ++y) {
            for (unsigned x = 0; x < w; ++x) line[x] = To565(pixel(y, x));
            std::fwrite(line.data(), 2, w, gFrames);
        }
    }
    if (gStateFrom >= 0 && gFrameNo >= gStateFrom && gFrameNo <= gStateTo) {
        char name[512];
        std::snprintf(name, sizeof(name), "ram_%04d.bin", gFrameNo);
        Dump(name, snes_dbg_wram, 0x20000);
        std::snprintf(name, sizeof(name), "vram_%04d.bin", gFrameNo);
        Dump(name, snes_dbg_vram, 0x10000);
    }
    if (gOamFrames && snes_dbg_oam) std::fwrite(snes_dbg_oam(), 1, 0x220, gOamFrames);
    if (gHalf) {
        for (unsigned y = 0; y + 1 < h; y += 2) {
            gRow.clear();
            for (unsigned x = 0; x + 1 < w; x += 2) {
                unsigned sum[3] = {0, 0, 0};
                for (unsigned dy = 0; dy < 2; ++dy)
                    for (unsigned dx = 0; dx < 2; ++dx) {
                        const uint16_t c = To565(pixel(y + dy, x + dx));
                        sum[0] += ((c >> 11) & 0x1F) << 3;
                        sum[1] += ((c >> 5) & 0x3F) << 2;
                        sum[2] += (c & 0x1F) << 3;
                    }
                gRow.push_back(uint8_t(sum[0] / 4));
                gRow.push_back(uint8_t(sum[1] / 4));
                gRow.push_back(uint8_t(sum[2] / 4));
            }
            std::fwrite(gRow.data(), 1, gRow.size(), gHalf);
        }
    }
    ++gFrameNo;
}

void audio(int16_t left, int16_t right) {
    if (!gAudio) return;
    const int16_t pair[2] = {left, right};
    std::fwrite(pair, 2, 2, gAudio);
}

size_t audioBatch(const int16_t* data, size_t frames) {
    if (gAudio) std::fwrite(data, 4, frames, gAudio);
    return frames;
}

void inputPoll() {}

int16_t inputState(unsigned port, unsigned, unsigned, unsigned id) {
    if (port != 0 || id > 11) return 0;
    return (gButtons & (0x8000u >> id)) ? 1 : 0;
}

bool environment(unsigned cmd, void* data) {
    switch (cmd) {
        case 9:   // SET_SYSTEM_AV_INFO directory for save files
        case 31:  // SET_SAVE_DIRECTORY
            if (data) *static_cast<const char**>(data) = "/tmp";
            return true;
        case 10:  // SET_PIXEL_FORMAT
            if (data) gFormat = *static_cast<const int*>(data);
            return true;
        case 3:   // SET_INPUT_DESCRIPTORS
        case 6:   // SET_CONTROLLER_INFO
            return true;
        default:
            return false;
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 5) {
        std::printf("usage: %s <core.so> <rom> <outdir> <frames>\n", argv[0]);
        return 2;
    }
    const int frames = std::atoi(argv[4]);
    gDir = argv[3];
    if (const char* v = std::getenv("FRAMES_FROM")) gFrom = std::atoi(v);
    if (const char* v = std::getenv("FRAMES_TO")) gTo = std::atoi(v);
    if (const char* v = std::getenv("FRAME_STRIDE")) gStride = std::max(1, std::atoi(v));
    if (const char* v = std::getenv("REG_FRAME")) gRegFrame = std::atoi(v);
    if (const char* v = std::getenv("RAW_FRAME")) gRawFrame = std::atoi(v);
    if (const char* v = std::getenv("STATE_FROM")) gStateFrom = std::atoi(v);
    if (const char* v = std::getenv("STATE_TO")) gStateTo = std::atoi(v);
    if (const char* v = std::getenv("INPUT_HOLD")) gHold = std::atoi(v);

    std::vector<std::pair<int, int>> script;
    std::string scriptStorage;
    if (const char* env = std::getenv("INPUT_SCRIPT")) {
        const char* text = env;
        if (env[0] == '@') {
            if (FILE* in = std::fopen(env + 1, "rb")) {
                char buffer[4096];
                size_t got;
                while ((got = std::fread(buffer, 1, sizeof(buffer), in)) > 0)
                    scriptStorage.append(buffer, got);
                std::fclose(in);
            }
            text = scriptStorage.c_str();
        }
        while (*text) {
            int frame = 0, mask = 0;
            if (std::sscanf(text, "%d:%d", &frame, &mask) != 2) break;
            script.push_back({frame, mask});
            text = std::strchr(text, ';');
            if (!text) break;
            ++text;
        }
    }

    void* handle = dlopen(argv[1], RTLD_NOW);
    if (!handle) {
        std::printf("dlopen: %s\n", dlerror());
        return 3;
    }
    snes_dbg_vram = reinterpret_cast<const unsigned char* (*)()>(dlsym(handle, "snes_dbg_vram"));
    snes_dbg_cgram = reinterpret_cast<const unsigned char* (*)()>(dlsym(handle, "snes_dbg_cgram"));
    snes_dbg_oam = reinterpret_cast<const unsigned char* (*)()>(dlsym(handle, "snes_dbg_oam"));
    snes_dbg_fillram = reinterpret_cast<const unsigned char* (*)()>(dlsym(handle, "snes_dbg_fillram"));
    snes_dbg_wram = reinterpret_cast<const unsigned char* (*)()>(dlsym(handle, "snes_dbg_wram"));
    snes_dbg_pc = reinterpret_cast<unsigned int (*)()>(dlsym(handle, "snes_dbg_pc"));
    snes_dbg_sp = reinterpret_cast<unsigned int (*)()>(dlsym(handle, "snes_dbg_sp"));

    auto setEnvironment = reinterpret_cast<void (*)(EnvFn)>(dlsym(handle, "retro_set_environment"));
    auto setVideo = reinterpret_cast<void (*)(VideoFn)>(dlsym(handle, "retro_set_video_refresh"));
    auto setAudio = reinterpret_cast<void (*)(AudioFn)>(dlsym(handle, "retro_set_audio_sample"));
    auto setAudioBatch =
        reinterpret_cast<void (*)(AudioBatchFn)>(dlsym(handle, "retro_set_audio_sample_batch"));
    auto setPoll = reinterpret_cast<void (*)(InputPollFn)>(dlsym(handle, "retro_set_input_poll"));
    auto setState = reinterpret_cast<void (*)(InputStateFn)>(dlsym(handle, "retro_set_input_state"));
    auto init = reinterpret_cast<void (*)()>(dlsym(handle, "retro_init"));
    auto loadGame = reinterpret_cast<bool (*)(const void*)>(dlsym(handle, "retro_load_game"));
    auto run = reinterpret_cast<void (*)()>(dlsym(handle, "retro_run"));
    if (!setEnvironment || !setVideo || !init || !loadGame || !run) {
        std::printf("core is missing the libretro entry points\n");
        return 3;
    }
    // The environment callback has to be in place before retro_init: the core
    // asks for its pixel format and directories there.
    setEnvironment(environment);
    setVideo(video);
    if (setAudio) setAudio(audio);
    if (setAudioBatch) setAudioBatch(audioBatch);
    if (setPoll) setPoll(inputPoll);
    if (setState) setState(inputState);
    init();

    struct retro_game_info {
        const char* path;
        const void* data;
        size_t size;
        const char* meta;
    } info = {argv[2], nullptr, 0, nullptr};
    if (!loadGame(&info)) {
        std::printf("retro_load_game failed\n");
        return 4;
    }

    gFrames = std::fopen((gDir + "/frames565.raw").c_str(), "wb");
    gHalf = std::fopen((gDir + "/half.raw").c_str(), "wb");
    if (std::getenv("OAM_FRAMES")) gOamFrames = std::fopen((gDir + "/oam_frames.bin").c_str(), "wb");
    gAudio = std::fopen((gDir + "/audio.raw").c_str(), "wb");
    gMarks = std::fopen((gDir + "/marks.txt").c_str(), "w");
    if (!gFrames || !gHalf || !gAudio || !gMarks) {
        std::printf("cannot write to %s\n", gDir.c_str());
        return 5;
    }

    for (int frame = 0; frame < frames; ++frame) {
        gButtons = 0;
        for (const auto& press : script)
            if (frame >= press.first && frame < press.first + gHold) gButtons |= uint16_t(press.second);
        run();
        const unsigned char* fill = snes_dbg_fillram ? snes_dbg_fillram() : nullptr;
        std::fprintf(gMarks, "%d %02X %06X %04X\n", frame, fill ? fill[0x2100] : 0,
                     snes_dbg_pc ? snes_dbg_pc() : 0, snes_dbg_sp ? snes_dbg_sp() : 0);
    }
    std::fclose(gFrames);
    std::fclose(gHalf);
    if (gOamFrames) std::fclose(gOamFrames);
    std::fclose(gAudio);
    std::fclose(gMarks);
    std::printf("frames=%d %dx%d\n", gFrameNo, gW, gH);
    return 0;
}
