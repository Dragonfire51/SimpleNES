// Minimal SPC700 that executes the real 64-byte IPL boot ROM. The handshake is
// correct by construction instead of being re-derived as a state machine.
#pragma once
#include <cstdint>
#include <cstring>

class Spc700 {
public:
    static constexpr uint8_t kIpl[64] = {
        0xCD, 0xEF, 0xBD, 0xE8, 0x00, 0xC6, 0x1D, 0xD0,
        0xFC, 0x8F, 0xAA, 0xF4, 0x8F, 0xBB, 0xF5, 0x78,
        0xCC, 0xF4, 0xD0, 0xFB, 0x2F, 0x19, 0xEB, 0xF4,
        0xD0, 0xFC, 0x7E, 0xF4, 0xD0, 0x0B, 0xE4, 0xF5,
        0xCB, 0xF4, 0xD7, 0x00, 0xFC, 0xD0, 0xF3, 0xAB,
        0x01, 0x10, 0xEF, 0x7E, 0xF4, 0x10, 0xEB, 0xBA,
        0xF6, 0xDA, 0x00, 0xBA, 0xF4, 0xC4, 0xF4, 0xDD,
        0x5D, 0xD0, 0xDB, 0x1F, 0x00, 0x00, 0xC0, 0xFF,
    };

    uint8_t aram[65536];
    uint8_t cpuToApu[4];   // written by the S-CPU, read here at $F4-$F7
    uint8_t apuToCpu[4];   // written here at $F4-$F7, read by the S-CPU

    void Reset() {
        std::memset(aram, 0, sizeof aram);
        std::memset(cpuToApu, 0, sizeof cpuToApu);
        std::memset(apuToCpu, 0, sizeof apuToCpu);
        a = x = y = 0;
        sp = 0xEF;
        psw = 0x02;
        pc = 0xFFC0;
    }

    // Runs the IPL until it stalls on a port, so a whole transfer costs one call.
    void Run(uint16_t entry = 0) {
        entryPoint = entry;
        for (int guard = 0; guard < 1000000; ++guard) {
            if (!Step()) return;
        }
    }

    bool transferred() const { return bytesUploaded > 0; }
    uint16_t bytesUploaded = 0;

private:
    uint8_t a = 0, x = 0, y = 0, sp = 0xEF, psw = 0x02;
    uint16_t pc = 0xFFC0;
    uint16_t entryPoint = 0;

    bool Read(uint16_t addr, uint8_t& out) {
        if (addr >= 0xF4 && addr <= 0xF7) { out = cpuToApu[addr - 0xF4]; return true; }
        if (addr >= 0xFFC0) { out = kIpl[addr - 0xFFC0]; return true; }
        out = aram[addr];
        return true;
    }
    void Write(uint16_t addr, uint8_t v) {
        if (addr >= 0xF4 && addr <= 0xF7) { apuToCpu[addr - 0xF4] = v; return; }
        aram[addr] = v;
    }
    uint8_t Fetch() { uint8_t v = 0; Read(pc++, v); return v; }
    uint16_t Fetch16() { uint8_t lo = Fetch(), hi = Fetch(); return uint16_t(lo | (hi << 8)); }
    uint16_t Dp(uint8_t off) const { return uint16_t(((psw & 0x20) ? 0x0100 : 0) | off); }
    void SetNZ(uint8_t v) { psw = uint8_t((psw & ~0x82) | (v == 0 ? 0x02 : 0) | (v & 0x80)); }
    void Push(uint8_t v) { Write(uint16_t(0x0100 | sp--), v); }

    // Returns false when the ROM is blocked waiting on a port.
    bool Step() {
        if (pc >= 0xFFC0) {
            uint8_t op = Fetch();
            switch (op) {
                case 0xCD: x = Fetch(); SetNZ(x); break;              // MOV X,#imm
                case 0xBD: sp = x; break;                              // MOV SP,X
                case 0xE8: a = Fetch(); SetNZ(a); break;               // MOV A,#imm
                case 0xC6: Write(Dp(x), a); break;                     // MOV (X),A
                case 0x1D: x--; SetNZ(x); break;                       // DEC X
                case 0xD0: { int8_t r = int8_t(Fetch()); if (psw & 0x02) return false; pc = uint16_t(pc + r); break; } // BNE
                case 0x8F: { uint8_t v = Fetch(), d = Fetch(); Write(Dp(d), v); break; } // MOV dp,#imm
                case 0x78: { uint8_t v = Fetch(), d = Fetch(); uint8_t m = 0; Read(Dp(d), m);
                             psw = uint8_t((psw & ~0x03) | (a >= m ? 0x01 : 0) | ((a == m) ? 0x02 : 0)); break; } // CMP A,#imm
                case 0x2F: { int8_t r = int8_t(Fetch()); pc = uint16_t(pc + r); break; }  // BRA
                case 0xEB: { uint8_t d = Fetch(), m = 0; Read(Dp(d), m); y = m; SetNZ(y); break; } // MOV Y,dp
                case 0x7E: { uint8_t d = Fetch(), m = 0; Read(Dp(d), m);
                             psw = uint8_t((psw & ~0x03) | (y >= m ? 0x01 : 0) | (y == m ? 0x02 : 0)); break; } // CMP Y,dp
                case 0xE4: { uint8_t d = Fetch(), m = 0; Read(Dp(d), m); a = m; SetNZ(a); break; } // MOV A,dp
                case 0xCB: { uint8_t d = Fetch(); Write(Dp(d), y); break; }               // MOV dp,Y
                case 0xD7: { uint8_t d = Fetch(); uint8_t lo = 0, hi = 0; Read(Dp(d), lo); Read(Dp(d + 1), hi);
                             Write(uint16_t(lo | (hi << 8)) + y, a); ++bytesUploaded; break; } // MOV [dp]+Y,A
                case 0xFC: y++; SetNZ(y); break;                       // INC Y
                case 0xAB: { uint8_t d = Fetch(); uint8_t m = 0; Read(Dp(d), m); ++m; Write(Dp(d), m); SetNZ(m); break; } // INC dp
                case 0x10: { int8_t r = int8_t(Fetch()); if (psw & 0x80) return false; pc = uint16_t(pc + r); break; } // BPL
                case 0xBA: { uint8_t d = Fetch(); uint8_t lo = 0, hi = 0; Read(Dp(d), lo); Read(Dp(d + 1), hi);
                             a = lo; y = hi; uint16_t ya = uint16_t(lo | (hi << 8)); SetNZ(uint8_t(ya & 0xFF)); break; } // MOVW YA,dp
                case 0xDA: { uint8_t d = Fetch(); Write(Dp(d), a); Write(Dp(d + 1), y); break; } // MOVW dp,YA
                case 0xC4: { uint8_t d = Fetch(); Write(Dp(d), a); break; }               // MOV dp,A
                case 0xDD: a = y; SetNZ(a); break;                     // MOV A,Y
                case 0x5D: x = a; SetNZ(x); break;                     // MOV X,A
                case 0x1F: { uint16_t t = Fetch16(); uint8_t lo = 0, hi = 0;
                             Read(uint16_t(t + x), lo); Read(uint16_t(t + x + 1), hi); pc = uint16_t(lo | (hi << 8)); break; } // JMP [!abs+X]
                case 0x5F: pc = Fetch16(); break;                      // JMP !abs
                default: return false;
            }
            return true;
        }
        // Driver uploaded: hand control to it.
        pc = entryPoint ? entryPoint : pc;
        return false;
    }
};
