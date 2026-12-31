#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "bus.h"
#include "cpu65816.h"
#include "font6x8.h"
#include "apu.h"
#include "hdma.h"
#include "ppu.h"
#include "sa1.h"

// Owns the machine: the 65816, its bus, the PPU, the APU and the HDMA engine.
// Without a cartridge it draws an animated test pattern so the video backends
// can be compared. With one loaded it runs real scanlines and the on-screen
// display lives in the framebuffer so it shows up on every video backend.
class SnesCore {
public:
    static constexpr int WIDTH = 256;
    static constexpr int HEIGHT = Ppu::kHeight;
    static constexpr int MESSAGE_FRAMES = 150;  // ~2.5 s at 60 Hz
    // 262 lines * 1364 master cycles / 6 = ~59.5k CPU cycles per 60 Hz frame;
    // a PAL frame carries 312 lines, which is why its 50 Hz is not simply
    // 50/60 of the NTSC work per second.
    static constexpr int kNtscCpuCyclesPerFrame = 59561;
    static constexpr int kPalCpuCyclesPerFrame = 70928;

    int Scanlines() const { return m_pal ? 312 : 262; }
    int CpuCyclesPerFrame() const {
        return m_pal ? kPalCpuCyclesPerFrame : kNtscCpuCyclesPerFrame;
    }
    // snes9x renders the line at HC 128 of the line after it starts
    // (SNES_RENDER_START_HC), which is the dot that decides whether a write
    // from this line's interrupts lands on this row or the next.
    static constexpr int kDotsPerLine = 341;
    static constexpr int kRenderDot = 128;
    int CpuCyclesPerLine() const { return CpuCyclesPerFrame() / Scanlines(); }
    int CpuCycleRemainder() const { return CpuCyclesPerFrame() % Scanlines(); }

    // The PPU refreshes WRAM for 40 master clocks on every scanline (snes9x
    // charges SNES_WRAM_REFRESH_CYCLES at HC=538). The S-CPU loses that time;
    // the SPC700 keeps its own clock. Without it the S-CPU runs ~2.9% fast,
    // which is the lead the game built up over snes9x's intro.
    static constexpr int kRefreshDotsPerLine = 40;
    int TakeRefreshCycles() {
        m_refreshDots += kRefreshDotsPerLine;
        const int cycles = m_refreshDots / 6;
        m_refreshDots -= cycles * 6;
        return cycles;
    }
    bool IsPal() const { return m_pal; }
    bool SramDirty() const { return m_bus.SramDirty(); }
    void ClearSramDirty() { m_bus.ClearSramDirty(); }

    // Region comes from the cartridge header, so this is set once per load.
    void SetPal(bool pal) {
        m_pal = pal;
        m_ppu.SetPal(pal);
        // SNES PAL: 21.28137 MHz CPU and the same 24.607104 MHz APU clock.
        m_apuNumerator = 24607104ull * 6ull;
        m_apuDenominator = 24ull * (pal ? 21281370ull : 21477272ull);
    }

private:
    // Vertical colour bars, then a sweep line and per-channel ramps that expose
    // a swapped R/B channel or a wrong row order at a glance.
    static constexpr uint32_t BARS[8] = {
        0xFFFFFF, 0xFFFF00, 0x00FFFF, 0x00FF00,
        0xFF00FF, 0xFF0000, 0x0000FF, 0x000000,
    };
    static constexpr int RAMP_ROWS = 16;

    // One row more than the picture: row 0 is hardware line 0, the pre-render
    // line the S-PPU never shows, so the visible picture starts at row 1.
    std::vector<uint32_t> m_framebuffer;
    uint32_t* Fb() { return m_framebuffer.data() + WIDTH; }
    const uint32_t* Fb() const { return m_framebuffer.data() + WIDTH; }
    uint32_t m_frameCounter = 0;
    Bus m_bus;
    Sa1 m_sa1{m_bus};
    Cpu65816 m_cpu;
    Ppu m_ppu;
    Apu m_apu;
    Hdma m_hdma;
    uint8_t m_dmaLog[64][4] = {};
    uint32_t m_dmaLogSize[64] = {};
    uint32_t m_dmaLogSrc[64] = {};
    uint8_t m_dmaLogRegs[64][7] = {};
    uint32_t m_dmaLogNonZero[64] = {};
    int m_dmaLogCount = 0;
    uint64_t m_pcHist[0x1000] = {};
    uint64_t m_pcSampleCount = 0;
    uint64_t m_ppuWrites[0x40] = {};
    uint64_t m_dmaStarts = 0;
    uint64_t m_hdmaWrites = 0;
    uint64_t m_nmiEnables = 0;
    struct Reg4200Write { uint8_t value; uint32_t pc; };
    Reg4200Write m_reg4200[16] = {};
    struct ApuLogEntry { uint64_t cyc; uint32_t pc; uint8_t port; uint8_t value; uint8_t dir; };
    ApuLogEntry m_apuLog[32] = {};
    int m_apuLogCount = 0;
    ApuLogEntry m_apuReadLog[32] = {};
    int m_apuReadLogCount = 0;
    struct A1Write { uint8_t offset; uint8_t value; uint32_t pc; };
    A1Write m_a1Log[24] = {};
    A1Write m_bgLog[24] = {};
    int m_bgLogCount = 0;
    uint64_t m_bg1scWrites = 0, m_bg12nbaWrites = 0;
    uint8_t m_bg1scLast = 0, m_bg12nbaLast = 0;
    int m_a1LogCount = 0;
    int m_reg4200Count = 0;
    uint8_t m_last420B = 0;
    uint8_t m_last420C = 0;
    bool m_cartridgeAttached = false;
    uint64_t m_apuAcc = 0;
    int m_refreshDots = 0;
    int m_cpuSliceDebt = 0;
    std::string m_bannerLine1;
    std::string m_bannerLine2;
    std::string m_message;
    int m_messageFrames = 0;
    int m_bannerFrames = 0;
    bool m_debugStrip = false;
    // The blank/banner/message overlays are a frontend courtesy; recordings that
    // are diffed against a reference core turn them off to see the real picture.
    bool m_overlays = true;
    bool m_frameDrawn = false;

