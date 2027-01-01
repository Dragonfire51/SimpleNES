// Host tests for the 65816 core and the address bus. Build and run with
// tests/run_tests.sh (g++, no Windows, no libraries).
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#include "bus.h"
#include "cpu65816.h"

namespace {

int g_failures = 0;
int g_checks = 0;

void Report(bool ok, const char* expression, const char* file, int line, const char* detail) {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    std::printf("FAIL %s:%d  %s%s%s\n", file, line, expression, detail ? "  -> " : "",
                detail ? detail : "");
}

#define CHECK(cond) Report((cond), #cond, __FILE__, __LINE__, nullptr)
#define CHECK_EQ(actual, expected)                                                   \
    do {                                                                             \
        const long long a_ = static_cast<long long>(actual);                         \
        const long long e_ = static_cast<long long>(expected);                       \
        char buffer_[128];                                                           \
        std::snprintf(buffer_, sizeof(buffer_), "%s = 0x%llX, expected 0x%llX",      \
                      #actual, a_, e_);                                              \
        Report(a_ == e_, #actual " == " #expected, __FILE__, __LINE__, buffer_);     \
    } while (0)

// A 32 KiB LoROM image used as the test cartridge: code lives at $8000 and the
// vectors sit at the end of the bank, like a real image.
struct Fixture {
    std::vector<uint8_t> rom = std::vector<uint8_t>(0x8000, 0xEA);
    std::vector<uint8_t> sram = std::vector<uint8_t>(0x2000, 0);
    Bus bus;
    Cpu65816 cpu;

    Fixture() {
        bus.SetCartridge(rom.data(), rom.size(), "LoROM", &sram);
        cpu.Reset(bus);
        cpu.PC = 0x8000;
        cpu.E = true;
        cpu.P = Cpu65816::FlagI | Cpu65816::FlagM | Cpu65816::FlagX;
    }

    void Load(const std::vector<uint8_t>& code) {
        std::fill(rom.begin(), rom.end(), 0xEA);
        std::memcpy(rom.data(), code.data(), code.size());
        Vector(0x7FFA, 0x8000);  // NMI, emulation vector
        Vector(0x7FFC, 0x8000);  // RESET
        Vector(0x7FFE, 0xC000);  // IRQ/BRK, emulation vector
        Vector(0x7FEA, 0xE000);  // NMI, native vector
        Vector(0x7FE6, 0xB000);  // BRK, native vector
        Vector(0x7FEE, 0xD000);  // IRQ, native vector
        Vector(0x7FE4, 0xB000);  // COP, native vector
        Vector(0x7FF4, 0xA000);  // COP, emulation vector
        cpu.PC = 0x8000;
    }

    void Vector(uint16_t offset, uint16_t address) {
        rom[offset] = uint8_t(address);
        rom[offset + 1] = uint8_t(address >> 8);
    }

    int Run(int instructions) {
        int cycles = 0;
        for (int i = 0; i < instructions; ++i) cycles += cpu.Step(bus);
        return cycles;
    }

    // Exact cost of one instruction: the fractional slow-access wait is dropped
    // first so the previous instruction's leftover dots don't leak into it.
    int StepClean() {
        bus.ClearWaitDots();
        return cpu.Step(bus);
    }
};

void TestOpcodeTableCoverage() {
    for (int i = 0; i < 256; ++i) {
        const char* name = cpu65816::kMnemonics[i];
        CHECK(name != nullptr && name[0] != '\0');
        CHECK(static_cast<int>(cpu65816::kOpcodes[i].op) <
              static_cast<int>(cpu65816::Op::Count));
    }
    CHECK_EQ(std::strcmp(cpu65816::kMnemonics[0xEA], "NOP"), 0);
    CHECK_EQ(std::strcmp(cpu65816::kMnemonics[0x54], "MVN"), 0);
    CHECK_EQ(cpu65816::kOpcodes[0xBD].cycles, 4);  // LDA abs,X
    CHECK_EQ(cpu65816::kOpcodes[0x9D].cycles, 5);  // STA abs,X
}

void TestResetVector() {
    Fixture f;
    f.Vector(0x7FFC, 0x8123);
    f.cpu.Reset(f.bus);
    CHECK_EQ(f.cpu.PC, 0x8123);
    CHECK_EQ(f.cpu.E, 1);
    CHECK_EQ(f.cpu.S, 0x01FF);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagM, Cpu65816::FlagM);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagX, Cpu65816::FlagX);
    CHECK_EQ(f.cpu.D, 0);
    CHECK_EQ(f.cpu.PB, 0);
    CHECK_EQ(f.cpu.DB, 0);
}

void TestImmediateWidths() {
    Fixture f;
    f.Load({0x18, 0xFB,             // CLC / XCE -> native mode
            0xA9, 0x12,             // LDA #$12 (8-bit)
            0xA2, 0x34,             // LDX #$34
            0xC2, 0x20,             // REP #$20 -> 16-bit A
            0xA9, 0x78, 0x56,       // LDA #$5678
            0xC2, 0x10,             // REP #$10 -> 16-bit X
            0xA2, 0xBC, 0x9A});     // LDX #$9ABC
    f.Run(8);
    CHECK_EQ(f.cpu.A, 0x5678);
    CHECK_EQ(f.cpu.X, 0x9ABC);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagM, 0);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagX, 0);

    Fixture g;
    g.Load({0x18, 0xFB, 0xC2, 0x20, 0xA9, 0x34, 0x12, 0xE2, 0x20, 0xA9, 0x56});
    g.Run(6);
    CHECK_EQ(g.cpu.A, 0x1256);  // B keeps the high byte in 8-bit mode
}

