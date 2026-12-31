#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include "serialize.h"

// INIDISP ($2100) dims each 5-bit channel through this ramp. It is not a
// multiply: snes9x's mul_brightness table (its IPPU.XB) is the measured curve,
// and applying it when the colour is built -- rather than scaling the finished
// pixel -- is what keeps colour math on dimmed frames rounding like the
// reference. Row 15 is the identity.
inline constexpr uint8_t kBrightnessRamp[16][32] = {
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
         0, 0, 0, 0},  //  0
        {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2,
         2, 2, 2, 2},  //  1
        {0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3, 4,
         4, 4, 4, 4},  //  2
        {0, 0, 0, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5,
         6, 6, 6, 6},  //  3
        {0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 5, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7,
         7, 8, 8, 8},  //  4
        {0, 0, 1, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 5, 6, 6, 6, 7, 7, 7, 8, 8, 8, 9, 9,
         9, 10, 10, 10},  //  5
        {0, 0, 1, 1, 2, 2, 2, 3, 3, 4, 4, 4, 5, 5, 6, 6, 6, 7, 7, 8, 8, 8, 9, 9, 10, 10, 10,
         11, 11, 12, 12, 12},  //  6
        {0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12,
         12, 13, 13, 14, 14, 14},  //  7
        {0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13,
         13, 14, 14, 15, 15, 16, 17},  //  8
        {0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 7, 7, 8, 8, 9, 10, 10, 11, 11, 12, 13, 13, 14, 14,
         15, 16, 16, 17, 17, 18, 19},  //  9
        {0, 1, 1, 2, 3, 3, 4, 5, 5, 6, 7, 7, 8, 9, 9, 10, 11, 11, 12, 13, 13, 14, 15, 15,
         16, 17, 17, 18, 19, 19, 20, 21},  // 10
        {0, 1, 1, 2, 3, 4, 4, 5, 6, 7, 7, 8, 9, 10, 10, 11, 12, 12, 13, 14, 15, 15, 16, 17,
         18, 18, 19, 20, 21, 21, 22, 23},  // 11
        {0, 1, 2, 2, 3, 4, 5, 6, 6, 7, 8, 9, 10, 10, 11, 12, 13, 14, 14, 15, 16, 17, 18, 18,
         19, 20, 21, 22, 22, 23, 24, 25},  // 12
        {0, 1, 2, 3, 3, 4, 5, 6, 7, 8, 9, 10, 10, 11, 12, 13, 14, 15, 16, 16, 17, 18, 19,
         20, 21, 22, 23, 23, 24, 25, 26, 27},  // 13
        {0, 1, 2, 3, 4, 5, 6, 7, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
         21, 22, 23, 24, 25, 26, 27, 28, 29},  // 14
        {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22,
         23, 24, 25, 26, 27, 28, 29, 30, 31},  // 15
};

// S-PPU: registers, VRAM/CGRAM/OAM and a scanline renderer. First slice of
// 0.4.0: BG modes 0 and 1 with 4bpp/2bpp tiles, backdrop colour, forced blank.
// Sprites, modes 2-7 and windows come next. No Windows headers: testable.
class Ppu {
public:
    static constexpr int kWidth = 256;
    // Per-line OBJ limits: 32 sprites and 34 tile columns.
    static constexpr int kSpritesPerLine = 32;
    static constexpr int kSpriteTilesPerLine = 34;
    static constexpr int kHeight = 239;  // full NTSC frame, including overscan
    static constexpr int kVisibleHeight = 224;
    static constexpr uint32_t kVramWords = 0x8000;
    static constexpr uint32_t kCgramBytes = 0x200;
    static constexpr uint32_t kOamBytes = 0x220;
    // Read-only views used by the host tools and tests.
    const uint8_t* Oam() const { return oam; }
    // Raw VRAM bytes, so a recording can be audited against a reference core.
    const uint8_t* VramBytes() const { return reinterpret_cast<const uint8_t*>(vram); }
    const uint16_t* VramData() const { return vram; }
    const uint8_t* CgramData() const { return cgram; }
    uint8_t Reg(int offset) const { return regs[offset & 0xFF]; }

    uint8_t regs[0x40] = {};
    bool m_pal = false;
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
    uint16_t vramMask1 = 0;   // VMAIN bits 2-3: tilemap translation window
    uint16_t vramFullGraphicCount = 0;
    uint16_t vramShift = 0;
    uint16_t cgramAddress = 0;
    bool cgramLow = true;
    uint16_t oamAddress = 0;  // 10-bit byte address; bit 9 selects the high table
    uint8_t oamLatch = 0;     // first byte of the low-table pair
    uint8_t fixedColor[3] = {};  // COLDATA red/green/blue, 5 bits each
    // $2132 through the brightness ramp, 5 bits per channel, resolved once
    // per line because the colour math runs per pixel.
    int mathFixed[3] = {0, 0, 0};
    int8_t mathLayer[kWidth] = {};  // layer that won each column of the line
    static constexpr int8_t kObjNoMath = -2;  // OBJ in palette 0-3: never math'd
    // $213E bits 6 (range over) and 7 (time over), set while a line drops
    // sprites past the 32-sprite or 34-tile limit, cleared at vblank.
    uint8_t stat77 = 0;
    // Decoded BG layers for the line being rendered: bgPix is the colour the
    // palette gives, bgPrio is 0 for transparent and 1/2 for the low and high
    // priority band of the tile.
    // CGRAM plus INIDISP resolved once per line instead of per pixel. The key
    // changes whenever CGRAM is written (HDMA colour cycling writes it every
    // line) or the brightness moves.
    uint32_t linePal[kWidth] = {};
    // Decoded BG layers for the line being rendered: the palette colour and the
    // priority band (0 transparent, 1 low, 2 high) of every column.
    uint32_t bgPix[4 * kWidth] = {};
    uint8_t bgPrio[4 * kWidth] = {};
    // Columns each layer actually painted, per band, so the priority chain
    // walks those instead of scanning the whole line again.
    uint8_t bgCols[4][2][kWidth] = {};
    uint16_t bgColsN[4][2] = {};
    uint8_t bgDecoded = 0;  // layers already decoded for this line
    uint32_t linePalKey = 0xFFFFFFFFu;
    uint32_t cgramSerial = 0;
    uint8_t sprIndex[kSpritesPerLine] = {};
    uint8_t sprTiles[kSpritesPerLine] = {};  // tile columns on screen
    uint8_t sprDraw[kSpritesPerLine] = {};   // of those, the budget allows
    int sprLineCount = 0;
    int sprLineY = -1;
    // Per column window decisions for the line being drawn: whether the
    // colour window forbids the sum and whether it clips the colour to black.
    uint8_t lineMath[kWidth] = {};
    uint8_t lineClip[kWidth] = {};
    // OBJ window per column ($212E bit 4), rebuilt only when a window
    // register moves.
    uint8_t sprWin[kWidth] = {};
    uint32_t sprWinKey = 0;
    uint8_t latch = 0;          // $2139/$213A style low/high latch
    uint8_t m7Latch = 0;
    int beamH = 0;
    int beamV = 0;
    // $2137 latches beamH/beamV into $213C/$213D. $4201 bit 7 gates the latch,
    // $213F reports it and resets both byte flip-flops.
    bool latchEnable = false;
    bool counterLatch = false;
    bool hFlip = false;
    bool vFlip = false;
    bool fieldFlag = false;
    uint16_t latchedH = 0;
    uint16_t latchedV = 0;
    uint8_t mdr = 0;
    int16_t m7a = 0x0100, m7b = 0, m7c = 0, m7d = 0x0100;
    int16_t m7x = 0, m7y = 0;
    bool needMultiply = false;
    int32_t multiplyResult = 0;
    uint16_t bgH[4] = {};
    uint16_t bgV[4] = {};
    // Hardware shares two latches across every BG scroll register: each write
    // completes the previous byte, and games (and HDMA) rely on that.
    uint8_t bgofsPPU1 = 0;
    uint8_t bgofsPPU2 = 0;
    uint8_t m7byte = 0;  // shared latch: each M7 write takes the previous byte as low
    uint64_t frames = 0;