    uint32_t SamplePattern(int x, int y) const {
        if (y >= HEIGHT - RAMP_ROWS) {
            const uint32_t level = static_cast<uint32_t>(255 * x / (WIDTH - 1));
            const int third = WIDTH / 3;
            if (x < third) return level << 16;
            if (x < 2 * third) return level << 8;
            return level;
        }

        const int sweepX = static_cast<int>((m_frameCounter * 2) % (WIDTH + 32)) - 16;
        if (x >= sweepX && x < sweepX + 16) return 0x808080;

        return BARS[(x * 8) / WIDTH];
    }

    // The OSD only has glyphs for printable ASCII, and the ROM title comes from
    // arbitrary cartridge bytes, so everything goes through here first.
    static std::string ToDisplayText(const std::string& text) {
        std::string out;
        for (char raw : text) {
            unsigned char c = static_cast<unsigned char>(raw);
            if (c >= 'a' && c <= 'z') c = static_cast<unsigned char>(c - 'a' + 'A');
            out.push_back(c >= 0x20 && c < 0x7F ? static_cast<char>(c) : ' ');
        }
        return out;
    }

    void DrawGlyph(int x, int y, int index, uint32_t color) {
        if (index < 0 || index >= 95) index = '?' - 0x20;
        const uint8_t* glyph = font6x8::kGlyphs[index];
        for (int cx = 0; cx < font6x8::kWidth; ++cx) {
            const uint8_t column = glyph[cx];
            if (!column) continue;
            for (int cy = 0; cy < font6x8::kHeight; ++cy) {
                if (!(column & (1u << cy))) continue;
                const int px = x + cx;
                const int py = y + cy;
                if (px < 0 || py < 0 || px >= WIDTH || py >= HEIGHT) continue;
                Fb()[py * WIDTH + px] = color;
            }
        }
    }

    void DrawText(int x, int y, const std::string& text, uint32_t color) {
        for (size_t i = 0; i < text.size(); ++i) {
            const int index = static_cast<int>(static_cast<unsigned char>(text[i])) - 0x20;
            DrawGlyph(x + static_cast<int>(i) * font6x8::kAdvance + 1, y + 1, index, 0x000000);
            DrawGlyph(x + static_cast<int>(i) * font6x8::kAdvance, y, index, color);
        }
    }

    void FillRect(int x, int y, int w, int h, uint32_t color) {
        for (int py = y; py < y + h; ++py) {
            if (py < 0 || py >= HEIGHT) continue;
            for (int px = x; px < x + w; ++px) {
                if (px < 0 || px >= WIDTH) continue;
                Fb()[py * WIDTH + px] = color;
            }
        }
    }

    // Small hint instead of the full monitor: the ROM is still holding INIDISP
    // in forced blank, so there is nothing to show yet.
    void DrawBlankHint() {
        DrawFilled(0, 0, WIDTH, 26, 0x000000);
        DrawText(6, 8, "SCREEN FORCED BLANK", 0xFFD040);
        const Cpu65816& cpu = m_cpu;
        char line[64];
        std::snprintf(line, sizeof(line), "PC %02X:%04X %s  CYC %llu", cpu.PB, cpu.PC,
                      cpu.LastMnemonic(), static_cast<unsigned long long>(cpu.TotalCycles()));
        DrawText(6, 18, line, 0x9FB8D0);
    }

    // APU clock (24,607,104 / 24) against the NTSC S-CPU clock
    // (21,477,272 / 6). The old 286/1000 ratio ran the SPC700 about 0.15%
    // slow, which made music drift below the correct 32,040.5 Hz rate.
    uint64_t m_apuNumerator = 24607104ull * 6ull;
    uint64_t m_apuDenominator = 24ull * 21477272ull;
    bool m_pal = false;

    // The SPC700 runs at 1.025296 MHz against the ~3.58 MHz S-CPU.
    void AdvanceApu(int cpuCycles) {
        m_apuAcc += uint64_t(cpuCycles) * m_apuNumerator;
        const int apuCycles = int(m_apuAcc / m_apuDenominator);
        m_apuAcc %= m_apuDenominator;
        m_apu.Run(apuCycles);
    }

