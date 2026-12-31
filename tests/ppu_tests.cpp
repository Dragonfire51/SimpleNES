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
    std::vector<uint32_t> pixels(256 * Ppu::kHeight);
    ppu.Render(pixels.data());
    return pixels;
}

// Park every OAM entry off screen so a test that sets up a handful of sprites
// is not competing with the 128 entries a fresh PPU leaves at (0,0).
void HideAllSprites(Ppu& ppu) {
    for (int i = 0; i < 128; ++i) ppu.oam[i * 4 + 1] = 240;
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
    CHECK_EQ(ppu.CgramColor(1), 0xFF0000u);
    SetColor(ppu, 2, 0x7FFF);
    CHECK_EQ(ppu.CgramColor(2), 0xFFFFFFu);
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

void TestVmainTilemapTranslation() {
    Ppu ppu;
    ppu.Reset();
    ppu.Write(0x2115, 0x84);  // word access + 32x32 tilemap translation
    ppu.Write(0x2116, 0x00);
    ppu.Write(0x2117, 0x00);
    for (int i = 0; i < 3; ++i) {
        ppu.Write(0x2118, uint8_t(0x10 + i));
        ppu.Write(0x2119, 0x00);
    }
    CHECK_EQ(ppu.vram[0], 0x0010);
    CHECK_EQ(ppu.vram[8], 0x0011);
    CHECK_EQ(ppu.vram[16], 0x0012);
    CHECK_EQ(ppu.vram[1], 0x0000);
    CHECK_EQ(ppu.vramAddress, 3);
}

void TestBgScrollLatches() {
    Ppu ppu;
    ppu.Reset();
    ppu.Write(0x210D, 0x34);  // BG1HOFS low
    ppu.Write(0x210D, 0x01);  // BG1HOFS high
    ppu.Write(0x210E, 0xC0);  // BG1VOFS low
    ppu.Write(0x210E, 0x01);  // BG1VOFS high
    CHECK_EQ(ppu.bgH[0], 0x134);
    CHECK_EQ(ppu.bgV[0], 0x1C0);
    ppu.Write(0x2110, 0xAE);  // BG2VOFS low
    ppu.Write(0x2110, 0x00);  // BG2VOFS high
    CHECK_EQ(ppu.bgV[1], 0x0AE);
}

void TestBgScrollLatchIsShared() {
    Ppu ppu;
    ppu.Reset();
    ppu.Write(0x210D, 0x34);  // BG1HOFS completes with the previous byte
    ppu.Write(0x210F, 0x01);  // BG2HOFS borrows the same shared latch
    CHECK_EQ(ppu.bgH[1], 0x130);
    ppu.Write(0x210E, 0x77);  // BG1VOFS low
    ppu.Write(0x2110, 0x02);  // BG2VOFS high, completed by the shared latch
    CHECK_EQ(ppu.bgV[1], 0x277);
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
    HideAllSprites(ppu);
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

void TestSpriteHighTilePage() {
    Ppu ppu;
    ppu.Reset();
    HideAllSprites(ppu);
    SetColor(ppu, 0, 0x0000);
    SetColor(ppu, 128 + 1, 0x001F);
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x2101, 0x08);  // OBSEL name select 1: tiles $100-$1FF at +$2000
    ppu.Write(0x212C, 0x10);
    ppu.Write(0x2100, 0x0F);
    ppu.oam[0] = 0;
    ppu.oam[1] = 0;  // OAM y is the line before the first drawn one
    ppu.oam[2] = 0x00;        // tile low byte
    ppu.oam[3] = 0x01;        // tile bit 8, palette 0
    ppu.vram[0x2000] = 0x0080;  // tile $100, pixel 0, colour 1
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[1 * 256 + 0], 0xFF0000u);
}

void TestBgCharBaseNibble() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 0, 0x0000);
    SetColor(ppu, 1, 0x001F);   // red
    ppu.Write(0x2105, 0x00);    // mode 0
    ppu.Write(0x2107, 0x04);    // map at $0400
    ppu.Write(0x210B, 0x01);    // BG1 chars at $1000 words, not $0800
    ppu.Write(0x212C, 0x01);    // BG1 on
    ppu.Write(0x2100, 0x0F);
    for (int row = 0; row < 8; ++row) ppu.vram[0x1000 + row] = 0x00FF;
    ppu.vram[0x0400] = 0x0000;
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[0], 0xFF0000u);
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
    CHECK_EQ(pixels[1 * 256 + 0], 0xFF0000u);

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
    ppu.Write(0x2100, 0x80);  // forced blank blanks the DAC output
    const auto blank = Frame(ppu);
    CHECK_EQ(blank[0], 0x000000u);
    ppu.Write(0x2100, 0x0F);
    const auto drawn = Frame(ppu);  // tile 0 is all colour 0 (transparent)
    CHECK_EQ(drawn[0], 0xFFFFFFu);
}

