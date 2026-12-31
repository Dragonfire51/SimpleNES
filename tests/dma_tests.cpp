// Host tests for the DMA engine: a channel copies ROM bytes into the PPU
// registers, which is how every game uploads its tiles and palettes.
#include <cstdio>
#include <cstring>
#include <vector>

#include "cartridge.h"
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

// A transfer holds the S-CPU off the bus for 8 master clocks per byte, which is
// what snes9x charges (SLOW_ONE_CYCLE per byte) and what makes a level-load
// upload cost the frames it does on hardware.
void TestDmaBlocksTheCpu() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();

    bus.Write(0x4300, 0x00);
    bus.Write(0x4301, 0x18);
    bus.Write(0x4302, 0x00);
    bus.Write(0x4303, 0x80);
    bus.Write(0x4304, 0x00);
    bus.Write(0x4305, 0x04);  // 4 bytes
    bus.Write(0x4306, 0x00);
    bus.ClearWaitDots();
    bus.Write(0x420B, 0x01);
    // 4 bytes x 8 clocks = 32 dots = 5 whole cycles plus 2 dots carried over.
    const int blocked = bus.TakeWaitCycles();  // consuming: not safe inside CHECK_EQ
    CHECK_EQ(blocked, 5);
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
    CHECK_EQ(core.GetPpu().CgramColor(1), 0xFF0000u);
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
void TestDmaTransferModes() {
    const uint8_t payload[4] = {0x11, 0x22, 0x33, 0x44};
    struct Case { uint8_t mode; uint8_t bgmode; uint8_t bgmode2; };
    const Case cases[] = {
        {1, 0x33, 0x44}, {2, 0x44, 0x00}, {3, 0x22, 0x44}, {4, 0x11, 0x22},
        {5, 0x33, 0x44}, {6, 0x44, 0x00}, {7, 0x22, 0x44},
    };
    for (const Case& test : cases) {
        std::vector<uint8_t> rom(0x8000, 0xEA);
        std::vector<uint8_t> sram(0x2000, 0);
        std::memcpy(rom.data() + 0x40, payload, sizeof(payload));
        SnesCore core;
        core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
        Bus& bus = core.GetBusMutable();
        bus.Write(0x4300, test.mode);  // mode; A -> B
        bus.Write(0x4301, 0x05);       // BGMODE
        bus.Write(0x4302, 0x40);
        bus.Write(0x4303, 0x80);
        bus.Write(0x4304, 0x00);
        bus.Write(0x4305, 0x04);
        bus.Write(0x4306, 0x00);
        bus.Write(0x420B, 0x01);
        core.RunDma();
        CHECK_EQ(core.GetPpu().regs[0x05], test.bgmode);
        if (test.bgmode2) CHECK_EQ(core.GetPpu().regs[0x06], test.bgmode2);
    }
}

void TestWramDma() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    rom[0x40] = 0x5A;
    rom[0x41] = 0xA5;

    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x2181, 0x00);  // WMADD = $1000
    bus.Write(0x2182, 0x10);
    bus.Write(0x2183, 0x00);
    bus.Write(0x4300, 0x00);  // mode 0
    bus.Write(0x4301, 0x80);  // B bus: WMDATA
    bus.Write(0x4302, 0x40);
    bus.Write(0x4303, 0x80);
    bus.Write(0x4304, 0x00);
    bus.Write(0x4305, 0x02);
    bus.Write(0x4306, 0x00);
    bus.Write(0x420B, 0x01);
    core.RunDma();

    CHECK_EQ(bus.Wram()[0x1000], 0x5A);
    CHECK_EQ(bus.Wram()[0x1001], 0xA5);
}

