// Scan a ROM and report which PPU features it ever turns on, so work on the
// renderer goes to the paths the games actually use.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

#include "cartridge.h"
#include "snes_core.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: featscan <rom> [frames]\n");
        return 2;
    }
    const int frames = argc > 2 ? std::atoi(argv[2]) : 600;
    Cartridge cart;
    std::string error;
    if (!cart.Load(argv[1], &error)) {
        std::printf("load failed: %s\n", error.c_str());
        return 1;
    }
    SnesCore core;
    core.AttachCartridge(cart.Data().data(), cart.Data().size(), cart.Mapping(), &cart.Sram(),
                         cart.IsSlowRom(), cart.IsPal(), cart.HasSa1());
    std::map<std::string, int> seen;
    for (int frame = 0; frame < frames; ++frame) {
        core.RunFrame();
        const Ppu& ppu = core.GetPpu();
        auto note = [&](const char* name, bool on) {
            if (on && !seen[name]) seen[name] = frame;
        };
        const int mode = ppu.Reg(0x05) & 7;
        char key[64];
        std::snprintf(key, sizeof key, "mode %d", mode);
        note(key, true);
        const uint8_t setini = ppu.Reg(0x33);
        note("interlace ($2133 bit0)", (setini & 1) != 0);
        note("pseudo-hires ($2133 bit3)", (setini & 8) != 0);
        note("overscan ($2133 bit2)", (setini & 4) != 0);
        note("obj interlace ($2133 bit1)", (setini & 2) != 0);
        note("M7 extbg ($2133 bit6)", (setini & 0x40) != 0);
        const uint8_t tm = ppu.Reg(0x2C), ts = ppu.Reg(0x2D);
        note("BG3 on main", (tm & 4) != 0);
        note("BG4 on main", (tm & 8) != 0);
        note("OBJ on sub ($212D bit4)", (ts & 0x10) != 0);
        note("sub screen any", ts != 0);
        const uint8_t cgwsel = ppu.Reg(0x30);
        note("direct colour ($2130 bit0)", (cgwsel & 1) != 0);
        note("add subscreen ($2130 bit1)", (cgwsel & 2) != 0);
        note("colour window ($2130 bits4-5)", ((cgwsel >> 4) & 3) != 0);
        note("colour math any ($2131)", ppu.Reg(0x31) != 0);
        note("window 1 ($2123/24/25)", ppu.Reg(0x23) || ppu.Reg(0x24) || ppu.Reg(0x25));
        note("window 2 bits", (ppu.Reg(0x23) & 0xCC) || (ppu.Reg(0x24) & 0xCC) ||
                                  (ppu.Reg(0x25) & 0xCC));
        note("obj window ($212E bit4)", (ppu.Reg(0x2E) & 0x10) != 0);
        note("sub obj window ($212F bit4)", (ppu.Reg(0x2F) & 0x10) != 0);
        note("mosaic ($2106)", ppu.Reg(0x06) != 0);
        note("offset-per-tile ($2105 bit3)", (mode == 2 || mode == 4) || (ppu.Reg(0x05) & 8));
        note("mode7 ($2105:7)", mode == 7);
        note("OBJ priority rotation ($2103 bit7)", (ppu.Reg(0x03) & 0x80) != 0);
        note("OBSEL name base != 0", (ppu.Reg(0x01) & 3) != 0);
        note("OBSEL name select != 0", (ppu.Reg(0x01) & 0x18) != 0);
        note("large sprites ($2101:5)", ((ppu.Reg(0x01) >> 5) & 7) != 0);
        note("HDMA ($420C)", core.GetBusMutable().Peek(0x420C) != 0);
        for (int i = 0; i < 4; ++i) {
            const uint8_t bg = ppu.Reg(0x07 + i) & 0xFC;
            if (bg) {
                std::snprintf(key, sizeof key, "BG%d tilemap outside $0000-$07FF: $%02X", i + 1, bg);
                note(key, true);
            }
        }
    }
    std::printf("%s: %d frames\n", argv[1], frames);
    for (const auto& entry : seen)
        std::printf("  frame %4d  %s\n", entry.second, entry.first.c_str());
    return 0;
}
