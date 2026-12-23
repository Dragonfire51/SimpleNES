#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

// S-PPU: registers, VRAM/CGRAM/OAM and a scanline renderer. First slice of
// 0.4.0: BG modes 0 and 1 with 4bpp/2bpp tiles, backdrop colour, forced blank.
// Sprites, modes 2-7 and windows come next. No Windows headers: testable.
class Ppu {
public:
    static constexpr int kWidth = 256;
    static constexpr int kHeight = 224;
    static constexpr uint32_t kVramWords = 0x8000;
    static constexpr uint32_t kCgramBytes = 0x200;
    static constexpr uint32_t kOamBytes = 0x220;

    uint8_t regs[0x40] = {};
    uint16_t vram[kVramWords] = {};
    uint8_t cgram[kCgramBytes] = {};
    uint8_t oam[kOamBytes] = {};
    uint16_t vramAddress = 0;
    uint64_t vramWrites = 0;
    uint16_t vramWriteMin = 0xFFFF;
    uint16_t vramWriteMax = 0;
    uint64_t vramBlocks[256] = {};
    uint8_t vramStep = 1;     // 1, 32 or 128 units from VMAIN bits 0-1
    bool vramWord = false;    // VMAIN bit 7: step after $2119 instead of $2118
    uint16_t cgramAddress = 0;
    bool cgramLow = true;
    uint16_t oamAddress = 0;  // 9-bit word address; bit 8 selects the high table
    uint8_t oamFlip = 0;      // 0 = low byte of the pair, 1 = high byte
    uint8_t latch = 0;          // $2139/$213A style low/high latch
    uint8_t m7Latch = 0;
    uint8_t latchedH = 0;
    uint8_t latchedV = 0;
    int16_t m7a = 0x0100, m7b = 0, m7c = 0, m7d = 0x0100;
    int16_t m7x = 0, m7y = 0;
    bool needMultiply = false;
    int32_t multiplyResult = 0;
    uint16_t bgH[4] = {};
    uint16_t bgV[4] = {};
    uint8_t scrollLatch[8] = {};
    uint8_t m7byte = 0;  // shared latch: each M7 write takes the previous byte as low
    uint64_t frames = 0;

    void Reset() {
        std::memset(regs, 0, sizeof(regs));
        std::memset(vram, 0, sizeof(vram));
        std::memset(cgram, 0, sizeof(cgram));
        std::memset(oam, 0, sizeof(oam));
        vramAddress = 0;
        vramStep = 1;
        vramWord = false;
        cgramAddress = 0;
        cgramLow = true;
        oamAddress = 0;
        oamFlip = 0;
        m7a = m7d = 0x0100;
        m7b = m7c = 0;
        m7x = m7y = 0;
        m7byte = 0;
        needMultiply = false;
        multiplyResult = 0;
        std::memset(bgH, 0, sizeof(bgH));
        std::memset(bgV, 0, sizeof(bgV));
        std::memset(scrollLatch, 0, sizeof(scrollLatch));
        latchedH = latchedV = 0;
        frames = 0;
    }

    uint8_t Inidisp() const { return regs[0x00]; }
    bool ForcedBlank() const { return (regs[0x00] & 0x80) != 0; }
    int Brightness() const { return regs[0x00] & 0x0F; }
    int BgMode() const { return regs[0x05] & 0x07; }
    bool BgEnabled(int layer) const { return (regs[0x2C] & (1u << layer)) != 0; }

    // Only the H/V counters answer: everything else reads as open bus for now.
    uint8_t Read(uint32_t address) {
        switch (address & 0x3F) {
            case 0x37:  // SLHV: latch the counters
                latchedH = 0x01;
                latchedV = 0x00;
                return 0xFF;
            case 0x34:  // MPYL
            case 0x35:  // MPYM
            case 0x36: {  // MPYH
                if (needMultiply) {
                    multiplyResult = int32_t(m7a) * int32_t(int16_t(m7b) >> 8);
                    needMultiply = false;
                }
                return uint8_t(uint32_t(multiplyResult) >> ((address & 3) * 8));
            }
            case 0x38: return latchedH;  // OPHCT low
            case 0x39: return 0;         // OPHCT high
            case 0x3A: return latchedV;  // OPVCT low
            case 0x3B: return 0;         // OPVCT high
            default: return 0xFF;
        }
    }