void TestBrightness() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 0, 0x7FFF);
    ppu.Write(0x2100, 0x08);  // brightness 8/15
    const auto half = Frame(ppu);
    // Not 8/15 of 31: the ramp is snes9x's measured table, which puts 31 at 17.
    CHECK_EQ(half[0], 0x8C8C8Cu);
    ppu.Write(0x2100, 0x00);  // brightness 0 -> black
    const auto black = Frame(ppu);
    CHECK_EQ(black[0], 0x000000u);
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
    ppu.Write(0x211B, 0x00); ppu.Write(0x211B, 0x01);  // M7A = $0100
    ppu.Write(0x211E, 0x00); ppu.Write(0x211E, 0x01);  // M7D = $0100
    ppu.vram[0] = 0x0500;  // tilemap tile 0 (low byte), character pixel colour 5 (high byte)
    const auto pixels = Frame(ppu);
    CHECK_EQ(ppu.m7a, 0x0100);
    CHECK_EQ(pixels[0], 0x00FF00u);
}

void TestMode7DirectColor() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 0x38, 0x001F);  // CGRAM red; direct colour must ignore it
    ppu.Write(0x2105, 0x07);
    ppu.Write(0x212C, 0x01);
    ppu.Write(0x2100, 0x0F);
    ppu.Write(0x2130, 0x01);      // direct colour
    ppu.Write(0x211B, 0x00); ppu.Write(0x211B, 0x01);
    ppu.Write(0x211E, 0x00); ppu.Write(0x211E, 0x01);
    ppu.vram[0] = 0x3800;         // tile 0, palette byte $38 (green)
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[0], 0x00E700u);
}

void Test4bppPlaneRows() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 1, 0x001F);  // red
    SetColor(ppu, 2, 0x03E0);  // green
    ppu.Write(0x2105, 0x01);   // mode 1, BG1 4bpp
    ppu.Write(0x2107, 0x04);
    ppu.Write(0x210B, 0x00);
    ppu.Write(0x212C, 0x01);
    ppu.Write(0x2100, 0x0F);
    ppu.vram[0] = 0x0080;  // row 0, plane 0: colour 1 at x=0
    ppu.vram[1] = 0x8000;  // row 1, plane 1: colour 2 at x=0
    ppu.vram[0x0400] = 0x0000;
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[0], 0xFF0000u);
    CHECK_EQ(pixels[256], 0x00FF00u);
}

void Test16x16BgTiles() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 1, 0x001F);
    SetColor(ppu, 2, 0x03E0);
    SetColor(ppu, 3, 0x7C00);
    SetColor(ppu, 4, 0x03FF);
    ppu.Write(0x2105, 0x11);  // mode 1, BG1 16x16 tiles
    ppu.Write(0x2107, 0x04);
    ppu.Write(0x210B, 0x00);
    ppu.Write(0x212C, 0x01);
    ppu.Write(0x2100, 0x0F);
    ppu.vram[0x0000] = 0x0080;        // tile 0, top-left: colour 1
    ppu.vram[0x0010] = 0x8000;        // tile 1, top-right: colour 2
    ppu.vram[0x0100] = 0x8080;        // tile 16, bottom-left: colour 3
    ppu.vram[0x0118] = 0x0080;        // tile 17, bottom-right: colour 4
    ppu.vram[0x0400] = 0x0000;
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[0], 0xFF0000u);
    CHECK_EQ(pixels[8], 0x00FF00u);
    CHECK_EQ(pixels[8 * 256], 0x0000FFu);
    CHECK_EQ(pixels[8 * 256 + 8], 0xFFFF00u);
}

void TestOamPorts() {
    Ppu ppu;
    ppu.Reset();
    ppu.Write(0x2102, 0x00);
    ppu.Write(0x2104, 0x12);
    ppu.Write(0x2104, 0x34);
    CHECK_EQ(ppu.oam[0], 0x12);
    CHECK_EQ(ppu.oam[1], 0x34);
    ppu.Write(0x2102, 0x00);  // OAMADDL preserves the high-table bit
    ppu.Write(0x2103, 0x01);  // address $200: high table
    ppu.Write(0x2104, 0xAA);
    ppu.Write(0x2104, 0xBB);
    CHECK_EQ(ppu.oam[0x200], 0xAA);
    CHECK_EQ(ppu.oam[0x201], 0xBB);
}

