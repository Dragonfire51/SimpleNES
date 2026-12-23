#pragma once
#include "spc700.h"

// APU side of the S-CPU link: one SPC700 with its 64 KiB ARAM and the four
// ports. The IPL boot ROM runs for real, so the upload handshake is the
// hardware's.
class Apu {
public:
    Spc700 spc;

    void Reset() {
        spc.Reset();
        // Let the IPL zero its direct page and announce $BBAA before the S-CPU
        // starts polling.
        for (int i = 0; i < 100000 && (spc.apuToCpu[0] != 0xAA || spc.apuToCpu[1] != 0xBB); ++i) spc.Step();
    }
    void WritePort(int index, uint8_t value) { spc.WritePort(index, value); }
    uint8_t ReadPort(int index) const { return spc.ReadPort(index); }
    void Run(int cycles) { spc.Run(cycles); }
    // True once a sound driver has taken over from the IPL ROM.
    bool Ready() const { return !spc.IplEnabled(); }
};