// DMAP bit 7 turns a transfer around: the B bus feeds the A bus, which is how
// a game copies a VRAM/OAM data port back into WRAM. Reading $2180 as the
// source also proves the A-bus bank register is honoured ($7E:2100 is WRAM,
// not the $2100 register file the old 16-bit address would have hit).
void TestDmaReadsTheBBus() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    for (int i = 0; i < 16; ++i) bus.Wram()[0x2100 + i] = uint8_t(0x30 + i);
    bus.Write(0x2181, 0x00);  // WMADD = $2100, the B-bus source
    bus.Write(0x2182, 0x21);
    bus.Write(0x2183, 0x00);
    bus.Write(0x4300, 0x80);  // mode 0, B -> A
    bus.Write(0x4301, 0x80);  // BBAD: $2180 WMDATA
    bus.Write(0x4302, 0x00);  // A address = $70:0000 (SRAM)
    bus.Write(0x4303, 0x00);
    bus.Write(0x4304, 0x70);
    bus.Write(0x4305, 0x10);
    bus.Write(0x4306, 0x00);
    bus.Write(0x420B, 0x01);
    core.RunDma();

    for (int i = 0; i < 16; ++i) CHECK_EQ(sram[size_t(i)], 0x30 + i);
    CHECK_EQ(bus.IoByte(0x4302), 0x10);  // A1T walked forward
}

// DMAP bit 4 walks the A address down, which games use to read a table out
// back to front.
void TestDmaBackwardsAddress() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    for (int i = 0; i < 4; ++i) bus.Wram()[0x2100 + i] = uint8_t(0xA0 + i);
    bus.Write(0x2181, 0x00);  // WMADD = $0200
    bus.Write(0x2182, 0x02);
    bus.Write(0x2183, 0x00);
    bus.Write(0x4300, 0x10);  // mode 0, A address decrements
    bus.Write(0x4301, 0x80);  // BBAD: $2180
    bus.Write(0x4302, 0x03);  // A address = $7E:2103
    bus.Write(0x4303, 0x21);
    bus.Write(0x4304, 0x7E);
    bus.Write(0x4305, 0x04);
    bus.Write(0x4306, 0x00);
    bus.Write(0x420B, 0x01);
    core.RunDma();

    CHECK_EQ(bus.Wram()[0x200], 0xA3);
    CHECK_EQ(bus.Wram()[0x201], 0xA2);
    CHECK_EQ(bus.Wram()[0x202], 0xA1);
    CHECK_EQ(bus.Wram()[0x203], 0xA0);
    CHECK_EQ(bus.IoByte(0x4302), 0xFF);  // wrapped down past $00
}

// $43x4 selects the A-bus bank, so a transfer can read past bank $00.
void TestDmaUsesTheSourceBank() {
    std::vector<uint8_t> rom(0x10000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    rom[0x0000] = 0x11;  // $00:8000 in LoROM
    rom[0x8000] = 0x99;  // $01:8000 in LoROM
    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x2181, 0x00);  // WMADD = $0300
    bus.Write(0x2182, 0x03);
    bus.Write(0x2183, 0x00);
    bus.Write(0x4300, 0x00);  // mode 0, A -> B
    bus.Write(0x4301, 0x80);  // BBAD: $2180
    bus.Write(0x4302, 0x00);  // A address = $01:8000
    bus.Write(0x4303, 0x80);
    bus.Write(0x4304, 0x01);
    bus.Write(0x4305, 0x02);
    bus.Write(0x4306, 0x00);
    bus.Write(0x420B, 0x01);
    core.RunDma();

    CHECK_EQ(bus.Wram()[0x300], 0x99);
}

// The A bus cannot see the B bus or the CPU's registers: a transfer aimed
// there reads zero and writes nothing (bsnes CPU::Channel::validA).
void TestDmaIgnoresIoAddresses() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x2181, 0x00);  // WMADD = $0400
    bus.Write(0x2182, 0x04);
    bus.Write(0x2183, 0x00);
    bus.Write(0x4300, 0x00);  // mode 0, A -> B
    bus.Write(0x4301, 0x80);  // BBAD: $2180
    bus.Write(0x4302, 0x18);  // A address = $00:2118, a B-bus port
    bus.Write(0x4303, 0x21);
    bus.Write(0x4304, 0x00);
    bus.Write(0x4305, 0x02);
    bus.Write(0x4306, 0x00);
    bus.Write(0x420B, 0x01);
    core.RunDma();
    CHECK_EQ(bus.Wram()[0x400], 0x00);
    CHECK_EQ(bus.Wram()[0x401], 0x00);

    // And a B -> A transfer cannot write into the PPU either.
    const uint64_t before = core.PpuWriteCount(0x00);
    bus.Write(0x4300, 0x80);  // mode 0, B -> A
    bus.Write(0x4301, 0x80);
    bus.Write(0x4302, 0x00);  // A address = $00:2100, INIDISP
    bus.Write(0x4303, 0x21);
    bus.Write(0x4304, 0x00);
    bus.Write(0x4305, 0x01);
    bus.Write(0x420B, 0x01);
    core.RunDma();
    CHECK_EQ(core.PpuWriteCount(0x00), before);
}

