// Host tests for the APU boot link: the real IPL handshake, the upload path and
// a few SPC700 instruction cases. No Windows needed.
#include <cstdio>
#include "apu.h"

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

// Runs the APU until a port reads the wanted value, or the budget runs out.
bool RunUntilPort(Apu& apu, int port, uint8_t want, int budget = 2000000) {
    for (int i = 0; i < budget; ++i) {
        if (apu.ReadPort(port) == want) return true;
        apu.Run(2);
    }
    return false;
}

// Runs the APU until the IPL has announced $BBAA on both ports.
bool RunUntilIplAnnounce(Apu& apu) {
    for (int i = 0; i < 2000000; ++i) {
        if (apu.ReadPort(0) == 0xAA && apu.ReadPort(1) == 0xBB) return true;
        apu.Run(2);
    }
    return false;
}

// What a game does at boot: wait for $BBAA, hand over an address, then a
// program. The SPC700 starts at the IPL entry on reset and only announces
// $BBAA after its RAM-clear loop, so a real game first spins until it appears.
void Upload(Apu& apu, uint16_t address, const uint8_t* code, int size, uint16_t entry) {
    CHECK_EQ(RunUntilIplAnnounce(apu), true);  // IPL boots a while after reset
    apu.WritePort(2, uint8_t(address));
    apu.WritePort(3, uint8_t(address >> 8));
    apu.WritePort(1, 0xCC);
    apu.WritePort(0, 0xCC);
    for (int i = 0; i < 40000 && apu.ReadPort(0) != 0xCC; ++i) apu.Run(2);
    CHECK_EQ(apu.ReadPort(0), 0xCC);
    for (int i = 0; i < size; ++i) {
        apu.WritePort(1, code[i]);
        apu.WritePort(0, uint8_t(i));
        const bool echoed = RunUntilPort(apu, 0, uint8_t(i));  // IPL echoes the counter
        Report(echoed, "transfer counter echoed", __LINE__, apu.ReadPort(0), uint8_t(i));
        apu.Run(8);  // the port is echoed one instruction before the store
        Report(apu.spc.aram[address + i] == code[i], "byte in ARAM", __LINE__,
               apu.spc.aram[address + i], code[i]);
    }
    apu.WritePort(2, uint8_t(entry));
    apu.WritePort(3, uint8_t(entry >> 8));
    apu.WritePort(1, 0x00);
    apu.WritePort(0, uint8_t(size + 2));
    for (int i = 0; i < 40000 && apu.ReadPort(0) != uint8_t(size + 2); ++i) apu.Run(2);
    CHECK_EQ(apu.ReadPort(0), uint8_t(size + 2));
}

void TestIplAnnounces() {
    Apu apu;
    apu.Reset();
    // The IPL is NOT pre-booted: the SPC700 starts at its reset vector and only
    // announces $BBAA after clearing ARAM (~720 cycles). Real hardware behaves
    // the same way, so the S-CPU's first poll sees 00, not $BBAA.
    CHECK_EQ(apu.ReadPort(0), 0x00);
    CHECK_EQ(apu.ReadPort(1), 0x00);
    CHECK_EQ(RunUntilIplAnnounce(apu), true);
    CHECK_EQ(apu.Ready(), 0);
}

void TestUploadAndRun() {
    Apu apu;
    apu.Reset();
    // MOV A,#$5A ; MOV $F4,A ; MOV $F5,#$A5 ; BRA -2
    const uint8_t program[] = {0xE8, 0x5A, 0xC4, 0xF4, 0x8F, 0xA5, 0xF5, 0x8F, 0x00, 0xF1, 0x2F, 0xFE};
    Upload(apu, 0x0300, program, sizeof program, 0x0300);
    for (int i = 0; i < int(sizeof program); ++i) CHECK_EQ(apu.spc.aram[0x0300 + i], program[i]);
    for (int i = 0; i < 2000 && apu.ReadPort(0) != 0x5A; ++i) apu.Run(2);
    apu.Run(32);  // let the driver finish its first instructions
    CHECK_EQ(apu.ReadPort(0), 0x5A);
    CHECK_EQ(apu.ReadPort(1), 0xA5);
    CHECK_EQ(apu.Ready(), 1);
}

void TestPortLatch() {
    Apu apu;
    apu.Reset();
    apu.ReadPort(0);
    for (int i = 0; i < 4; ++i) apu.WritePort(i, uint8_t(0x40 + i));
    for (int i = 0; i < 4; ++i) CHECK_EQ(apu.spc.cpuToApu[i], 0x40 + i);
}

