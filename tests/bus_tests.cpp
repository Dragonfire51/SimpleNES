// Host tests for the joypad registers: $4218 carries A/X/L/R and $4219 the
// B/Y/Select/Start/d-pad group, while $4016 shifts the twelve buttons.
#include <cstdio>
#include <vector>

#include "apu.h"
#include "bus.h"
#include "ppu.h"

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

void TestAutoJoypadRegisters() {
    Bus bus;
    bus.SetButtons(0x8000 | 0x4000 | 0x2000 | 0x1000 |
                   0x0800 | 0x0400 | 0x0200 | 0x0100);
    CHECK_EQ(bus.Peek(0x4218), 0x00);
    CHECK_EQ(bus.Peek(0x4219), 0xFF);

    bus.SetButtons(0x0080 | 0x0040 | 0x0020 | 0x0010);
    CHECK_EQ(bus.Peek(0x4218), 0xF0);
    CHECK_EQ(bus.Peek(0x4219), 0x00);

    bus.SetButtons(0x0080 | 0x0010 | 0x0800 | 0x0100);  // A, R, Up, Right
    CHECK_EQ(bus.Peek(0x4218), 0x90);
    CHECK_EQ(bus.Peek(0x4219), 0x09);
}

// The S-CPU's per-access cost follows bsnes' CPU::read tree, which is the same
// table snes9x uses in memory_speed(): ROM/SRAM 8 dots (6 for FastROM in banks
// $80-$FF once MEMSEL is set), WRAM and its low mirrors 8, the PPU/APU ports and
// the internal CPU registers 6, and only the joypad ports $4016/$4017 pay 12.
void TestAccessDots() {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    std::vector<uint8_t> sram(0x2000, 0);
    Bus slow;
    slow.SetCartridge(rom.data(), rom.size(), "LoROM", &sram, true);
    Bus fast;
    fast.SetCartridge(rom.data(), rom.size(), "LoROM", &sram, false);

    CHECK_EQ(slow.AccessDots(0x008000), 8);   // ROM, slow cart
    CHECK_EQ(fast.AccessDots(0x008000), 8);   // bank $00 keeps 8 even on FastROM
    CHECK_EQ(fast.AccessDots(0x808000), 8);   // FastROM window, MEMSEL still clear
    fast.Write(0x00420D, 0x01);               // MEMSEL
    CHECK_EQ(fast.AccessDots(0x808000), 6);   // FastROM window, MEMSEL set
    CHECK_EQ(slow.AccessDots(0x808000), 8);   // slow cart, same window
    CHECK_EQ(slow.AccessDots(0x000000), 8);   // WRAM mirror
    CHECK_EQ(slow.AccessDots(0x7E0000), 8);   // WRAM
    CHECK_EQ(slow.AccessDots(0x000600), 8);   // SRAM window under $7FFF
    CHECK_EQ(slow.AccessDots(0x002100), 6);   // PPU ports
    CHECK_EQ(slow.AccessDots(0x002140), 6);   // APU ports
    CHECK_EQ(slow.AccessDots(0x004210), 6);   // internal CPU register
    CHECK_EQ(slow.AccessDots(0x004016), 12);  // joypad
}

void TestApuOnlyInIoBanks() {
    Bus bus;
    Apu apu;
    bus.SetApu(&apu);
    bus.Write(0x7E2140, 0x42);  // WRAM, not the APU port
    CHECK_EQ(apu.spc.cpuToApu[0], 0x00);
    CHECK_EQ(bus.Peek(0x7E2140), 0x42);
    bus.Write(0x002140, 0x55);
    CHECK_EQ(apu.spc.cpuToApu[0], 0x55);
    CHECK_EQ(bus.Peek(0x7E2140), 0x42);
    bus.Write(0x802140, 0x66);
    CHECK_EQ(apu.spc.cpuToApu[0], 0x66);
}

void TestPpuCounterRead() {
    Bus bus;
    Ppu ppu;
    bus.m_onIoRead = [&ppu](uint32_t address) { return ppu.Read(address); };
    ppu.SetBeamPosition(0x107, 0xD8);  // H dot 263, line 216

    // $4201 bit 7 gates the latch: until it is set, SLHV does nothing.
    bus.Peek(0x2137);  // SLHV must reach the PPU, not the $4016 case
    CHECK_EQ(bus.Peek(0x213D), 0x00);
    ppu.SetLatchEnable(true);
    bus.Peek(0x2137);
    CHECK_EQ(bus.Peek(0x213D), 0xD8);        // OPVCT low byte
    CHECK_EQ(bus.Peek(0x213D) & 0x01, 0x00);  // high byte: bit 8 clear
    CHECK_EQ(bus.Peek(0x213C), 0x07);        // OPHCT low byte
    CHECK_EQ(bus.Peek(0x213C) & 0x01, 0x01);  // high byte: bit 8 set
    const uint8_t latched = bus.Peek(0x213F);
    CHECK_EQ(latched & 0x40, 0x40);           // a latch happened
    const uint8_t acked = bus.Peek(0x213F);
    CHECK_EQ(acked & 0x40, 0x00);             // and the read cleared it
    CHECK_EQ(bus.Peek(0x213C), 0x07);         // $213F restarted the flip-flops
}