void TestAbsoluteAndDirectPage() {
    Fixture f;
    f.Load({0xA9, 0xAB,             // LDA #$AB
            0x8D, 0x00, 0x03,       // STA $0300
            0xA9, 0x00,             // LDA #$00
            0xAD, 0x00, 0x03,       // LDA $0300
            0x85, 0x10,             // STA $10
            0xA5, 0x10,             // LDA $10
            0x74, 0x15});           // STZ $15,X (X = 0)
    f.Run(7);
    CHECK_EQ(f.cpu.A, 0xAB);
    CHECK_EQ(f.bus.Wram()[0x300], 0xAB);
    CHECK_EQ(f.bus.Wram()[0x10], 0xAB);
    CHECK_EQ(f.bus.Wram()[0x15], 0x00);
}

void TestDirectPageIndexedUsesWideIndex() {
    Fixture f;
    f.Load({0x18, 0xFB,             // CLC / XCE -> native mode
            0xC2, 0x30,             // REP #$30 -> 16-bit A/X/Y
            0xA2, 0x00, 0x01,       // LDX #$0100
            0xB5, 0xF0});           // LDA $F0,X
    f.cpu.D = 0x1000;
    f.bus.Wram()[0x11F0] = 0x42;
    f.bus.Wram()[0x11F1] = 0x00;
    f.bus.Wram()[0x10F0] = 0x99;
    f.Run(5);
    CHECK_EQ(f.cpu.A, 0x42);

    // In emulation mode with D low byte zero, dp,X wraps inside the page.
    Fixture g;
    g.Load({0xA2, 0x00, 0xB5, 0xF0});  // LDX #$00 / LDA $F0,X
    g.cpu.X = 0x2100;
    g.bus.Wram()[0x00F0] = 0x55;
    g.Run(2);
    CHECK_EQ(g.cpu.A, 0x55);
}

void TestAbsoluteUsesDataBank() {
    Fixture f;
    f.Load({0xAD, 0x40, 0x00});  // LDA $0040
    f.cpu.DB = 0x7F;
    f.bus.Wram()[0x10040] = 0x42;
    f.bus.Wram()[0x00040] = 0x99;
    f.Run(1);
    CHECK_EQ(f.cpu.A, 0x42);
}

void TestIndexedReadPageCrossCycles() {
    Fixture f;
    f.Load({0xBD, 0xFF, 0x04});  // LDA $04FF,X
    f.cpu.X = 0x0001;
    f.cpu.P &= uint8_t(~Cpu65816::FlagX);
    // 4 base + 1 page cross + 1 for the 8-dot ROM/WRAM accesses.
    CHECK_EQ(f.StepClean(), 6);

    Fixture g;
    g.Load({0xBD, 0xFF, 0x04});
    g.cpu.X = 0;
    CHECK_EQ(g.StepClean(), 5);  // 4 base + 1 for the 8-dot accesses, no cross
}

void TestAdcSubFlags() {
    Fixture f;
    f.Load({0x18, 0xA9, 0x7F, 0x69, 0x01});  // CLC / LDA #$7F / ADC #$01
    f.Run(3);
    CHECK_EQ(f.cpu.A, 0x80);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagV, Cpu65816::FlagV);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagN, Cpu65816::FlagN);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagC, 0);

    Fixture g;
    g.Load({0x38, 0xA9, 0x10, 0xE9, 0x20});  // SEC / LDA #$10 / SBC #$20
    g.Run(3);
    CHECK_EQ(g.cpu.A, 0xF0);
    CHECK_EQ(g.cpu.P & Cpu65816::FlagC, 0);

    Fixture h;
    h.Load({0xFB, 0x18, 0xC2, 0x20, 0xA9, 0x34, 0x12, 0x69, 0x11, 0x11});
    h.Run(5);
    CHECK_EQ(h.cpu.A, 0x2345);

    Fixture d;
    d.Load({0xF8, 0x18, 0xA9, 0x19, 0x69, 0x28});  // SED / CLC / LDA #$19 / ADC #$28
    d.Run(4);
    CHECK_EQ(d.cpu.A, 0x47);
}