void TestHdmaDirect() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    // LoROM $009000 is file offset $1000. A count byte with bit 7 clear
    // repeats its one data byte for that many lines.
    rom[0x1000] = 0x04;
    rom[0x1001] = 0x0F;
    rom[0x1002] = 0x00;  // end

    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x4300, 0x00);  // mode 0, direct
    bus.Write(0x4301, 0x00);  // $2100 INIDISP
    bus.Write(0x4302, 0x00);  // table $009000
    bus.Write(0x4303, 0x90);
    bus.Write(0x4304, 0x00);
    bus.Write(0x420C, 0x01);
    core.RunFrame();
    CHECK_EQ(core.GetPpu().Inidisp(), 0x0F);
}

void TestHdmaRepeat() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    rom[0x1000] = 0x02;  // two lines, one byte repeated
    rom[0x1001] = 0x0F;
    rom[0x1002] = 0x00;  // end
    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x4300, 0x00);
    bus.Write(0x4301, 0x00);
    bus.Write(0x4302, 0x00);
    bus.Write(0x4303, 0x90);
    bus.Write(0x4304, 0x00);
    bus.Write(0x420C, 0x01);
    core.RunFrame();
    CHECK_EQ(core.GetPpu().Inidisp(), 0x0F);
}

// Bit 7 set makes the entry a block per line: the data pointer walks the
// table instead of repeating one value. The two lines differ so a repeat
// implementation cannot pass.
void TestHdmaPerLineData() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    rom[0x1000] = 0x82;  // two lines, one block each
    rom[0x1001] = 0x00;  // line 1: forced blank
    rom[0x1002] = 0x0F;  // line 2: full brightness
    rom[0x1003] = 0x00;  // end
    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x4300, 0x00);
    bus.Write(0x4301, 0x00);
    bus.Write(0x4302, 0x00);
    bus.Write(0x4303, 0x90);
    bus.Write(0x4304, 0x00);
    bus.Write(0x420C, 0x01);
    core.RunFrame();
    CHECK_EQ(core.GetPpu().Inidisp(), 0x0F);
}

void TestHdmaMode2WritesSameRegister() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    // One line, mode 2: both bytes go to $210E, forming a 16-bit scroll.
    rom[0x1000] = 0x01;
    rom[0x1001] = 0x34;
    rom[0x1002] = 0x01;
    rom[0x1003] = 0x00;

    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x4300, 0x02);  // mode 2, direct
    bus.Write(0x4301, 0x0E);  // BG1VOFS
    bus.Write(0x4302, 0x00);  // table $009000
    bus.Write(0x4303, 0x90);
    bus.Write(0x4304, 0x00);
    bus.Write(0x420C, 0x01);
    core.RunFrame();
    CHECK_EQ(core.GetPpu().bgV[0], 0x0134);
    CHECK_EQ(core.GetPpu().bgH[1], 0x0000);
}

void TestHdmaIndirect() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    // Entry: two lines, 16-bit data address $9100, then data in ROM.
    rom[0x1000] = 0x02;
    rom[0x1001] = 0x00;
    rom[0x1002] = 0x91;
    rom[0x1003] = 0x00;
    rom[0x1100] = 0x03;
    rom[0x1101] = 0x03;

    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x4300, 0x40);  // indirect HDMA, mode 0
    bus.Write(0x4301, 0x00);
    bus.Write(0x4302, 0x00);
    bus.Write(0x4303, 0x90);
    bus.Write(0x4304, 0x00);
    bus.Write(0x4307, 0x00);  // indirect bank
    bus.Write(0x420C, 0x01);
    core.RunFrame();
    CHECK_EQ(core.GetPpu().Inidisp(), 0x03);
}

