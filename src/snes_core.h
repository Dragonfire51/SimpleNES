#pragma once
#include <cstdint>
#include <vector>

// Stand-in for the real SNES PPU: produces an animated 256x224 test pattern so
// the video backends can be brought up and compared before the CPU/PPU exist.
class SnesCore {
public:
    static constexpr int WIDTH = 256;
    static constexpr int HEIGHT = 224;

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

public:
    SnesCore() : m_framebuffer(WIDTH * HEIGHT, 0) {}

    void RunFrame() {
        for (int y = 0; y < HEIGHT; ++y) {
            for (int x = 0; x < WIDTH; ++x) {
                m_framebuffer[y * WIDTH + x] = SamplePattern(x, y);
            }
        }
        ++m_frameCounter;
    }

    const uint32_t* GetFramebuffer() const { return m_framebuffer.data(); }
    uint32_t GetFrameCounter() const { return m_frameCounter; }
};
