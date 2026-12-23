// Host tests for the PPU: register file, VRAM/CGRAM addressing, tile decoding,
// mode 7, windows and colour math. No Windows, no libraries.
#include <cstdio>
#include <vector>

#include "ppu.h"

namespace {
int g_failures = 0;
int g_checks = 0;

void Report(bool ok, const char* what, const char* file, int line, unsigned got, unsigned want) {
    ++g_checks;
    if (ok) return;
    ++g_failures;
    std::printf("FAIL %s:%d  %s: got 0x%X want 0x%X\n", file, line, what, got, want);
}
#define CHECK_EQ(a, b) Report((a) == (b), #a " == " #b, __FILE__, __LINE__, unsigned(a), unsigned(b))

std::vector<uint32_t> Frame(Ppu& ppu) {
    std::vector<uint32_t> pixels(256 * 224);
    ppu.Render(pixels.data());
    return pixels;
}

void SetColor(Ppu& ppu, int index, uint16_t bgr) {
    ppu.Write(0x2121, uint8_t(index));
    ppu.Write(0x2122, uint8_t(bgr));
    ppu.Write(0x2122, uint8_t(bgr >> 8));
}

void TestCgramColor() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 1, 0x001F);  // pure red, 5 bits per channel
    CHECK_EQ(ppu.Color(1), 0xFF0000u);
    SetColor(ppu, 2, 0x7FFF);
    CHECK_EQ(ppu.Color(2), 0xFFFFFFu);
}

void TestVramAddressing() {
    Ppu ppu;
    ppu.Reset();
    ppu.Write(0x2115, 0x00);  // increment by 1
    ppu.Write(0x2116, 0x34);
    ppu.Write(0x2117, 0x12);
    ppu.Write(0x2118, 0xAB);
    CHECK_EQ(ppu.vramAddress, 0x1235);
    CHECK_EQ(ppu.vram[0x1234], 0xAB);
    ppu.Write(0x2115, 0x01);  // increment by 32
    ppu.Write(0x2118, 0xCD);
    CHECK_EQ(ppu.vramAddress, 0x1255);
}

void TestWordIncrement() {
    Ppu ppu;
    ppu.Reset();
    ppu.Write(0x2115, 0x80);  // word access, increment by 1
    ppu.Write(0x2116, 0x00);
    ppu.Write(0x2117, 0x12);  // $1200
    ppu.Write(0x2118, 0x34);
    ppu.Write(0x2119, 0x12);
    ppu.Write(0x2118, 0x78);
    ppu.Write(0x2119, 0x56);
    CHECK_EQ(ppu.vram[0x1200], 0x1234);
    CHECK_EQ(ppu.vram[0x1201], 0x5678);  // the second word must not be skipped
    CHECK_EQ(ppu.vramAddress, 0x1202);
}

void TestTilemapEntry() {
    Ppu ppu;
    ppu.Reset();
    ppu.Write(0x2107, 0x04);  // BG1SC: map base $0400
    ppu.vram[0x0400] = 0x1234;
    CHECK_EQ(ppu.TilemapEntry(0, 0, 0), 0x1234);
    ppu.vram[0x0401] = 0x0011;  // next tile on the row
    CHECK_EQ(ppu.TilemapEntry(0, 8, 0), 0x0011);
}

void TestSpriteSizeBit() {
    Ppu ppu;
    ppu.Reset();
    ppu.Write(0x2101, 0x03);    // OBSEL: size 8/16, OBJ tiles at $6000
    ppu.Write(0x2105, 0x00);    // mode 0
    ppu.Write(0x212C, 0x10);    // OBJ on
    ppu.Write(0x2100, 0x0F);
    SetColor(ppu, 0, 0x0000);
    SetColor(ppu, 128 + 15, 0x7FFF);
    for (int i = 0; i < 0x200; ++i) ppu.vram[0x6000 + i] = 0xFFFF;
    ppu.oam[0] = 0;             // sprite 0: x=0
    ppu.oam[1] = 0;             //             y=0
    ppu.oam[2] = 0;             //             tile 0
    ppu.oam[3] = 0;             //             palette 0, no flips
    ppu.oam[0x200] = 0x02;      // high table bit1: large (16x16)

    auto pixels = Frame(ppu);
    CHECK_EQ(pixels[7 * 256 + 7], 0xFFFFFFu);
    CHECK_EQ(pixels[15 * 256 + 15], 0xFFFFFFu);  // only inside a 16x16 sprite

    ppu.oam[0x200] = 0x00;      // small (8x8)
    pixels = Frame(ppu);
    CHECK_EQ(pixels[7 * 256 + 7], 0xFFFFFFu);
    CHECK_EQ(pixels[15 * 256 + 15], 0x000000u);
}