void TestLoRomBanksAbove2Mb() {
    std::vector<uint8_t> rom(0x280000, 0);
    rom[0x200000] = 0x5A;    // bank $C0:$8000
    rom[0x27FFFF] = 0xA5;    // bank $CF:$FFFF
    Bus bus;
    bus.SetCartridge(rom.data(), rom.size(), "LoROM", nullptr);
    CHECK_EQ(bus.Peek(0xC08000), 0x5A);
    CHECK_EQ(bus.Peek(0xCFFFFF), 0xA5);
}

void TestIrqFlagLatchesAfterDisable() {
    Bus bus;
    bus.Write(0x4200, 0x20);
    bus.Write(0x4209, 0xD8);
    bus.Write(0x420A, 0x00);
    bus.SetHvCounters(0, 0xD8);
    bus.CheckIrq();
    CHECK_EQ(bus.IrqAsserted(), 1);
    bus.Write(0x4200, 0x11);
    CHECK_EQ(bus.IrqAsserted(), 1);
    const unsigned timeup = bus.Peek(0x4211);
    CHECK_EQ(timeup & 0x80, 0x80);
    CHECK_EQ(bus.IrqAsserted(), 0);
}

// An instruction moves the beam on every bus access as well as at its end, and
// the IRQ condition is only checked once per instruction, so an HTIME crossing
// can fall between two checks. Mega Man X sets HTIME 96 and one 6-cycle
// instruction stepped 88 -> 99: the crossing was lost, its H-IRQ handler (the
// one that clears the $0BA0 handshake) never ran, and the boot sat in its idle
// loop with CGRAM empty until frame 574 while snes9x had the logo up by 20.
void TestIrqSeesHTimeCrossedBetweenChecks() {
    Bus bus;
    bus.Write(0x4200, 0x10);  // H-IRQ only
    bus.Write(0x4207, 96);
    bus.Write(0x4208, 0x00);
    bus.SetHvCounters(0, 96);
    bus.SetHCounterDots(88 * 4);  // h = 88, below the target
    bus.CheckIrq();
    CHECK_EQ(bus.IrqAsserted(), 0);
    bus.AdvanceCounters(9 * 4);   // a bus access inside the instruction: h = 97
    bus.AdvanceCounters(2 * 4);   // the instruction's own tail: h = 99
    bus.CheckIrq();
    CHECK_EQ(bus.IrqAsserted(), 1);

    // The latch belongs to the line it happened on.
    Bus next;
    next.Write(0x4200, 0x10);
    next.Write(0x4207, 96);
    next.SetHvCounters(0, 96);
    next.SetHCounterDots(97 * 4);  // crossing recorded on this line...
    next.SetHvCounters(0, 97);     // ...must not survive into the next one
    next.SetHCounterDots(4 * 4);
    next.CheckIrq();
    CHECK_EQ(next.IrqAsserted(), 0);
}

// The frontend writes a battery save only when the game changed it, so a write
// has to leave a mark and writing the file has to clear it.
void TestSramDirtyFlag() {
    std::vector<uint8_t> rom(0x8000, 0x00);
    std::vector<uint8_t> sram(0x2000, 0xFF);
    Bus bus;
    bus.SetCartridge(rom.data(), rom.size(), "LoROM", &sram);
    CHECK_EQ(bus.SramDirty(), 0);
    bus.Write(0x700000, 0x42);
    CHECK_EQ(sram[0], 0x42);
    CHECK_EQ(bus.SramDirty(), 1);
    bus.ClearSramDirty();
    CHECK_EQ(bus.SramDirty(), 0);

    std::vector<uint8_t> noSave;
    Bus bare;
    bare.SetCartridge(rom.data(), rom.size(), "LoROM", &noSave);
    bare.Write(0x700000, 0x42);
    CHECK_EQ(bare.SramDirty(), 0);
}