    void Reset() {
        std::memset(regs, 0, sizeof(regs));
        std::memset(vram, 0, sizeof(vram));
        // Power-on CGRAM is undefined on real hardware. snes9x fills it with a
        // gradient test pattern, and games that read a palette entry they never
        // wrote (FFMQ's title text does) look different unless the fill matches.
        for (int c = 0; c < 256; ++c) {
            const uint16_t bgr = uint16_t(((c & 7) << 2) |
                                          ((((c >> 3) & 7) << 2) << 5) |
                                          ((((c >> 6) & 2) << 3) << 10));
            cgram[c * 2] = uint8_t(bgr);
            cgram[c * 2 + 1] = uint8_t(bgr >> 8);
        }
        std::memset(oam, 0, sizeof(oam));
        vramAddress = 0;
        vramStep = 1;
        vramWord = false;
        vramMask1 = 0;
        vramFullGraphicCount = 0;
        vramShift = 0;
        cgramAddress = 0;
        cgramLow = true;
        oamAddress = 0;
        oamLatch = 0;
        m7a = m7d = 0x0100;
        m7b = m7c = 0;
        m7x = m7y = 0;
        m7byte = 0;
        std::memset(fixedColor, 0, sizeof(fixedColor));
        needMultiply = false;
        multiplyResult = 0;
        std::memset(bgH, 0, sizeof(bgH));
        std::memset(bgV, 0, sizeof(bgV));
        bgofsPPU1 = bgofsPPU2 = 0;
        latchedH = latchedV = 0;
        latchEnable = counterLatch = false;
        hFlip = vFlip = fieldFlag = false;
        mdr = 0;
        frames = 0;
        stat77 = 0;
        sprLineCount = 0;
        sprLineY = -1;
    }

    // $213E reports the range/time over flags of the frame that just ended;
    // the PPU clears them when vblank starts.
    void BeginVBlank() {
        stat77 = 0;
        sprLineY = -1;
    }

    // Savestate block: VRAM, CGRAM, OAM, the forty registers and the internal
    // latches. Without it a load left the picture to whatever the game redrew.
    void Serialize(state::Writer& out) const {
        out.Tag("PPU1");
        out.Bytes(regs, sizeof regs);
        for (uint16_t word : vram) out.U16(word);
        out.Bytes(cgram, sizeof cgram);
        out.Bytes(oam, sizeof oam);
        out.U16(vramAddress);
        out.U16(vramWriteMin);
        out.U16(vramWriteMax);
        out.U8(vramStep);
        out.Bool(vramWord);
        out.U16(vramMask1);
        out.U16(vramFullGraphicCount);
        out.U16(vramShift);
        out.U16(cgramAddress);
        out.Bool(cgramLow);
        out.U16(oamAddress);
        out.U8(oamLatch);
        out.Bytes(fixedColor, sizeof fixedColor);
        out.U8(latch);
        out.U8(m7Latch);
        out.U16(latchedH);
        out.U16(latchedV);
        out.U8(uint8_t(latchEnable | (counterLatch << 1) | (hFlip << 2) | (vFlip << 3) |
                     (fieldFlag << 4)));
        out.U8(mdr);
        out.I32(beamH);
        out.I32(beamV);
        out.I16(m7a);
        out.I16(m7b);
        out.I16(m7c);
        out.I16(m7d);
        out.I16(m7x);
        out.I16(m7y);
        out.Bool(needMultiply);
        out.I32(multiplyResult);
        for (uint16_t value : bgH) out.U16(value);
        for (uint16_t value : bgV) out.U16(value);
        out.U8(bgofsPPU1);
        out.U8(bgofsPPU2);
        out.U8(m7byte);
        out.U64(frames);
        out.U32(kFieldCount);
    }

    bool Deserialize(state::Reader& in) {
        if (!in.Tag("PPU1")) return false;
        in.Bytes(regs, sizeof regs);
        for (uint16_t& word : vram) word = in.U16();
        in.Bytes(cgram, sizeof cgram);
        in.Bytes(oam, sizeof oam);
        vramAddress = in.U16();
        vramWriteMin = in.U16();
        vramWriteMax = in.U16();
        vramStep = in.U8();
        vramWord = in.Bool();
        vramMask1 = in.U16();
        vramFullGraphicCount = in.U16();
        vramShift = in.U16();
        cgramAddress = in.U16();
        cgramLow = in.Bool();
        oamAddress = in.U16();
        oamLatch = in.U8();
        in.Bytes(fixedColor, sizeof fixedColor);
        latch = in.U8();
        m7Latch = in.U8();
        latchedH = in.U16();
        latchedV = in.U16();
        {
            const uint8_t flags = in.U8();
            latchEnable = (flags & 0x01) != 0;
            counterLatch = (flags & 0x02) != 0;
            hFlip = (flags & 0x04) != 0;
            vFlip = (flags & 0x08) != 0;
            fieldFlag = (flags & 0x10) != 0;
        }
        mdr = in.U8();
        beamH = in.I32();
        beamV = in.I32();
        m7a = in.I16();
        m7b = in.I16();
        m7c = in.I16();
        m7d = in.I16();
        m7x = in.I16();
        m7y = in.I16();
        needMultiply = in.Bool();
        multiplyResult = in.I32();
        for (uint16_t& value : bgH) value = in.U16();
        for (uint16_t& value : bgV) value = in.U16();
        bgofsPPU1 = in.U8();
        bgofsPPU2 = in.U8();
        m7byte = in.U8();
        frames = in.U64();
        // CGRAM, OAM and the registers just changed behind the caches' backs.
        linePalKey = 0xFFFFFFFFu;
        sprLineY = -1;
        stat77 = 0;
        return in.Ok() && in.U32() == kFieldCount;
    }

    uint8_t Inidisp() const { return regs[0x00]; }
    bool ForcedBlank() const { return (regs[0x00] & 0x80) != 0; }
    int Brightness() const { return regs[0x00] & 0x0F; }
    int BgMode() const { return regs[0x05] & 0x07; }
    bool BgEnabled(int layer) const { return (regs[0x2C] & (1u << layer)) != 0; }
    bool Overscan() const { return (regs[0x33] & 0x04) != 0; }
    void SetPal(bool pal) { m_pal = pal; }
    bool IsPal() const { return m_pal; }
    // Timing height: 224 lines normally, 239 when SETINI bit 2 is set. FEDA
    // leaves SETINI clear but still draws narration in lines 224-238, so the
    // frame buffer always renders the full 239 lines; only the vblank length
    // follows the real mode.
    // PAL frames have 312 lines and always show the full 239; NTSC shows 224
    // unless SETINI asks for the overscan lines too.
    int ActiveHeight() const { return (m_pal || Overscan()) ? kHeight : kVisibleHeight; }
    int RenderHeight() const { return kHeight; }