void TestLogicAndCompare() {
    Fixture f;
    f.Load({0xA9, 0xF0, 0x29, 0x3C, 0xC9, 0x30});  // LDA #$F0 / AND #$3C / CMP #$30
    f.Run(3);
    CHECK_EQ(f.cpu.A, 0x30);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagC, Cpu65816::FlagC);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagZ, Cpu65816::FlagZ);

    Fixture g;
    g.Load({0xA9, 0x10, 0xC9, 0x11});
    g.Run(2);
    CHECK_EQ(g.cpu.P & Cpu65816::FlagC, 0);
    CHECK_EQ(g.cpu.P & Cpu65816::FlagN, Cpu65816::FlagN);
}

void TestBranches() {
    Fixture f;
    f.Load({0xA2, 0x00,             // 8000 LDX #$00
            0xE8,                   // 8002 INX
            0xE0, 0x05,             // 8003 CPX #$05
            0xD0, 0xFB,             // 8005 BNE $8002
            0x80, 0x02,             // 8007 BRA $800B
            0xA9, 0xFF,             // 8009 LDA #$FF (skipped)
            0xA9, 0x42});           // 800B LDA #$42
    f.Run(20);
    CHECK_EQ(f.cpu.X, 5);
    CHECK_EQ(f.cpu.A, 0x42);
}

void TestSubroutines() {
    Fixture j;
    j.Load({0x20, 0x0A, 0x80,       // 8000 JSR $800A
            0xA9, 0x11,             // 8003 LDA #$11
            0x00, 0x00, 0x00, 0x00, 0x00,
            0xA9, 0x22,             // 800A LDA #$22
            0x60});                 // 800C RTS
    j.Run(4);
    CHECK_EQ(j.cpu.A, 0x11);
    CHECK_EQ(j.cpu.S, 0x01FF);

    Fixture k;
    k.rom.resize(0x10000);
    k.bus.SetCartridge(k.rom.data(), k.rom.size(), "LoROM", &k.sram);
    std::fill(k.rom.begin(), k.rom.end(), 0xEA);
    k.rom[0] = 0x22;  // JSL $818000
    k.rom[1] = 0x00;
    k.rom[2] = 0x80;
    k.rom[3] = 0x81;
    k.rom[0x8000] = 0xA9;  // LDA #$33
    k.rom[0x8001] = 0x33;
    k.rom[0x8002] = 0x6B;  // RTL
    k.cpu.PC = 0x8000;
    k.cpu.PB = 0;
    k.cpu.E = false;
    k.Run(3);
    CHECK_EQ(k.cpu.A, 0x33);
    CHECK_EQ(k.cpu.PB, 0x00);
    CHECK_EQ(k.cpu.PC, 0x8004);  // RTL returns to the byte after the JSL
}

void TestStack() {
    Fixture f;
    f.Load({0x18, 0xFB,             // CLC / XCE -> native mode
            0xC2, 0x20,             // REP #$20
            0xA9, 0x34, 0x12,       // LDA #$1234
            0x48,                   // PHA
            0xA9, 0x00, 0x00,       // LDA #$0000
            0x68});                 // PLA
    f.Run(7);
    CHECK_EQ(f.cpu.A, 0x1234);
    CHECK_EQ(f.cpu.S, 0x01FF);

    Fixture g;
    g.Load({0xA2, 0x77, 0xDA});  // LDX #$77 / PHX
    g.Run(2);
    CHECK_EQ(g.cpu.S, 0x01FE);
    CHECK_EQ(g.bus.Wram()[0x1FF], 0x77);

    Fixture h;
    h.cpu.DB = 0x80;
    h.Load({0x18, 0xFB,             // CLC / XCE -> native mode
            0xC2, 0x20,             // REP #$20
            0xA9, 0x00, 0x80,       // LDA #$8000 -> N set
            0x8B,                   // PHB
            0xA9, 0x01, 0x00,       // LDA #$0001 -> N and Z clear
            0xAB});                 // PLB
    h.Run(7);
    CHECK_EQ(h.cpu.DB, 0x80);
    CHECK_EQ(h.cpu.P & Cpu65816::FlagN, Cpu65816::FlagN);  // PLB takes N and Z from the bank
    CHECK_EQ(h.cpu.P & Cpu65816::FlagZ, 0);

    Fixture i;
    i.Load({0x18, 0xFB, 0x8B, 0xAB});  // CLC / XCE, PHB $00, PLB
    i.Run(4);
    CHECK_EQ(i.cpu.DB, 0x00);
    CHECK_EQ(i.cpu.P & Cpu65816::FlagZ, Cpu65816::FlagZ);
}


