// Headless recorder: raw s16le stereo at the DSP rate, a half-resolution RGB
// frame per frame, full-resolution frames over a window, and a per-frame
// fingerprint of WRAM. Used to compare this core against snes9x frame by frame.
//
//   record <rom> <outdir> <frames> [fullFrom fullTo]
//
// INPUT_SCRIPT="frame:mask;frame:mask" presses the given joypad bits (the
// 16-bit auto-joypad order, so bit 12 is Start) for INPUT_HOLD frames (2).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include "cartridge.h"
#include "snes_core.h"

namespace {

std::vector<std::pair<int, int>> ParseScript() {
    std::vector<std::pair<int, int>> script;
    std::string storage;
    const char* text = std::getenv("INPUT_SCRIPT");
    // "@path" reads the presses from a file, which keeps long playthroughs off
    // the command line.
    if (text && text[0] == '@') {
        if (FILE* in = std::fopen(text + 1, "rb")) {
            char buffer[4096];
            size_t got;
            while ((got = std::fread(buffer, 1, sizeof(buffer), in)) > 0) storage.append(buffer, got);
            std::fclose(in);
        }
        text = storage.c_str();
    }
    while (text && *text) {
        int frame = 0, mask = 0;
        if (std::sscanf(text, "%d:%d", &frame, &mask) != 2) break;
        script.push_back({frame, mask});
        text = std::strchr(text, ';');
        if (!text) break;
        ++text;
    }
    return script;
}

void WriteHalfRes(const uint32_t* fb, FILE* out, std::vector<uint8_t>& row) {
    for (int y = 0; y < 112; ++y) {
        for (int x = 0; x < 128; ++x) {
            uint32_t sum[3] = {0, 0, 0};
            for (int dy = 0; dy < 2; ++dy)
                for (int dx = 0; dx < 2; ++dx) {
                    const uint32_t p = fb[(y * 2 + dy) * 256 + x * 2 + dx];
                    sum[0] += (p >> 16) & 0xFF;
                    sum[1] += (p >> 8) & 0xFF;
                    sum[2] += p & 0xFF;
                }
            row[x * 3 + 0] = uint8_t(sum[0] / 4);
            row[x * 3 + 1] = uint8_t(sum[1] / 4);
            row[x * 3 + 2] = uint8_t(sum[2] / 4);
        }
        std::fwrite(row.data(), 1, row.size(), out);
    }
}

void WriteFrames565(const uint32_t* fb, FILE* out, std::vector<uint16_t>& row) {
    for (int y = 0; y < 224; ++y) {
        for (int x = 0; x < 256; ++x) {
            const uint32_t p = fb[y * 256 + x];
            row[x] = uint16_t(((p >> 19) & 0x1F) << 11 | ((p >> 10) & 0x3F) << 5 | ((p >> 3) & 0x1F));
        }
        std::fwrite(row.data(), 2, row.size(), out);
    }
}

void WriteFullRes(const uint32_t* fb, const std::string& path) {
    FILE* out = std::fopen(path.c_str(), "wb");
    if (!out) return;
    std::fprintf(out, "P6\n256 224\n255\n");
    for (int y = 0; y < 224; ++y)
        for (int x = 0; x < 256; ++x) {
            const uint32_t p = fb[y * 256 + x];
            const uint8_t rgb[3] = {uint8_t((p >> 16) & 0xFF), uint8_t((p >> 8) & 0xFF), uint8_t(p & 0xFF)};
            std::fwrite(rgb, 1, 3, out);
        }
    std::fclose(out);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::printf("usage: record rom outdir frames [fullFrom fullTo]\n");
        return 2;
    }
    const int frames = std::atoi(argv[3]);
    const int fullFrom = argc > 4 ? std::atoi(argv[4]) : -1;
    const int fullTo = argc > 5 ? std::atoi(argv[5]) : -1;
    const std::string dir = argv[2];

    Cartridge cart;
    std::string error;
    if (!cart.Load(argv[1], &error)) {
        std::printf("load: %s\n", error.c_str());
        return 3;
    }
    SnesCore core;
    core.AttachCartridge(cart.Data().data(), cart.Data().size(), cart.Mapping(), &cart.Sram(),
                         cart.IsSlowRom(), cart.IsPal(), cart.HasSa1());

    FILE* audio = std::fopen((dir + "/audio.raw").c_str(), "wb");
    FILE* marks = std::fopen((dir + "/audio_marks.txt").c_str(), "w");
    FILE* half = std::fopen((dir + "/half.raw").c_str(), "wb");
    FILE* frames565 = std::fopen((dir + "/frames565.raw").c_str(), "wb");
    FILE* oamDump = std::fopen((dir + "/oam.bin").c_str(), "wb");
    FILE* cgramDump = std::fopen((dir + "/cgram.bin").c_str(), "wb");
    FILE* state = std::fopen((dir + "/state.txt").c_str(), "w");
    if (!audio || !marks || !half || !state || !frames565 || !oamDump) {
        std::printf("cannot write to %s\n", dir.c_str());
        return 4;
    }

    core.SetOverlays(false);
    const auto script = ParseScript();
    const char* holdText = std::getenv("INPUT_HOLD");
    const int hold = holdText ? std::atoi(holdText) : 2;
    const char* fromText = std::getenv("FRAMES_FROM");
    const char* toText = std::getenv("FRAMES_TO");
    const int framesFrom = fromText ? std::atoi(fromText) : 0;
    const int framesTo = toText ? std::atoi(toText) : 1 << 30;
    // FRAME_STRIDE keeps every Nth frame, so a long run stays small and both
    // recorders line up on the same frames.
    const char* strideText = std::getenv("FRAME_STRIDE");
    const int frameStride = strideText ? std::max(1, std::atoi(strideText)) : 1;
    std::vector<int16_t> pcm;
    std::vector<uint8_t> row(128 * 3);
    std::vector<uint16_t> row565(256);
    std::vector<uint8_t> baseWram;
    uint64_t samples = 0;