    void Write(uint32_t address, uint8_t value) {
        const uint32_t offset = address & 0x3F;
        if (offset != 0x18 && offset != 0x19 && offset != 0x22 && offset != 0x21 &&
            offset != 0x16 && offset != 0x17) {
            regs[offset] = value;
        }
        switch (offset) {
            case 0x15: {
                const uint8_t steps[4] = {1, 32, 128, 128};
                vramStep = steps[value & 0x03];
                vramWord = (value & 0x80) != 0;
                break;
            }
            case 0x16:
                vramAddress = uint16_t((vramAddress & 0xFF00) | value);
                break;
            case 0x17:
                vramAddress = uint16_t((vramAddress & 0x00FF) | (value << 8));
                break;
            case 0x18:
                NoteVramWrite();
                vram[vramAddress & 0x7FFF] =
                    uint16_t((vram[vramAddress & 0x7FFF] & 0xFF00) | value);
                if (!vramWord) AdvanceVram();
                break;
            case 0x19:
                NoteVramWrite();
                vram[vramAddress & 0x7FFF] =
                    uint16_t((vram[vramAddress & 0x7FFF] & 0x00FF) | (uint16_t(value) << 8));
                if (vramWord) AdvanceVram();
                break;
            case 0x21:
                cgramAddress = value;
                cgramLow = true;
                break;
            case 0x22:
                if (cgramLow) {
                    cgram[(cgramAddress << 1) & 0x1FF] = value;
                } else {
                    cgram[((cgramAddress << 1) | 1) & 0x1FF] = value;
                    cgramAddress = uint16_t((cgramAddress + 1) & 0xFF);
                }
                cgramLow = !cgramLow;
                break;
            case 0x02:  // OAMADDL
                oamAddress = uint16_t(((regs[0x03] & 1) << 8) | value);
                oamFlip = 0;
                break;
            case 0x03:  // OAMADDH: bit 0 is address bit 8, bit 7 enables priority rotation
                oamAddress = uint16_t(((value & 1) << 8) | regs[0x02]);
                oamFlip = 0;
                break;
            case 0x04:  // OAMDATA: pairs of bytes; bit 8 addresses the 32-byte high table
                if (oamAddress & 0x100) {
                    oam[0x200 + ((oamAddress & 0x0F) << 1) + oamFlip] = value;
                } else {
                    oam[((oamAddress & 0xFF) << 1) + oamFlip] = value;
                }
                oamFlip ^= 1;
                if (!oamFlip) oamAddress = uint16_t((oamAddress + 1) & 0x1FF);
                break;
            case 0x0D: case 0x0F: case 0x11: case 0x13: {  // BG1-4 HOFS
                const int layer = (offset - 0x0D) / 2;
                if (!scrollLatch[layer]) {
                    bgH[layer] = uint16_t((bgH[layer] & 0x300) | value);
                } else {
                    bgH[layer] = uint16_t((bgH[layer] & 0xFF) | ((value & 0x03) << 8));
                }
                scrollLatch[layer] ^= 1;
                break;
            }
            case 0x0E: case 0x10: case 0x12: case 0x14: {  // BG1-4 VOFS
                const int layer = (offset - 0x0E) / 2;
                if (!scrollLatch[4 + layer]) {
                    bgV[layer] = uint16_t((bgV[layer] & 0x300) | value);
                } else {
                    bgV[layer] = uint16_t((bgV[layer] & 0xFF) | ((value & 0x03) << 8));
                }
                scrollLatch[4 + layer] ^= 1;
                break;
            }
            case 0x1B: WriteM7(m7a, value); needMultiply = true; break;
            case 0x1C: WriteM7(m7b, value); needMultiply = true; break;
            case 0x1D: WriteM7(m7c, value); break;
            case 0x1E: WriteM7(m7d, value); break;
            case 0x1F: WriteM7(m7x, value); break;
            case 0x20: WriteM7(m7y, value); break;
            default:
                break;
        }
    }