    int RunCpuSlice(int cycles, bool hblank, int line, int hDotsBase = 0) {
        // Each scanline slice stops after the first instruction that crosses
        // its boundary. Carry that overshoot into the next slice so a frame
        // still executes its nominal 59561 CPU cycles; otherwise the APU gets
        // ~0.6% extra cycles and the music slowly runs ahead of the picture.
        cycles -= m_cpuSliceDebt;
        int elapsed = 0;
        while (elapsed < cycles) {
            const int used = m_cpu.Step(m_bus);
            apuCycleLogBase += uint64_t(used);
            ++g_cpuInstr;
            if (m_sa1.Configured()) m_sa1.Run(used * 3);
            // A handler can disable $4200 or acknowledge $4211 mid-slice; the
            // CPU must see the line drop immediately or it re-enters the IRQ.
            m_cpu.SetIrqLine(m_bus.IrqAsserted());
            elapsed += used;
            if ((++m_pcSampleCount & 0x3F) == 0) ++m_pcHist[(m_cpu.PC >> 4) & 0xFFF];
            AdvanceApu(used);
            // Six master clocks per cycle, DMA included: the counter keeps
            // moving through a WAI, which is how a handler can be woken by the
            // H timer after the CPU has already parked itself.
            m_bus.SetHCounterDots(hDotsBase + elapsed * 6);
            m_ppu.SetBeamPosition(m_bus.HCounter(), line);
            if (hblank) {
                m_bus.CheckIrq();
                if (m_bus.IrqAsserted()) m_cpu.SetIrqLine(true);
            }
        }
        m_cpuSliceDebt = elapsed - cycles;
        return elapsed;
    }

    // Runs one frame in scanline order: vblank first (the NMI handler uploads
    // tiles and sets the PPU up), then the visible lines for the current mode.
    // HDMA runs before each visible line and the line is drawn before that
    // line's CPU slice, so an IRQ handler that waits for HBlank changes the
    // next line. In 224-line mode the extra 15 lines are still rendered after
    // the visible period for games such as FEDA that draw into that area
    // without setting SETINI.
    void RunCpuFrame(bool render = true) {
        if (render) {
            for (int y = 0; y < HEIGHT; ++y)
                std::memset(Fb() + y * WIDTH, 0, sizeof(uint32_t) * WIDTH);
            m_frameDrawn = false;
        }
        const int visibleLines = m_ppu.ActiveHeight();
        const int vblankLines = Scanlines() - visibleLines;
        m_hdma.StartFrame(m_bus);
        m_bus.SetVblankFlag(true);
        m_ppu.BeginVBlank();
        m_ppu.SetBeamPosition(0, visibleLines);
        if (m_bus.IoByte(0x4200) & 0x80) m_cpu.TriggerNmi();  // NMITIMEN bit 7

        for (int line = 0; line < vblankLines; ++line) {
            const int vline = visibleLines + line;
            m_bus.SetHvCounters(0, vline);
            m_ppu.SetBeamPosition(0, vline);
            // The beam keeps counting through vblank and both timers keep
            // comparing: a game that puts VTIME at line 224, or that splits
            // vblank work with HTIME, gets its handler there instead of never.
            m_bus.CheckIrq();
            m_cpu.SetIrqLine(m_bus.IrqAsserted());
            const int refreshCycles = TakeRefreshCycles();
            if (refreshCycles > 0) AdvanceApu(refreshCycles);
            RunCpuSlice(CpuCyclesPerLine() + (line < CpuCycleRemainder() ? 1 : 0) - refreshCycles,
                        true, vline);
        }
        m_bus.SetVblankFlag(false);

        for (int line = 0; line < visibleLines; ++line) {
            const int frameLine = vblankLines + line;
            // Line 0 is the pre-render line and is never shown, so it takes no
            // transfer: the first row of the picture reads the first entry of
            // the table. Spending one here put every HDMA effect one line high
            // against the reference (tools/mkline.py hdma).
            const int hdmaCycles = line == 0 ? 0 : m_hdma.RunLine(m_bus) / 6;
            // The stolen clocks still pass for the SPC, which has its own clock.
            if (hdmaCycles > 0) AdvanceApu(hdmaCycles);
            m_bus.SetHvCounters(0, line);
            m_ppu.SetBeamPosition(0, line);
            m_bus.CheckIrq();
            m_cpu.SetIrqLine(m_bus.IrqAsserted());
            const int refreshCycles = TakeRefreshCycles();
            if (refreshCycles > 0) AdvanceApu(refreshCycles);
            const int lineCycles = CpuCyclesPerLine() +
                                   (frameLine < CpuCycleRemainder() ? 1 : 0) - hdmaCycles -
                                   refreshCycles;
            // snes9x draws row V-1 at HC 128 of line V, not at the end of it:
            // a write from an IRQ that fires at the top of the line reaches the
            // row being drawn, while one from an H-IRQ past HC 128 (the usual
            // mid-screen split) reaches the next row. Splitting the slice there
            // keeps both, which FFMQ's fade needs: it unblanks from the H-IRQ
            // at H=232 and must land a row later than the V-IRQ at H=0.
            const int renderCycles = lineCycles * kRenderDot / kDotsPerLine;
            const int beforeRender = RunCpuSlice(renderCycles, true, line);
            m_cpu.SetIrqLine(m_bus.IrqAsserted());
            if (render) {
                if (!m_ppu.ForcedBlank()) m_frameDrawn = true;
                m_ppu.SetBeamPosition(m_bus.HCounter(), line);
                m_ppu.RenderLine(m_framebuffer.data(), line);
            }
            RunCpuSlice(lineCycles - renderCycles, true, line, beforeRender * 6);
            m_cpu.SetIrqLine(m_bus.IrqAsserted());
        }
        // The first line past the visible area is the last one snes9x still
        // feeds to HDMA, so it gets its transfer even when the frame is not
        // painted; the extra rows of interlace mode get none.
        if (visibleLines <= m_ppu.RenderHeight()) m_hdma.RunLine(m_bus);
        if (render) {
            for (int line = visibleLines; line <= m_ppu.RenderHeight(); ++line) {
                m_ppu.SetBeamPosition(0, line);
                m_ppu.RenderLine(m_framebuffer.data(), line);
            }
            ++m_ppu.frames;
        }
        if (g_frameLog) {
            std::fprintf(g_frameLog, "%d %llu %llu %02X:%04X\n", g_frameIdx,
                         static_cast<unsigned long long>(m_cpu.TotalCycles()), g_cpuInstr,
                         m_cpu.PB, m_cpu.PC);
        }
        ++g_frameIdx;
    }

