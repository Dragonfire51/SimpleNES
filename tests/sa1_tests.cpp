// Host tests for the SA-1 coprocessor: CPU-visible I-RAM, banked BW-RAM,
// ROM mapping and the shared arithmetic registers.
#include <cstdio>
#include <vector>

#include "bus.h"
#include "sa1.h"

namespace {

int g_failures = 0;
int g_checks = 0;

void Report(bool ok, const char* expression, const char* file, int line) {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    std::printf("FAIL %s:%d  %s\n", file, line, expression);
}

#define CHECK(cond) Report((cond), #cond, __FILE__, __LINE__)
#define CHECK_EQ(actual, expected)                                                   \
    do {                                                                             \
        const long long a_ = static_cast<long long>(actual);                         \
        const long long e_ = static_cast<long long>(expected);                       \
        if (a_ != e_)                                                                \
            std::printf("%s = 0x%llX, expected 0x%llX\n", #actual, a_, e_);          \
        Report(a_ == e_, #actual " == " #expected, __FILE__, __LINE__);              \
    } while (0)

struct Fixture {
    std::vector<uint8_t> rom = std::vector<uint8_t>(0x100000, 0);
    std::vector<uint8_t> bwram = std::vector<uint8_t>(0x8000, 0);
    Bus bus;
    Sa1 sa1{bus};

    Fixture() {
        bus.SetCartridge(rom.data(), rom.size(), "LoROM", &bwram);
        sa1.Configure(rom.data(), rom.size(), &bwram);
        bus.m_sa1Read = [this](uint32_t address) { return sa1.ReadSa1(address); };
        bus.m_sa1Write = [this](uint32_t address, uint8_t value) { sa1.WriteSa1(address, value); };
    }
};

void TestIramVisibilityAndProtection() {
    Fixture f;
    f.sa1.WriteCpu(0x003000, 0x12);  // CIWP starts clear, so S-CPU writes are masked
    CHECK_EQ(f.sa1.ReadSa1(0x000000), 0x00);

    f.sa1.WriteCpu(0x222A, 0xFF);  // CIWP: allow the S-CPU view
    f.sa1.WriteCpu(0x003000, 0x12);
    CHECK_EQ(f.sa1.ReadCpu(0x003000), 0x12);
    CHECK_EQ(f.sa1.ReadSa1(0x000000), 0x12);
    CHECK_EQ(f.sa1.ReadCpu(0x0037FF), 0x00);

    f.sa1.WriteSa1(0x000001, 0x34);  // SIWP still clear, so the SA-1 write is masked
    CHECK_EQ(f.sa1.ReadSa1(0x000001), 0x00);
    f.sa1.WriteCpu(0x2229, 0xFF);  // SIWP: allow the SA-1 view
    f.sa1.WriteSa1(0x000001, 0x34);
    CHECK_EQ(f.sa1.ReadSa1(0x000001), 0x34);
}

void TestSa1WramAndPpuWindows() {
    Fixture f;
    f.bus.SetVblankFlag(true);
    CHECK_EQ(f.sa1.ReadSa1(0x004212), 0x80);

    f.sa1.WriteSa1(0x7E1234, 0x5A);
    CHECK_EQ(f.bus.WramRead(0x7E1234), 0x5A);
    f.bus.WramWrite(0x7F1234, 0xA5);
    CHECK_EQ(f.sa1.ReadSa1(0x7F1234), 0xA5);
}

void TestRomMapping() {
    Fixture f;
    f.rom[0x10] = 0x5A;
    f.rom[0x8010] = 0xA5;
    CHECK_EQ(f.sa1.ReadCpu(0x008010), 0x5A);  // S-CPU LoROM
    CHECK_EQ(f.sa1.ReadSa1(0xC08010), 0xA5);  // SA-1 HiROM bank
}

void TestBwramBankWindow() {
    Fixture f;
    f.sa1.WriteCpu(0x2224, 0x01);  // SBM = 1
    f.sa1.WriteCpu(0x2226, 0x80);  // SWEN
    f.sa1.WriteCpu(0x006000, 0x77);
    CHECK_EQ(f.bwram[0x2000], 0x77);
    CHECK_EQ(f.sa1.ReadCpu(0x006000), 0x77);
}

void TestSharedMultiply() {
    Fixture f;
    f.sa1.WriteCpu(0x2250, 0x00);  // unsigned multiply
    f.sa1.WriteCpu(0x2251, 0x34);
    f.sa1.WriteCpu(0x2252, 0x12);
    f.sa1.WriteCpu(0x2253, 0x10);
    f.sa1.WriteCpu(0x2254, 0x00);
    CHECK_EQ(f.sa1.ReadSa1(0x002306), 0x40);
    CHECK_EQ(f.sa1.ReadSa1(0x002307), 0x23);
    CHECK_EQ(f.sa1.ReadSa1(0x002308), 0x01);
    CHECK_EQ(f.sa1.ReadSa1(0x002309), 0x00);
}

void TestSa1ReleaseAndStep() {
    Fixture f;
    f.rom[0] = 0xEA;  // NOP at SA-1 00:8000 (LoROM offset 0)
    f.sa1.WriteCpu(0x2203, 0x00);
    f.sa1.WriteCpu(0x2204, 0x80);  // CRV = $8000
    f.sa1.WriteCpu(0x2200, 0x00);  // release reset
    CHECK(!f.sa1.ResetHeld());
    f.sa1.Run(1);
    CHECK_EQ(f.sa1.Cpu().PB, 0x00);
    CHECK_EQ(f.sa1.Cpu().PC, 0x8001);
}

}  // namespace

int main() {
    TestIramVisibilityAndProtection();
    TestSa1WramAndPpuWindows();
    TestRomMapping();
    TestBwramBankWindow();
    TestSharedMultiply();
    TestSa1ReleaseAndStep();
    std::printf("sa1_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
