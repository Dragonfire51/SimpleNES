// Cartridge header parsing, mostly the coprocessor byte at $7FD6. A Cx4 cart
// (Mega Man X2/X3, type $34) used to be read as an SA-1 cart because the type
// bytes were checked for $34/$35 and the SA-1 is $1A; the frontend then turned
// the SA-1 mapping on for a chip it does not carry and the game showed garbage
// instead of saying what it needs. Build and run with tests/run_tests.sh.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "cartridge.h"

namespace {

int g_failures = 0;
int g_checks = 0;

void Check(bool ok, const char* expression, int line, const std::string& detail = "") {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    std::printf("FAIL tests/cartridge_tests.cpp:%d  %s%s%s\n", line, expression,
                detail.empty() ? "" : "  -> ", detail.c_str());
}

#define CHECK(x) Check((x), #x, __LINE__)
#define CHECK_EQ(a, b)                                                             \
    do {                                                                           \
        const auto lhs = (a);                                                      \
        const auto rhs = (b);                                                      \
        Check(lhs == rhs, #a " == " #b, __LINE__,                                  \
              "got " + std::to_string(long(lhs)) + ", expected " + std::to_string(long(rhs))); \
    } while (0)

// Writes a 32 KiB LoROM image with the given map mode and cartridge type and
// loads it back through the real loader.
Cartridge LoadRom(uint8_t mapMode, uint8_t cartridgeType) {
    std::vector<uint8_t> rom(0x8000, 0xEA);
    const size_t base = 0x7FC0;
    const char* title = "HEADER TEST ROM      ";
    for (size_t i = 0; i < 21; ++i) rom[base + i] = uint8_t(title[i]);
    rom[base + 0x15] = mapMode;
    rom[base + 0x16] = cartridgeType;
    rom[base + 0x17] = 0x08;  // 256 KiB
    rom[base + 0x18] = 0x03;  // 8 KiB SRAM
    rom[base + 0x19] = 0x01;  // North America, NTSC
    rom[base + 0x1A] = 0x33;
    rom[base + 0x1B] = 0x00;
    for (size_t i = 0x7FE0; i < 0x7FE4; ++i) rom[i] = 0x00;
    // A valid checksum pair keeps ScoreHeader happy on both bases.
    rom[base + 0x1C] = 0xAA;
    rom[base + 0x1D] = 0xBB;
    rom[base + 0x1E] = 0x55;
    rom[base + 0x1F] = 0x44;

    const char* path = "/tmp/cartridge_tests.sfc";
    std::FILE* f = std::fopen(path, "wb");
    if (!f) {
        std::printf("cannot write %s\n", path);
        std::exit(1);
    }
    std::fwrite(rom.data(), 1, rom.size(), f);
    std::fclose(f);

    Cartridge cart;
    std::string error;
    if (!cart.Load(path, &error)) {
        std::printf("load failed: %s\n", error.c_str());
        std::exit(1);
    }
    return cart;
}

void TestSa1IsStillDetected() {
    // $7FD5 = $23 is the LoROM + fast + SA-1 map mode; $7FD6 = $1A is the type.
    const Cartridge byMap = LoadRom(0x23, 0x02);
    CHECK(byMap.HasSa1());
    CHECK(byMap.Coprocessor() == Cartridge::Chip::Sa1);
    CHECK(!byMap.NeedsMissingChip());
    CHECK(byMap.Mapping() == "LoROM+SA-1");

    const Cartridge byType = LoadRom(0x20, 0x1A);
    CHECK(byType.HasSa1());
    CHECK(byType.Coprocessor() == Cartridge::Chip::Sa1);
}

void TestSa1BwRamIs256k() {
    // The header cannot express the SA-1's BW-RAM and every board carries
    // 256 KiB, so the loader gives SA-1 carts the full range.
    const Cartridge sa1 = LoadRom(0x23, 0x02);
    CHECK_EQ(sa1.SramBytes(), 256u * 1024u);
    const Cartridge plain = LoadRom(0x20, 0x02);
    CHECK_EQ(plain.SramBytes(), 8u * 1024u);
}

void TestCx4IsNotSa1() {
    const Cartridge cart = LoadRom(0x20, 0x34);
    CHECK(!cart.HasSa1());
    CHECK(cart.Coprocessor() == Cartridge::Chip::Cx4);
    CHECK(cart.NeedsMissingChip());
    CHECK(cart.Mapping() == "LoROM+Cx4");
    CHECK(std::string(Cartridge::ChipName(cart.Coprocessor())) == "Cx4");
}

void TestOtherChips() {
    struct Case {
        uint8_t type;
        Cartridge::Chip chip;
    };
    const Case cases[] = {
        {0x13, Cartridge::Chip::SuperFx},  // Star Fox, Yoshi's Island
        {0x03, Cartridge::Chip::Dsp1},     // Pilotwings
        {0x25, Cartridge::Chip::Obc1},
        {0xF3, Cartridge::Chip::Spc7110},
        {0x55, Cartridge::Chip::Srtc},
    };
    for (const Case& c : cases) {
        const Cartridge cart = LoadRom(0x20, c.type);
        CHECK_EQ(int(cart.Coprocessor()), int(c.chip));
        CHECK(cart.NeedsMissingChip());
    }
}

void TestPlainCartridgeHasNoChip() {
    const Cartridge cart = LoadRom(0x20, 0x02);  // ROM + RAM + battery
    CHECK(cart.Coprocessor() == Cartridge::Chip::None);
    CHECK(!cart.NeedsMissingChip());
    CHECK(!cart.HasSa1());
    CHECK(cart.Mapping() == "LoROM");
    CHECK_EQ(cart.Sram().size(), size_t(0x2000));
}

}  // namespace

int main() {
    TestSa1IsStillDetected();
    TestSa1BwRamIs256k();
    TestCx4IsNotSa1();
    TestOtherChips();
    TestPlainCartridgeHasNoChip();
    std::printf("cartridge_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