    void NoteVramWrite() {
        ++vramWrites;
        if (vramAddress < vramWriteMin) vramWriteMin = vramAddress;
        if (vramAddress > vramWriteMax) vramWriteMax = vramAddress;
        ++vramBlocks[(vramAddress >> 7) & 0xFF];
    }

    void AdvanceVram() {
        vramAddress = uint16_t((vramAddress + vramStep) & 0x7FFF);
    }

    uint32_t Color(int index) const {
        const uint16_t bgr = uint16_t(cgram[(index << 1) & 0x1FF] |
                                      (uint16_t(cgram[((index << 1) | 1) & 0x1FF]) << 8));
        // 5 bits per channel expand to 8 with (v << 3) | (v >> 2), like the DAC.
        const uint32_t r5 = bgr & 0x1F, g5 = (bgr >> 5) & 0x1F, b5 = (bgr >> 10) & 0x1F;
        const uint32_t r = (r5 << 3) | (r5 >> 2);
        const uint32_t g = (g5 << 3) | (g5 >> 2);
        const uint32_t b = (b5 << 3) | (b5 >> 2);
        return (r << 16) | (g << 8) | b;
    }

    // Renders one 256x224 frame as 0x00RRGGBB.
    void Render(uint32_t* out) {
        for (int y = 0; y < kHeight; ++y) RenderLine(out, y);
        ++frames;
    }

    // One scanline with the registers as they stand now. The frame loop calls
    // this after HDMA and after any IRQ handler that changed the PPU registers.
    void RenderLine(uint32_t* out, int y) {
        if (y < 0 || y >= kHeight) return;
        const uint32_t backdrop = Color(0);
        for (int x = 0; x < kWidth; ++x) out[y * kWidth + x] = backdrop;
        if (ForcedBlank()) return;
        const int mode = BgMode();
        if (mode == 0) {
            for (int layer = 0; layer < 4; ++layer) RenderBg(out, layer, 2, y);
        } else if (mode == 2) {
            RenderBg(out, 0, 4, y);
            RenderBg(out, 1, 4, y);
        } else if (mode == 3) {
            RenderBg(out, 0, 8, y);
            RenderBg(out, 1, 4, y);
        } else if (mode == 4) {
            RenderBg(out, 0, 8, y);
            RenderBg(out, 1, 2, y);
        } else if (mode == 5) {
            RenderBg(out, 0, 4, y);
            RenderBg(out, 1, 2, y);
        } else if (mode == 6) {
            RenderBg(out, 0, 4, y);
        } else if (mode == 7) {
            RenderMode7(out, y);
        } else if (mode == 1) {
            RenderBg(out, 0, 4, y);
            RenderBg(out, 1, 4, y);
            RenderBg(out, 2, 2, y);
        }
        RenderSprites(out, y);
    }

