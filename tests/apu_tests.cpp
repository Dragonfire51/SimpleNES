// Host tests for the APU boot link: the IPL handshake and the upload path.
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

// Mirrors what a game does at boot: $BBAA, address + $CC, then data blocks.
void TestIplHandshake() {
    Apu apu;
    apu.Reset();
    CHECK_EQ(apu.stage == Apu::Stage::WaitIpl, 1);

    apu.WritePort(0, 0xAA);   // STA $2140 stores the low byte first
    apu.WritePort(1, 0xBB);
    CHECK_EQ(apu.ReadPort(0), 0xAA);
    CHECK_EQ(apu.ReadPort(1), 0xBB);
    CHECK_EQ(apu.stage == Apu::Stage::WaitAddress, 1);

    apu.WritePort(2, 0x00);
    apu.WritePort(3, 0x02);
    apu.WritePort(1, 0xCC);
    CHECK_EQ(apu.ReadPort(1), 0xCC);

    const uint8_t program[3] = {0xCD, 0xEF, 0x12};
    for (int i = 0; i < 3; ++i) {
        apu.WritePort(1, program[i]);        // $2141: data byte
        apu.WritePort(0, uint8_t(i + 1));    // $2140: byte counter
        CHECK_EQ(apu.ReadPort(0), i + 1);    // the IPL echoes the counter
    }
    CHECK_EQ(apu.aram[0x0200], 0xCD);
    CHECK_EQ(apu.aram[0x0201], 0xEF);
    CHECK_EQ(apu.aram[0x0202], 0x12);
    CHECK_EQ(apu.bytesUploaded, 3);

    apu.WritePort(2, 0x00);   // entry point $0200
    apu.WritePort(3, 0x02);
    apu.WritePort(0, 0x00);   // a zero counter ends the transfer
    CHECK_EQ(apu.Ready(), 1);
    CHECK_EQ(apu.entryPoint, 0x0200);
}

void TestIdlePorts() {
    Apu apu;
    apu.Reset();
    CHECK_EQ(apu.ReadPort(0), 0xAA);  // the IPL announces $BBAA at power-on
    apu.WritePort(0, 0x12);
    CHECK_EQ(apu.ReadPort(0), 0x12);  // after the handshake the port is a latch
}
}  // namespace

int main() {
    TestIplHandshake();
    TestIdlePorts();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