    // Only the H/V counters answer: everything else reads as open bus for now.
    uint8_t Read(uint32_t address) {
        switch (address & 0x3F) {
            case 0x37:  // SLHV: reading latches the counters, if $4201 bit 7 allows
                if (latchEnable) {
                    latchedH = uint16_t(beamH & 0x1FF);
                    latchedV = uint16_t(beamV & 0x1FF);
                    counterLatch = true;
                }
                return mdr;
            case 0x34:  // MPYL
            case 0x35:  // MPYM
            case 0x36: {  // MPYH
                if (needMultiply) {
                    multiplyResult = int32_t(m7a) * int32_t(int16_t(m7b) >> 8);
                    needMultiply = false;
                }
                return uint8_t(uint32_t(multiplyResult) >> ((address & 3) * 8));
            }
            case 0x3C:  // OPHCT: low byte, then the high byte with bit 8 in bit 0
                if (!hFlip) {
                    hFlip = true;
                    mdr = uint8_t(latchedH);
                } else {
                    hFlip = false;
                    mdr = uint8_t((latchedH >> 8) | (mdr & 0xFE));
                }
                return mdr;
            case 0x3D:  // OPVCT: same flip-flop, for the vertical counter
                if (!vFlip) {
                    vFlip = true;
                    mdr = uint8_t(latchedV);
                } else {
                    vFlip = false;
                    mdr = uint8_t((latchedV >> 8) | (mdr & 0xFE));
                }
                return mdr;
            case 0x3E:  // STAT77: range/time over, plus the PPU1 version
                mdr = uint8_t((mdr & 0x10) | stat77 | 0x01);
                return mdr;
            case 0x3F: {          // STAT78: field, region and the latch flag
                // Bit 6 reports a latch since the last read here, and stays set
                // while $4201 bit 7 is clear (bsnes STAT78).
                const uint8_t flag = (!latchEnable || counterLatch) ? 0x40 : 0x00;
                mdr = uint8_t(0x03 | (m_pal ? 0x10 : 0x00) | (fieldFlag ? 0x80 : 0x00) | flag);
                hFlip = false;
                vFlip = false;
                counterLatch = false;
                return mdr;
            }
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
                if (value & 0x0C) {
                    static const uint16_t shifts[4] = {0, 5, 6, 7};
                    static const uint16_t counts[4] = {0, 32, 64, 128};
                    const int index = (value & 0x0C) >> 2;
                    vramFullGraphicCount = counts[index];
                    vramMask1 = uint16_t(vramFullGraphicCount * 8 - 1);
                    vramShift = shifts[index];
                } else {
                    vramFullGraphicCount = 0;
                }
                break;
            }
            case 0x16:
                vramAddress = uint16_t((vramAddress & 0xFF00) | value);
                break;
            case 0x17:
                vramAddress = uint16_t((vramAddress & 0x00FF) | (value << 8));
                break;
            case 0x18: {
                NoteVramWrite();
                const uint16_t address = MappedVramAddress();
                vram[address] = uint16_t((vram[address] & 0xFF00) | value);
                if (!vramWord) AdvanceVram();
                break;
            }
            case 0x19: {
                NoteVramWrite();
                const uint16_t address = MappedVramAddress();
                vram[address] = uint16_t((vram[address] & 0x00FF) | (uint16_t(value) << 8));
                if (vramWord) AdvanceVram();
                break;
            }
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
                    ++cgramSerial;
                }
                cgramLow = !cgramLow;
                break;
            case 0x32:
                if (value & 0x20) fixedColor[0] = value & 0x1F;
                if (value & 0x40) fixedColor[1] = value & 0x1F;
                if (value & 0x80) fixedColor[2] = value & 0x1F;
                break;
            case 0x02:  // OAMADDL
                oamAddress = uint16_t((oamAddress & 0x200) | (value << 1));
                break;
            case 0x03:  // OAMADDH: bit 0 is address bit 9, bit 7 enables priority rotation
                oamAddress = uint16_t(((value & 1) << 9) | (oamAddress & 0x1FE));
                break;
            case 0x04:  // OAMDATA: low table pairs bytes; high table is byte addressed
                if (oamAddress & 0x200) {
                    oam[oamAddress & 0x21F] = value;
                } else if ((oamAddress & 1) == 0) {
                    oamLatch = value;
                } else {
                    oam[oamAddress & 0x1FE] = oamLatch;
                    oam[(oamAddress & 0x1FE) + 1] = value;
                }
                oamAddress = uint16_t((oamAddress + 1) & 0x3FF);
                if (oamAddress >= 0x220) oamAddress = 0x200;
                break;
            case 0x0D: case 0x0F: case 0x11: case 0x13: {  // BG1-4 HOFS
                const int layer = (offset - 0x0D) / 2;
                // Hardware keeps the low 3 bits of the previous BGnHOFS in the
                // latch and takes the high 3 bits from the register being
                // written; the latch is shared by all four BG scroll ports.
                bgH[layer] = uint16_t((value << 8) | (bgofsPPU1 & ~7) | ((bgH[layer] >> 8) & 7));
                bgofsPPU1 = value;
                break;
            }
            case 0x0E: case 0x10: case 0x12: case 0x14: {  // BG1-4 VOFS
                const int layer = (offset - 0x0E) / 2;
                bgV[layer] = uint16_t((value << 8) | bgofsPPU1);
                bgofsPPU1 = value;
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

    // VMAIN bits 2-3 remap a sequential tilemap upload into the PPU's
    // 32x32/64x32/32x64 VRAM arrangement. Super Famista 5 uploads its
    // name tables this way, so without the translation the tilemap points at
    // tile data and the screen fills with stripes.
    uint16_t MappedVramAddress() const {
        if (!vramFullGraphicCount) return uint16_t(vramAddress & 0x7FFF);
        const uint16_t rem = uint16_t(vramAddress & vramMask1);
        const uint16_t address =
            uint16_t((vramAddress & ~vramMask1) + (rem >> vramShift) +
                     ((rem & (vramFullGraphicCount - 1)) << 3));
        return uint16_t(address & 0x7FFF);
    }

    uint32_t ColorFromBgr(uint16_t bgr) const {
        const uint8_t* ramp = kBrightnessRamp[Brightness()];
        const uint32_t r = Expand(ramp[bgr & 0x1F]);
        const uint32_t g = Expand(ramp[(bgr >> 5) & 0x1F]);
        const uint32_t b = Expand(ramp[(bgr >> 10) & 0x1F]);
        return (r << 16) | (g << 8) | b;
    }

    // 5 bits per channel expand to 8 with (v << 3) | (v >> 2), like the DAC.
    static uint32_t Expand(uint32_t v5) { return (v5 << 3) | (v5 >> 2); }

    // Colour as the DAC shows it, i.e. after the INIDISP ramp.
    uint32_t Color(int index) const {
        const uint16_t bgr = uint16_t(cgram[(index << 1) & 0x1FF] |
                                      (uint16_t(cgram[((index << 1) | 1) & 0x1FF]) << 8));
        return ColorFromBgr(bgr);
    }

    // The same word without the ramp: what CGRAM holds, which is what the
    // tests about the 5-bit packing and about CGDATA transfers want.
    uint32_t CgramColor(int index) const {
        const uint16_t bgr = uint16_t(cgram[(index << 1) & 0x1FF] |
                                      (uint16_t(cgram[((index << 1) | 1) & 0x1FF]) << 8));
        const uint32_t r = Expand(bgr & 0x1F), g = Expand((bgr >> 5) & 0x1F), b = Expand((bgr >> 10) & 0x1F);
        return (r << 16) | (g << 8) | b;
    }

    // $2130 bit 0: modes 3/4/7 take the low bit of each channel from the
    // tilemap entry and the rest from the palette byte.
    uint32_t DirectColor(int palette, int tile) const {
        const int bgr = ((palette << 7) & 0x6000) + (tile & 0x1000) +
                        ((palette << 4) & 0x0380) + ((tile >> 5) & 0x0040) +
                        ((palette << 2) & 0x001C) + ((tile >> 9) & 0x0002);
        return ColorFromBgr(uint16_t(bgr));
    }

    void SetBeamPosition(int h, int v) {
        beamH = h & 0x1FF;
        beamV = v & 0x1FF;
    }
    void SetLatchEnable(bool on) { latchEnable = on; }
    void ToggleField() { fieldFlag = !fieldFlag; }

    // The priority chain of a BG mode as slots on a 1..12 scale, front-most
    // highest: the line is painted from the top slot down and the first opaque
    // pixel wins. snes9x offsets its depths so sprites land on 36+4p and the
    // BGs on 32+Z, which puts OBJ priority 3 in front of BG1 even when the tile
    // is high priority - `bgprio` in tools/mkspr.py settles that against the
    // reference. `bpp`, when given, receives the bit depth of every BG layer.
    static int PriorityTable(int mode, bool bg3High, int* low, int* high, int* spr,
                             int* bpp = nullptr) {
        int localBpp[4] = {2, 2, 2, 2};
        int* depth = bpp ? bpp : localBpp;
        spr[0] = 3; spr[1] = 6; spr[2] = 9; spr[3] = 12;
        if (mode == 0) {
            low[0] = 8; high[0] = 11;
            low[1] = 7; high[1] = 10;
            low[2] = 2; high[2] = 5;
            low[3] = 1; high[3] = 4;
            return 12;
        }
        if (mode == 1) {
            depth[0] = depth[1] = 4;
            if (bg3High) {
                // BG3 high tiles take the very front, above even OBJ priority 3.
                low[0] = 5; high[0] = 8;
                low[1] = 4; high[1] = 7;
                low[2] = 2; high[2] = 10;
                spr[0] = 1; spr[1] = 3; spr[2] = 6; spr[3] = 9;
                return 10;
            }
            low[0] = 6; high[0] = 9;
            low[1] = 5; high[1] = 8;
            low[2] = 1; high[2] = 3;
            spr[0] = 2; spr[1] = 4; spr[2] = 7; spr[3] = 10;
            return 10;
        }
        if (mode == 2 || mode == 3 || mode == 4 || mode == 5) {
            depth[0] = (mode == 2) ? 4 : (mode == 3) ? 8 : (mode == 4) ? 8 : 4;
            depth[1] = (mode == 2) ? 4 : (mode == 3) ? 4 : (mode == 4) ? 2 : 2;
            low[0] = 3; high[0] = 7;
            low[1] = 1; high[1] = 5;
            spr[0] = 2; spr[1] = 4; spr[2] = 6; spr[3] = 8;
            return 8;
        }
        if (mode == 6) {
            depth[0] = 4;
            low[0] = 2; high[0] = 5;
            spr[0] = 1; spr[1] = 3; spr[2] = 4; spr[3] = 6;
            return 6;
        }
        return 12;
    }

    // Renders one 256x239 frame as 0x00RRGGBB.
    void Render(uint32_t* out) {
        for (int y = 0; y < RenderHeight(); ++y) RenderLine(out, y);
        ++frames;
    }

    // One scanline with the registers as they stand now. The frame loop calls
    // this after HDMA and after any IRQ handler that changed the PPU registers.
    // `y` may be RenderHeight(): the core keeps one row below the picture so
    // the row that the pre-render line pushes off the top is real pixels.
    void RenderLine(uint32_t* out, int y) {
        if (y < 0 || y > RenderHeight()) return;
        if (ForcedBlank()) {
            std::fill(out + y * kWidth, out + (y + 1) * kWidth, 0u);
            return;
        }
        const uint32_t palKey = (cgramSerial << 4) | uint32_t(regs[0x00] & 0x0F);
        if (palKey != linePalKey) {
            linePalKey = palKey;
            for (int i = 0; i < 256; ++i) linePal[i] = Color(i);
        }
        const uint32_t backdrop = linePal[0];
        const uint8_t* fixedRamp = kBrightnessRamp[Brightness()];
        mathFixed[0] = fixedRamp[fixedColor[0]];
        mathFixed[1] = fixedRamp[fixedColor[1]];
        mathFixed[2] = fixedRamp[fixedColor[2]];
        const bool backdropMath = (regs[0x31] & 0x20) != 0;
        for (int x = 0; x < kWidth; ++x) {
            lineMath[x] = ColorMathAllowed(x) ? 1 : 0;
            lineClip[x] = ClipToBlack(x) ? 1 : 0;
        }
        for (int x = 0; x < kWidth; ++x) {
            uint32_t color = lineClip[x] ? 0u : backdrop;
            if (backdropMath && lineMath[x]) color = ApplyMath(5, color);
            out[y * kWidth + x] = color;
            mathLayer[x] = -1;  // backdrop
        }
        bool opaque[kWidth] = {};
        const int mode = BgMode();
        int bpp[4] = {2, 2, 2, 2};
        int low[4] = {0, 0, 0, 0};
        int high[4] = {0, 0, 0, 0};
        int spr[4] = {3, 6, 9, 12};
        int maxPriority = PriorityTable(mode, (regs[0x05] & 0x08) != 0, low, high, spr, bpp);
        bool layerUsed[4] = {low[0] || high[0], low[1] || high[1],
                             low[2] || high[2], low[3] || high[3]};
        bgDecoded = 0;
        // With the subscreen in the math the whole layer is needed, not just
        // the columns the main screen still had room for.
        const bool subOn = (regs[0x30] & 0x02) != 0;
        // Draw from the front-most priority down so the first opaque pixel
        // wins, matching the PPU's fixed priority chain. A layer is decoded the
        // first time one of its bands comes up, skipping the columns the front
        // layers already claimed, and its other band then reuses the decode.
        if (mode == 7) {
            const int sprMode7[4] = {1, 3, 4, 5};
            for (int p = 5; p >= 3; --p) RenderSprites(out, y, opaque, p, sprMode7);
            RenderMode7(out, y, opaque);
            RenderSprites(out, y, opaque, 1, sprMode7);
        } else {
            for (int p = maxPriority; p >= 1; --p) {
                for (int layer = 0; layer < 4; ++layer) {
                    if (!layerUsed[layer] || !BgEnabled(layer)) continue;
                    const bool wantHigh = high[layer] == p;
                    if (!wantHigh && low[layer] != p) continue;
                    if (!(bgDecoded & (1u << layer))) {
                        DecodeBgLine(layer, bpp[layer], y, subOn ? nullptr : opaque);
                        bgDecoded |= uint8_t(1u << layer);
                    }
                    CompositeBgBand(out, layer, y, wantHigh, opaque);
                }
                bool spriteAtPriority = false;
                for (int q = 0; q < 4; ++q) spriteAtPriority |= (spr[q] == p);
                if (spriteAtPriority) RenderSprites(out, y, opaque, p, spr);
            }
        }
        RenderSubscreen(out, y, backdrop, mode, bpp, layerUsed);
    }

    // Walks one BG layer along a scanline and hands each run of identical
    // pixels to `emit`. Everything that only depends on the tile is hoisted
    // out of the pixel loop and the tilemap entry is re-read only when the
    // source crosses a tile, so there is no division per pixel. `opaque`, when
    // given, skips runs the front layers already covered before decoding them.
    void DecodeBgLine(int layer, int bpp, int y, const bool* opaque) {
        bgColsN[layer][0] = 0;
        bgColsN[layer][1] = 0;
        const uint8_t charReg = layer < 2 ? 0x0B : 0x0C;
        const int nibble = (layer & 1) ? 4 : 0;
        // $210B/$210C give the character base in 4 KiB units, which is also the
        // VRAM word address here.
        const uint32_t charBase = uint32_t((regs[charReg] >> nibble) & 0x0F) << 12;
        const int mosaic = ((regs[0x06] >> (layer + 4)) & 1) ? ((regs[0x06] & 0x0F) + 1) : 1;
        const int tileSize = ((regs[0x05] >> (4 + layer)) & 1) ? 16 : 8;
        const int tileShift = tileSize == 16 ? 4 : 3;
        const int scrollH = bgH[layer] & 0x3FF;
        const int syBase = (mosaic > 1 ? y - (y % mosaic) : y) + (bgV[layer] & 0x3FF);
        const int fineY = syBase & (tileSize - 1);
        const int bgMode = BgMode();
        const bool direct = (regs[0x30] & 0x01) &&
                            (bgMode == 3 || bgMode == 4 || bgMode == 7);
        uint32_t* rowPix = bgPix + layer * kWidth;
        uint8_t* rowPrio = bgPrio + layer * kWidth;
        uint8_t* cols[2] = {bgCols[layer][0], bgCols[layer][1]};
        int counts[2] = {0, 0};
        int cachedCell = -1;
        uint16_t entry = 0;
        int x = 0;
        // One character row per pass: the four bitplane words are fetched once
        // and serve eight pixels, and a run only ends where the character, the
        // 16x16 half or a mosaic block changes.
        while (x < kWidth) {
            const int block = mosaic > 1 ? x - (x % mosaic) : x;
            const int srcX = block + scrollH;
            const int fine = srcX & 7;
            int count = std::min(8 - fine, kWidth - x);
            if (mosaic > 1) count = std::min(count, block + mosaic - x);
            const int cell = srcX >> tileShift;
            if (cell != cachedCell) {
                cachedCell = cell;
                entry = TilemapEntry(layer, srcX, syBase, tileSize);
            }
            const bool flipX = (entry & 0x4000) != 0;
            const bool flipY = (entry & 0x8000) != 0;
            const int fineYFlip = flipY ? tileSize - 1 - fineY : fineY;
            // Which of the four characters of a 16x16 cell this half shows.
            const int cellFine = srcX & (tileSize - 1);
            const int fx = flipX ? tileSize - 1 - cellFine : cellFine;
            int tile = entry & 0x03FF;
            if (tileSize == 16) tile = (tile + (fineYFlip >> 3) * 16 + (fx >> 3)) & 0x03FF;
            const uint32_t rowAddr =
                charBase + uint32_t(tile) * uint32_t(bpp * 4) + uint32_t(fineYFlip & 7);
            const uint32_t w0 = vram[rowAddr & 0x7FFF];
            const uint32_t w1 = bpp > 2 ? vram[(rowAddr + 8) & 0x7FFF] : 0;
            const uint32_t w2 = bpp > 4 ? vram[(rowAddr + 16) & 0x7FFF] : 0;
            const uint32_t w3 = bpp > 4 ? vram[(rowAddr + 24) & 0x7FFF] : 0;
            const int tilePixels = int((entry >> 10) & 0x07) * (1 << bpp);
            const int band = (entry & 0x2000) ? 1 : 0;
            uint8_t* col = cols[band];
            int n = counts[band];
            int p = flipX ? 7 - fine : fine;
            // A mosaic block shows one source pixel for its whole width.
            const int step = mosaic > 1 ? 0 : (flipX ? -1 : 1);
            for (int i = 0; i < count; ++i, p += step) {
                int color = int(((w0 >> (7 - p)) & 1) | (((w0 >> (15 - p)) & 1) << 1));
                if (bpp > 2) {
                    color |= int(((w1 >> (7 - p)) & 1) << 2) |
                             int(((w1 >> (15 - p)) & 1) << 3);
                    if (bpp > 4) {
                        color |= int(((w2 >> (7 - p)) & 1) << 4) |
                                 int(((w2 >> (15 - p)) & 1) << 5) |
                                 int(((w3 >> (7 - p)) & 1) << 6) |
                                 int(((w3 >> (15 - p)) & 1) << 7);
                    }
                }
                if (color == 0) {
                    rowPrio[x + i] = 0;  // lower layers show
                    continue;
                }
                if (opaque && opaque[x + i]) continue;
                const int index = tilePixels + color;
                rowPix[x + i] = direct ? DirectColor(index, entry) : linePal[index & 0xFF];
                rowPrio[x + i] = uint8_t(band + 1);
                col[n++] = uint8_t(x + i);
            }
            counts[band] = n;
            x += count;
        }
        bgColsN[layer][0] = uint16_t(counts[0]);
        bgColsN[layer][1] = uint16_t(counts[1]);
    }

    // Copies one priority band of an already decoded layer into the line.
    void CompositeBgBand(uint32_t* out, int layer, int y, bool high, bool* opaque) {
        const int band = high ? 1 : 0;
        const int count = bgColsN[layer][band];
        if (count == 0) return;
        const uint32_t* rowPix = bgPix + layer * kWidth;
        const uint8_t* cols = bgCols[layer][band];
        uint32_t* row = out + y * kWidth;
        // Hoisted out of the column loop: the stores through `out` may alias
        // `regs`, so every register load would otherwise be repeated per pixel.
        const uint8_t adsub = regs[0x31];
        const bool mathOn = ((adsub >> layer) & 1) && (regs[0x30] & 0x02) == 0;
        const bool subtract = (adsub & 0x80) != 0;
        const bool halve = (adsub & 0x40) != 0;
        const int fr = mathFixed[0], fg = mathFixed[1], fb = mathFixed[2];
        const uint8_t winSel = (layer < 2) ? regs[0x23] : regs[0x24];
        const int winShift = (layer & 1) * 4;
        const bool winOn = ((regs[0x2E] >> layer) & 1) &&
                           ((winSel >> winShift) & 0x0F) != 0;
        for (int i = 0; i < count; ++i) {
            const int x = cols[i];
            if (opaque[x]) continue;
            if (winOn && !WindowAllows(layer, x)) continue;
            const uint32_t base = lineClip[x] ? 0u : rowPix[x];
            row[x] = mathOn ? MathColor(base, subtract, halve, fr, fg, fb) : base;
            mathLayer[x] = int8_t(layer);
            opaque[x] = true;
        }
    }

    // Tilemap entry for a screen position, honouring the 32x32/64x32 layout bits.
    uint16_t TilemapEntry(int layer, int px, int py, int tileSize = 8) const {
        const uint32_t mapBase = uint32_t(regs[0x07 + layer] & 0xFC) << 8;
        const int sizeBits = regs[0x07 + layer] & 0x03;
        const int width = (sizeBits & 1) ? 64 : 32;
        const int height = (sizeBits & 2) ? 64 : 32;
        // tileSize is 8 or 16: shifts keep the two divisions out of the tile
        // walk, which runs once per character cell of every layer and line.
        const int shift = tileSize == 16 ? 4 : 3;
        const int tileX = px >> shift;
        const int tileY = py >> shift;
        // Scroll counters can be 16-bit after shared-latch writes; reduce them
        // to the tilemap before deciding which of the four screens is used.
        const int mapX = width == 64 ? (tileX & 63) : (tileX & 31);
        const int mapY = height == 64 ? (tileY & 63) : (tileY & 31);
        uint32_t address = mapBase + uint32_t(mapX >= 32 ? 0x400 : 0);
        if (mapY >= 32) address += uint32_t(width == 64 ? 0x800 : 0x400);
        address += uint32_t(mapY & 31) * 32 + uint32_t(mapX & 31);
        return vram[address & 0x7FFF];
    }

private:
    static constexpr uint32_t kFieldCount = 1;

    static constexpr int kSpriteSizes[8][4] = {
        {8, 8, 16, 16}, {8, 8, 32, 32}, {8, 8, 64, 64}, {16, 16, 32, 32},
        {16, 16, 64, 64}, {32, 32, 64, 64}, {16, 32, 32, 64}, {16, 32, 32, 64},
    };

    // OAM x is nine bits signed: 256..511 are the sprites hanging off the left
    // edge, which the hardware still draws in part.
    static int SpriteX(int rawX) {
        if (rawX == 256) return 0;  // the one value the hardware folds back
        return rawX >= 256 ? rawX - 512 : rawX;
    }

    void BuildSpriteLine(int y) {
        sprLineY = y;
        sprLineCount = 0;
        const int sizeCode = (regs[0x01] >> 5) & 0x07;
        int budget = kSpriteTilesPerLine;
        const int first = (regs[0x03] & 0x80) ? ((oamAddress >> 2) & 127) : 0;
        for (int i = 0; i < 128; ++i) {
            const int sprite = (first + i) & 127;
            const int base = sprite * 4;
            const uint8_t high = oam[0x200 + (sprite >> 2)];
            const int shift = (sprite & 3) * 2;
            const bool big = ((high >> (shift + 1)) & 1) != 0;
            const int spriteW = kSpriteSizes[sizeCode][big ? 2 : 0];
            const int spriteH = kSpriteSizes[sizeCode][big ? 3 : 1];
            // Framebuffer row r is hardware line r+1 and OAM y is the line
            // before the sprite's first one.
            const int y0 = oam[base + 1] + 1;
            if (y < y0 || y >= y0 + spriteH) continue;
            const int x0 = SpriteX(int(oam[base]) + (((high >> shift) & 1) << 8));
            if (x0 <= -spriteW || x0 > 256) continue;
            // The PPU evaluates 32 sprites per line and drops the rest.
            if (sprLineCount >= kSpritesPerLine) {
                stat77 |= 0x40;
                break;
            }
            const int slot = sprLineCount++;
            sprIndex[slot] = uint8_t(sprite);
            sprTiles[slot] = 0;
            const int columns = (spriteW + 7) / 8;
            for (int tx = 0; tx < columns; ++tx) {
                const int left = x0 + tx * 8;
                if (left < -7 || left > 255) continue;  // no pixel on screen
                --budget;
                ++sprTiles[slot];
            }
        }
        // 34 tile columns per line. snes9x carries the overrun as a debt that
        // each following sprite pays off (`tiles` starts at 34 - total and only
        // grows), so a line with too many sprites loses its leading tiles
        // instead of its trailing ones. Matching that keeps overflowing lines
        // (FFMQ's intro scroll) identical to the reference.
        if (budget < 0) stat77 |= 0x80;
        int running = budget;
        for (int i = 0; i < sprLineCount; ++i) {
            running += sprTiles[i];
            sprDraw[i] = running > 0 ? uint8_t(std::min<int>(sprTiles[i], running)) : 0;
        }
    }

    // The OBJ window costs a dozen register reads per column, so it is built
    // once per line (or as soon as a window register moves mid-line) instead of
    // inside the pixel loop.
    void RefreshSpriteWindows() {
        uint32_t key = 2166136261u;
        for (int r = 0x23; r <= 0x2F; ++r) {
            key ^= regs[r];
            key *= 16777619u;
        }
        if (key == sprWinKey) return;
        sprWinKey = key;
        for (int x = 0; x < kWidth; ++x) sprWin[x] = WindowAllows(4, x, false) ? 1 : 0;
    }

    void RenderSprites(uint32_t* out, int onlyY, bool* opaque = nullptr,
                       int onlyPriority = -1, const int* priorityTable = nullptr) {
        if (!(regs[0x2C] & 0x10)) return;  // $212C bit 4: OBJ enabled
        if (onlyY < 0 || onlyY > RenderHeight()) return;
        if (sprLineY != onlyY) BuildSpriteLine(onlyY);
        RefreshSpriteWindows();
        const uint8_t* win = sprWin;
        const uint8_t objsel = regs[0x01];
        const int sizeCode = (objsel >> 5) & 0x07;
        // OBSEL bits 0-1 give the sprite tile base in 16 KiB steps. Tile
        // numbers $100-$1FF start 8 KiB after the first 256 tiles, plus the
        // name-select gap from bits 3-4.
        const uint32_t charBase = uint32_t(objsel & 0x03) << 13;
        const uint32_t nameGap = 0x1000u + (uint32_t((objsel >> 3) & 0x03) << 12);
        // Higher OAM entries have lower priority, so walk forward and let the
        // first sprite that reaches a pixel keep it.
        for (int i = 0; i < sprLineCount; ++i) {
            const int sprite = sprIndex[i];
            const int base = sprite * 4;
            const uint8_t attr = oam[base + 3];
            const int priority = (attr >> 4) & 0x03;
            const int globalPriority = priorityTable ? priorityTable[priority] : priority;
            if (onlyPriority >= 0 && globalPriority != onlyPriority) continue;
            const uint8_t high = oam[0x200 + (sprite >> 2)];
            const int shift = (sprite & 3) * 2;
            const int x0 = SpriteX(int(oam[base]) + (((high >> shift) & 1) << 8));
            const int y0 = oam[base + 1] + 1;
            const int tile = oam[base + 2] | ((attr & 1) << 8);
            const int palette = 128 + ((attr & 0x0E) << 3);
            const bool flipX = (attr & 0x40) != 0;
            const bool flipY = (attr & 0x80) != 0;
            const bool big = ((high >> (shift + 1)) & 1) != 0;
            const int spriteW = kSpriteSizes[sizeCode][big ? 2 : 0];
            const int tilesX = (spriteW + 7) / 8;
            const int blockRows = spriteW / 8;
            const int ty = (onlyY - y0) / 8;
            const int rowInTile = (onlyY - y0) % 8;
            const int srcPy = flipY ? 7 - rowInTile : rowInTile;
            // Vertical flip reverses each width-sized block instead of the
            // whole sprite, which is how the PPU walks non-square sprites.
            const int tileRow = flipY
                ? (ty / blockRows) * blockRows + (blockRows - 1 - ty % blockRows)
                : ty;
            int drawn = 0;
            for (int tx = 0; tx < tilesX; ++tx) {
                const int left = x0 + tx * 8;
                if (left < -7 || left > 255) continue;
                if (drawn >= sprDraw[i]) break;  // tile budget ran out
                ++drawn;
                // Tile columns wrap within the 16x16 name grid.
                const int tileCol = flipX ? tilesX - 1 - tx : tx;
                const int chrx = ((tile & 0x0F) + tileCol) & 0x0F;
                const int chry = (((tile >> 4) & 0x0F) + tileRow) & 0x0F;
                const int nameSelect = (tile >> 8) & 1;
                const int tileNumber = (nameSelect << 8) | (chry << 4) | chrx;
                const uint32_t address = charBase + (nameSelect ? nameGap : 0u) +
                    uint32_t(tileNumber & 0xFF) * 16u;
                for (int px = 0; px < 8; ++px) {
                    const int sx = left + (flipX ? 7 - px : px);
                    if (sx < 0 || sx >= kWidth) continue;
                    if (!win[sx]) continue;
                    if (opaque && opaque[sx]) continue;
                    int color = 0;
                    for (int bit = 0; bit < 4; bit += 2) {
                        const uint32_t plane = address + uint32_t(srcPy) + (bit ? 8u : 0u);
                        const uint8_t low = uint8_t(vram[plane & 0x7FFF] & 0xFF);
                        const uint8_t hi = uint8_t(vram[plane & 0x7FFF] >> 8);
                        color |= ((low >> (7 - px)) & 1) << bit;
                        color |= ((hi >> (7 - px)) & 1) << (bit + 1);
                    }
                    if (color == 0) continue;
                    // The PPU only lets sprites in palettes 4-7 through the
                    // colour math (bsnes: obj palette >= 192, snes9x:
                    // Palette & 4). A palette 0-3 sprite keeps its colour even
                    // where $2131 bit 4 is set, which is what keeps FFMQ's red
                    // flash off its logo.
                    const bool objMath = ((attr >> 1) & 0x07) >= 4;
                    const uint32_t pal = lineClip[sx]
                        ? 0u : linePal[(palette + color) & 0xFF];
                    out[onlyY * kWidth + sx] = objMath ? ApplyMath(-1, pal) : pal;
                    mathLayer[sx] = objMath ? 4 : kObjNoMath;
                    if (opaque) opaque[sx] = true;
                }
            }
        }
    }

    // $212E TMW gates each layer; W12SEL/W34SEL pick windows 1 and/or 2 and
    // their inversion, WH0-WH3 give the edges and $212A selects the combine.
    // Window 1/2 of a layer as the select registers define them: $2123 for
    // BG1/BG2, $2124 for BG3/BG4 and $2125 for OBJ and the colour window, with
    // the combine logic from $212A/$212B. No enable mask here: $212E/$212F say
    // whether a layer uses its window at all, and the colour window has no bit
    // there.
    bool InsideWindow(int layer, int x) const {
        const uint8_t select = layer < 2 ? regs[0x23] : layer < 4 ? regs[0x24] : regs[0x25];
        const int shift = (layer & 1) * 4;
        const bool win1Invert = ((select >> shift) & 1) != 0;
        const bool win1Enable = ((select >> (shift + 1)) & 1) != 0;
        const bool win2Invert = ((select >> (shift + 2)) & 1) != 0;
        const bool win2Enable = ((select >> (shift + 3)) & 1) != 0;
        if (!win1Enable && !win2Enable) return false;
        const bool inside1 = x >= regs[0x26] && x <= regs[0x27];
        const bool inside2 = x >= regs[0x28] && x <= regs[0x29];
        const bool mask1 = win1Invert ? !inside1 : inside1;
        const bool mask2 = win2Invert ? !inside2 : inside2;
        if (win1Enable && win2Enable) {
            const uint8_t logicReg = layer < 4 ? regs[0x2A] : regs[0x2B];
            const int logic = (logicReg >> ((layer & 3) * 2)) & 0x03;
            switch (logic) {
                case 1: return mask1 && mask2;
                case 2: return mask1 != mask2;
                case 3: return mask1 == mask2;
                default: return mask1 || mask2;
            }
        }
        return win1Enable ? mask1 : mask2;
    }

    bool WindowAllows(int layer, int x, bool sub = false) const {
        const uint8_t mask = sub ? regs[0x2F] : regs[0x2E];
        if (!(mask & (1u << layer))) return true;
        return !InsideWindow(layer, x);
    }

    // $2130 splits into two window decisions that apply per column: bits 6-7
    // clip the layer colour to black and bits 4-5 forbid the sum, each with the
    // same four modes (never, outside the colour window, inside it, always) and
    // the same colour window from $2125/$212B.
    bool ColorWindowInside(int x) const { return InsideWindow(5, x); }

    bool ColorMathAllowed(int x) const {
        const int mode = (regs[0x30] >> 4) & 0x03;
        if (mode == 0) return true;
        if (mode == 3) return false;
        const bool inside = ColorWindowInside(x);
        return mode == 1 ? inside : !inside;
    }

    bool ClipToBlack(int x) const {
        const int mode = (regs[0x30] >> 6) & 0x03;
        if (mode == 0) return false;
        if (mode == 3) return true;
        const bool inside = ColorWindowInside(x);
        return mode == 1 ? !inside : inside;
    }

    uint32_t FixedColor() const {
        const uint8_t* ramp = kBrightnessRamp[Brightness()];
        const uint32_t r = Expand(ramp[fixedColor[0]]);
        const uint32_t g = Expand(ramp[fixedColor[1]]);
        const uint32_t b = Expand(ramp[fixedColor[2]]);
        return (r << 16) | (g << 8) | b;
    }

    // Colour math with the fixed colour, with the per-line state already
    // resolved: the caller hoists the registers because `out` may alias `regs`
    // and the compiler has to reload them on every pixel otherwise.
    //
    // The PPU adds in the 5-bit CGRAM domain and only then feeds the DAC, so
    // the rounding has to happen there: halving expanded 8-bit channels is off
    // by one on odd sums (FFMQ's red flash comes out 24 instead of 23).
    static uint32_t MathColor(uint32_t color, bool subtract, bool halve, int fr, int fg, int fb) {
        int r = int((color >> 19) & 0x1F);
        int g = int((color >> 11) & 0x1F);
        int b = int((color >> 3) & 0x1F);
        r = subtract ? r - fr : r + fr;
        g = subtract ? g - fg : g + fg;
        b = subtract ? b - fb : b + fb;
        if (halve) {
            r >>= 1; g >>= 1; b >>= 1;
        }
        r = std::clamp(r, 0, 31);
        g = std::clamp(g, 0, 31);
        b = std::clamp(b, 0, 31);
        return (Expand(uint32_t(r)) << 16) | (Expand(uint32_t(g)) << 8) | Expand(uint32_t(b));
    }

    uint32_t ApplyMath(int layer, uint32_t color) const {
        const uint8_t adsub = regs[0x31];
        const int bit = (layer < 0) ? 4 : layer;
        if (((adsub >> bit) & 1) == 0) return color;
        // $2130 bit 1 makes the subscreen pixel the operand, so the sum needs
        // that pixel: the line is finished in RenderSubscreen once it exists.
        if ((regs[0x30] & 0x02) != 0) return color;
        return MathColor(color, (adsub & 0x80) != 0, (adsub & 0x40) != 0,
                         mathFixed[0], mathFixed[1], mathFixed[2]);
    }

    // Subscreen variant of the colour math: used when $2130 bit 1 is set.
    // `haveSub` is false when the subscreen is transparent there and the fixed
    // colour stands in for it: the hardware then adds the fixed colour without
    // halving (snes9x's MATHS1_2 takes the fn() branch when SD has no 0x20 bit),
    // which is what keeps a bright OBJ over an empty subscreen from dimming.
    uint32_t ApplySubMath(int layer, uint32_t main, uint32_t sub, bool haveSub) const {
        if ((regs[0x30] & 0x02) == 0) return main;
        const uint8_t adsub = regs[0x31];
        if (((adsub >> layer) & 1) == 0) return main;
        const bool subtract = (adsub & 0x80) != 0;
        const bool halve = haveSub && (adsub & 0x40) != 0;
        int r = int((main >> 19) & 0x1F);
        int g = int((main >> 11) & 0x1F);
        int b = int((main >> 3) & 0x1F);
        const int sr = int((sub >> 19) & 0x1F);
        const int sg = int((sub >> 11) & 0x1F);
        const int sb = int((sub >> 3) & 0x1F);
        r = subtract ? r - sr : r + sr;
        g = subtract ? g - sg : g + sg;
        b = subtract ? b - sb : b + sb;
        if (halve) {
            r >>= 1; g >>= 1; b >>= 1;
        }
        r = std::clamp(r, 0, 31);
        g = std::clamp(g, 0, 31);
        b = std::clamp(b, 0, 31);
        return (Expand(uint32_t(r)) << 16) | (Expand(uint32_t(g)) << 8) | Expand(uint32_t(b));
    }


    // $2130 bit 1 ("add subscreen") makes every math-enabled pixel a sum of
    // the main pixel and the subscreen pixel at that column, backdrop
    // included, so the line can only be finished once the sub screen exists.
    void RenderSubscreen(uint32_t* out, int y, uint32_t backdrop, int mode,
                         const int* bpp, const bool* layerUsed) {
        (void)backdrop;
        if ((regs[0x30] & 0x02) == 0) return;
        // The sub screen has its own enable mask ($212D) and window ($212F): a
        // layer can sit on the subscreen alone (FFMQ puts BG1 there and only
        // OBJ on the main screen), so $212C must not gate it. Ranks record
        // which chain slot painted a column so the frontmost layer wins no
        // matter what order the layers are walked in.
        uint32_t sub[kWidth];
        int rank[kWidth];
        for (int x = 0; x < kWidth; ++x) {
            sub[x] = 0xFFFFFFFF;
            rank[x] = -1;
        }
        int low[4] = {0, 0, 0, 0};
        int high[4] = {0, 0, 0, 0};
        int spr[4] = {3, 6, 9, 12};
        PriorityTable(mode, (regs[0x05] & 0x08) != 0, low, high, spr);
        if (mode != 7) {
            const uint8_t ts = regs[0x2D];
            for (int layer = 0; layer < 4; ++layer) {
                if (!(ts & (1u << layer)) || !layerUsed[layer]) continue;
                if (!(bgDecoded & (1u << layer))) {
                    DecodeBgLine(layer, bpp[layer], y, nullptr);
                    bgDecoded |= uint8_t(1u << layer);
                }
                const uint32_t* rowPix = bgPix + layer * kWidth;
                const uint8_t* rowPrio = bgPrio + layer * kWidth;
                for (int x = 0; x < kWidth; ++x) {
                    if (rowPrio[x] == 0 || !WindowAllows(layer, x, true)) continue;
                    const int slot = rowPrio[x] > 1 ? high[layer] : low[layer];
                    if (slot <= rank[x]) continue;
                    sub[x] = lineClip[x] ? 0u : rowPix[x];
                    rank[x] = slot;
                }
            }
        }
        for (int x = 0; x < kWidth; ++x) {
            if (!lineMath[x]) continue;
            if (mathLayer[x] == kObjNoMath) continue;
            const int layer = mathLayer[x] < 0 ? 5 : mathLayer[x];
            const bool haveSub = sub[x] != 0xFFFFFFFF;
            const uint32_t operand = haveSub ? sub[x] : FixedColor();
            out[y * kWidth + x] = ApplySubMath(layer, out[y * kWidth + x], operand, haveSub);
        }
    }

    void WriteM7(int16_t& reg, uint8_t value) {
        reg = int16_t(m7byte | (value << 8));
        m7byte = value;
    }

    static int SignExtend13(int value) {
        value &= 0x1FFF;
        return (value & 0x1000) ? value - 0x2000 : value;
    }

    void RenderMode7(uint32_t* out, int onlyY = -1, bool* opaque = nullptr) {
        if (!BgEnabled(0)) return;
        const int repeat = (regs[0x1A] >> 6) & 0x03;
        const bool wrap = repeat < 2;
        const bool flipX = (regs[0x1A] & 0x01) != 0;
        const bool flipY = (regs[0x1A] & 0x02) != 0;
        // M7X/M7Y and the BG1 scroll registers (M7HOFS/M7VOFS) are 13-bit signed.
        const int cx = SignExtend13(m7x);
        const int cy = SignExtend13(m7y);
        const int hofs = SignExtend13(bgH[0]);
        const int vofs = SignExtend13(bgV[0]);
        const int firstY = onlyY >= 0 ? onlyY : 0;
        const int lastY = onlyY >= 0 ? onlyY : RenderHeight() - 1;
        int orgX = (hofs - cx) & ~0x1C00;
        int orgY = (vofs - cy) & ~0x1C00;
        if (orgX < 0) orgX |= 0x1C00;
        if (orgY < 0) orgY |= 0x1C00;
        const int64_t mask = ~int64_t(0x3F);
        for (int y = firstY; y <= lastY; ++y) {
            const int sy = flipY ? (255 - y) : y;
            for (int x = 0; x < kWidth; ++x) {
                const int sx = flipX ? (255 - x) : x;
                if (opaque && opaque[x]) continue;
                // The PPU masks the origin and each product separately before
                // adding them. Keeping the full products changes which source
                // tile a pixel lands on at tile boundaries and leaves 1 px
                // seams across Mode 7 artwork.
                int64_t tx = ((int64_t(m7a) * orgX) & mask) +
                             ((int64_t(m7b) * orgY) & mask) + (int64_t(cx) << 8) +
                             ((int64_t(m7b) * sy) & mask) + int64_t(m7a) * sx;
                int64_t ty = ((int64_t(m7c) * orgX) & mask) +
                             ((int64_t(m7d) * orgY) & mask) + (int64_t(cy) << 8) +
                             ((int64_t(m7d) * sy) & mask) + int64_t(m7c) * sx;
                tx >>= 8;
                ty >>= 8;
                const bool outside = ((tx | ty) & ~int64_t(0x3FF)) != 0;
                if (!wrap && outside) {
                    // Screen over 2 is transparent; 3 fills with tile 00h.
                    if (repeat == 2) continue;
                }
                int px = int(tx) & 0x3FF;
                int py = int(ty) & 0x3FF;
                int tile;
                if (!wrap && outside) {
                    tile = 0;
                    px &= 7;
                    py &= 7;
                } else {
                    // Mode 7: the 128x128 tilemap lives in the low bytes of VRAM
                    // and the 8x8 character data in the high bytes.
                    tile = vram[((py >> 3) * 128 + (px >> 3)) & 0x7FFF] & 0xFF;
                }
                const int color = vram[(tile * 64 + (py & 7) * 8 + (px & 7)) & 0x7FFF] >> 8;
                if (color == 0) continue;
                if (!WindowAllows(0, x)) continue;
                const uint32_t pixel = lineClip[x] ? 0u
                    : (regs[0x30] & 0x01) ? DirectColor(color, 0) : linePal[color];
                out[y * kWidth + x] = ApplyMath(0, pixel);
                mathLayer[x] = 0;
                if (opaque) opaque[x] = true;
            }
        }
    }

};
