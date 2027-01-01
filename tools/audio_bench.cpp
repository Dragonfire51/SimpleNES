// What one emulated frame costs at each output rate: the core plus the whole
// waveOut path, against the fake card in tests/fakewin. Answers "is 44.1 kHz
// slower?" with numbers instead of arithmetic.
//
//   g++ -std=c++17 -O2 -D_WIN32 -Itests/fakewin -Isrc tools/audio_bench.cpp -o
//       audio_bench -pthread
//   ./audio_bench <rom> <frames> [rate ...]
//
// Prints the median emulation, audio and total time per frame, their 99th
// percentile, how many frames went over 16.64 ms, and where the trim and the
// ring settled. The fake card's clock is advanced by rate/60.0988 per frame, so
// it consumes at its own nominal rate like a real one.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "audio_out.h"
#include "cartridge.h"
#include "config.h"
#include "snes_core.h"

namespace {

constexpr int kPumpSlices = 8;

double Percentile(std::vector<double> v, double p) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    return v[size_t(p * (v.size() - 1))];
}

void Run(const char* rom, int frames, int rate) {
    Cartridge cart;
    std::string error;
    if (!cart.Load(rom, &error)) {
        std::printf("load: %s\n", error.c_str());
        return;
    }
    SnesCore core;
    core.AttachCartridge(cart.Data().data(), cart.Data().size(), cart.Mapping(), &cart.Sram(),
                         cart.IsSlowRom(), cart.IsPal(), cart.HasSa1());
    core.SetOverlays(false);

    FakeDevice().Reset();
    AudioOut out;
    out.Start(reinterpret_cast<HWND>(1), rate, 100);

    std::vector<int16_t> pcm;
    std::vector<double> emu, audio, total;
    pcm.reserve(4096);
    for (int frame = 0; frame < frames; ++frame) {
        core.SetButtons(0);
        const auto t0 = std::chrono::steady_clock::now();
        core.RunFrame();
        const auto t1 = std::chrono::steady_clock::now();
        pcm.clear();
        int16_t left = 0, right = 0;
        while (core.GetApuMutable().PopSample(left, right)) {
            pcm.push_back(left);
            pcm.push_back(right);
        }
        out.Push(pcm.data(), int(pcm.size() / 2));
        const auto t2 = std::chrono::steady_clock::now();
        // The card plays its own rate, not the DSP's 32,040 Hz: advancing it by
        // the source frames would make it run 27 % fast at 44.1 kHz.
        FakeDevice().Play(double(rate) / 60.0988);
        for (int slice = 0; slice < kPumpSlices; ++slice) out.Pump();
        if (frame >= 60) {  // the priming buffers are not representative
            emu.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
            audio.push_back(std::chrono::duration<double, std::milli>(t2 - t1).count());
            total.push_back(std::chrono::duration<double, std::milli>(t2 - t0).count());
        }
    }
    const double budget = 1000.0 / 60.0988;
    int over = 0;
    for (double t : total) over += t > budget;
    std::printf("  %6d Hz  emu %6.3f  audio %6.3f (p99 %6.3f)  total %6.3f ms  p99 %6.3f  worst %6.3f"
                "  over %3d/%zu  (%.1f%% of %.2f ms)  trim %.4f  ring %d\n",
                rate, Percentile(emu, 0.5), Percentile(audio, 0.5), Percentile(audio, 0.99),
                Percentile(total, 0.5), Percentile(total, 0.99), Percentile(total, 1.0), over, total.size(),
                100.0 * Percentile(total, 0.5) / budget, budget, out.Trim(), out.RingFrames());
    out.Stop();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::printf("usage: audio_bench <rom> <frames> [rate ...]\n");
        return 2;
    }
    const int frames = std::atoi(argv[2]);
    std::printf("%s, %d frames\n", argv[1], frames);
    if (argc > 3) {
        for (int i = 3; i < argc; ++i) Run(argv[1], frames, std::atoi(argv[i]));
    } else {
        for (int rate : Config::kSampleRates) Run(argv[1], frames, rate);
    }
    return 0;
}