    void DrawCpuMonitor() {
        for (int y = 0; y < HEIGHT; ++y) {
            const uint32_t shade = uint32_t(12 + y / 12);
            for (int x = 0; x < WIDTH; ++x) {
                Fb()[y * WIDTH + x] = (shade << 16) | (shade << 8) | (shade + 24);
            }
        }
        char flags[9];
        const char* names = "NVMXDIZC";
        for (int i = 0; i < 8; ++i) {
            flags[i] = (m_cpu.P & (0x80 >> i)) ? names[i] : '-';
        }
        flags[8] = 0;

        char line[64];
        DrawText(6, 26, std::string("65816 ") + m_cpu.LastMnemonic(), 0x7FE8FF);
        std::snprintf(line, sizeof(line), "PC %02X:%04X   DB %02X", m_cpu.PB, m_cpu.PC, m_cpu.DB);
        DrawText(6, 40, line, 0xFFFFFF);
        std::snprintf(line, sizeof(line), "A %04X  X %04X", m_cpu.A, m_cpu.X);
        DrawText(6, 52, line, 0xC8FFC8);
        std::snprintf(line, sizeof(line), "Y %04X  S %04X", m_cpu.Y, m_cpu.S);
        DrawText(6, 64, line, 0xC8FFC8);
        std::snprintf(line, sizeof(line), "D %04X  P %02X %s", m_cpu.D, m_cpu.P, flags);
        DrawText(6, 76, line, 0xFFE08C);
        std::snprintf(line, sizeof(line), "MODE %s  CYC %011llu", m_cpu.E ? "EMU" : "NATIVE",
                      static_cast<unsigned long long>(m_cpu.TotalCycles()));
        DrawText(6, 88, line, 0xFFE08C);
        std::snprintf(line, sizeof(line), "BGMODE %02X  IO WRITES %llu", m_bus.IoByte(0x2105),
                      static_cast<unsigned long long>(m_bus.IoWrites()));
        DrawText(6, 100, line, 0xA8C8FF);

        const char* state = m_cpu.Stopped() ? "STOPPED" : (m_cpu.Waiting() ? "WAITING" : "RUNNING");
        DrawText(6, 118, std::string("STATE ") + state, 0xFFFFFF);
        DrawFilled(6, 130, 244, 1, 0x335577);
        DrawText(6, 138, "NO CARTRIDGE LOADED: THIS IS", 0x9FB8D0);
        DrawText(6, 150, "THE CPU STATUS PANEL.", 0x9FB8D0);
        std::snprintf(line, sizeof(line), "APU %s  DMA CH %d",
                      m_apu.Ready() ? "BOOTED" : "WAITING", 0);
        (void)line;
        DrawText(6, 168, line, 0x8FA8C0);
    }

    void DrawFilled(int x, int y, int w, int h, uint32_t color) {
        for (int row = y; row < y + h && row < HEIGHT; ++row) {
            for (int col = x; col < x + w && col < WIDTH; ++col) {
                if (row >= 0 && col >= 0) Fb()[row * WIDTH + col] = color;
            }
        }
    }

    void DrawBanner() {
        if (m_bannerLine1.empty() || m_bannerFrames <= 0) return;
        FillRect(0, 0, WIDTH, 20, 0x101010);
        DrawText(3, 2, m_bannerLine1, 0xFFFFFF);
        if (!m_bannerLine2.empty()) DrawText(3, 11, m_bannerLine2, 0xFFD060);
    }

    void DrawMessage() {
        if (m_messageFrames <= 0 || m_message.empty()) return;
        const int textWidth = static_cast<int>(m_message.size()) * font6x8::kAdvance;
        const int boxWidth = textWidth + 12 > WIDTH ? WIDTH : textWidth + 12;
        const int boxX = (WIDTH - boxWidth) / 2;
        const int boxY = VisibleHeight() - 30;
        FillRect(boxX, boxY, boxWidth, 18, 0x000080);
        FillRect(boxX, boxY, boxWidth, 1, 0xFFFFFF);
        FillRect(boxX, boxY + 17, boxWidth, 1, 0xFFFFFF);
        const int textX = boxX + (boxWidth - textWidth) / 2;
        DrawText(textX, boxY + 5, m_message, 0xFFFFFF);
    }

public:
    SnesCore() : m_framebuffer(WIDTH * (HEIGHT + 1), 0) { m_bus.SetApu(&m_apu); }