void TestJumpAndCallUseProgramBank() {
    Fixture f;
    f.cpu.PB = 0x80;
    f.cpu.DB = 0x7E;
    f.Load({0x20, 0x00, 0x90,  // JSR $9000
            0xEA});             // NOP
    f.rom[0x1000] = 0x60;       // RTS at $80:9000 (LoROM bank 80 offset 1000)
    f.Run(2);
    CHECK_EQ(f.cpu.PB, 0x80);
    CHECK_EQ(f.cpu.PC, 0x8003);

    Fixture g;
    g.cpu.PB = 0x80;
    g.cpu.DB = 0x7E;
    g.Load({0x4C, 0x00, 0x90});  // JMP $9000
    g.rom[0x1000] = 0xEA;
    g.Run(1);
    CHECK_EQ(g.cpu.PB, 0x80);
    CHECK_EQ(g.cpu.PC, 0x9000);
}

void TestIndirect() {
    Fixture f;
    f.Load({0xA9, 0x99,             // LDA #$99
            0x8D, 0x04, 0x03,       // STA $0304
            0xA9, 0x00,             // LDA #$00
            0xA0, 0x04,             // LDY #$04
            0xB1, 0x20});           // LDA ($20),Y
    f.bus.Write(0x20, 0x00);
    f.bus.Write(0x21, 0x03);
    f.Run(5);
    CHECK_EQ(f.cpu.A, 0x99);

    Fixture g;
    g.Load({0x6C, 0x20, 0x80});  // JMP ($8020)
    g.rom[0x20] = 0x00;
    g.rom[0x21] = 0x90;
    g.Run(1);
    CHECK_EQ(g.cpu.PC, 0x9000);

    // JMP (abs) takes its pointer from bank zero, not from the program bank:
    // Doraemon dispatches its state machine through a direct-page pointer
    // while running from the $C0 ROM bank.
    Fixture h;
    h.cpu.PB = 0x80;
    h.bus.Wram()[0x20] = 0x00;
    h.bus.Wram()[0x21] = 0x90;
    h.Load({0x6C, 0x20, 0x00});  // JMP ($0020)
    h.Run(1);
    CHECK_EQ(h.cpu.PC, 0x9000);
    CHECK_EQ(h.cpu.PB, 0x80);
}

void TestDirectPageIndirectUsesDataBank() {
    Fixture f;
    f.cpu.DB = 0x7E;
    f.bus.Wram()[0x20] = 0x00;
    f.bus.Wram()[0x21] = 0x43;
    f.Load({0xA9, 0x34,       // LDA #$34
            0x92, 0x20});     // STA ($20)
    f.Run(2);
    CHECK_EQ(f.bus.Wram()[0x4300], 0x34);
    CHECK_EQ(f.bus.Peek(0x4300), 0x00);
}

void TestIncDecShift() {
    Fixture f;
    f.Load({0x1A, 0x3A, 0x0A});  // INC A / DEC A / ASL A
    f.Run(3);
    CHECK_EQ(f.cpu.A, 0);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagZ, Cpu65816::FlagZ);

    Fixture g;
    g.Load({0xA9, 0xF0, 0x0A});  // LDA #$F0 / ASL A
    g.Run(2);
    CHECK_EQ(g.cpu.A, 0xE0);
    CHECK_EQ(g.cpu.P & Cpu65816::FlagC, Cpu65816::FlagC);

    Fixture h;
    h.Load({0xA9, 0x01, 0x4A});  // LDA #$01 / LSR A
    h.Run(2);
    CHECK_EQ(h.cpu.A, 0x00);
    CHECK_EQ(h.cpu.P & Cpu65816::FlagC, Cpu65816::FlagC);
}

void TestMemoryInc() {
    Fixture f;
    f.bus.Write(0x0300, 0xFF);
    f.Load({0xEE, 0x00, 0x03});  // INC $0300
    f.Run(1);
    CHECK_EQ(f.bus.Peek(0x0300), 0x00);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagZ, Cpu65816::FlagZ);
}

void TestBlockMove() {
    Fixture f;
    f.Load({0x54, 0x7E, 0x7E});  // MVN $7E,$7E
    f.cpu.A = 4;
    f.cpu.X = 0x0100;
    f.cpu.Y = 0x0200;
    for (int i = 0; i < 4; ++i) f.bus.Write(0x7E0100 + i, uint8_t(0xA0 + i));
    f.Run(5);
    for (int i = 0; i < 4; ++i) CHECK_EQ(f.bus.Peek(0x7E0200 + i), 0xA0 + i);
    CHECK_EQ(f.cpu.A, 0xFFFF);
}

