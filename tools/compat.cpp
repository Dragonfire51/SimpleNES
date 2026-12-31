#include <cstdio>
#include <cstdlib>
#include <string>
#include "cartridge.h"
#include "snes_core.h"

// Reads the result line a test ROM prints. Most of the ROMs in higan's
// snes-test-roms suite draw a text console whose tilemap entries hold the
// character code, so the tilemap can be decoded without OCR: try every 1 KB
// tilemap window with both strides and keep the one with the most printable
// characters. Build and run from the repository root:
//
//   g++ -std=c++17 -O2 -Isrc tools/compat.cpp -o compat
//   ./compat "/path/to/snes-test-roms/blargg-spc-6/spc_smp.sfc" 1200
struct Console {
    int base = -1;
    int stride = 32;
    int score = 0;
};

Console FindConsole(const Ppu& ppu) {
    Console best;
    for (int base = 0; base < 0x8000; base += 0x400) {
        for (int stride : {32, 64}) {
            int score = 0;
            for (int row = 0; row < 28; ++row) {
                for (int col = 0; col < 32; ++col) {
                    const uint16_t entry = ppu.vram[(base >> 1) + row * stride + col];
                    const uint8_t tile = entry & 0xFF;
                    if (tile >= 0x20 && tile < 0x7F && (entry >> 8 & 0x3C) == 0) ++score;
                }
            }
            if (score > best.score) best = {base, stride, score};
        }
    }
    return best;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: %s <rom> [frames]\n", argv[0]);
        return 2;
    }
    const int frames = argc > 2 ? std::atoi(argv[2]) : 1200;
    Cartridge cart;
    std::string error;
    if (!cart.Load(argv[1], &error)) {
        std::printf("load: %s\n", error.c_str());
        return 2;
    }
    SnesCore core;
    core.AttachCartridge(cart.Data().data(), cart.Data().size(), cart.Mapping(), &cart.Sram(),
                         cart.IsSlowRom(), cart.IsPal(), cart.HasSa1());
    for (int i = 0; i < frames; ++i) core.RunFrame(false);

    const Ppu& ppu = core.GetPpu();
    const Console console = FindConsole(ppu);
    std::printf("%s frames=%d mode=%d base=%04X stride=%d score=%d\n", cart.Title().c_str(), frames,
                ppu.regs[0x05] & 0x07, console.base, console.stride, console.score);
    if (console.base < 0) return 0;
    for (int row = 0; row < 28; ++row) {
        std::string line;
        for (int col = 0; col < 32; ++col) {
            const uint16_t entry = ppu.vram[(console.base >> 1) + row * console.stride + col];
            const uint8_t tile = entry & 0xFF;
            line.push_back(tile >= 0x20 && tile < 0x7F ? char(tile) : ' ');
        }
        while (!line.empty() && line.back() == ' ') line.pop_back();
        if (!line.empty()) std::printf("|%s|\n", line.c_str());
    }
    return 0;
}