    // One-line diagnostic strip: what the PPU is being told to draw and where the
    // CPU is. Keeps the picture visible while a game misbehaves.
    void DrawDebugStrip() {
        uint32_t used = 0;
        for (uint32_t i = 0; i < Ppu::kVramWords; ++i) {
            if (m_ppu.vram[i] != 0) ++used;
        }
        char line[128];
        std::snprintf(line, sizeof(line), "M%d TM%02X TS%02X SC%02X NBA%02X VRAM%05u PC%02X:%04X %s",
                      m_ppu.BgMode(), m_bus.IoByte(0x212C), m_bus.IoByte(0x212D),
                      m_bus.IoByte(0x2107), m_bus.IoByte(0x210B), used,
                      m_cpu.PB, m_cpu.PC, m_apu.Ready() ? "APU-OK" : "APU-WAIT");
        DrawFilled(0, VisibleHeight() - 11, WIDTH, 11, 0x101820);
        DrawText(2, VisibleHeight() - 10, line, 0x90E0FF);
    }

    // Runs one emulated frame without painting it, for test ROMs that only
    // report through VRAM or the APU ports.
    void RunCpuFrameOnly() { RunCpuFrame(false); }

    // A skipped frame (`render` false) still runs the machine but leaves the
    // last picture on screen, so a frontend that fell behind can catch up
    // without paying for the render and without a black flash.
    void RunFrame(bool render = true) {
        if (m_cartridgeAttached) {
            RunCpuFrame(render);
            if (render && m_overlays && m_ppu.ForcedBlank() && !m_frameDrawn) DrawBlankHint();
            if (render && m_debugStrip) DrawDebugStrip();
        } else if (render) {
            for (int y = 0; y < HEIGHT; ++y) {
                for (int x = 0; x < WIDTH; ++x) {
                    Fb()[y * WIDTH + x] = SamplePattern(x, y);
                }
            }
        }
        if (render && m_overlays) {
            DrawBanner();
            DrawMessage();
        }
        ++m_frameCounter;
        m_ppu.ToggleField();
        if (m_messageFrames > 0) --m_messageFrames;
        if (m_bannerFrames > 0) --m_bannerFrames;
    }