void TestBitTsbTrb() {
    Fixture f;
    f.bus.Write(0x0300, 0xF0);
    f.Load({0xA9, 0x0F, 0x0C, 0x00, 0x03});  // LDA #$0F / TSB $0300
    f.Run(2);
    CHECK_EQ(f.bus.Peek(0x0300), 0xFF);

    Fixture g;
    g.bus.Write(0x0300, 0xFF);
    g.Load({0xA9, 0x0F, 0x1C, 0x00, 0x03});  // LDA #$0F / TRB $0300
    g.Run(2);
    CHECK_EQ(g.bus.Peek(0x0300), 0xF0);

    Fixture h;
    h.bus.Write(0x0300, 0xC0);
    h.Load({0xA9, 0x01, 0x2C, 0x00, 0x03});  // LDA #$01 / BIT $0300
    h.Run(2);
    CHECK_EQ(h.cpu.P & Cpu65816::FlagZ, Cpu65816::FlagZ);
    CHECK_EQ(h.cpu.P & Cpu65816::FlagN, Cpu65816::FlagN);
    CHECK_EQ(h.cpu.P & Cpu65816::FlagV, Cpu65816::FlagV);
}

void TestTransfers() {
    Fixture f;
    f.Load({0xA9, 0x80, 0xAA, 0x8A, 0xA8, 0x98, 0xBA});  // TAX / TXA / TAY / TYA / TSX
    f.Run(6);
    CHECK_EQ(f.cpu.Y, 0x80);
    CHECK_EQ(f.cpu.A, 0x80);
    CHECK_EQ(f.cpu.X, 0xFF);
}

void TestXceAndNativeMode() {
    Fixture f;
    f.Load({0x18, 0xFB});  // CLC / XCE
    f.Run(2);
    CHECK_EQ(f.cpu.E, 0);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagC, Cpu65816::FlagC);
    CHECK_EQ(f.cpu.S, 0x01FF);

    Fixture g;
    g.Load({0x38, 0xFB});  // SEC / XCE
    g.cpu.E = false;
    g.Run(2);
    CHECK_EQ(g.cpu.E, 1);
    CHECK_EQ(g.cpu.P & Cpu65816::FlagM, Cpu65816::FlagM);
}

void TestBrkVector() {
    Fixture f;
    f.Load({0x00, 0x00});  // BRK
    f.Run(1);
    CHECK_EQ(f.cpu.PC, 0xC000);
    CHECK_EQ(f.cpu.S, 0x01FC);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagI, Cpu65816::FlagI);

    Fixture g;
    g.Load({0x00, 0x00});
    g.cpu.E = false;
    g.Run(1);
    CHECK_EQ(g.cpu.PC, 0xB000);
    CHECK_EQ(g.cpu.S, 0x01FB);
}

void TestNmi() {
    Fixture f;
    f.Load({0xEA, 0xEA, 0xEA});
    f.cpu.E = false;
    f.cpu.TriggerNmi();
    // 8 base + 2: PB/PC/P pushed to WRAM and the vector read all cost 8 dots.
    CHECK_EQ(f.StepClean(), 10);
    CHECK_EQ(f.cpu.PC, 0xE000);
    CHECK_EQ(f.cpu.PB, 0);
    CHECK_EQ(f.cpu.S, 0x01FB);
}

void TestWaiAndStp() {
    Fixture f;
    f.Load({0xCB});  // WAI
    f.Run(1);
    CHECK_EQ(f.cpu.Waiting(), 1);
    CHECK_EQ(f.cpu.Step(f.bus), 1);

    Fixture g;
    g.Load({0xDB});  // STP
    g.Run(1);
    CHECK_EQ(g.cpu.Stopped(), 1);
    CHECK_EQ(g.cpu.Step(g.bus), 1);

    Fixture h;
    h.Load({0xCB, 0xA9, 0x42});  // WAI; LDA #$42
    h.Run(1);
    CHECK_EQ(h.cpu.Waiting(), 1);
    h.cpu.SetIrqLine(true);  // I is set, so this resumes without vectoring
    CHECK_EQ(h.StepClean(), 2);
    CHECK_EQ(h.cpu.Waiting(), 0);
    CHECK_EQ(h.cpu.PC, 0x8003);
    CHECK_EQ(h.cpu.A, 0x42);
}