void TestOamHighTableBytes() {
    Ppu ppu;
    ppu.Reset();
    ppu.Write(0x2102, 0x00);
    ppu.Write(0x2103, 0x01);  // high table, byte addressed
    for (int i = 0; i < 32; ++i) ppu.Write(0x2104, uint8_t(i));
    for (int i = 0; i < 32; ++i) CHECK_EQ(ppu.oam[0x200 + i], i);
    CHECK_EQ(ppu.oamAddress, 0x200);
}

void TestOamDmaLayout() {
    Ppu ppu;
    ppu.Reset();
    ppu.Write(0x2102, 0x00);
    for (int i = 0; i < 544; ++i) ppu.Write(0x2104, uint8_t(i));
    for (int i = 0; i < 512; ++i) CHECK_EQ(ppu.oam[i], uint8_t(i));
    for (int i = 0; i < 32; ++i) CHECK_EQ(ppu.oam[0x200 + i], uint8_t(512 + i));
    CHECK_EQ(ppu.oamAddress, 0x200);
}

void TestSpriteViaPorts() {
    Ppu ppu;
    ppu.Reset();
    HideAllSprites(ppu);
    SetColor(ppu, 0x80 + 1, 0x001F);
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x2101, 0x00);
    ppu.Write(0x212C, 0x10);  // OBJ on, no BG
    ppu.Write(0x2100, 0x0F);
    ppu.Write(0x2102, 0x00);
    ppu.Write(0x2104, 0x00);  // sprite 0 X
    ppu.Write(0x2104, 0x00);  // sprite 0 Y: 0 puts the sprite on row 1
    ppu.Write(0x2104, 0x00);  // tile
    ppu.Write(0x2104, 0x00);  // palette, no flips
    ppu.Write(0x2102, 0x00);
    ppu.Write(0x2103, 0x01);  // high table
    ppu.Write(0x2104, 0x00);  // size 8x8, X high 0
    ppu.Write(0x2104, 0x00);
    ppu.vram[0x0000] = 0x0080;  // tile 0, pixel 0, colour 1
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[1 * 256 + 0], 0xFF0000u);
}

void TestSpriteHighOamIndex() {
    Ppu ppu;
    ppu.Reset();
    ppu.Write(0x2101, 0x03);    // OBSEL: size 8/16, OBJ tiles at $6000
    ppu.Write(0x2105, 0x00);    // mode 0
    ppu.Write(0x212C, 0x10);    // OBJ on
    ppu.Write(0x2100, 0x0F);
    SetColor(ppu, 0, 0x0000);
    SetColor(ppu, 128 + 15, 0x7FFF);
    for (int i = 0; i < 0x200; ++i) ppu.vram[0x6000 + i] = 0xFFFF;
    // Sprites 64 and up index the table at 256 bytes and beyond, which is why
    // the entry offset must not be an 8-bit value. Sprite 4 is hidden, so a
    // sprite that reads its entry by mistake draws nothing at all.
    HideAllSprites(ppu);
    ppu.oam[4 * 4 + 1] = 240;
    ppu.oam[68 * 4 + 0] = 40;
    ppu.oam[68 * 4 + 1] = 0;  // line 1 is the first visible row
    ppu.oam[100 * 4 + 0] = 80;
    ppu.oam[100 * 4 + 1] = 0;
    ppu.oam[0x200 + (68 >> 2)] = 0;   // both 8x8
    ppu.oam[0x200 + (100 >> 2)] = 0;

    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[1 * 256 + 40], 0xFFFFFFu);
    CHECK_EQ(pixels[1 * 256 + 80], 0xFFFFFFu);
}

// The PPU evaluates 32 sprites per line; the rest are dropped and $213E bit 6
// reports it. Games that cycle OAM on that flag need it to behave.
void TestSpriteRangeOver() {
    Ppu ppu;
    ppu.Reset();
    ppu.Write(0x2101, 0x03);  // OBSEL: size 8/16, OBJ tiles at $6000
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x10);
    ppu.Write(0x2100, 0x0F);
    SetColor(ppu, 128 + 15, 0x7FFF);
    for (int i = 0; i < 0x200; ++i) ppu.vram[0x6000 + i] = 0xFFFF;
    HideAllSprites(ppu);
    for (int i = 0; i < 33; ++i) {
        ppu.oam[i * 4 + 0] = i < 32 ? 0 : 100;  // the 33rd sits on its own
        ppu.oam[i * 4 + 1] = 0;                 // first row is line 1
    }
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[1 * 256 + 0], 0xFFFFFFu);
    CHECK_EQ(pixels[1 * 256 + 100], 0x000000u);  // 33rd sprite dropped
    CHECK_EQ(ppu.Read(0x213E) & 0x40, 0x40u);
    CHECK_EQ(ppu.Read(0x213E) & 0x80, 0x00u);
}

