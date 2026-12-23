#include <cstdio>
#include <cstdlib>
#include <vector>
// Runs a ROM on the host (no Windows, no Wine) and writes the last frame as a
// PPM: `g++ -std=c++17 -Isrc tools/hostrun.cpp -o hostrun && ./hostrun game.sfc 200 out.ppm`.
#include "snes_core.h"

int main(int argc, char** argv) {
    std::vector<uint8_t> rom(1 << 20, 0xEA), sram(0x2000, 0);
    std::FILE* f = std::fopen(argv[1], "rb");
    if (!f) return 1;
    const size_t got = std::fread(rom.data(), 1, rom.size(), f);
    std::fclose(f);
    rom.resize(got);
    const int frames = argc > 2 ? std::atoi(argv[2]) : 120;
    SnesCore core;
    core.AttachCartridge(rom.data(), rom.size(), "LoROM", &sram);
    const int marks[] = {1, 2, 5, 10, 30, 60, 120, 200};
    int next = 0;
    for (int i = 0; i < frames; ++i) {
        core.SetButtons(((i % 60) < 4 && i >= 5) ? 0x0080 : 0x0000);  // tap B every second
        core.RunFrame();
        if (next < 8 && i + 1 == marks[next]) {
            const uint32_t pc = (uint32_t(core.GetCpu().PB) << 16) | core.GetCpu().PC;
            std::printf("frame %3d  PC=%02X:%04X  bytes:", i + 1, core.GetCpu().PB, core.GetCpu().PC);
            for (int b = 0; b < 6; ++b) std::printf(" %02X", core.GetBus().Peek(pc + b));
            std::printf("  E=%d stopped=%d waiting=%d\n", core.GetCpu().E ? 1 : 0,
                        core.GetCpu().Stopped() ? 1 : 0, core.GetCpu().Waiting() ? 1 : 0);
            ++next;
        }
    }
    const uint32_t* fb = core.GetFramebuffer();
    std::FILE* out = std::fopen(argv[3] ? argv[3] : "/tmp/rom.ppm", "wb");
    std::fprintf(out, "P6\n256 224\n255\n");
    for (int i = 0; i < 256 * 224; ++i) {
        std::fputc((fb[i] >> 16) & 0xFF, out);
        std::fputc((fb[i] >> 8) & 0xFF, out);
        std::fputc(fb[i] & 0xFF, out);
    }
    std::fclose(out);
    {
        std::FILE* dump = std::fopen("/tmp/vram.bin", "wb");
        std::fwrite(core.GetPpu().vram, 2, Ppu::kVramWords, dump);
        std::fclose(dump);
        const uint16_t* vram = core.GetPpu().vram;
        std::printf("tilemap $0000: ");
        for (int i = 0; i < 16; ++i) std::printf("%04X ", vram[i]);
        std::printf("\nfont $4000:    ");
        for (int i = 0; i < 16; ++i) std::printf("%04X ", vram[0x2000 + i]);
        std::printf("\nfont $4100:    ");
        for (int i = 0; i < 16; ++i) std::printf("%04X ", vram[0x2080 + i]);
        std::printf("\n");
    }
    for (int i = 0; i < core.ApuLogCount(); ++i)
        std::printf("  apu %s $%04X %s $%02X at %02X:%04X  cyc %llu\n", core.ApuLogDir(i) ? "wr" : "rd",
                    core.ApuLogPort(i), core.ApuLogDir(i) ? "=" : "->", core.ApuLogValue(i),
                    (core.ApuLogPc(i) >> 16) & 0xFF, core.ApuLogPc(i) & 0xFFFF,
                    (unsigned long long)core.ApuLogCyc(i));
    std::printf("APU writes at bus: $2140 x%llu $2141 x%llu $2142 x%llu $2143 x%llu\n",
                (unsigned long long)core.GetBus().ApuWriteCount(0), (unsigned long long)core.GetBus().ApuWriteCount(1),
                (unsigned long long)core.GetBus().ApuWriteCount(2), (unsigned long long)core.GetBus().ApuWriteCount(3));
    std::printf("APU reads: $2140 x%llu last=$%02X  $2141 x%llu last=$%02X  $2142 last=$%02X  $2143 last=$%02X\n",
                (unsigned long long)core.GetBus().ApuReadCount(0), core.GetBus().ApuLastRead(0),
                (unsigned long long)core.GetBus().ApuReadCount(1), core.GetBus().ApuLastRead(1),
                core.GetBus().ApuLastRead(2), core.GetBus().ApuLastRead(3));
    std::printf("BG1SC writes=%llu last=$%02X   BG12NBA writes=%llu last=$%02X\n",
                (unsigned long long)core.Bg1scWrites(), core.Bg1scLast(),
                (unsigned long long)core.Bg12nbaWrites(), core.Bg12nbaLast());
    std::printf("BG regs (%d):", core.BgLogCount());
    for (int i = 0; i < core.BgLogCount(); ++i)
        std::printf(" $21%02X=$%02X@%02X:%04X", core.BgLogOffset(i), core.BgLogValue(i),
                    (core.BgLogPc(i) >> 16) & 0xFF, core.BgLogPc(i) & 0xFFFF);
    std::printf("\n");
    std::printf("A1 writes (%d):", core.A1LogCount());
    for (int i = 0; i < core.A1LogCount(); ++i)
        std::printf(" $43%02X=$%02X@%02X:%04X", core.A1LogOffset(i), core.A1LogValue(i),
                    (core.A1LogPc(i) >> 16) & 0xFF, core.A1LogPc(i) & 0xFFFF);
    std::printf("\n");
    std::printf("$4200 writes (%d):", core.Reg4200Count());
    for (int i = 0; i < core.Reg4200Count(); ++i)
        std::printf(" $%02X@%02X:%04X", core.Reg4200Value(i),
                    (core.Reg4200Pc(i) >> 16) & 0xFF, core.Reg4200Pc(i) & 0xFFFF);
    std::printf("\n");
    std::printf("NMI enabled %llu times (1 = normal boot, many = re-init loop)\n",
                (unsigned long long)core.NmiEnables());
    std::printf("420B starts=%llu last=$%02X   420C writes=%llu last=$%02X\n",
                (unsigned long long)core.DmaStarts(), core.Last420B(),
                (unsigned long long)core.HdmaWrites(), core.Last420C());
    std::printf("dma log (%d):\n", core.DmaLogCount());
    for (int i = 0; i < core.DmaLogCount() && i < 20; ++i) {
        std::printf("  ch%d bbad=$21%02X mode=%d src=$%02X:%04X size=%u regs=",
                    core.DmaLogField(i, 0), core.DmaLogField(i, 1), core.DmaLogField(i, 2),
                    (core.DmaLogSrc(i) >> 16) & 0xFF, core.DmaLogSrc(i) & 0xFFFF,
                    core.DmaLogSize(i));
        for (int r = 0; r < 7; ++r) std::printf("%02X ", core.DmaLogReg(i, r));
        std::printf("nz=%u", core.DmaLogNonZero(i));
        std::printf("\n");
    }
    std::printf("vram writes=%llu range=$%04X-$%04X\n",
                (unsigned long long)core.GetPpu().vramWrites,
                core.GetPpu().vramWriteMin, core.GetPpu().vramWriteMax);
    for (int b = 0; b < 256; ++b) {
        if (core.GetPpu().vramBlocks[b])
            std::printf("  block $%04X-%04X: %llu\n", b << 7, (b << 7) + 127,
                        (unsigned long long)core.GetPpu().vramBlocks[b]);
    }
    std::printf("writes: VMDATAL=%llu VMDATAH=%llu CGADD=%llu CGDATA=%llu VMAIN=%llu dma=%llu\n",
                (unsigned long long)core.PpuWriteCount(0x18), (unsigned long long)core.PpuWriteCount(0x19),
                (unsigned long long)core.PpuWriteCount(0x21), (unsigned long long)core.PpuWriteCount(0x22),
                (unsigned long long)core.PpuWriteCount(0x15), (unsigned long long)core.DmaStarts());
    {
        const uint64_t* hist = core.PcHistogram();
        for (int top = 0; top < 6; ++top) {
            int best = -1;
            for (int i = 0; i < 0x1000; ++i) {
                if (hist[i] && (best < 0 || hist[i] > hist[best])) best = i;
            }
            if (best < 0) break;
            std::printf("hot %d: $%04X..$%04X  %llu samples\n", top, best << 4, (best << 4) + 15,
                        (unsigned long long)hist[best]);
            const_cast<uint64_t*>(hist)[best] = 0;
        }
    }
    uint32_t used = 0;
    for (uint32_t i = 0; i < Ppu::kVramWords; ++i) {
        if (core.GetPpu().vram[i] != 0) ++used;
    }
    std::printf("frames=%d mode=%d blank=%d TM=%02X VRAM use=%u\n", frames, core.GetPpu().BgMode(),
                core.GetPpu().ForcedBlank(), core.GetBus().IoByte(0x212C), used);
    return 0;
}