void TestBusMapping() {
    std::vector<uint8_t> rom(0x10000);
    for (size_t i = 0; i < rom.size(); ++i) rom[i] = uint8_t(i & 0xFF);
    std::vector<uint8_t> sram(0x2000, 0);

    Bus lo;
    lo.SetCartridge(rom.data(), rom.size(), "LoROM", &sram);
    CHECK_EQ(lo.Peek(0x008000), rom[0x0000]);
    CHECK_EQ(lo.Peek(0x018000), rom[0x8000]);
    CHECK_EQ(lo.Peek(0x00FFFC), rom[0x7FFC]);
    CHECK_EQ(lo.MappingType(), Bus::Mapping::LoRom);

    lo.Write(0x001000, 0x5A);
    CHECK_EQ(lo.Peek(0x001000), 0x5A);
    CHECK_EQ(lo.Peek(0x7E1000), 0x5A);
    lo.Write(0x7E4000, 0x33);
    lo.Write(0x7F4000, 0x77);
    CHECK_EQ(lo.Peek(0x7F4000), 0x77);
    CHECK_EQ(lo.Peek(0x7E4000), 0x33);

    lo.Write(0x700000, 0x12);
    CHECK_EQ(lo.Peek(0x700000), 0x12);
    CHECK_EQ(lo.Peek(0x700001), 0x00);

    lo.Write(0x2105, 0x09);
    CHECK_EQ(lo.IoByte(0x2105), 0x09);
    CHECK_EQ(lo.Peek(0x2105), 0x09);

    Bus hi;
    hi.SetCartridge(rom.data(), rom.size(), "HiROM", &sram);
    CHECK_EQ(hi.Peek(0xC00000), rom[0x0000]);
    CHECK_EQ(hi.Peek(0xC08000), rom[0x8000]);
    CHECK_EQ(hi.MappingType(), Bus::Mapping::HiRom);
}

void TestSerialization() {
    Fixture f;
    f.cpu.A = 0x1234;
    f.cpu.X = 0x5678;
    f.cpu.PC = 0x9ABC;
    f.cpu.S = 0x01F0;
    std::vector<uint8_t> blob;
    f.cpu.Serialize(blob);
    CHECK_EQ(blob.size(), Cpu65816::kSerializedBytes);

    Cpu65816 copy;
    CHECK(copy.Deserialize(blob.data(), blob.size()));
    CHECK_EQ(copy.A, 0x1234);
    CHECK_EQ(copy.X, 0x5678);
    CHECK_EQ(copy.PC, 0x9ABC);
    CHECK_EQ(copy.S, 0x01F0);
    CHECK_EQ(copy.E, 1);
}

void TestEightBitCompareUsesLowByte() {
    Fixture f;
    // Native mode (XCE) lets REP/SEP pick 16/8-bit; A = $FF05, CMP #$0A must
    // compare $05 (carry clear), not $FF05.
    f.Load({0x18, 0xFB, 0xC2, 0x20, 0xA9, 0x05, 0xFF, 0xE2, 0x20, 0xC9, 0x0A});
    f.Run(6);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagC, 0);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagZ, 0);
    CHECK_EQ(f.cpu.A, 0xFF05);

    // Equal low bytes still set Z and C, even with a non-zero B.
    f.Load({0x18, 0xFB, 0xC2, 0x20, 0xA9, 0x0A, 0xFF, 0xE2, 0x20, 0xC9, 0x0A});
    f.Run(6);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagC, Cpu65816::FlagC);
    CHECK_EQ(f.cpu.P & Cpu65816::FlagZ, Cpu65816::FlagZ);
}

// The 65816 clears the high bytes of X/Y when the index size flag goes 8-bit
// (SEP #$10, or PLP/RTI restoring an 8-bit X flag), and leaves them alone when
// it goes 16-bit. Without this, code that does LDX #$xxxx / SEP #$10 / JMP (abs,X)
// indexes the wrong table row when A's B-byte is non-zero at TAX.
void TestSepClearsIndexHighBytes() {
    {
        // SEP #$10 (native): X/Y drop to 8-bit and their high bytes vanish.
        Fixture f;
        f.cpu.E = false;
        f.cpu.P = 0x20;  // 16-bit M and X
        f.cpu.X = 0x1234;
        f.cpu.Y = 0x5678;
        f.Load({0xE2, 0x10});  // SEP #$10
        f.Run(1);
        CHECK_EQ(f.cpu.X, 0x0034);
        CHECK_EQ(f.cpu.Y, 0x0078);
        CHECK(f.cpu.P & Cpu65816::FlagX);
    }
    {
        // REP #$10 goes back to 16-bit X but leaves the current value alone.
        Fixture f;
        f.cpu.E = false;
        f.cpu.P = 0x30;  // M and X set (8-bit registers)
        f.cpu.X = 0x00AB;
        f.cpu.Y = 0x0009;
        f.Load({0xC2, 0x10});  // REP #$10
        f.Run(1);
        CHECK_EQ(f.cpu.X, 0x00AB);
        CHECK_EQ(f.cpu.Y, 0x0009);
        CHECK(!(f.cpu.P & Cpu65816::FlagX));
    }
    {
        // PLP restoring an 8-bit X flag clears the high bytes too.
        Fixture f;
        f.cpu.E = false;
        f.cpu.P = 0x30;  // M and X set (8-bit registers)
        f.cpu.X = 0x1234;
        f.cpu.Y = 0x5678;
        f.Load({0x08,              // PHP            pushes P ($30, X set)
                0xC2, 0x30,        // REP #$30       (16-bit registers)
                0xA2, 0x34, 0x12,  // LDX #$1234
                0xA0, 0x78, 0x56,  // LDY #$5678
                0x28});            // PLP            restores X set -> high bytes cleared
        f.Run(6);
        CHECK_EQ(f.cpu.X, 0x0034);
        CHECK_EQ(f.cpu.Y, 0x0078);
    }
}