void TestMode0Render() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 0, 0x0000);
    SetColor(ppu, 1, 0x001F);   // red
    SetColor(ppu, 3, 0x03E0);   // green
    ppu.Write(0x2105, 0x00);    // mode 0
    ppu.Write(0x2107, 0x04);    // map at $0400
    ppu.Write(0x210B, 0x00);    // chars at $0000
    ppu.Write(0x212C, 0x01);    // BG1 on
    ppu.Write(0x2100, 0x0F);    // no forced blank
    for (int row = 0; row < 8; ++row) ppu.vram[row] = 0x00FF;  // tile 0: plane 0 all set
    ppu.vram[0x0400] = 0x0000;
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[0], 0xFF0000u);

    // Palette 1, colour 3 -> CGRAM index 7.
    ppu.vram[8] = 0xC0C0;      // tile 1, planes 0 and 1: leftmost two pixels
    ppu.vram[0x0400] = 0x0401;  // palette 1, tile 1
    SetColor(ppu, 7, 0x03E0);
    const auto second = Frame(ppu);
    CHECK_EQ(second[0], 0x00FF00u);
}

void TestTransparencyAndBlank() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 0, 0x7FFF);
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x01);
    ppu.Write(0x2100, 0x80);  // forced blank -> everything is the backdrop
    const auto blank = Frame(ppu);
    CHECK_EQ(blank[0], 0xFFFFFFu);
    ppu.Write(0x2100, 0x0F);
    const auto drawn = Frame(ppu);  // tile 0 is all colour 0 (transparent)
    CHECK_EQ(drawn[0], 0xFFFFFFu);
}

void TestFlipX() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 1, 0x001F);
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x01);
    ppu.Write(0x2100, 0x0F);
    ppu.vram[0] = 0x0080;  // leftmost pixel of tile 0 is colour 1
    ppu.Write(0x2107, 0x04);
    ppu.vram[0x0400] = 0x4000;  // horizontal flip
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[0], 0x000000u);
    CHECK_EQ(pixels[7], 0xFF0000u);
}

void TestMode7() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 5, 0x03E0);
    ppu.Write(0x2105, 0x07);
    ppu.Write(0x212C, 0x01);
    ppu.Write(0x2100, 0x0F);
    ppu.Write(0x211B, 0x00); ppu.Write(0x211C, 0x01);  // M7A = $0100
    ppu.Write(0x211D, 0x00); ppu.Write(0x211E, 0x00);  // M7B = 0
    ppu.Write(0x211F, 0x00); ppu.Write(0x2120, 0x00);  // M7C = 0
    for (int i = 0; i < 128 * 128; ++i) ppu.vram[i] = 1;      // tilemap: tile 1 everywhere
    ppu.vram[32] = 0x0005;                                    // tile 1, first pixel: colour 5
    const auto pixels = Frame(ppu);
    CHECK_EQ(ppu.m7a, 0x0100);
    CHECK_EQ(pixels[0], 0x00FF00u);  // tile 1 row 0 is colour 5 (green)
}

void TestColorMathHalving() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 0, 0x7FFF);
    SetColor(ppu, 1, 0x7FFF);
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x01);
    ppu.Write(0x2100, 0x0F);
    for (int row = 0; row < 8; ++row) ppu.vram[row * 2] = 0xFF;
    ppu.Write(0x2130, 0x02);            // CGWSEL: colour math on
    ppu.Write(0x2131, 0x40 | 0x01);     // CGADSUB: halve, BG1
    ppu.Write(0x2107, 0x04);
    ppu.vram[0x0400] = 0x00;
    ppu.vram[0x0401] = 0x00;
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[0], 0x7F7F7Fu);
}

void TestWindowMask() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 0, 0x001F);
    SetColor(ppu, 1, 0x03E0);
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x01);
    ppu.Write(0x2100, 0x0F);
    for (int row = 0; row < 8; ++row) ppu.vram[row] = 0x00FF;
    ppu.Write(0x2107, 0x04);
    ppu.vram[0x0400] = 0x0000;
    ppu.Write(0x2126, 8);    // WH0: left edge 8
    ppu.Write(0x2127, 15);   // WH0: right edge 15
    ppu.Write(0x2123, 0x02); // W12SEL: BG1 window 1 enabled
    ppu.Write(0x212E, 0x01); // TMW: BG1 masked
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[0], 0xFF0000u);   // outside the window: backdrop (red)
    CHECK_EQ(pixels[10], 0x00FF00u);  // inside: green
}
}  // namespace

int main() {
    TestCgramColor();
    TestVramAddressing();
    TestWordIncrement();
    TestTilemapEntry();
    TestSpriteSizeBit();
    TestMode0Render();
    TestTransparencyAndBlank();
    TestFlipX();
    TestMode7();
    TestColorMathHalving();
    TestWindowMask();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
