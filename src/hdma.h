#pragma once
#include <cstdint>

#include "bus.h"

// HDMA: eight channels that copy a small table entry into the B bus at the
// start of every scanline. Direct tables keep their data after the line count;
// indirect tables point at data in the bank selected by $43x7. Transfer modes
// 1/2 write two bytes and modes 3-7 write four, which covers the gradients,
// scroll splits and colour windows used by commercial games.
class Hdma {
public:
    void Reset() {
        m_enabled = 0;
        for (Channel& channel : m_channels) channel = Channel{};
    }

    // Writing $420C (re)starts every channel at the beginning of its table.
    void SetEnabled(uint8_t value, Bus& bus) {
        m_enabled = value;
        StartChannels(bus);
    }

    // HDMAEN is often left untouched between frames; restart the tables anyway
    // so a table that ended last frame starts again from its first entry.
    void StartFrame(Bus& bus) {
        m_enabled = bus.IoByte(0x420C);
        StartChannels(bus);
    }

    // Returns the master-clock dots the engine stole from the S-CPU on this
    // line: 8 per table fetch and 8 per byte written to the B bus.
    int RunLine(Bus& bus) {
        int dots = 0;
        for (int index = 0; index < 8; ++index) {
            if (!(m_enabled & (1u << index))) continue;
            Channel& channel = m_channels[index];
            if (channel.done) continue;
            const uint32_t base = 0x4300 + uint32_t(index) * 0x10;
            const uint8_t control = bus.IoByte(base);
            const int mode = control & 0x07;
            const int bytes = kModeBytes[mode];
            if (channel.lines == 0) {
                const uint8_t count = bus.Peek(channel.table);
                channel.table = (channel.table + 1) & 0xFFFFFF;
                dots += 8;
                if (count == 0) {
                    channel.done = true;
                    continue;
                }
                // Bit 7 clear means the entry's data is written unchanged for
                // every line it covers; set, the data pointer walks the table
                // and each line gets its own bytes (snes9x's HDMAReadLineCount
                // stores Repeat = !(count & 0x80)).
                channel.repeat = (count & 0x80) == 0;
                channel.lines = count & 0x7F;
                if (control & 0x40) {  // indirect: the entry holds a 16-bit address
                    const uint16_t address = uint16_t(bus.Peek(channel.table) |
                                                      (bus.Peek(channel.table + 1) << 8));
                    channel.table = (channel.table + 2) & 0xFFFFFF;
                    dots += 16;
                    channel.data = (uint32_t(bus.IoByte(base + 7)) << 16) | address;
                } else {
                    channel.data = channel.table;
                    const uint32_t entryBytes = channel.repeat
                        ? uint32_t(bytes)
                        : uint32_t(channel.lines) * uint32_t(bytes);
                    channel.table = (channel.table + entryBytes) & 0xFFFFFF;
                }
            }

            const uint8_t bbad = bus.IoByte(base + 1);
            const uint8_t* offsets = kModeOffsets[mode];
            for (int i = 0; i < bytes; ++i) {
                const uint8_t value = bus.Peek(channel.data + uint32_t(i));
                bus.Write(0x2100u + bbad + offsets[i], value);
                dots += 8;
            }
            if (!channel.repeat)
                channel.data = (channel.data + uint32_t(bytes)) & 0xFFFFFF;
            --channel.lines;
        }
        return dots;
    }

    uint8_t Enabled() const { return m_enabled; }

private:
    static constexpr int kModeBytes[8] = {1, 2, 2, 4, 4, 4, 2, 4};
    // B-bus offsets per transfer mode. Modes 2/6 write the same register twice
    // (low and high byte), and modes 3/7 repeat B/B+1, so a per-byte increment
    // would send the high byte of a scroll register to its neighbour.
    static constexpr uint8_t kModeOffsets[8][4] = {
        {0, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 0, 0}, {0, 0, 1, 1},
        {0, 1, 2, 3}, {0, 1, 0, 1}, {0, 0, 0, 0}, {0, 0, 1, 1},
    };

    struct Channel {
        uint32_t table = 0;
        uint32_t data = 0;
        uint8_t lines = 0;
        bool repeat = false;
        bool done = true;
    };

    Channel m_channels[8];
    uint8_t m_enabled = 0;

    void StartChannels(Bus& bus) {
        for (int index = 0; index < 8; ++index) {
            const uint32_t base = 0x4300 + uint32_t(index) * 0x10;
            Channel& channel = m_channels[index];
            channel.table = uint32_t(bus.IoByte(base + 2)) |
                            (uint32_t(bus.IoByte(base + 3)) << 8) |
                            (uint32_t(bus.IoByte(base + 4)) << 16);
            channel.data = 0;
            channel.lines = 0;
            channel.repeat = false;
            channel.done = (m_enabled & (1u << index)) == 0;
        }
    }
};