void TestHdmaIndirectAdvancesData() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    // Bit 7 set: each line reads its own block, so the indirect pointer walks
    // the pointed-at data.
    rom[0x1000] = 0x82;
    rom[0x1001] = 0x00;
    rom[0x1002] = 0x91;
    rom[0x1003] = 0x00;
    rom[0x1100] = 0x03;
    rom[0x1101] = 0x05;

    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x4300, 0x40);
    bus.Write(0x4301, 0x00);
    bus.Write(0x4302, 0x00);
    bus.Write(0x4303, 0x90);
    bus.Write(0x4304, 0x00);
    bus.Write(0x4307, 0x00);
    bus.Write(0x420C, 0x01);
    core.RunFrame();
    CHECK_EQ(core.GetPpu().Inidisp(), 0x05);
}

void TestHblankFlag() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    // Poll HVBJOY until HBlank starts, then leave a marker in WRAM.
    const uint8_t code[] = {0x2C, 0x12, 0x42, 0x50, 0xFB,
                            0xA9, 0x01, 0x85, 0x00, 0x4C, 0x00, 0x80};
    std::memcpy(rom.data(), code, sizeof(code));
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;

    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    core.RunFrame();
    CHECK_EQ(core.GetBus().Wram()[0], 0x01);
}

void TestIrqHandler() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    // Reset at $8000 loops; the emulation-mode IRQ vector points at $8010.
    const uint8_t reset[] = {0x58, 0xEA, 0x4C, 0x00, 0x80};
    const uint8_t irq[] = {0xA9, 0x01, 0x85, 0x00, 0xAD, 0x11, 0x42, 0x40};
    std::memcpy(rom.data(), reset, sizeof(reset));
    std::memcpy(rom.data() + 0x10, irq, sizeof(irq));
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    rom[0x7FFE] = 0x10;
    rom[0x7FFF] = 0x80;

    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x4200, 0x20);  // V-IRQ enabled (NMITIMEN bit 5), NMI off
    bus.Write(0x4209, 0x10);  // line 16
    core.RunFrame();
    CHECK_EQ(bus.Wram()[0], 0x01);  // handler ran
    CHECK_EQ(bus.IrqFlag(), 0);     // reading $4211 acknowledged it
}


// V-IRQ and H-IRQ keep comparing through vblank: a game that splits its
// vblank work with a timer at line 224 (the first line after the picture) gets
// the handler there, and one that never fires is a game stuck waiting on it.
void TestIrqHandlerInVblank() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    const uint8_t reset[] = {0x58, 0xEA, 0x4C, 0x00, 0x80};
    const uint8_t irq[] = {0xA9, 0x01, 0x85, 0x00, 0xAD, 0x11, 0x42, 0x40};
    std::memcpy(rom.data(), reset, sizeof(reset));
    std::memcpy(rom.data() + 0x10, irq, sizeof(irq));
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    rom[0x7FFE] = 0x10;
    rom[0x7FFF] = 0x80;

    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x4200, 0x20);  // V-IRQ enabled, NMI off
    bus.Write(0x4209, uint8_t(core.GetPpu().ActiveHeight()));  // first vblank line
    core.RunFrame();
    CHECK_EQ(bus.Wram()[0], 0x01);
    CHECK_EQ(bus.IrqFlag(), 0);
}

void TestIrqEnableBits() {
    Bus bus;
    bus.Write(0x4209, 0x10);  // V target 16, not the current line 0
    bus.Write(0x4207, 0xE8);  // H target 232

    bus.Write(0x4200, 0x20);  // V-IRQ only
    bus.SetHvCounters(0xE8, 0x00);  // beam parked on the H target
    bus.CheckIrq();
    CHECK_EQ(bus.IrqFlag(), 0);

    bus.Write(0x4200, 0x10);  // H-IRQ only
    bus.SetHvCounters(0xE8, 0x00);
    bus.CheckIrq();
    CHECK_EQ(bus.IrqFlag(), 1);
}