    void AttachCartridge(const uint8_t* rom, size_t bytes, const std::string& mapping,
                         std::vector<uint8_t>* sram, bool slowRom = false, bool pal = false,
                         bool sa1 = false) {
        m_bus.Reset();
        m_bus.SetCartridge(rom, bytes, mapping, sram, slowRom);
        const bool hasSa1 = sa1 || mapping.find("SA1") != std::string::npos ||
                            mapping.find("SA-1") != std::string::npos;
        m_sa1.Configure(hasSa1 ? rom : nullptr, hasSa1 ? bytes : 0, hasSa1 ? sram : nullptr);
        m_sa1.onCpuIrq = [this](bool line) { m_bus.SetSa1Irq(line); };
        if (hasSa1) {
            m_bus.m_sa1Read = [this](uint32_t address) { return m_sa1.ReadSa1(address); };
            m_bus.m_sa1Write = [this](uint32_t address, uint8_t value) {
                m_sa1.WriteSa1(address, value);
            };
            m_bus.m_sa1CpuRead = [this](uint32_t address) { return m_sa1.ReadCpu(address); };
            m_bus.m_sa1CpuWrite = [this](uint32_t address, uint8_t value) {
                m_sa1.WriteCpu(address, value);
            };
        } else {
            m_bus.m_sa1Read = nullptr;
            m_bus.m_sa1Write = nullptr;
            m_bus.m_sa1CpuRead = nullptr;
            m_bus.m_sa1CpuWrite = nullptr;
        }
        m_ppu.Reset();
        m_apu.Reset();
        m_hdma.Reset();
        m_apuAcc = 0;
        m_cpuSliceDebt = 0;
        m_bus.m_onApuWrite = [this](int port, uint8_t value) {
            if (m_apuLogCount < 32) {
                ApuLogEntry& e = m_apuLog[m_apuLogCount++];
                e.pc = (uint32_t(m_cpu.PB) << 16) | m_cpu.PC;
                e.port = uint8_t(0x2140 + port);
                e.value = value;
                e.dir = 1;
                e.cyc = m_cpu.TotalCycles();
            }
        };
        m_bus.m_onApuRead = [this](int port, uint8_t value) {
            if (m_apuLogCount < 32) {
                ApuLogEntry& e = m_apuLog[m_apuLogCount++];
                e.pc = (uint32_t(m_cpu.PB) << 16) | m_cpu.PC;
                e.port = uint8_t(0x2140 + port);
                e.value = value;
                e.dir = 0;
                e.cyc = m_cpu.TotalCycles();
            }
        };
        m_bus.m_onIoWrite = [this](uint32_t address, uint8_t value) {
            const uint32_t offset = address & 0xFFFF;
            if (offset >= 0x2100 && offset <= 0x213F) m_ppu.Write(offset, value);
            if (offset >= 0x2140 && offset <= 0x217F) m_apu.WritePort(int((offset - 0x2140) & 3), value);
            if (offset >= 0x2140 && offset <= 0x2143) {
                if (m_apuLogCount < 32) {
                    m_apuLog[m_apuLogCount].pc = (uint32_t(m_cpu.PB) << 16) | m_cpu.PC;
                    m_apuLog[m_apuLogCount].port = uint8_t(offset);
                    m_apuLog[m_apuLogCount].value = value;
                    ++m_apuLogCount;
                }
            }
            if (offset == 0x4201) m_ppu.SetLatchEnable((value & 0x80) != 0);
            if (offset == 0x4200) {
                if (value & 0x80) ++m_nmiEnables;
                const int slot = m_reg4200Count % 16;
                m_reg4200[slot].value = value;
                m_reg4200[slot].pc = (uint32_t(m_cpu.PB) << 16) | m_cpu.PC;
                ++m_reg4200Count;
            }
            if (offset >= 0x4302 && offset <= 0x4304 && m_a1LogCount < 24) {
                m_a1Log[m_a1LogCount].offset = uint8_t(offset - 0x4300);
                m_a1Log[m_a1LogCount].value = value;
                m_a1Log[m_a1LogCount].pc = (uint32_t(m_cpu.PB) << 16) | m_cpu.PC;
                ++m_a1LogCount;
            }
            if (offset == 0x2107) { ++m_bg1scWrites; m_bg1scLast = value; }
            if (offset == 0x210B) { ++m_bg12nbaWrites; m_bg12nbaLast = value; }
            if ((offset == 0x2107 || offset == 0x210B || offset == 0x2105) && m_bgLogCount < 24) {
                m_bgLog[m_bgLogCount].offset = uint8_t(offset & 0xFF);
                m_bgLog[m_bgLogCount].value = value;
                m_bgLog[m_bgLogCount].pc = (uint32_t(m_cpu.PB) << 16) | m_cpu.PC;
                ++m_bgLogCount;
            }
            if (offset == 0x420B) { ++m_dmaStarts; m_last420B = value; RunDma(); }
            if (offset == 0x420C) {
                ++m_hdmaWrites;
                m_last420C = value;
                m_hdma.SetEnabled(value, m_bus);
            }
            if (offset >= 0x2100 && offset <= 0x213F) ++m_ppuWrites[offset - 0x2100];
        };
        m_bus.m_onIoRead = [this](uint32_t address) -> uint8_t {
            const uint32_t offset = address & 0xFFFF;
            if (offset >= 0x2140 && offset <= 0x217F) return m_apu.ReadPort(int((offset - 0x2140) & 3));
            return m_ppu.Read(address);
        };
        SetPal(pal);
        m_cpu.Reset(m_bus);
        m_cartridgeAttached = true;
    }

    void ResetCpu() { m_cpu.Reset(m_bus); }

    // Console reset: keeps the cartridge and its SRAM, clears the rest.
    void ResetMachine() {
        m_bus.Reset();
        m_ppu.Reset();
        m_apu.Reset();
        m_hdma.Reset();
        m_apuAcc = 0;
        m_cpuSliceDebt = 0;
        m_sa1.Reset();
        m_cpu.Reset(m_bus);
        m_frameCounter = 0;
    }

    // The A bus is the address card plus the $43x4 bank, and it cannot see the
    // B bus or the CPU's own registers: a transfer aimed there reads zero and
    // writes nothing (bsnes CPU::Channel::validA).
    static bool ValidDmaAddress(uint32_t address) {
        if ((address & 0x40FF00) == 0x2100) return false;
        if ((address & 0x40FE00) == 0x4000) return false;
        if ((address & 0x40FFE0) == 0x4200) return false;
        if ((address & 0x40FF80) == 0x4300) return false;
        return true;
    }

    // WRAM-to-WRAM is the one transfer the hardware refuses: reading and
    // writing $2180 at the same time would need two A-bus cycles.
    static bool WramAddress(uint32_t address) {
        return (address & 0xFE0000) == 0x7E0000 || (address & 0x40E000) == 0x0000;
    }

    // The B bus is the $2100-$21FF window: PPU registers and data ports, the
    // APU ports and the WRAM data port. A B -> A transfer reads it, which is how
    // a game pulls OAM or VRAM back into WRAM.
    uint8_t ReadBusB(uint8_t offset) {
        if (offset >= 0x40 && offset <= 0x43) return m_apu.ReadPort(int(offset & 0x03));
        if (offset >= 0x80 && offset <= 0x83) return m_bus.Peek(0x2100u + offset);
        return m_ppu.Read(0x2100u + offset);
    }

    void WriteBusB(uint8_t offset, uint8_t value) {
        if (offset >= 0x40 && offset <= 0x43) {
            m_apu.WritePort(int(offset & 0x03), value);
            if (m_apuLogCount < 32) {
                m_apuLog[m_apuLogCount].pc = (uint32_t(m_cpu.PB) << 16) | m_cpu.PC;
                m_apuLog[m_apuLogCount].port = uint8_t(0x2140 + (offset & 0x03));
                m_apuLog[m_apuLogCount].value = value;
                ++m_apuLogCount;
            }
        } else if (offset >= 0x80 && offset <= 0x83) {
            // WMDATA/WMADD are B-bus registers too. Games upload code and
            // tables to WRAM through $2180; sending those bytes to the PPU
            // both loses the upload and corrupts VRAM.
            m_bus.Write(0x2100u + offset, value);
        } else {
            m_ppu.Write(0x2100u + offset, value);
        }
    }