    for (int frame = 0; frame < frames; ++frame) {
        uint16_t buttons = 0;
        for (const auto& press : script)
            if (frame >= press.first && frame < press.first + hold) buttons |= uint16_t(press.second);
        core.SetButtons(buttons);
        core.RunFrame();

        int16_t left = 0, right = 0;
        while (core.GetApuMutable().PopSample(left, right)) {
            pcm.push_back(left);
            pcm.push_back(right);
        }
        std::fwrite(pcm.data(), 2, pcm.size(), audio);
        samples += pcm.size() / 2;
        pcm.clear();
        std::fprintf(marks, "%llu\n", (unsigned long long)samples);

        // The WRAM difference against the first frame, so that the power-on
        // contents of the two emulators cancel out.
        const uint8_t* wram = core.GetBusMutable().Wram();
        if (baseWram.empty()) baseWram.assign(wram, wram + 0x20000);
        uint64_t hash = 1469598103934665603ull;
        for (uint32_t i = 0; i < 0x20000; ++i) {
            hash ^= uint8_t(wram[i] ^ baseWram[i]);
            hash *= 1099511628211ull;
        }
        const Cpu65816& cpu = core.GetCpu();
        std::fprintf(state, "%016llX %02X:%04X %04X %02X %llu %02X\n", (unsigned long long)hash,
                     cpu.PB, cpu.PC, cpu.S, wram[0x13],
                     (unsigned long long)cpu.TotalCycles(), core.GetPpu().Reg(0x00));
        // The whole PPU register file, once per frame: when a picture drifts
        // the register that caused it is usually visible here without a rebuild.
        std::fprintf(state, "regs ");
        for (int i = 0; i < 0x40; ++i) std::fprintf(state, "%02X", core.GetPpu().Reg(i));
        std::fputc('\n', state);

        const char* dumpAt = std::getenv("RAM_DUMP_FRAME");
        if (dumpAt && frame == std::atoi(dumpAt)) {
            FILE* dump = std::fopen((dir + "/ram.bin").c_str(), "wb");
            if (dump) {
                std::fwrite(wram, 1, 0x20000, dump);
                std::fclose(dump);
            }
        }
        // STATE_FROM/STATE_TO dump the whole machine state on every frame of a
        // window, so a state comparison can search for the frame offset that
        // lines the two emulators up instead of assuming they are in phase.
        const char* stateFrom = std::getenv("STATE_FROM");
        const char* stateTo = std::getenv("STATE_TO");
        if (stateFrom && stateTo && frame >= std::atoi(stateFrom) && frame <= std::atoi(stateTo)) {
            char name[512];
            std::snprintf(name, sizeof(name), "%s/vram_%04d.bin", dir.c_str(), frame);
            if (FILE* dump = std::fopen(name, "wb")) {
                std::fwrite(core.GetPpu().VramBytes(), 1, 0x10000, dump);
                std::fclose(dump);
            }
            std::snprintf(name, sizeof(name), "%s/ram_%04d.bin", dir.c_str(), frame);
            if (FILE* dump = std::fopen(name, "wb")) {
                std::fwrite(wram, 1, 0x20000, dump);
                std::fclose(dump);
            }
            std::snprintf(name, sizeof(name), "%s/ppu_%04d.bin", dir.c_str(), frame);
            if (FILE* dump = std::fopen(name, "wb")) {
                for (int i = 0; i < 0x40; ++i) std::fputc(core.GetPpu().Reg(i), dump);
                std::fclose(dump);
            }
        }
        const char* vramAt = std::getenv("VRAM_DUMP_FRAME");
        if (vramAt && frame == std::atoi(vramAt)) {
            FILE* dump = std::fopen((dir + "/vram.bin").c_str(), "wb");
            if (dump) {
                std::fwrite(core.GetPpu().VramBytes(), 1, 0x10000, dump);
                std::fclose(dump);
            }
            FILE* regsDump = std::fopen((dir + "/ppu.bin").c_str(), "wb");
            if (regsDump) {
                for (int i = 0; i < 0x40; ++i) std::fputc(core.GetPpu().Reg(i), regsDump);
                std::fclose(regsDump);
            }
        }
        const uint32_t* fb = core.GetFramebuffer();
        WriteHalfRes(fb, half, row);
        // OAM plus the four registers the sprite path depends on, one record
        // per frame, so a recording can be audited sprite by sprite.
        const Ppu& ppu = core.GetPpu();
        std::fwrite(ppu.Oam(), 1, 0x220, oamDump);
        const uint8_t spriteRegs[4] = {ppu.Reg(0x01), ppu.Reg(0x05), ppu.Reg(0x2C), ppu.Reg(0x03)};
        std::fwrite(spriteRegs, 1, 4, oamDump);
        std::fwrite(ppu.CgramData(), 1, 0x200, cgramDump);
        if (frame >= framesFrom && frame < framesTo && frame % frameStride == 0)
            WriteFrames565(fb, frames565, row565);
        if (frame >= fullFrom && frame <= fullTo) {
            char name[512];
            std::snprintf(name, sizeof(name), "%s/full/f_%04d.ppm", dir.c_str(), frame);
            WriteFullRes(fb, name);
        }
    }
    std::fclose(audio);
    std::fclose(marks);
    std::fclose(half);
    std::fclose(frames565);
    std::fclose(oamDump);
    std::fclose(cgramDump);
    std::fclose(state);
    std::printf("frames=%d samples=%llu (%.3f/frame)\n", frames, (unsigned long long)samples,
                double(samples) / frames);
    return 0;
}