// 34 tile columns per line. The reference carries the overrun as a running
// debt that each following sprite pays off, so the 35th column costs the
// leading sprite its last column instead of dropping the trailing sprite.
void TestSpriteTileBudget() {
    Ppu ppu;
    ppu.Reset();
    HideAllSprites(ppu);
    ppu.Write(0x2101, 0x00);  // OBSEL: small 8x8, large 16x16, tiles at $0000
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x10);
    ppu.Write(0x2100, 0x0F);
    SetColor(ppu, 128 + 15, 0x7FFF);
    for (int i = 0; i < 0x20; ++i) ppu.vram[i] = 0xFFFF;  // tiles 0 and 1 are solid
    // Sprite 0 is a solid 16x16 at the left edge, so its two columns show.
    ppu.oam[0] = 0;
    ppu.oam[1] = 0;
    ppu.oam[2] = 0;
    ppu.oam[0x200] |= 0x02;  // 16x16
    // Sixteen transparent 16x16 sprites stacked on each other eat 32 more.
    for (int i = 1; i <= 16; ++i) {
        ppu.oam[i * 4 + 0] = 16;
        ppu.oam[i * 4 + 1] = 0;
        ppu.oam[i * 4 + 2] = 4;  // tile 4: transparent
        ppu.oam[0x200 + (i >> 2)] |= uint8_t(0x02 << ((i & 3) * 2));
    }
    auto pixels = Frame(ppu);
    CHECK_EQ(pixels[1 * 256 + 0], 0xFFFFFFu);
    CHECK_EQ(pixels[1 * 256 + 8], 0xFFFFFFu);
    CHECK_EQ(ppu.Read(0x213E) & 0x80, 0x00u);  // 34 columns still fit

    // One 8x8 sprite too many: the debt lands on sprite 0's right column, and
    // the sprite at the end of the list still shows.
    ppu.oam[17 * 4 + 0] = 200;
    ppu.oam[17 * 4 + 1] = 0;
    ppu.oam[17 * 4 + 2] = 0;
    pixels = Frame(ppu);
    CHECK_EQ(pixels[1 * 256 + 0], 0xFFFFFFu);
    CHECK_EQ(pixels[1 * 256 + 8], 0x000000u);
    CHECK_EQ(pixels[1 * 256 + 200], 0xFFFFFFu);
    CHECK_EQ(ppu.Read(0x213E) & 0x80, 0x80u);
}

// OAM x is nine bits signed, so 256..511 hang off the left edge and still show
// their visible columns instead of vanishing.
void TestSpriteLeftEdge() {
    Ppu ppu;
    ppu.Reset();
    ppu.Write(0x2101, 0x03);
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x10);
    ppu.Write(0x2100, 0x0F);
    SetColor(ppu, 128 + 15, 0x7FFF);
    for (int i = 0; i < 0x200; ++i) ppu.vram[0x6000 + i] = 0xFFFF;
    HideAllSprites(ppu);
    ppu.oam[0 * 4 + 0] = 0xFC;  // -4
    ppu.oam[0 * 4 + 1] = 0;
    ppu.oam[0x200 + 0] = 0x01;  // X high bit set: x = 256 - 4
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[1 * 256 + 0], 0xFFFFFFu);
    CHECK_EQ(pixels[1 * 256 + 3], 0xFFFFFFu);
    CHECK_EQ(pixels[1 * 256 + 4], 0x000000u);
}

