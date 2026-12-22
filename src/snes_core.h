#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "font6x8.h"

// Stand-in for the real SNES PPU: produces an animated 256x224 test pattern so
// the video backends can be brought up and compared before the CPU/PPU exist.
// It also owns the on-screen display (banner + transient messages) because the
// OSD has to live in the framebuffer to show up on every backend.
class SnesCore {
public:
    static constexpr int WIDTH = 256;
    static constexpr int HEIGHT = 224;
    static constexpr int MESSAGE_FRAMES = 150;  // ~2.5 s at 60 Hz

private:
    // Vertical colour bars, then a sweep line and per-channel ramps that expose
    // a swapped R/B channel or a wrong row order at a glance.
    static constexpr uint32_t BARS[8] = {
        0xFFFFFF, 0xFFFF00, 0x00FFFF, 0x00FF00,
        0xFF00FF, 0xFF0000, 0x0000FF, 0x000000,
    };
    static constexpr int RAMP_ROWS = 16;

    std::vector<uint32_t> m_framebuffer;
    uint32_t m_frameCounter = 0;
    std::string m_bannerLine1;
    std::string m_bannerLine2;
    std::string m_message;
    int m_messageFrames = 0;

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
                m_framebuffer[py * WIDTH + px] = color;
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
                m_framebuffer[py * WIDTH + px] = color;
            }
        }
    }

    void DrawBanner() {
        if (m_bannerLine1.empty()) return;
        FillRect(0, 0, WIDTH, 20, 0x101010);
        DrawText(3, 2, m_bannerLine1, 0xFFFFFF);
        if (!m_bannerLine2.empty()) DrawText(3, 11, m_bannerLine2, 0xFFD060);
    }

    void DrawMessage() {
        if (m_messageFrames <= 0 || m_message.empty()) return;
        const int textWidth = static_cast<int>(m_message.size()) * font6x8::kAdvance;
        const int boxWidth = textWidth + 12 > WIDTH ? WIDTH : textWidth + 12;
        const int boxX = (WIDTH - boxWidth) / 2;
        const int boxY = HEIGHT - 30;
        FillRect(boxX, boxY, boxWidth, 18, 0x000080);
        FillRect(boxX, boxY, boxWidth, 1, 0xFFFFFF);
        FillRect(boxX, boxY + 17, boxWidth, 1, 0xFFFFFF);
        const int textX = boxX + (boxWidth - textWidth) / 2;
        DrawText(textX, boxY + 5, m_message, 0xFFFFFF);
    }

public:
    SnesCore() : m_framebuffer(WIDTH * HEIGHT, 0) {}

    void RunFrame() {
        for (int y = 0; y < HEIGHT; ++y) {
            for (int x = 0; x < WIDTH; ++x) {
                m_framebuffer[y * WIDTH + x] = SamplePattern(x, y);
            }
        }
        DrawBanner();
        DrawMessage();
        ++m_frameCounter;
        if (m_messageFrames > 0) --m_messageFrames;
    }

    const uint32_t* GetFramebuffer() const { return m_framebuffer.data(); }
    uint32_t GetFrameCounter() const { return m_frameCounter; }
    void SetFrameCounter(uint32_t value) { m_frameCounter = value; }

    void SetBanner(const std::string& line1, const std::string& line2) {
        m_bannerLine1 = ToDisplayText(line1);
        m_bannerLine2 = ToDisplayText(line2);
    }

    void ShowMessage(const std::string& text) {
        m_message = ToDisplayText(text);
        m_messageFrames = MESSAGE_FRAMES;
    }

    const std::string& GetMessage() const { return m_message; }
};