    // Tilemap entry for a screen position, honouring the 32x32/64x32 layout bits.
    uint16_t TilemapEntry(int layer, int px, int py, int tileSize = 8) const {
        const uint32_t mapBase = uint32_t(regs[0x07 + layer] & 0xFC) << 8;
        const uint32_t charBase = uint32_t(regs[0x0B + layer] & 0x0F) << 12;
        (void)charBase;
        const int sizeBits = regs[0x07 + layer] & 0x03;
        const int width = (sizeBits & 1) ? 64 : 32;
        const int height = (sizeBits & 2) ? 64 : 32;
        int tileX = px / tileSize;
        int tileY = py / tileSize;
        const int screenX = (width == 64 && tileX >= 32) ? 1 : 0;
        const int screenY = (height == 64 && tileY >= 32) ? 1 : 0;
        tileX &= 31;
        tileY &= 31;
        uint32_t address = mapBase + uint32_t(screenX) * 0x400;
        if (screenY) address += uint32_t(width == 64 ? 0x800 : 0x400);
        address += uint32_t(tileY) * 32 + uint32_t(tileX);
        return vram[address & 0x7FFF];
    }

private:
    static constexpr int kSpriteSizes[8][4] = {
        {8, 8, 16, 16}, {8, 8, 32, 32}, {8, 8, 64, 64}, {16, 16, 32, 32},
        {16, 16, 64, 64}, {32, 32, 64, 64}, {16, 32, 32, 64}, {16, 32, 32, 64},
    };

    void RenderSprites(uint32_t* out, int onlyY = -1) {
        if (!(regs[0x2C] & 0x10)) return;  // $212C bit 4: OBJ enabled
        const uint8_t objsel = regs[0x01];
        const int sizeCode = (objsel >> 5) & 0x07;
        const uint32_t charBase = uint32_t(objsel & 0x07) << 13;
        const uint32_t nameGap = uint32_t((objsel >> 3) & 0x03) << 12;
        // Higher OAM entries have lower priority, so draw 127..0 and let the
        // earlier (lower-numbered) sprites overwrite the later ones.
        for (int i = 127; i >= 0; --i) {
            const uint8_t base = uint8_t(i * 4);
            const uint8_t attr = oam[base + 3];
            const uint8_t high = oam[0x200 + (i >> 2)];
            const int shift = (i & 3) * 2;
            const int xHigh = ((high >> shift) & 1) << 8;
            const bool big = ((high >> (shift + 1)) & 1) != 0;
            const int spriteW = kSpriteSizes[sizeCode][big ? 2 : 0];
            const int spriteH = kSpriteSizes[sizeCode][big ? 3 : 1];
            const int x0 = int(oam[base]) + xHigh;
            const int y0 = oam[base + 1] + 1;
            if (x0 >= 256 && x0 < 512 - 256) continue;
            const int tile = oam[base + 2] | ((attr & 1) << 8);
            const int palette = 128 + ((attr & 0x0E) << 3);
            const bool flipX = (attr & 0x40) != 0;
            const bool flipY = (attr & 0x80) != 0;
            const int tilesX = (spriteW + 7) / 8;
            const int tilesY = (spriteH + 7) / 8;
            for (int ty = 0; ty < tilesY; ++ty) {
                for (int tx = 0; tx < tilesX; ++tx) {
                    const int sequence = ty * 16 + tx;
                    const int tileNumber = (tile + sequence) & 0x1FF;
                    const uint32_t address = charBase +
                        (tileNumber >= 0x100 ? 0x1000u + nameGap : 0u) +
                        uint32_t(tileNumber & 0xFF) * 16u;
                    for (int py = 0; py < 8; ++py) {
                        for (int px = 0; px < 8; ++px) {
                            const int sx = x0 + tx * 8 + (flipX ? 7 - px : px);
                            const int sy = y0 + ty * 8 + (flipY ? 7 - py : py);
                            if (onlyY >= 0 && sy != onlyY) continue;
                            if (sx < 0 || sx >= kWidth || sy < 0 || sy >= kHeight) continue;
                            int color = 0;
                            for (int bit = 0; bit < 4; bit += 2) {
                                const uint32_t plane = address + uint32_t(py) + (bit ? 8u : 0u);
                                const uint8_t low = uint8_t(vram[plane & 0x7FFF] & 0xFF);
                                const uint8_t high = uint8_t(vram[plane & 0x7FFF] >> 8);
                                color |= ((low >> (7 - px)) & 1) << bit;
                                color |= ((high >> (7 - px)) & 1) << (bit + 1);
                            }
                            if (color == 0) continue;
                            out[sy * kWidth + sx] = ApplyMath(-1, Color(palette + color));
                        }
                    }
                }
            }
        }
    }