// (d,S),Y reads a 16-bit pointer off the stack, adds Y and accesses the data
// bank. FFMQ's far-call trampoline at $00:97BE dispatches through the table
// at $02:EF0E this way; treating the mode as plain stack-relative + Y read the
// wrong word and sent the call to a BRK guard.
void TestStackRelativeIndirectIndexed() {
    Fixture f;
    f.cpu.E = false;
    f.cpu.P = 0x00;  // 16-bit A and X/Y
    f.cpu.S = 0x1F00;
    f.cpu.D = 0x0000;
    f.cpu.DB = 0x7E;
    f.cpu.Y = 0x0010;
    f.bus.Wram()[0x1F04] = 0x00;  // pointer at (S + $04)
    f.bus.Wram()[0x1F05] = 0x21;  // -> $2110
    f.bus.Wram()[0x2110] = 0xEF;
    f.bus.Wram()[0x2111] = 0xBE;
    f.bus.Wram()[0x1F14] = 0xAA;  // what the old buggy mode read
    f.Load({0xB3, 0x04});         // LDA ($04,S),Y
    f.Run(1);
    CHECK_EQ(f.cpu.A, 0xBEEF);

    // 8-bit accumulator variant: same pointer, low byte only.
    Fixture g;
    g.cpu.E = false;
    g.cpu.P = 0x20;  // 8-bit A
    g.cpu.S = 0x1F00;
    g.cpu.DB = 0x7E;
    g.cpu.Y = 0x0000;
    g.bus.Wram()[0x1F04] = 0x00;
    g.bus.Wram()[0x1F05] = 0x21;
    g.bus.Wram()[0x2100] = 0x5A;
    g.Load({0xB3, 0x04});  // LDA ($04,S),Y
    g.Run(1);
    CHECK_EQ(g.cpu.A & 0xFF, 0x5A);

    // STA (d,S),Y writes through the pointer as well.
    Fixture h;
    h.cpu.E = false;
    h.cpu.P = 0x00;
    h.cpu.S = 0x1F00;
    h.cpu.DB = 0x7E;
    h.cpu.Y = 0x0010;
    h.cpu.A = 0x1234;
    h.bus.Wram()[0x1F04] = 0x00;
    h.bus.Wram()[0x1F05] = 0x21;
    h.Load({0x93, 0x04});  // STA ($04,S),Y
    h.Run(1);
    CHECK_EQ(h.bus.Wram()[0x2110], 0x34);
    CHECK_EQ(h.bus.Wram()[0x2111], 0x12);
}

// A 16-bit push or pull pays the internal cycle the transfer needs on top of
// the extra stack access, so PHA/PHX are 3 cycles with an 8-bit register and 5
// with a 16-bit one, PLA/PLX 4 and 6 (65816 datasheet, "add 1 cycle if m=0").
// Feda's boot delay loop is six PHX/PLX pairs of 16 bits, which is where a
// missing cycle here showed up as the intro running fifteen frames ahead.
void TestPushPullWidthCycles() {
    Fixture pha8;
    pha8.Load({0x48});
    pha8.cpu.P |= Cpu65816::FlagM;
    CHECK_EQ(pha8.StepClean(), 3);

    Fixture pha16;
    pha16.Load({0x48});
    pha16.cpu.P &= uint8_t(~Cpu65816::FlagM);
    CHECK_EQ(pha16.StepClean(), 5);

    Fixture phx8;
    phx8.Load({0xDA});
    phx8.cpu.P |= Cpu65816::FlagX;
    CHECK_EQ(phx8.StepClean(), 3);

    Fixture phx16;
    phx16.Load({0xDA});
    phx16.cpu.P &= uint8_t(~Cpu65816::FlagX);
    CHECK_EQ(phx16.StepClean(), 5);

    Fixture pla8;
    pla8.Load({0x68});
    pla8.cpu.P |= Cpu65816::FlagM;
    CHECK_EQ(pla8.StepClean(), 4);

    Fixture pla16;
    pla16.Load({0x68});
    pla16.cpu.P &= uint8_t(~Cpu65816::FlagM);
    CHECK_EQ(pla16.StepClean(), 6);

    Fixture plx8;
    plx8.Load({0xFA});
    plx8.cpu.P |= Cpu65816::FlagX;
    CHECK_EQ(plx8.StepClean(), 4);

    Fixture plx16;
    plx16.Load({0xFA});
    plx16.cpu.P &= uint8_t(~Cpu65816::FlagX);
    CHECK_EQ(plx16.StepClean(), 6);
}