void TestHirqTarget() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    const uint8_t reset[] = {0x58, 0xEA, 0x4C, 0x00, 0x80};
    const uint8_t irq[] = {0xA9, 0x01, 0x85, 0x00, 0xAD, 0x11, 0x42, 0x40};
    std::memcpy(rom.data(), reset, sizeof(reset));
    std::memcpy(rom.data() + 0x10, irq, sizeof(irq));
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    rom[0x7FFE] = 0x10;
    rom[0x7FFF] = 0x80;

    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x4200, 0x10);  // H-IRQ only
    bus.Write(0x4207, 0xE8);
    bus.Write(0x4208, 0x00);
    core.RunFrame();
    CHECK_EQ(bus.Wram()[0], 0x01);
    CHECK_EQ(bus.IrqFlag(), 0);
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
    // The red we wrote is gone: CGRAM is back to the power-on test pattern
    // (index 1 there is red 4, index 8 green 4).
    CHECK_EQ(core.GetPpu().CgramColor(1), 0x210000u);
    CHECK_EQ(core.GetPpu().CgramColor(8), 0x002100u);
    CHECK_EQ(bus.IoByte(0x4200), 0);
    CHECK_EQ(core.HasCartridge(), 1);
    CHECK_EQ(sram[0], 0x5A);
}

bool BlankStripDrawn(SnesCore& core) {
    const uint32_t* fb = core.GetFramebuffer();
    for (int y = 0; y < 26; ++y)
        for (int x = 0; x < 256; ++x)
            if (fb[y * 256 + x] == 0xFFD040) return true;
    return false;
}

// The machine state has to carry the APU: a load used to keep WRAM and the
// 65816 registers only, so the music came back with stale sample data.
void TestStateKeepsApu() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    // Reset vector -> $8000, then WAI so the frame ends quickly.
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    rom[0x7FFE] = 0x00;
    rom[0x7FFF] = 0x80;
    rom[0] = 0xCB;  // WAI

    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    core.RunFrame();
    Apu& apu = core.GetApuMutable();
    apu.spc.aram[0x0123] = 0x5A;
    apu.spc.aram[0x4567] = 0xA5;
    apu.dsp.Write(0x0C, 0x33);
    const uint16_t savedPc = apu.spc.pc;

    std::vector<uint8_t> state;
    core.SerializeState(state);
    const size_t withApu = state.size();

    apu.spc.aram[0x0123] = 0;
    apu.spc.aram[0x4567] = 0;
    apu.dsp.Write(0x0C, 0x00);
    apu.spc.pc = 0x1234;

    const bool loaded = core.DeserializeState(state.data(), state.size());
    CHECK_EQ(loaded, 1);
    CHECK_EQ(apu.spc.aram[0x0123], 0x5A);
    CHECK_EQ(apu.spc.aram[0x4567], 0xA5);
    CHECK_EQ(apu.dsp.regs[0x0C], 0x33);
    CHECK_EQ(apu.spc.pc, savedPc);

    // A payload without the APU block (an older, shorter state) is refused.
    const bool rejected = core.DeserializeState(state.data(), withApu - 8);
    CHECK_EQ(rejected, 0);
}

// A ROM whose reset code turns on mode 1 with a white 8x8 tile in the top-left
// corner: the frame is not blank, so it can be compared pixel for pixel.
void LoadWhiteTileRom(SnesCore& core, std::vector<uint8_t>& rom, std::vector<uint8_t>& sram) {
    rom.assign(0x8000, 0xEA);
    sram.assign(0x2000, 0);
    const uint8_t code[] = {0xA9, 0x0F, 0x8D, 0x00, 0x21, 0xA9, 0x01, 0x8D, 0x05, 0x21,
                            0xA9, 0x01, 0x8D, 0x0B, 0x21, 0xA9, 0x01, 0x8D, 0x2C, 0x21,
                            0xCB};
    std::memcpy(rom.data(), code, sizeof code);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    rom[0x7FFE] = 0x00;
    rom[0x7FFF] = 0x80;

    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x2107, 0x00);  // BG1SC: tilemap at $0000
    bus.Write(0x2116, 0x00);
    bus.Write(0x2117, 0x00);
    bus.Write(0x2118, 0x00);  // tilemap entry 0: tile 0, palette 0
    bus.Write(0x2119, 0x00);
    bus.Write(0x2116, 0x00);
    bus.Write(0x2117, 0x10);  // tile 0 data at word $1000
    bus.Write(0x2118, 0xFF);  // plane 0: every pixel on
    bus.Write(0x2119, 0x00);
    for (int i = 1; i < 16; ++i) {  // the other planes stay clear
        bus.Write(0x2118, 0x00);
        bus.Write(0x2119, 0x00);
    }
    bus.Write(0x2121, 0x01);  // CGRAM colour 1
    bus.Write(0x2122, 0xFF);
    bus.Write(0x2122, 0x7F);
}

