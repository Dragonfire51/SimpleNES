// Runs the 65C816 test cartridge from snes-tests (cputest/cputest-full.sfc) on
// the host and reads its verdict back out of the tilemap. The ROM writes its
// text straight into the BG1 map, ASCII in the low byte, from word $0021
// ("Running" at boot, "Success" or "Failed" when it is done; the test counter
// is at $0061).
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "snes_core.h"

namespace {

constexpr uint16_t kTextAddr = 0x0021;
constexpr uint16_t kVerdictAddr = 0x0032;
constexpr uint16_t kTestNumAddr = 0x006E;

std::string VramText(const uint16_t* vram, uint16_t addr, int maxChars) {
    std::string text;
    for (int i = 0; i < maxChars; ++i) {
        const uint8_t ch = static_cast<uint8_t>(vram[addr + i] & 0xFF);
        if (ch == 0 || ch < 0x20 || ch > 0x7E) break;
        text.push_back(static_cast<char>(ch));
    }
    return text;
}

}  // namespace

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "cputest-full.sfc";
    std::FILE* f = std::fopen(path, "rb");
    if (!f) {
        std::printf("cannot open %s\n", path);
        return 1;
    }
    std::vector<uint8_t> rom(1 << 20, 0);
    const size_t got = std::fread(rom.data(), 1, rom.size(), f);
    std::fclose(f);
    rom.resize(got);
    std::vector<uint8_t> sram(0x2000, 0);
    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);

    const int maxFrames = argc > 2 ? std::atoi(argv[2]) : 4000;
    const uint16_t* vram = core.GetPpu().vram;
    std::string verdict;
    std::string lastCounter;
    int idle = 0;
    int frames = 0;
    for (; frames < maxFrames; ++frames) {
        core.RunCpuFrameOnly();
        verdict = VramText(vram, kVerdictAddr, 12);
        if (verdict == "Success" || verdict == "Failed") break;
        const std::string counter = VramText(vram, kTestNumAddr, 6);
        if (!counter.empty() && counter == lastCounter) {
            if (++idle > 600) break;  // hung on a test: the counter stopped
        } else {
            idle = 0;
            lastCounter = counter;
        }
    }

    const std::string header = VramText(vram, kTextAddr, 12);
    const std::string counter = VramText(vram, kTestNumAddr, 6);
    std::printf("cputest: status \"%s\" verdict \"%s\" counter \"%s\" after %d frames\n",
                header.c_str(), verdict.c_str(), counter.c_str(), frames);
    if (verdict != "Success") {
        std::printf("cputest: FAILED, the ROM stopped on test %s\n", counter.c_str());
        return 1;
    }
    std::printf("cputest: all 65C816 instruction tests pass\n");
    return 0;
}