void TestSpriteFlipOrder() {
    Ppu ppu;
    ppu.Reset();
    HideAllSprites(ppu);
    ppu.Write(0x2101, 0x03);    // OBSEL: size 8/16, OBJ tiles at $6000
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x10);
    ppu.Write(0x2100, 0x0F);
    SetColor(ppu, 0x80 + 1, 0x001F);  // red
    SetColor(ppu, 0x80 + 2, 0x03E0);  // green
    ppu.vram[0x6000] = 0x0080;        // tile 0, leftmost pixel red
    ppu.vram[0x6010] = 0x0100;        // tile 1, rightmost pixel green
    ppu.oam[0] = 0;
    ppu.oam[1] = 0;  // OAM y is the line before the first drawn one
    ppu.oam[2] = 0;
    ppu.oam[3] = 0x40;                // palette 0, flip X
    ppu.oam[0x200] = 0x02;            // 16x16
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[256], 0x00FF00u);      // left edge is tile 1, mirrored
    CHECK_EQ(pixels[256 + 15], 0xFF0000u); // right edge is tile 0
}

void TestSpriteTileGridWrap() {
    Ppu ppu;
    ppu.Reset();
    HideAllSprites(ppu);
    ppu.Write(0x2101, 0x03);
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x10);
    ppu.Write(0x2100, 0x0F);
    SetColor(ppu, 0x80 + 1, 0x001F);
    SetColor(ppu, 0x80 + 2, 0x03E0);
    ppu.vram[0x6000] = 0x8000;        // tile 0, left pixel green
    ppu.vram[0x60F0] = 0x0080;        // tile 15, left pixel red
    ppu.oam[0] = 0;
    ppu.oam[1] = 0;  // OAM y is the line before the first drawn one
    ppu.oam[2] = 0x0F;                // 16x16 starting at tile 15
    ppu.oam[3] = 0;
    ppu.oam[0x200] = 0x02;
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[256], 0xFF0000u);      // tile 15
    CHECK_EQ(pixels[256 + 8], 0x00FF00u);  // wraps to tile 0, not tile 16
}

void TestSpriteVerticalFlipBlocks() {
    Ppu ppu;
    ppu.Reset();
    HideAllSprites(ppu);
    ppu.Write(0x2101, 0xC3);    // OBSEL: size 16x32, OBJ tiles at $6000
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x10);
    ppu.Write(0x2100, 0x0F);
    SetColor(ppu, 0x80 + 1, 0x001F);  // red
    SetColor(ppu, 0x80 + 2, 0x03E0);  // green
    SetColor(ppu, 0x80 + 3, 0x7C00);  // blue
    for (int row = 0; row < 8; ++row) {
        ppu.vram[0x6000 + row] = 0x00FF;  // tile $00, colour 1
        ppu.vram[0x6100 + row] = 0xFF00;  // tile $10, colour 2
        ppu.vram[0x6200 + row] = 0xFFFF;  // tile $20, colour 3
        ppu.vram[0x6300 + row] = 0x00FF;  // tile $30, colour 1
    }
    ppu.oam[0] = 0;
    ppu.oam[1] = 0;  // OAM y is the line before the first drawn one
    ppu.oam[2] = 0;
    ppu.oam[3] = 0x80;                // vertical flip
    ppu.oam[0x200] = 0x00;            // 16x32
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[1 * 256], 0x00FF00u);  // tile row 1, not row 3
    CHECK_EQ(pixels[9 * 256], 0xFF0000u);  // tile row 0
    CHECK_EQ(pixels[17 * 256], 0xFF0000u); // second block starts at row 3
    CHECK_EQ(pixels[25 * 256], 0x0000FFu);// and row 2 below it
}

void TestSpriteNameGap() {
    Ppu ppu;
    ppu.Reset();
    HideAllSprites(ppu);
    ppu.Write(0x2101, 0x0A);    // OBJ tiles at $4000, name select 1
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x10);
    ppu.Write(0x2100, 0x0F);
    SetColor(ppu, 0x80 + 1, 0x001F);
    ppu.vram[0x6000] = 0x0080;        // tile $100 at $4000 + $2000
    ppu.oam[0] = 0;
    ppu.oam[1] = 0;  // OAM y is the line before the first drawn one
    ppu.oam[2] = 0x00;                // low byte
    ppu.oam[3] = 0x01;                // name select 1, tile $100
    ppu.oam[0x200] = 0;
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[256], 0xFF0000u);
}