void TestSerialJoypad() {
    Bus bus;
    bus.SetButtons(0x0080 | 0x0010 | 0x0800 | 0x0100);  // A, R, Up, Right
    bus.Write(0x4016, 1);
    bus.Write(0x4016, 0);
    unsigned serial = 0;
    for (int i = 0; i < 12; ++i) serial = (serial << 1) | (bus.Peek(0x4016) & 1);
    CHECK_EQ(serial, 0x099);
}
// The multiply/divide ALU is a shift register clocked by the bus, not an
// instant calculation: the product takes eight cycles, the quotient sixteen,
// RDDIV holds WRMPYB:WRMPYA while a multiply runs, and a write that lands in
// the middle of either operation is dropped.
void TestMultiplyDivideAlu() {
    Bus bus;
    bus.Write(0x4202, 0xA3);            // WRMPYA
    bus.Write(0x4203, 0x81);            // WRMPYB starts the multiply
    CHECK_EQ(bus.Peek(0x4216), 0x00);   // RDMPY is cleared until it completes
    for (int cycle = 0; cycle < 8; ++cycle) bus.Read(0x004210);
    CHECK_EQ(bus.Peek(0x4216), 0x23);   // $A3 * $81 = $5223
    CHECK_EQ(bus.Peek(0x4217), 0x52);
    CHECK_EQ(bus.Peek(0x4214), 0x81);   // RDDIV keeps WRMPYB...
    CHECK_EQ(bus.Peek(0x4215), 0x00);   // ...and the high byte stays clear

    bus.Write(0x4204, 0x59);            // WRDIVL
    bus.Write(0x4205, 0xA3);            // WRDIVH: dividend $A359
    bus.Write(0x4206, 0x81);            // WRDIVB
    CHECK_EQ(bus.Peek(0x4216), 0x59);   // RDMPY holds the dividend meanwhile
    CHECK_EQ(bus.Peek(0x4217), 0xA3);
    for (int cycle = 0; cycle < 16; ++cycle) bus.Read(0x004210);
    CHECK_EQ(bus.Peek(0x4214), 0x44);   // $A359 / $81 = $0144
    CHECK_EQ(bus.Peek(0x4215), 0x01);
    CHECK_EQ(bus.Peek(0x4216), 0x15);   // remainder 21
    CHECK_EQ(bus.Peek(0x4217), 0x00);

    bus.Write(0x4204, 0xFF);
    bus.Write(0x4205, 0xFF);
    bus.Write(0x4206, 0x00);            // divide by zero
    for (int cycle = 0; cycle < 16; ++cycle) bus.Read(0x004210);
    CHECK_EQ(bus.Peek(0x4214), 0xFF);   // quotient saturates to $FFFF
    CHECK_EQ(bus.Peek(0x4215), 0xFF);
    CHECK_EQ(bus.Peek(0x4216), 0xFF);   // and RDMPY keeps the dividend
    CHECK_EQ(bus.Peek(0x4217), 0xFF);

    // A multiply that arrives during the divide is dropped, but it still
    // clears RDMPY (bsnes CPU::writeIO returns after zeroing the product).
    bus.Write(0x4204, 0x59);
    bus.Write(0x4205, 0xA3);
    bus.Write(0x4206, 0x81);
    bus.Write(0x4202, 0xA3);
    bus.Write(0x4203, 0x81);
    CHECK_EQ(bus.Peek(0x4216), 0x00);   // RDMPY is cleared even when dropped
    for (int cycle = 0; cycle < 16; ++cycle) bus.Read(0x004210);
    // The running division keeps shifting from the cleared RDMPY, so its
    // quotient and remainder are garbage from here on; hardware does the same,
    // though not with the same garbage. Only the invariants above are pinned.
    CHECK_EQ(bus.Peek(0x4216), 0x00);
}

// The shift register is clocked by the master clock, so the cycles an
// instruction spends without touching the bus (XBA, PLP, the internal cycle of
// RTS) count too. Mystic Quest divides with two XBA between WRDIVB and RDDIV
// and read half the quotient before the ALU was stepped by instruction length.
void TestAluAdvancesOnInstructionCycles() {
    Bus bus;
    bus.Write(0x4204, 0x97);            // dividend $0297
    bus.Write(0x4205, 0x02);
    bus.Write(0x4206, 0x30);            // divide by $30
    bus.BeginInstruction();
    bus.EndInstruction(4);              // STA $4206
    CHECK_EQ(bus.Peek(0x4214), 0x00);   // four cycles in, still shifting
    bus.BeginInstruction();
    bus.EndInstruction(3);              // XBA
    bus.BeginInstruction();
    bus.EndInstruction(3);              // XBA
    bus.BeginInstruction();
    bus.EndInstruction(4);              // PLP
    bus.BeginInstruction();
    bus.EndInstruction(6);              // RTS
    CHECK_EQ(bus.Peek(0x4214), 0x0D);   // $0297 / $30 = 13
    CHECK_EQ(bus.Peek(0x4215), 0x00);
    CHECK_EQ(bus.Peek(0x4216), 0x27);   // remainder $27
}

}  // namespace

int main() {
    TestAccessDots();
    TestAutoJoypadRegisters();
    TestApuOnlyInIoBanks();
    TestPpuCounterRead();
    TestLoRomBanksAbove2Mb();
    TestIrqFlagLatchesAfterDisable();
    TestIrqSeesHTimeCrossedBetweenChecks();
    TestSramDirtyFlag();
    TestSerialJoypad();
    TestMultiplyDivideAlu();
    TestAluAdvancesOnInstructionCycles();
    if (g_failures) {
        std::printf("%d checks, %d failures\n", g_checks, g_failures);
        return 1;
    }
    std::printf("%d checks, 0 failures\n", g_checks);
    return 0;
}