    // Transfer modes walk the B-bus offset within each group: 1/5 alternate two
    // registers, 3/7 write one register twice, 4 hits four in a row.
    static int BusOffsetForMode(int mode, uint32_t index) {
        switch (mode) {
            case 1: case 5: return int(index & 1);
            case 3: case 7: return int((index >> 1) & 1);
            case 4: return int(index & 3);
            default: return 0;
        }
    }

    // $420B: copies every enabled channel, A bus to B bus or back. Games upload
    // tiles, tilemaps and palettes this way (and read OAM back), so without it
    // VRAM stays empty and the screen stays black.
    void RunDma() {
        const uint8_t enable = m_bus.IoByte(0x420B);
        for (int channel = 0; channel < 8; ++channel) {
            if (!(enable & (1u << channel))) continue;
            const uint32_t base = 0x4300 + uint32_t(channel) * 0x10;
            const uint8_t bbad = m_bus.IoByte(base + 1);  // $43x1: B-bus offset
            uint32_t source = uint32_t(m_bus.IoByte(base + 2)) |
                              (uint32_t(m_bus.IoByte(base + 3)) << 8);
            const uint32_t bank = uint32_t(m_bus.IoByte(base + 4)) << 16;
            uint32_t size = uint32_t(m_bus.IoByte(base + 5) | (m_bus.IoByte(base + 6) << 8));
            // Writing $00 to $43x5 means a full 64 KiB transfer, not an idle
            // channel. Super Mario World uses that to clear VRAM at level load.
            if (size == 0) size = 0x10000;
            const uint8_t control = m_bus.IoByte(base + 0x00);  // $43x0 DMAP
            const int mode = control & 0x07;
            if (m_dmaLogCount < 64) {
                m_dmaLog[m_dmaLogCount][0] = uint8_t(channel);
                m_dmaLog[m_dmaLogCount][1] = bbad;
                m_dmaLog[m_dmaLogCount][2] = uint8_t(mode);
                m_dmaLog[m_dmaLogCount][3] = 0;
                m_dmaLogSize[m_dmaLogCount] = size;
                m_dmaLogSrc[m_dmaLogCount] = bank | source;
                for (int r = 0; r < 7; ++r) m_dmaLogRegs[m_dmaLogCount][r] = m_bus.IoByte(base + r);
                ++m_dmaLogCount;
            }
            // DMAP bit 3 keeps the A-bus address fixed (a ROM filling VRAM with
            // a constant pattern), bit 4 walks it backwards, bit 7 swaps the
            // ends so the B bus feeds WRAM.
            const bool fixedSource = (control & 0x08) != 0;
            const bool backwards = (control & 0x10) != 0;
            const bool fromB = (control & 0x80) != 0;
            uint32_t nonZero = 0;
            for (uint32_t i = 0; i < size; ++i) {
                const uint8_t target = uint8_t((bbad + BusOffsetForMode(mode, i)) & 0xFF);
                const uint32_t address = bank | source;
                if (fromB) {
                    // The refused case must not even read: $2180 would move the
                    // WRAM cursor the hardware leaves alone.
                    if (ValidDmaAddress(address) && !(target == 0x80 && WramAddress(address)))
                        m_bus.Write(address, ReadBusB(target));
                } else {
                    const uint8_t byte = ValidDmaAddress(address) ? m_bus.Peek(address) : 0;
                    if (byte) ++nonZero;
                    WriteBusB(target, byte);
                }
                if (!fixedSource) source = (source + (backwards ? 0xFFFF : 1)) & 0xFFFF;
            }
            // The CPU is off the bus for the whole transfer: 8 clocks per byte.
            m_bus.ChargeDmaDots(int(size) * 8);
            if (m_dmaLogCount > 0 && m_dmaLogCount <= 64) m_dmaLogNonZero[m_dmaLogCount - 1] = nonZero;
            m_bus.SetIoByte(base + 2, uint8_t(source));
            m_bus.SetIoByte(base + 3, uint8_t(source >> 8));
        }
        m_bus.SetIoByte(0x420B, 0);
    }