void TestSpriteLinesFollowThePicture() {
    // OBSEL y is a hardware line and the frame keeps line 0 as the pre-render
    // row the picture hides, so a sprite at y = 1 starts on the first visible
    // row and one at the bottom of the screen ends on the last visible row.
    Ppu ppu;
    ppu.Reset();
    HideAllSprites(ppu);
    SetColor(ppu, 0, 0x0000);
    SetColor(ppu, 0x80 + 1, 0x001F);
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x2101, 0x00);
    ppu.Write(0x212C, 0x10);
    ppu.Write(0x2100, 0x0F);
    for (int row = 0; row < 8; ++row) ppu.vram[row] = 0x0080;  // tile 0, all rows
    ppu.oam[0] = 0;
    ppu.oam[1] = 0;
    ppu.oam[2] = 0x00;
    ppu.oam[3] = 0x00;
    ppu.oam[0x200] = 0x00;
    const auto top = Frame(ppu);
    CHECK_EQ(top[1 * 256 + 0], 0xFF0000u);   // first visible row
    CHECK_EQ(top[8 * 256 + 0], 0xFF0000u);   // last row of the sprite
    CHECK_EQ(top[9 * 256 + 0], 0x000000u);   // nothing below it

    Ppu bottom;
    bottom.Reset();
    SetColor(bottom, 0, 0x0000);
    SetColor(bottom, 0x80 + 1, 0x001F);
    bottom.Write(0x2105, 0x00);
    bottom.Write(0x2101, 0x00);
    bottom.Write(0x212C, 0x10);
    bottom.Write(0x2100, 0x0F);
    for (int row = 0; row < 8; ++row) bottom.vram[row] = 0x0080;
    bottom.oam[0] = 0;
    bottom.oam[1] = 216;   // rows 217..224, the last one shown
    bottom.oam[2] = 0x00;
    bottom.oam[3] = 0x00;
    bottom.oam[0x200] = 0x00;
    const auto tail = Frame(bottom);
    CHECK_EQ(tail[216 * 256 + 0], 0x000000u);   // one row above the sprite
    CHECK_EQ(tail[217 * 256 + 0], 0xFF0000u);
    CHECK_EQ(tail[224 * 256 + 0], 0xFF0000u);   // bottom row of the picture
}

void Test64x64Tilemap() {
    Ppu ppu;
    ppu.Reset();
    ppu.Write(0x2107, 0x07);  // BG1 map $0400, 64x64
    ppu.vram[0x0400] = 0x1111;
    ppu.vram[0x0800] = 0x2222;
    ppu.vram[0x0C00] = 0x3333;
    ppu.vram[0x1000] = 0x4444;
    CHECK_EQ(ppu.TilemapEntry(0, 0, 0), 0x1111);
    CHECK_EQ(ppu.TilemapEntry(0, 256, 0), 0x2222);
    CHECK_EQ(ppu.TilemapEntry(0, 0, 256), 0x3333);
    CHECK_EQ(ppu.TilemapEntry(0, 256, 256), 0x4444);
    CHECK_EQ(ppu.TilemapEntry(0, 512, 0), 0x1111);  // 64 tiles wrap to screen 0
    CHECK_EQ(ppu.TilemapEntry(0, 768, 0), 0x2222);  // 96 tiles wrap to screen 1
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
    ppu.Write(0x2130, 0x00);            // fixed-colour math, no subscreen
    ppu.Write(0x2131, 0x40 | 0x01);     // CGADSUB: halve, BG1
    ppu.Write(0x2107, 0x04);
    ppu.vram[0x0400] = 0x00;
    ppu.vram[0x0401] = 0x00;
    const auto pixels = Frame(ppu);
    // The sum is rounded in the 5-bit CGRAM domain: $1F + 0 halved is $0F,
    // which the DAC turns into 123, not the 127 an 8-bit halve would give.
    CHECK_EQ(pixels[0], 0x7B7B7Bu);
}

// $2130 bit 1 makes the subscreen pixel the operand of the sum. A layer that
// is opaque on both screens must therefore come back unchanged under
// "add, halve", not halved: the two operands cancel.
void TestSubscreenMathUsesSubscreenPixel() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 0, 0x0000);
    SetColor(ppu, 1, 0x7FFF);
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x01);            // BG1 on the main screen
    ppu.Write(0x212D, 0x01);            // and on the sub screen
    ppu.Write(0x2100, 0x0F);
    for (int row = 0; row < 8; ++row) ppu.vram[row * 2] = 0xFF;
    ppu.Write(0x2130, 0x02);            // CGWSEL: subscreen math
    ppu.Write(0x2131, 0x40 | 0x01);     // CGADSUB: halve, BG1
    ppu.Write(0x2107, 0x04);
    ppu.vram[0x0400] = 0x00;
    ppu.vram[0x0401] = 0x00;
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[0], 0xFFFFFFu);
}