    // $212E TMW gates each layer; W12SEL/W34SEL pick the window and inversion,
    // WH0-WH3 give the left/right edges. Approximation: the logical OR of the
    // two windows per layer, without the per-window combine logic.
    bool WindowAllows(int layer, int x) const {
        if (!(regs[0x2E] & (1u << layer))) return true;
        const uint8_t select = (layer < 2) ? regs[0x23] : regs[0x24];
        const int shift = (layer & 1) * 4;
        if (((select >> (shift + 1)) & 1) == 0) return true;
        const bool invert = ((select >> (shift + 2)) & 1) != 0;
        const int left = regs[0x26 + (layer & 1)];
        const int right = regs[0x27 + (layer & 1)];
        const bool inside = x >= left && x <= right;
        return invert ? !inside : inside;
    }

    // $2130 CGWSEL bit 1 enables colour math; $2131 CGADSUB picks subtract
    // (bit 7), halving (bit 6) and the layers (bits 0-4, 4 = OBJ).
    uint32_t ApplyMath(int layer, uint32_t color) const {
        if ((regs[0x30] & 0x02) == 0) return color;
        const uint8_t adsub = regs[0x31];
        const int bit = (layer < 0) ? 4 : layer;
        if (((adsub >> bit) & 1) == 0) return color;
        const bool subtract = (adsub & 0x80) != 0;
        const bool halve = (adsub & 0x40) != 0;
        int r = int((color >> 16) & 0xFF);
        int g = int((color >> 8) & 0xFF);
        int b = int(color & 0xFF);
        if (halve) {
            r >>= 1; g >>= 1; b >>= 1;
        } else {
            const uint8_t coldata = regs[0x32];
            const int value = coldata & 0x1F;
            const int scaled = (value << 3) | (value >> 2);
            if (coldata & 0x20) r = subtract ? r - scaled : r + scaled;
            if (coldata & 0x40) g = subtract ? g - scaled : g + scaled;
            if (coldata & 0x80) b = subtract ? b - scaled : b + scaled;
            r = std::clamp(r, 0, 255);
            g = std::clamp(g, 0, 255);
            b = std::clamp(b, 0, 255);
        }
        return (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
    }

    void WriteM7(int16_t& reg, uint8_t value) {
        reg = int16_t(m7byte | (value << 8));
        m7byte = value;
    }

    static int SignExtend13(int value) {
        value &= 0x1FFF;
        return (value & 0x1000) ? value - 0x2000 : value;
    }

    void RenderMode7(uint32_t* out, int onlyY = -1) {
        if (!BgEnabled(0)) return;
        const bool wrap = (regs[0x1A] & 0x80) != 0;
        const bool flipX = (regs[0x1A] & 0x01) != 0;
        const bool flipY = (regs[0x1A] & 0x02) != 0;
        // M7X/M7Y and the BG1 scroll registers (M7HOFS/M7VOFS) are 13-bit signed.
        const int cx = SignExtend13(m7x);
        const int cy = SignExtend13(m7y);
        const int hofs = SignExtend13(bgH[0]);
        const int vofs = SignExtend13(bgV[0]);
        const int firstY = onlyY >= 0 ? onlyY : 0;
        const int lastY = onlyY >= 0 ? onlyY : kHeight - 1;
        for (int y = firstY; y <= lastY; ++y) {
            const int sy = flipY ? (kHeight - 1 - y) : y;
            for (int x = 0; x < kWidth; ++x) {
                const int sx = flipX ? (kWidth - 1 - x) : x;
                const int64_t dx = sx + hofs - cx;
                const int64_t dy = sy + vofs - cy;
                int64_t tx = (int64_t(m7a) * dx + int64_t(m7b) * dy + (int64_t(cx) << 8)) >> 8;
                int64_t ty = (int64_t(m7c) * dx + int64_t(m7d) * dy + (int64_t(cy) << 8)) >> 8;
                if (!wrap && (((tx | ty) & ~int64_t(0x3FF)) != 0)) continue;
                const int px = int(tx) & 0x3FF;
                const int py = int(ty) & 0x3FF;
                // Mode 7: the 128x128 tilemap lives in the low bytes of VRAM and
                // the 8x8 character data in the high bytes.
                const int tile = vram[((py >> 3) * 128 + (px >> 3)) & 0x7FFF] & 0xFF;
                const int color = vram[(tile * 64 + (py & 7) * 8 + (px & 7)) & 0x7FFF] >> 8;
                if (color == 0) continue;
                if (!WindowAllows(0, x)) continue;
                out[y * kWidth + x] = ApplyMath(0, Color(color));
            }
        }
    }

    void RenderBg(uint32_t* out, int layer, int bpp, int onlyY = -1) {
        if (!BgEnabled(layer)) return;
        const bool charLow = layer < 2;
        const uint8_t charReg = charLow ? 0x0B : 0x0C;
        const int nibble = (layer & 1) ? 4 : 0;
        const uint32_t charBase = uint32_t((regs[charReg] >> nibble) & 0x0F) << 12;
        const int mosaic = ((regs[0x06] >> (layer + 4)) & 1) ? ((regs[0x06] & 0x0F) + 1) : 1;
        const int firstY = onlyY >= 0 ? onlyY : 0;
        const int lastY = onlyY >= 0 ? onlyY : kHeight - 1;
        for (int y = firstY; y <= lastY; ++y) {
            for (int x = 0; x < kWidth; ++x) {
                const int sx = (mosaic > 1 && (x % mosaic) ? x - (x % mosaic) : x) + bgH[layer];
                const int sy = (mosaic > 1 && (y % mosaic) ? y - (y % mosaic) : y) + bgV[layer];
                if (!WindowAllows(layer, x)) continue;
                const int tileSize = ((regs[0x05] >> (4 + layer)) & 1) ? 16 : 8;
                const uint16_t entry = TilemapEntry(layer, sx, sy, tileSize);
                const int palette = (entry >> 10) & 0x07;
                const bool flipX = (entry & 0x4000) != 0;
                const bool flipY = (entry & 0x8000) != 0;
                int fineX = sx % tileSize;
                int fineY = sy % tileSize;
                if (flipX) fineX = tileSize - 1 - fineX;
                if (flipY) fineY = tileSize - 1 - fineY;
                int tile = entry & 0x03FF;
                if (tileSize == 16) tile = (tile + (fineY >> 3) * 16 + (fineX >> 3)) & 0x03FF;
                const int px = fineX & 7;
                const int py = fineY & 7;
                const uint32_t tileAddress = charBase + uint32_t(tile) * uint32_t(bpp * 4);
                int color = 0;
                if (bpp == 2) {
                    const uint16_t plane = vram[(tileAddress + uint32_t(py)) & 0x7FFF];
                    color = int(((plane >> (7 - px)) & 1) | (((plane >> (15 - px)) & 1) << 1));
                } else {
                    for (int bit = 0; bit < bpp; bit += 2) {
                        const uint32_t plane = tileAddress + uint32_t(py) +
                                               uint32_t((bit / 2) * 8);
                        const uint16_t word = vram[plane & 0x7FFF];
                        const uint8_t low = uint8_t(word & 0xFF);
                        const uint8_t high = uint8_t(word >> 8);
                        color |= ((low >> (7 - px)) & 1) << bit;
                        color |= ((high >> (7 - px)) & 1) << (bit + 1);
                    }
                }
                if (color == 0) continue;  // transparent: lower layers show through
                out[y * kWidth + x] = ApplyMath(layer, Color(palette * (1 << bpp) + color));
            }
        }
    }
};
