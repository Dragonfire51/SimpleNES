// Host tests for the DMA engine: a channel copies ROM bytes into the PPU
// registers, which is how every game uploads its tiles and palettes.
#include <cstdio>
#include <cstring>
#include <vector>

#include "snes_core.h"

namespace {
int g_failures = 0;
int g_checks = 0;

void Report(bool ok, const char* what, int line, unsigned got, unsigned want) {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    std::printf("FAIL line %d  %s: got 0x%X want 0x%X\n", line, what, got, want);
}
#define CHECK_EQ(a, b) Report((a) == (b), #a " == " #b, __LINE__, unsigned(a), unsigned(b))

void TestVramUpload() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    // Data the DMA channel reads: four bytes at $8010.
    const uint8_t payload[4] = {0x11, 0x22, 0x33, 0x44};
    std::memcpy(rom.data() + 0x10, payload, sizeof(payload));

    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();

    bus.Write(0x2116, 0x00);  // VMADDL = $0000
    bus.Write(0x2117, 0x00);
    bus.Write(0x4300, 0x00);  // DMAP: mode 0 (one register), A -> B
    bus.Write(0x4301, 0x18);  // BBAD: $2118 VMDATAL
    bus.Write(0x4302, 0x10);  // A address = $8010
    bus.Write(0x4303, 0x80);
    bus.Write(0x4304, 0x00);
    bus.Write(0x4305, 0x04);  // size = 4
    bus.Write(0x4306, 0x00);
    bus.Write(0x420B, 0x01);  // start channel 0
    core.RunDma();

    CHECK_EQ(core.GetPpu().vram[0], 0x11);
    CHECK_EQ(core.GetPpu().vram[1], 0x22);
    CHECK_EQ(core.GetPpu().vram[2], 0x33);
    CHECK_EQ(core.GetPpu().vram[3], 0x44);
    CHECK_EQ(bus.IoByte(0x420B), 0x00);      // the start register clears itself
    CHECK_EQ(bus.IoByte(0x4302), 0x14);      // the source advanced by four
}

void TestCgramUpload() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    rom[0x20] = 0x1F;  // red, low byte
    rom[0x21] = 0x00;  // red, high byte

    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x2121, 0x01);  // CGADD = 1
    bus.Write(0x4300, 0x00);
    bus.Write(0x4301, 0x22);  // CGDATA
    bus.Write(0x4302, 0x20);
    bus.Write(0x4303, 0x80);
    bus.Write(0x4304, 0x00);
    bus.Write(0x4305, 0x02);
    bus.Write(0x4306, 0x00);
    bus.Write(0x420B, 0x01);
    core.RunDma();
    CHECK_EQ(core.GetPpu().Color(1), 0xFF0000u);
}
void TestPairMode() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    rom[0x30] = 0x12; rom[0x31] = 0x34;  // two bytes for $2118/$2119
    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x2115, 0x80);  // VMAIN: word access, step after $2119
    bus.Write(0x2116, 0x00);
    bus.Write(0x2117, 0x00);
    bus.Write(0x4300, 0x01);  // DMAP mode 1: $2118 then $2119
    bus.Write(0x4301, 0x18);
    bus.Write(0x4302, 0x30);
    bus.Write(0x4303, 0x80);
    bus.Write(0x4304, 0x00);
    bus.Write(0x4305, 0x02);
    bus.Write(0x4306, 0x00);
    bus.Write(0x420B, 0x01);
    core.RunDma();
    CHECK_EQ(core.GetPpu().vram[0], 0x3412);  // VMDATAL low byte, VMDATAH high byte
}
void TestMachineReset() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    sram[0] = 0x5A;
    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();

    core.SetFrameCounter(42);
    bus.Write(0x2105, 0x07);
    bus.Write(0x2121, 0x01);
    bus.Write(0x2122, 0x1F);
    bus.Write(0x4200, 0x80);
    CHECK_EQ(core.GetPpu().BgMode(), 7);

    core.ResetMachine();
    CHECK_EQ(core.GetFrameCounter(), 0);
    CHECK_EQ(core.GetPpu().BgMode(), 0);
    CHECK_EQ(core.GetPpu().Color(1), 0);
    CHECK_EQ(bus.IoByte(0x4200), 0);
    CHECK_EQ(core.HasCartridge(), 1);
    CHECK_EQ(sram[0], 0x5A);
}
}  // namespace

int main() {
    TestMachineReset();
    TestPairMode();
    TestVramUpload();
    TestCgramUpload();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