// With the subscreen operand enabled but nothing on the subscreen, the fixed
// colour stands in for it and the sum is not halved (snes9x's MATHS1_2 takes
// the fn() branch when the sub pixel is transparent). FFMQ's intro relies on
// it: a white OBJ over an empty BG1 subscreen stays white instead of greying.
void TestSubscreenMathTransparentSubSkipsHalving() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 0, 0x0000);
    SetColor(ppu, 1, 0x7FFF);
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x01);            // BG1 on the main screen only
    ppu.Write(0x2100, 0x0F);
    for (int row = 0; row < 8; ++row) ppu.vram[row * 2] = 0xFF;
    ppu.Write(0x2130, 0x02);            // CGWSEL: subscreen math
    ppu.Write(0x2131, 0x40 | 0x01);     // CGADSUB: halve, BG1
    ppu.Write(0x2107, 0x04);
    ppu.vram[0x0400] = 0x00;
    ppu.vram[0x0401] = 0x00;
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[0], 0xFFFFFFu);
}

// Only sprites in palettes 4-7 take part in the colour math, which is what
// bsnes checks as "obj palette >= 192" and snes9x as "Palette & 4". FFMQ's
// intro flashes a red backdrop over its palette-0 logo and the logo must keep
// its colours.
void TestObjColorMathOnlyForUpperPalettes() {
    Ppu ppu;
    ppu.Reset();
    HideAllSprites(ppu);
    SetColor(ppu, 0, 0x0000);
    SetColor(ppu, 0x80 + 1, 0x0C63);   // sprite palette 0, colour 1: dark grey
    SetColor(ppu, 0xC0 + 1, 0x0C63);   // sprite palette 4, colour 1: dark grey
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x10);           // OBJ only
    ppu.Write(0x2100, 0x0F);
    for (int row = 0; row < 8; ++row) ppu.vram[row] = 0x00FF;  // colour 1 on every row
    ppu.Write(0x2130, 0x00);           // fixed-colour math
    ppu.Write(0x2131, 0x10);           // add to OBJ
    ppu.Write(0x2132, 0x3F);           // fixed colour red 31
    ppu.oam[0] = 0;
    ppu.oam[1] = 0;                    // OAM y is the line before the first drawn one
    ppu.oam[2] = 0x00;
    ppu.oam[3] = 0x00;                 // palette 0
    ppu.oam[0x200] = 0;
    auto pixels = Frame(ppu);
    CHECK_EQ(pixels[256], 0x181818u);  // palette 0: no math
    ppu.oam[3] = 0x08;                 // palette 4
    pixels = Frame(ppu);
    CHECK_EQ(pixels[256], 0xFF1818u);  // red saturated, green and blue kept
}

void TestFixedColorHalveAddsBeforeHalving() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 0, 0x0000);
    SetColor(ppu, 1, 0x001F);
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x01);
    ppu.Write(0x2100, 0x0F);
    for (int row = 0; row < 8; ++row) ppu.vram[row * 2] = 0x00FF;
    ppu.Write(0x2130, 0x00);            // fixed-colour math, no subscreen
    ppu.Write(0x2131, 0x40 | 0x01);     // halve, BG1
    ppu.Write(0x2132, 0x3F);            // fixed colour red 31
    ppu.Write(0x2107, 0x04);
    ppu.vram[0x0400] = 0x00;
    ppu.vram[0x0401] = 0x00;
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[0], 0xFF0000u);
}

void TestMode1BgPriority() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 0, 0x0000);
    SetColor(ppu, 1, 0x001F);   // BG1 palette 0 colour 1: red
    SetColor(ppu, 5, 0x03E0);   // BG3 palette 1 colour 1: green
    ppu.Write(0x212C, 0x05);    // BG1 + BG3
    ppu.Write(0x2100, 0x0F);
    ppu.Write(0x2107, 0x04);    // BG1 map $0400
    ppu.Write(0x2109, 0x10);    // BG3 map $1000
    ppu.Write(0x210B, 0x00);    // BG1 chars $0000
    ppu.Write(0x210C, 0x10);    // BG3 chars $1000
    for (int i = 0; i < 8; ++i) ppu.vram[i] = 0x00FF;          // BG1 colour 1
    for (int i = 0; i < 8; ++i) ppu.vram[0x1000 + i] = 0x00FF;  // BG3 colour 1
    ppu.vram[0x0400] = 0x0000;              // BG1: tile 0, priority 0
    ppu.vram[0x1000] = 0x2400;              // BG3: tile 0, palette 1, priority 1

    ppu.Write(0x2105, 0x01);    // mode 1, BG3 priority bit clear
    auto pixels = Frame(ppu);
    CHECK_EQ(pixels[1 * 256 + 0], 0xFF0000u);  // BG1 low is in front of BG3 high

    ppu.Write(0x2105, 0x09);    // mode 1, BG3 priority bit set
    pixels = Frame(ppu);
    CHECK_EQ(pixels[0], 0x00FF00u);  // BG3 high moves to the front
}