void TestInstructions() {
    Spc700 spc;
    spc.Reset();
    // MOV A,#$12 ; ADC A,#$34 ; P is 0 at reset with C=0.
    spc.aram[0x0200] = 0xE8; spc.aram[0x0201] = 0x12;
    spc.aram[0x0202] = 0x88; spc.aram[0x0203] = 0x34;  // 0x88 = ADC A,#imm
    spc.pc = 0x0200;
    spc.Step();
    CHECK_EQ(spc.a, 0x12);
    spc.Step();
    CHECK_EQ(spc.a, 0x46);
    CHECK_EQ(spc.psw & 0x01, 0);  // no carry
    CHECK_EQ(spc.psw & 0x08, 0);  // no half carry

    // MOV dp,#imm ; MOV dp,#imm ; INCW dp
    spc.aram[0x0204] = 0x8F; spc.aram[0x0205] = 0xFF; spc.aram[0x0206] = 0x10;
    spc.aram[0x0207] = 0x8F; spc.aram[0x0208] = 0xFF; spc.aram[0x0209] = 0x11;
    spc.aram[0x020A] = 0x3A; spc.aram[0x020B] = 0x10;  // INCW $10
    spc.pc = 0x0204;
    spc.Step();
    spc.Step();
    spc.Step();
    CHECK_EQ(spc.aram[0x10], 0x00);
    CHECK_EQ(spc.aram[0x11], 0x00);
    CHECK_EQ(spc.psw & 0x02, 0x02);  // Z set by INCW wrapping

    // DAA after 0x99 with H set gives 0x9F, N set.
    spc.a = 0x99;
    spc.psw = 0x0A;  // H and Z
    spc.aram[0x0210] = 0xDF;  // DAA
    spc.pc = 0x0210;
    spc.Step();
    CHECK_EQ(spc.a, 0x9F);
    CHECK_EQ(spc.psw & 0x80, 0x80);
}
void TestRunClocksRequestedRate() {
    Apu apu;
    apu.Reset();
    const uint64_t before = apu.spc.cycles;
    for (int i = 0; i < 1000; ++i) apu.Run(1);
    const uint64_t delta = apu.spc.cycles - before;
    // The carry absorbs instruction overshoot: 1000 requested APU cycles stay
    // within one SPC instruction instead of growing to ~3250.
    CHECK_EQ(delta >= 1000 && delta <= 1008, true);

    Apu dsp;
    dsp.Reset();
    dsp.Run(32000);  // 1.024 MHz / 32 = 32 kHz
    CHECK_EQ(dsp.AvailableSamples() >= 995 && dsp.AvailableSamples() <= 1005, true);
}

void TestTimers() {
    // Timer 0 polled the way Final Fantasy Mystic Quest boots its driver:
    // MOV $FA,#$04 ; MOV $F1,#$01 ; loop: MOV Y,$FD ; BEQ loop
    Spc700 spc;
    spc.Reset();
    const uint8_t program[] = {0x8F, 0x04, 0xFA, 0x8F, 0x01, 0xF1,
                               0xEB, 0xFD, 0xF0, 0xFC};
    std::memcpy(&spc.aram[0x0200], program, sizeof program);
    spc.pc = 0x0200;
    spc.Run(400);  // 4 ticks of 128 cycles: no overflow yet
    CHECK_EQ(spc.y, 0);
    spc.Run(300);
    CHECK_EQ(spc.y, 1);
    // Reading the output register hands the count over once and clears it.
    const uint8_t afterRead = spc.Peek(0x00FD);
    CHECK_EQ(afterRead, 0);

    // Timer 2 ticks every 16 cycles, so three overflows are 48 cycles.
    Spc700 fast;
    fast.Reset();
    fast.pc = 0x03F0;  // zeroed ARAM: a NOP sled
    fast.Poke(0x00FC, 0x01);  // timer 2 target 1
    fast.Poke(0x00F1, 0x04);  // enable timer 2
    fast.Run(48);
    const uint8_t three = fast.Peek(0x00FF);
    CHECK_EQ(three, 3);
    const uint8_t cleared = fast.Peek(0x00FF);
    CHECK_EQ(cleared, 0);
    fast.Run(256);  // 16 more overflows wrap the nibble
    const uint8_t wrapped = fast.Peek(0x00FF);
    CHECK_EQ(wrapped, 0);

    // CONTROL bits 4 and 5 clear the input ports.
    Spc700 ports;
    ports.Reset();
    ports.cpuToApu[0] = 0x42;
    ports.cpuToApu[1] = 0x24;
    ports.Poke(0x00F1, 0x10);
    CHECK_EQ(ports.cpuToApu[0], 0);
    CHECK_EQ(ports.cpuToApu[1], 0);
}

}  // namespace

int main() {
    TestIplAnnounces();
    TestUploadAndRun();
    TestPortLatch();
    TestInstructions();
    TestRunClocksRequestedRate();
    TestTimers();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
