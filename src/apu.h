#pragma once
#include <cstdint>
#ifdef APU_TRACE
#include <cstdio>
#endif

#include "dsp.h"
#include "spc700.h"

// Stereo sample ring between the emulated DSP and the host audio backend.
class AudioRing {
public:
    static constexpr int kCapacity = 4096;

    void Push(int16_t left, int16_t right) {
        mLeft[mWrite] = left;
        mRight[mWrite] = right;
        mWrite = (mWrite + 1) % kCapacity;
        if (mCount == kCapacity) mRead = (mRead + 1) % kCapacity;
        else ++mCount;
    }
    bool Pop(int16_t& left, int16_t& right) {
        if (!mCount) return false;
        left = mLeft[mRead];
        right = mRight[mRead];
        mRead = (mRead + 1) % kCapacity;
        --mCount;
        return true;
    }
    int Count() const { return mCount; }
    void Clear() { mRead = mWrite = mCount = 0; }

private:
    int16_t mLeft[kCapacity] = {};
    int16_t mRight[kCapacity] = {};
    int mRead = 0;
    int mWrite = 0;
    int mCount = 0;
};

// APU side of the S-CPU link: one SPC700 with its 64 KiB ARAM, the S-DSP and
// the four ports. The IPL boot ROM runs for real, so the upload handshake is
// the hardware's.
class Apu {
public:
    Spc700 spc;
    Dsp dsp;
    AudioRing audio;

    Apu() {
        spc.dspRead = [this](uint8_t address) { return dsp.Read(address); };
        spc.dspWrite = [this](uint8_t address, uint8_t value) { dsp.Write(address, value); };
        dsp.SetAram(spc.aram);
    }

    void Reset() {
        spc.Reset();
        dsp.Reset();
        dsp.SetAram(spc.aram);
        audio.Clear();
        m_dspClock = 0;
        // The SPC700 boots its IPL in step with the S-CPU. The $BBAA
        // announcement must NOT be pre-run here: on real hardware the SPC is
        // ~3.5x slower than the S-CPU, so the S-CPU's first poll of $2140
        // happens while the IPL is still clearing ARAM (ports read 00). Games
        // like FFMQ key their boot on that value; pre-booting made us skip a
        // whole driver-init block that snes9x and the real machine execute.
    }

    void WritePort(int index, uint8_t value) {
#ifdef APU_TRACE
        std::fprintf(stderr, "S-CPU -> APU port%d = %02X\n", index, value);
#endif
        spc.WritePort(index, value);
    }
    uint8_t ReadPort(int index) const { return spc.ReadPort(index); }

    void Run(int cycles) {
        // Carry the overshoot of the last SPC instruction into the next call, so
        // averaging over many small calls still clocks the APU at 1.025296 MHz.
        m_apuBudget += cycles;
        while (m_apuBudget > 0) {
            const int used = spc.Step();
            ++spcSteps;
            m_apuBudget -= used;
            m_dspClock += used;
            while (m_dspClock >= 32) {  // 1.025296 MHz / 32 = 32,040.5 Hz
                m_dspClock -= 32;
                int16_t left = 0, right = 0;
                dsp.Sample(spc.aram, left, right);
                audio.Push(left, right);
            }
        }
    }

    // Savestate block: both chips plus the fractional clocks that keep the APU
    // and the DSP in step. The host-side sample queue is dropped on load, since
    // those samples belong to a timeline that no longer exists.
    void Serialize(state::Writer& out) const {
        out.Tag("APU1");
        spc.Serialize(out);
        dsp.Serialize(out);
        out.U64(uint64_t(m_apuBudget));
        out.I32(m_dspClock);
        out.U32(kFieldCount);
    }

    bool Deserialize(state::Reader& in) {
        if (!in.Tag("APU1")) return false;
        if (!spc.Deserialize(in)) return false;
        if (!dsp.Deserialize(in)) return false;
        m_apuBudget = int64_t(in.U64());
        m_dspClock = in.I32();
        audio.Clear();
        dsp.SetAram(spc.aram);
        return in.Ok() && in.U32() == kFieldCount;
    }

    bool PopSample(int16_t& left, int16_t& right) { return audio.Pop(left, right); }
    int AvailableSamples() const { return audio.Count(); }

    // True once a sound driver has taken over from the IPL ROM.
    bool Ready() const { return !spc.IplEnabled(); }

    static constexpr uint32_t kFieldCount = 1;

    int64_t m_apuBudget = 0;
    int m_dspClock = 0;
    uint64_t spcSteps = 0;   // SPC700 instructions retired (host diagnostics)
};