    bool HasCartridge() const { return m_cartridgeAttached; }
    bool HasSa1() const { return m_sa1.Configured(); }
    const Sa1& GetSa1() const { return m_sa1; }
    Sa1& GetSa1Mutable() { return m_sa1; }
    const Cpu65816& Cpu() const { return m_cpu; }
    const Bus& GetBus() const { return m_bus; }
    Bus& GetBusMutable() { return m_bus; }
    const Ppu& GetPpu() const { return m_ppu; }
    const Cpu65816& GetCpu() const { return m_cpu; }
    void SetButtons(uint16_t buttons) { m_bus.SetButtons(buttons); }
    uint64_t PpuWriteCount(int offset) const { return m_ppuWrites[offset & 0x3F]; }
    uint64_t DmaStarts() const { return m_dmaStarts; }
    uint64_t HdmaWrites() const { return m_hdmaWrites; }
    uint64_t NmiEnables() const { return m_nmiEnables; }
    int Reg4200Count() const { return m_reg4200Count; }
    int A1LogCount() const { return m_a1LogCount; }
    int BgLogCount() const { return m_bgLogCount; }
    int ApuLogCount() const { return m_apuLogCount; }
    uint32_t ApuLogPc(int i) const { return m_apuLog[i].pc; }
    uint8_t ApuLogPort(int i) const { return m_apuLog[i].port; }
    uint8_t ApuLogValue(int i) const { return m_apuLog[i].value; }
    uint8_t ApuLogDir(int i) const { return m_apuLog[i].dir; }
    uint64_t ApuLogCyc(int i) const { return m_apuLog[i].cyc; }
    int ApuReadLogCount() const { return m_apuReadLogCount; }
    uint32_t ApuReadLogPc(int i) const { return m_apuReadLog[i].pc; }
    uint8_t ApuReadLogPort(int i) const { return m_apuReadLog[i].port; }
    uint8_t ApuReadLogValue(int i) const { return m_apuReadLog[i].value; }
    uint64_t Bg1scWrites() const { return m_bg1scWrites; }
    uint64_t Bg12nbaWrites() const { return m_bg12nbaWrites; }
    uint8_t Bg1scLast() const { return m_bg1scLast; }
    uint8_t Bg12nbaLast() const { return m_bg12nbaLast; }
    uint8_t BgLogOffset(int i) const { return m_bgLog[i].offset; }
    uint8_t BgLogValue(int i) const { return m_bgLog[i].value; }
    uint32_t BgLogPc(int i) const { return m_bgLog[i].pc; }
    uint8_t A1LogOffset(int i) const { return m_a1Log[i].offset; }
    uint8_t A1LogValue(int i) const { return m_a1Log[i].value; }
    uint32_t A1LogPc(int i) const { return m_a1Log[i].pc; }
    uint8_t Reg4200Value(int i) const { return m_reg4200[i % 16].value; }
    uint32_t Reg4200Pc(int i) const { return m_reg4200[i % 16].pc; }
    uint8_t Last420B() const { return m_last420B; }
    uint8_t Last420C() const { return m_last420C; }
    const uint64_t* PcHistogram() const { return m_pcHist; }
    int DmaLogCount() const { return m_dmaLogCount; }
    uint32_t DmaLogSrc(int i) const { return m_dmaLogSrc[i]; }
    uint32_t DmaLogSize(int i) const { return m_dmaLogSize[i]; }
    uint8_t DmaLogField(int i, int f) const { return m_dmaLog[i][f]; }
    uint8_t DmaLogReg(int i, int r) const { return m_dmaLogRegs[i][r]; }
    uint32_t DmaLogNonZero(int i) const { return m_dmaLogNonZero[i]; }
    const Apu& GetApu() const { return m_apu; }
    Apu& GetApuMutable() { return m_apu; }

    // WRAM, the 65816 registers, the whole APU and the PPU.
    void SerializeState(std::vector<uint8_t>& out) const {
        out.insert(out.end(), m_bus.Wram(), m_bus.Wram() + Bus::kWramBytes);
        m_cpu.Serialize(out);
        out.push_back(m_cartridgeAttached ? 1 : 0);
        state::Writer block;
        m_apu.Serialize(block);
        m_ppu.Serialize(block);
        out.insert(out.end(), block.Data().begin(), block.Data().end());
    }

    bool DeserializeState(const uint8_t* data, size_t size) {
        const size_t needed = Bus::kWramBytes + Cpu65816::kSerializedBytes + 1;
        if (size < needed) return false;
        std::memcpy(m_bus.Wram(), data, Bus::kWramBytes);
        size_t offset = Bus::kWramBytes;
        if (!m_cpu.Deserialize(data + offset, size - offset)) return false;
        offset += Cpu65816::kSerializedBytes;
        m_cartridgeAttached = data[offset] != 0;
        ++offset;
        if (offset < size) {
            state::Reader in(data + offset, size - offset);
            if (!m_apu.Deserialize(in)) return false;
            if (!m_ppu.Deserialize(in)) return false;
        }
        return true;
    }

    const uint32_t* GetFramebuffer() const { return m_framebuffer.data() + WIDTH; }
    int VisibleHeight() const { return m_ppu.RenderHeight(); }
    uint32_t GetFrameCounter() const { return m_frameCounter; }
    void SetFrameCounter(uint32_t value) { m_frameCounter = value; }

    void SetBanner(const std::string& line1, const std::string& line2) {
        m_bannerLine1 = ToDisplayText(line1);
        m_bannerLine2 = ToDisplayText(line2);
        m_bannerFrames = MESSAGE_FRAMES;
    }

    void SetOverlays(bool on) { m_overlays = on; }
    void SetDebugStrip(bool on) { m_debugStrip = on; }
    void ToggleDebugStrip() { m_debugStrip = !m_debugStrip; }
    bool DebugStrip() const { return m_debugStrip; }

    void ShowMessage(const std::string& text) {
        m_message = ToDisplayText(text);
        m_messageFrames = MESSAGE_FRAMES;
    }

    const std::string& GetMessage() const { return m_message; }
};
