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
    std::vector<uint8_t> rom = std::vector<uint8_t>(0x500000, 0);
    std::vector<uint8_t> bwram;
    Bus bus;
    Sa1 sa1{bus};

    explicit Fixture(size_t bwramBytes = 0x8000) : bwram(bwramBytes, 0) {
        bus.SetCartridge(rom.data(), rom.size(), "LoROM", &bwram);
        sa1.Configure(rom.data(), rom.size(), &bwram);
        bus.m_sa1Read = [this](uint32_t address) { return sa1.ReadSa1(address); };
        bus.m_sa1Write = [this](uint32_t address, uint8_t value) { sa1.WriteSa1(address, value); };
    }
};

void TestSa1CanSelectItsOwnRomBank() {
    Fixture f;
    f.rom[0x000000] = 0x11;
    f.rom[0x400000] = 0x22;
    CHECK_EQ(f.sa1.ReadSa1(0xC00000), 0x11);
    f.sa1.WriteSa1(0x002220, 0x04);
    CHECK_EQ(f.sa1.ReadSa1(0xC00000), 0x22);
}

void TestIramVisibilityAndProtection() {
    Fixture f;
    f.sa1.WriteCpu(0x003000, 0x12);
    CHECK_EQ(f.sa1.ReadSa1(0x000000), 0x00);  // SIWP starts clear

    f.sa1.WriteCpu(0x2229, 0xFF);
    f.sa1.WriteCpu(0x003000, 0x12);
    CHECK_EQ(f.sa1.ReadCpu(0x003000), 0x12);
    CHECK_EQ(f.sa1.ReadSa1(0x000000), 0x12);
    CHECK_EQ(f.sa1.ReadCpu(0x0037FF), 0x00);

    f.sa1.WriteSa1(0x000000, 0x34);
    CHECK_EQ(f.sa1.ReadSa1(0x000000), 0x12);  // CIWP still clear
    f.sa1.WriteSa1(0x00222A, 0xFF);
    f.sa1.WriteSa1(0x000000, 0x34);
    CHECK_EQ(f.sa1.ReadSa1(0x000000), 0x34);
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

// Banks $40-$5F of the SA-1 address BW-RAM linearly and the whole 2 MiB window
// repeats the fitted memory; the S-CPU only decodes $40-$4F.
void TestBwramDirectWindow() {
    Fixture f(0x40000);
    f.sa1.WriteCpu(0x2226, 0x80);  // SWEN, so nothing is protected
    f.sa1.WriteSa1(0x00400000, 0x11);
    CHECK_EQ(f.bwram[0x0000], 0x11);
    CHECK_EQ(f.sa1.ReadSa1(0x00440000), 0x11);  // repeats every 256 KiB
    CHECK_EQ(f.sa1.ReadSa1(0x00500000), 0x11);  // $50-$5F is BW-RAM for the SA-1
    f.sa1.WriteSa1(0x00411234, 0x22);
    CHECK_EQ(f.bwram[0x11234], 0x22);
    CHECK_EQ(f.sa1.ReadSa1(0x00411234), 0x22);
    CHECK_EQ(f.sa1.ReadCpu(0x00411234), 0x22);  // the S-CPU sees the same bytes
    CHECK_EQ(f.sa1.ReadCpu(0x00511234), 0xFF);  // but $50-$5F is not its BW-RAM
}

// BWPA protects the first 0x100 << BWPA bytes from both CPUs, and only while
// both write enables are off (SA-1 RAM protection test, TEST ID 64-111).
void TestBwramWriteProtection() {
    Fixture f(0x40000);
    f.sa1.WriteCpu(0x2228, 0x02);  // protect $0000-$03FF
    f.sa1.WriteSa1(0x00400000, 0x55);
    CHECK_EQ(f.bwram[0x0000], 0x00);  // blocked for the SA-1
    f.sa1.WriteSa1(0x00400400, 0x66);
    CHECK_EQ(f.bwram[0x0400], 0x66);  // just past the area
    f.sa1.WriteCpu(0x00400000, 0x77);
    CHECK_EQ(f.bwram[0x0000], 0x00);  // blocked for the S-CPU too
    f.sa1.WriteCpu(0x2226, 0x80);     // SBWE on: the area stops protecting
    f.sa1.WriteCpu(0x00400000, 0x77);
    CHECK_EQ(f.bwram[0x0000], 0x77);
}

// Each register belongs to one CPU: writing it from the other one does nothing
// (SA-1 RAM protection test, TEST ID 191-195).
void TestRegisterOwnership() {
    Fixture f(0x40000);
    f.sa1.WriteSa1(0x002226, 0x80);  // SA-1 tries to set the S-CPU's SBWE
    f.sa1.WriteSa1(0x00400000, 0x12);
    CHECK_EQ(f.bwram[0x0000], 0x00);  // BWPA still protects it

    f.sa1.WriteSa1(0x002229, 0xFF);  // SA-1 tries to set the S-CPU's SIWP
    f.sa1.WriteCpu(0x003000, 0x34);
    CHECK_EQ(f.sa1.ReadSa1(0x000000), 0x00);

    f.sa1.WriteCpu(0x002227, 0x80);  // S-CPU tries to set the SA-1's CBWE
    f.sa1.WriteCpu(0x002220, 0x02);  // and its ROM bank
    f.rom[0x000000] = 0x11;
    f.rom[0x200000] = 0x22;
    CHECK_EQ(f.sa1.ReadSa1(0xC00000), 0x11);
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
    TestSa1CanSelectItsOwnRomBank();
    TestIramVisibilityAndProtection();
    TestRomMapping();
    TestBwramBankWindow();
    TestBwramDirectWindow();
    TestBwramWriteProtection();
    TestRegisterOwnership();
    TestSharedMultiply();
    TestSa1ReleaseAndStep();
    std::printf("sa1_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