// A loaded state must put the picture back: VRAM, CGRAM, OAM, the PPU registers
// and the frame the state belongs to must be identical after a reload.
void TestStateKeepsPpu() {
    std::vector<uint8_t> rom, sram;
    SnesCore core;
    LoadWhiteTileRom(core, rom, sram);
    Bus& bus = core.GetBusMutable();
    core.RunFrame();
    core.RunFrame();

    const uint32_t* frame = core.GetFramebuffer();
    std::vector<uint32_t> before(frame, frame + SnesCore::WIDTH * SnesCore::HEIGHT);
    int lit = 0;
    for (uint32_t pixel : before) lit += pixel != 0 ? 1 : 0;
    CHECK_EQ(lit > 0, 1);  // the frame is not blank, so comparing it means something

    const uint16_t savedTile = core.GetPpu().vram[0x1000];
    const uint8_t savedColour = core.GetPpu().cgram[3];
    std::vector<uint8_t> state;
    core.SerializeState(state);

    // Scramble every table through the ports, the way a bare load leaves them.
    bus.Write(0x2116, 0x00);
    bus.Write(0x2117, 0x10);
    bus.Write(0x2118, 0x00);
    bus.Write(0x2119, 0x00);
    bus.Write(0x2121, 0x01);
    bus.Write(0x2122, 0x00);
    bus.Write(0x2122, 0x00);
    bus.Write(0x2105, 0x00);
    core.RunFrame();

    const bool loaded = core.DeserializeState(state.data(), state.size());
    CHECK_EQ(loaded, 1);
    CHECK_EQ(core.GetPpu().vram[0x1000], savedTile);
    CHECK_EQ(core.GetPpu().cgram[3], savedColour);
    CHECK_EQ(core.GetPpu().regs[0x05], 0x01);

    core.RunFrame();
    const uint32_t* after = core.GetFramebuffer();
    bool same = true;
    for (size_t i = 0; i < before.size() && same; ++i) same = after[i] == before[i];
    CHECK_EQ(same, 1);
}

// A skipped frame has to keep the picture: the machine runs, the frontend is
// not asked to redraw, and nothing wipes the buffer.
void TestSkippedFrameKeepsPicture() {
    std::vector<uint8_t> rom, sram;
    SnesCore core;
    LoadWhiteTileRom(core, rom, sram);
    core.RunFrame();
    core.RunFrame();

    const uint32_t* frame = core.GetFramebuffer();
    std::vector<uint32_t> before(frame, frame + SnesCore::WIDTH * SnesCore::HEIGHT);
    const uint64_t apuBefore = core.GetApu().spc.instructions;
    const uint32_t frameBefore = core.GetFrameCounter();

    core.RunFrame(false);

    const uint32_t* after = core.GetFramebuffer();
    bool same = true;
    for (size_t i = 0; i < before.size() && same; ++i) same = after[i] == before[i];
    CHECK_EQ(same, 1);
    CHECK_EQ(core.GetFrameCounter(), frameBefore + 1);
    CHECK_EQ(core.GetApu().spc.instructions > apuBefore, 1);  // the machine ran
}