void TestWindowLayer2UsesWindow1() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 0, 0x001F);
    SetColor(ppu, 1, 0x03E0);
    ppu.Write(0x2105, 0x00);
    ppu.Write(0x212C, 0x02);  // BG2 on the main screen
    ppu.Write(0x2100, 0x0F);
    for (int row = 0; row < 8; ++row) ppu.vram[row] = 0x00FF;
    ppu.Write(0x2108, 0x04);  // BG2 map base $0400
    ppu.vram[0x0400] = 0x0000;
    ppu.Write(0x2126, 8);     // WH0/WH1 belong to window 1
    ppu.Write(0x2127, 15);
    ppu.Write(0x2123, 0x30);  // W12SEL: BG2 window 1 enabled, inverted
    ppu.Write(0x212E, 0x02);  // TMW: BG2 masked
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[1 * 256 + 0], 0xFF0000u);
    CHECK_EQ(pixels[10], 0x00FF00u);
}

void TestFixedColorAccumulates() {
    Ppu ppu;
    ppu.Reset();
    SetColor(ppu, 0, 0x0000);
    ppu.Write(0x2100, 0x0F);
    ppu.Write(0x2130, 0x02);  // subscreen math; no sub layers -> fixed colour
    ppu.Write(0x2131, 0x20);  // add to the backdrop
    ppu.Write(0x2132, 0x30);  // red 16
    ppu.Write(0x2132, 0x48);  // green 8
    ppu.Write(0x2132, 0x84);  // blue 4
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[0], 0x844221u);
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
    ppu.Write(0x2123, 0x03); // W12SEL: BG1 window 1 enabled, inverted
    ppu.Write(0x212E, 0x01); // TMW: BG1 masked
    const auto pixels = Frame(ppu);
    CHECK_EQ(pixels[1 * 256 + 0], 0xFF0000u);   // outside the window: backdrop (red)
    CHECK_EQ(pixels[10], 0x00FF00u);  // inside: green
}

void TestFrameHeight() {
    Ppu ppu;
    ppu.Reset();
    CHECK_EQ(ppu.Overscan(), false);
    CHECK_EQ(ppu.ActiveHeight(), 224);
    CHECK_EQ(ppu.RenderHeight(), 239);
    ppu.Write(0x2133, 0x04);
    CHECK_EQ(ppu.Overscan(), true);
    CHECK_EQ(ppu.ActiveHeight(), 239);
    CHECK_EQ(ppu.RenderHeight(), 239);
    std::vector<uint32_t> pixels(256 * 239);
    ppu.Render(pixels.data());
}
}  // namespace

int main() {
    TestCgramColor();
    TestVramAddressing();
    TestWordIncrement();
    TestVmainTilemapTranslation();
    TestBgScrollLatches();
    TestBgScrollLatchIsShared();
    TestTilemapEntry();
    TestSpriteSizeBit();
    TestSpriteHighTilePage();
    TestSpriteHighOamIndex();
    TestSpriteRangeOver();
    TestSpriteTileBudget();
    TestSpriteLeftEdge();
    TestBgCharBaseNibble();
    TestMode0Render();
    TestTransparencyAndBlank();
    TestBrightness();
    TestFlipX();
    TestMode7();
    TestMode7DirectColor();
    Test4bppPlaneRows();
    Test16x16BgTiles();
    TestOamPorts();
    TestOamHighTableBytes();
    TestOamDmaLayout();
    TestSpriteViaPorts();
    TestSpriteLinesFollowThePicture();
    TestSpriteFlipOrder();
    TestSpriteTileGridWrap();
    TestSpriteVerticalFlipBlocks();
    TestSpriteNameGap();
    Test64x64Tilemap();
    TestColorMathHalving();
    TestSubscreenMathUsesSubscreenPixel();
    TestSubscreenMathTransparentSubSkipsHalving();
    TestFixedColorHalveAddsBeforeHalving();
    TestObjColorMathOnlyForUpperPalettes();
    TestFixedColorAccumulates();
    TestWindowMask();
    TestMode1BgPriority();
    TestWindowLayer2UsesWindow1();
    TestFrameHeight();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
