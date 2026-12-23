// Runs spctest.sfc (snes-tests) on the host and reads its verdict from the APU
// ports. The ROM uploads three SPC700 test programs through the real IPL; each
// one reports success with port0=1 or failure with port0=2 plus the test number
// in ports 2/3.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "snes_core.h"

namespace {
std::string Hex(uint8_t high, uint8_t low) {
    char text[8];
    std::snprintf(text, sizeof text, "%02X%02X", high, low);
    return text;
}
}  // namespace

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "spctest.sfc";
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

    const int maxFrames = argc > 2 ? std::atoi(argv[2]) : 600;
    int blocks = 0;
    bool counted = false;
    for (int frame = 0; frame < maxFrames; ++frame) {
        core.RunCpuFrameOnly();
        const Spc700& spc = core.GetApu().spc;
        const bool running = !spc.IplEnabled();  // a driver has taken over
        const uint8_t port0 = spc.apuToCpu[0];
        if (!running) {
            counted = false;
            continue;
        }
        if (port0 == 2) {
            std::printf("spctest: Failed in block %d, test %s, PSW=%02X\n", blocks + 1,
                        Hex(spc.apuToCpu[3], spc.apuToCpu[2]).c_str(), spc.apuToCpu[1]);
            core.RunCpuFrameOnly();  // let the CPU acknowledge, so the registers arrive
            const Spc700& failed = core.GetApu().spc;
            std::printf("  A=%02X X=%02X Y=%02X\n", failed.apuToCpu[1], failed.apuToCpu[2],
                        failed.apuToCpu[3]);
            return 1;
        }
        if (port0 == 1 && !counted) {
            counted = true;
            ++blocks;
            std::printf("spctest: block %d passed through test %s (%d frames)\n", blocks,
                        Hex(spc.apuToCpu[3], spc.apuToCpu[2]).c_str(), frame + 1);
            if (blocks == 3) {
                std::printf("spctest: Success\n");
                return 0;
            }
        }
    }
    std::printf("spctest: no verdict after %d frames (%d blocks passed)\n", maxFrames, blocks);
    return 1;
}