// The same rule reaches every memory operand, not just the stack: the 8-bit
// count in the opcode table is one bus access short when the register is 16
// bits wide. Loads, stores and compares pay one cycle, read-modify-write pays
// two because the high byte is read and written again, and the accumulator
// forms pay nothing (65816 datasheet, "add 1 cycle if m=0", "add 2 cycles if
// m=0 (NOT the implied ones)", "add 1 cycle if x=0"). The fixture runs from a
// slow cartridge, so every case carries the 8-dot fetch penalty on top: the
// delta between the two widths is the number to read. UMK3 clears VRAM with
// 131072 iterations of `STA $2118/DEY/BNE` and took 21 frames to reach the end
// of it against the reference's 24 until the store was charged its fifth cycle.
void TestWideOperandCycles() {
    Fixture sta8;
    sta8.Load({0x8D, 0x00, 0x03});  // STA $0300
    CHECK_EQ(sta8.StepClean(), 5);  // 4 base + 1 slow

    Fixture sta16;
    sta16.Load({0x8D, 0x00, 0x03});
    sta16.cpu.P &= uint8_t(~Cpu65816::FlagM);
    CHECK_EQ(sta16.StepClean(), 6);  // +1 for the high byte

    Fixture lda8;
    lda8.Load({0xAD, 0x00, 0x03});  // LDA $0300
    CHECK_EQ(lda8.StepClean(), 5);

    Fixture lda16;
    lda16.Load({0xAD, 0x00, 0x03});
    lda16.cpu.P &= uint8_t(~Cpu65816::FlagM);
    CHECK_EQ(lda16.StepClean(), 6);

    Fixture ldaImm8;
    ldaImm8.Load({0xA9, 0x34});  // LDA #$34
    CHECK_EQ(ldaImm8.StepClean(), 2);

    Fixture ldaImm16;
    ldaImm16.Load({0xA9, 0x34, 0x12});  // LDA #$1234
    ldaImm16.cpu.P &= uint8_t(~Cpu65816::FlagM);
    CHECK_EQ(ldaImm16.StepClean(), 4);  // 3 base + 1 slow

    Fixture inc8;
    inc8.Load({0xEE, 0x00, 0x03});  // INC $0300
    CHECK_EQ(inc8.StepClean(), 7);

    Fixture inc16;
    inc16.Load({0xEE, 0x00, 0x03});
    inc16.cpu.P &= uint8_t(~Cpu65816::FlagM);
    CHECK_EQ(inc16.StepClean(), 10);  // +2 for the word, and its two extra accesses

    Fixture aslA16;
    aslA16.Load({0x0A});  // ASL A: no memory access, no penalty
    aslA16.cpu.P &= uint8_t(~Cpu65816::FlagM);
    CHECK_EQ(aslA16.StepClean(), 2);

    Fixture ldx8;
    ldx8.Load({0xAE, 0x00, 0x03});  // LDX $0300
    CHECK_EQ(ldx8.StepClean(), 5);

    Fixture ldx16;
    ldx16.Load({0xAE, 0x00, 0x03});
    ldx16.cpu.P &= uint8_t(~Cpu65816::FlagX);
    CHECK_EQ(ldx16.StepClean(), 6);  // +1 for the high byte

    Fixture ldaDp8;
    ldaDp8.Load({0xA5, 0x10});  // LDA $10
    CHECK_EQ(ldaDp8.StepClean(), 4);

    Fixture ldaDp16;
    ldaDp16.Load({0xA5, 0x10});
    ldaDp16.cpu.P &= uint8_t(~Cpu65816::FlagM);
    CHECK_EQ(ldaDp16.StepClean(), 5);
}

}  // namespace

int main() {
    TestOpcodeTableCoverage();
    TestResetVector();
    TestImmediateWidths();
    TestAbsoluteAndDirectPage();
    TestDirectPageIndexedUsesWideIndex();
    TestAbsoluteUsesDataBank();
    TestIndexedReadPageCrossCycles();
    TestPushPullWidthCycles();
    TestWideOperandCycles();
    TestAdcSubFlags();
    TestLogicAndCompare();
    TestEightBitCompareUsesLowByte();
    TestSepClearsIndexHighBytes();
    TestStackRelativeIndirectIndexed();
    TestBranches();
    TestSubroutines();
    TestStack();
    TestIndirect();
    TestJumpAndCallUseProgramBank();
    TestDirectPageIndirectUsesDataBank();
    TestIncDecShift();
    TestMemoryInc();
    TestBlockMove();
    TestBitTsbTrb();
    TestTransfers();
    TestXceAndNativeMode();
    TestBrkVector();
    TestNmi();
    TestWaiAndStp();
    TestBusMapping();
    TestSerialization();

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