// A golden hash of the same synthetic frame: any accidental change in the PPU
// pipeline moves it, so the renderer has a canary that does not need a ROM.
void TestGoldenFrameHash() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    const uint8_t code[] = {0xA9, 0x0F, 0x8D, 0x00, 0x21, 0xA9, 0x01, 0x8D, 0x05, 0x21,
                            0xA9, 0x01, 0x8D, 0x0B, 0x21, 0xA9, 0x03, 0x8D, 0x2C, 0x21,
                            0xCB};
    std::memcpy(rom.data(), code, sizeof code);
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    rom[0x7FFE] = 0x00;
    rom[0x7FFF] = 0x80;

    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x2107, 0x00);
    bus.Write(0x2116, 0x00);
    bus.Write(0x2117, 0x00);
    bus.Write(0x2118, 0x00);
    bus.Write(0x2119, 0x00);
    bus.Write(0x2116, 0x00);
    bus.Write(0x2117, 0x10);
    for (int i = 0; i < 8; ++i) {
        bus.Write(0x2118, uint8_t(0xF0 | i));  // a wedge so the tile is not uniform
        bus.Write(0x2119, uint8_t(0x0F));
    }
    for (int i = 0; i < 8; ++i) {
        bus.Write(0x2118, 0x00);
        bus.Write(0x2119, 0x00);
    }
    for (int i = 1; i < 16; ++i) {
        bus.Write(0x2121, uint8_t(i));
        bus.Write(0x2122, uint8_t(i * 0x0A));
        bus.Write(0x2122, uint8_t(i * 0x07));
    }
    core.RunFrame();
    core.RunFrame();
    const uint32_t* frame = core.GetFramebuffer();
    uint64_t hash = 1469598103934665603ull;  // FNV-1a
    for (int i = 0; i < SnesCore::WIDTH * SnesCore::HEIGHT; ++i) {
        hash ^= frame[i] & 0xFFFFFFu;
        hash *= 1099511628211ull;
    }
    // Recorded once from a known-good build; a mismatch means the picture
    // changed, which is exactly what this canary is for.
    const uint64_t golden = 0x5d9f4d6acb63ec03ull;
    if (hash != golden) std::printf("golden frame hash: %016llx (want %016llx)\n",
                                    (unsigned long long)hash, (unsigned long long)golden);
    CHECK_EQ(hash == golden, 1);
}

// The region byte decides the frame geometry: PAL carts run 312 lines at 50 Hz
// with the full 239 visible, NTSC ones 262 lines at 60.0988 Hz with 224.
void TestRegionDecidesFrameGeometry() {
    std::vector<uint8_t> rom(0x8000, 0x00);
    const char title[] = "REGION TEST";
    std::memcpy(rom.data(), title, sizeof title - 1);
    rom[0x7FD5] = 0x20;  // fast ROM
    rom[0x7FD6] = 0x02;  // LoROM
    rom[0x7FD7] = 0x09;
    rom[0x7FD9] = 0x02;  // Europe: PAL
    rom[0x7FFC] = 0x00;
    rom[0x7FFD] = 0x80;
    const char* path = "/tmp/snes_region_probe.sfc";
    std::FILE* out = std::fopen(path, "wb");
    std::fwrite(rom.data(), 1, rom.size(), out);
    std::fclose(out);

    std::string error;
    Cartridge cart;
    CHECK_EQ(cart.Load(path, &error), 1);
    CHECK_EQ(cart.IsPal(), 1);
    CHECK_EQ(cart.Mapping() == "LoROM", 1);
    CHECK_EQ(cart.HasSram(), 0);  // RAM size byte 0: no battery in the cart

    // The battery size comes from the header, not from the ROM length.
    rom[0x7FD8] = 0x03;  // 1 << (3 + 10) = 8 KiB
    out = std::fopen(path, "wb");
    std::fwrite(rom.data(), 1, rom.size(), out);
    std::fclose(out);
    Cartridge withSave;
    CHECK_EQ(withSave.Load(path, &error), 1);
    CHECK_EQ(withSave.SramBytes(), 8192);
    CHECK_EQ(withSave.HasSram(), 1);

    rom[0x7FD9] = 0x01;  // USA: NTSC
    out = std::fopen(path, "wb");
    std::fwrite(rom.data(), 1, rom.size(), out);
    std::fclose(out);
    Cartridge ntsc;
    CHECK_EQ(ntsc.Load(path, &error), 1);
    CHECK_EQ(ntsc.IsPal(), 0);
    std::remove(path);

    // A PAL core must spend a PAL frame's worth of cycles in one frame.
    rom[0x7FD9] = 0x0D;  // Korea: also PAL
    rom[0x8000] = 0xCB;  // WAI
    SnesCore palCore;
    std::vector<uint8_t> sram(0x2000, 0);
    palCore.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram, false, true);
    CHECK_EQ(palCore.IsPal(), 1);
    CHECK_EQ(palCore.Scanlines(), 312);
    CHECK_EQ(palCore.CpuCyclesPerFrame(), 70928);
    CHECK_EQ(palCore.GetPpu().ActiveHeight(), 239);
    const uint64_t before = palCore.GetCpu().TotalCycles();
    palCore.RunFrame();
    // The frame is 70,928 cycles long, but the PPU takes 40 master clocks of
    // every scanline for the WRAM refresh, so the CPU only gets the rest.
    const int palRefresh = palCore.Scanlines() * SnesCore::kRefreshDotsPerLine / 6;
    const int spent = int(palCore.GetCpu().TotalCycles() - before);
    CHECK_EQ(spent > 70928 - palRefresh - 10 && spent < 70928 - palRefresh + 10, 1);

    SnesCore ntscCore;
    ntscCore.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram, false, false);
    CHECK_EQ(ntscCore.IsPal(), 0);
    CHECK_EQ(ntscCore.Scanlines(), 262);
    CHECK_EQ(ntscCore.GetPpu().ActiveHeight(), 224);
    const uint64_t ntscBefore = ntscCore.GetCpu().TotalCycles();
    ntscCore.RunFrame();
    const int ntscRefresh = ntscCore.Scanlines() * SnesCore::kRefreshDotsPerLine / 6;
    const int ntscSpent = int(ntscCore.GetCpu().TotalCycles() - ntscBefore);
    CHECK_EQ(ntscSpent > 59561 - ntscRefresh - 10 && ntscSpent < 59561 - ntscRefresh + 10, 1);
}

void TestBlankStripHiddenWhenFrameWasDrawn() {
    // Final Fantasy Mystic Quest blanks the screen for the last visible lines
    // and turns it back on during vblank. By the end of the frame INIDISP is
    // blank again, but the picture is already in the framebuffer, so the
    // diagnostic strip must not paint over it.
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    rom[0x1000] = 0x7F;  // 127 lines, repeated data, INIDISP = $0F
    rom[0x1001] = 0x0F;
    rom[0x1002] = 0x59;  // 89 lines
    rom[0x1003] = 0x0F;
    rom[0x1004] = 0x08;  // 8 lines in forced blank
    rom[0x1005] = 0x80;
    rom[0x1006] = 0x00;  // end of table

    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    Bus& bus = core.GetBusMutable();
    bus.Write(0x4300, 0x00);
    bus.Write(0x4301, 0x00);  // INIDISP
    bus.Write(0x4302, 0x00);  // table at $009000
    bus.Write(0x4303, 0x90);
    bus.Write(0x4304, 0x00);
    bus.Write(0x420C, 0x01);  // HDMA channel 0
    core.RunFrame();
    CHECK_EQ(core.GetPpu().Inidisp(), 0x80);
    CHECK_EQ(BlankStripDrawn(core), 0);
}

void TestBlankStripShownWhenScreenStaysBlank() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    core.GetBusMutable().Write(0x2100, 0x80);
    core.RunFrame();
    CHECK_EQ(BlankStripDrawn(core), 1);
}
}  // namespace

int main() {
    TestDmaTransferModes();
    TestWramDma();
    TestDmaReadsTheBBus();
    TestDmaBackwardsAddress();
    TestDmaUsesTheSourceBank();
    TestDmaIgnoresIoAddresses();
    TestMachineReset();
    TestStateKeepsApu();
    TestStateKeepsPpu();
    TestGoldenFrameHash();
    TestRegionDecidesFrameGeometry();
    TestSkippedFrameKeepsPicture();
    TestHdmaDirect();
    TestHdmaMode2WritesSameRegister();
    TestHdmaIndirect();
    TestHdmaIndirectAdvancesData();
    TestHdmaRepeat();
    TestHdmaPerLineData();
    TestHblankFlag();
    TestIrqHandler();
    TestIrqHandlerInVblank();
    TestIrqEnableBits();
    TestHirqTarget();
    TestPairMode();
    TestDmaBlocksTheCpu();
    TestVramUpload();
    TestCgramUpload();
    TestBlankStripHiddenWhenFrameWasDrawn();
    TestBlankStripShownWhenScreenStaysBlank();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
