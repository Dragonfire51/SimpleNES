// SPC700 CPU: the full instruction set plus the I/O ports needed to boot from
// the IPL ROM. The real 64-byte IPL is executed, so the upload handshake is the
// hardware's rather than a re-derived state machine.
#pragma once
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

#include "serialize.h"
#ifdef APU_TRACE
#include <cstdio>
#endif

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

    uint8_t aram[0x10000] = {};
    uint8_t cpuToApu[4] = {};   // written by the S-CPU, read here at $F4-$F7
    uint8_t apuToCpu[4] = {};   // written here at $F4-$F7, read by the S-CPU

    uint8_t a = 0, x = 0, y = 0, sp = 0xEF, psw = 0x02;
    uint16_t pc = 0xFFC0;
    uint64_t cycles = 0;
    uint64_t instructions = 0;  // executed instructions (diagnostics and tests)

    void Reset() {
        std::memset(aram, 0, sizeof aram);
        std::memset(cpuToApu, 0, sizeof cpuToApu);
        std::memset(apuToCpu, 0, sizeof apuToCpu);
        a = x = y = 0;
        sp = 0xEF;
        psw = 0x02;
        pc = 0xFFC0;
        cycles = 0;
        ipl = true;
        test = 0x0A;
        control = 0x80;
        dspAddr = 0;
        stopped = false;
        std::memset(timerTarget, 0, sizeof timerTarget);
        std::memset(timerCount, 0, sizeof timerCount);
        std::memset(timerOut, 0, sizeof timerOut);
        std::memset(timerAcc, 0, sizeof timerAcc);
    }

    uint8_t Peek(uint16_t address) const { return Read(address); }
    void Poke(uint16_t address, uint8_t value) { Write(address, value); }

    void WritePort(int index, uint8_t value) { cpuToApu[index & 3] = value; }
    uint8_t ReadPort(int index) const { return apuToCpu[index & 3]; }
    bool IplEnabled() const { return ipl; }

    // The DSP registers live behind ports $F2/$F3; the APU wires these to Dsp.
    std::function<void(uint8_t, uint8_t)> dspWrite;
    std::function<uint8_t(uint8_t)> dspRead;

    int Step() {
        if (stopped) return 2;
        ramAccesses = 0;
        ioAccesses = 0;
        int used = Exec();
        used += ramAccesses * TestWaitStates() + ioAccesses * TestIoWaitStates();
        cycles += uint64_t(used);
        ++instructions;
        TickTimers(used);
        return used;
    }
    void Run(int budget) {
        while (budget > 0) budget -= Step();
    }

    // Savestate block: the 64 KiB of ARAM, both port latches, the registers, the
    // IPL/timer state and the cycles retired so far.
    void Serialize(state::Writer& out) const {
        out.Tag("SPC7");
        out.Bytes(aram, sizeof aram);
        out.Bytes(cpuToApu, sizeof cpuToApu);
        out.Bytes(apuToCpu, sizeof apuToCpu);
        out.U8(a);
        out.U8(x);
        out.U8(y);
        out.U8(sp);
        out.U8(psw);
        out.U16(pc);
        out.U64(cycles);
        out.Bool(ipl);
        out.Bool(stopped);
        out.U8(control);
        out.U8(dspAddr);
        out.U8(test);
        out.Bytes(timerTarget, sizeof timerTarget);
        out.Bytes(timerCount, sizeof timerCount);
        out.Bytes(timerOut, sizeof timerOut);
        for (uint32_t acc : timerAcc) out.U32(acc);
        out.U32(kFieldCount);
    }

    bool Deserialize(state::Reader& in) {
        if (!in.Tag("SPC7")) return false;
        in.Bytes(aram, sizeof aram);
        in.Bytes(cpuToApu, sizeof cpuToApu);
        in.Bytes(apuToCpu, sizeof apuToCpu);
        a = in.U8();
        x = in.U8();
        y = in.U8();
        sp = in.U8();
        psw = in.U8();
        pc = in.U16();
        cycles = in.U64();
        ipl = in.Bool();
        stopped = in.Bool();
        control = in.U8();
        dspAddr = in.U8();
        test = in.U8();
        in.Bytes(timerTarget, sizeof timerTarget);
        in.Bytes(timerCount, sizeof timerCount);
        in.Bytes(timerOut, sizeof timerOut);
        for (uint32_t& acc : timerAcc) acc = in.U32();
        return in.Ok() && in.U32() == kFieldCount;
    }

private:
    static constexpr uint32_t kFieldCount = 2;

    bool ipl = true;
    bool stopped = false;
    uint8_t test = 0x0A;
    mutable int ramAccesses = 0;
    mutable int ioAccesses = 0;
    uint8_t control = 0x80;
    uint8_t dspAddr = 0;
    uint8_t timerTarget[3] = {};
    uint8_t timerCount[3] = {};
    mutable uint8_t timerOut[3] = {};  // 4-bit overflow counter, $FD-$FF reads clear it
    uint32_t timerAcc[3] = {};

    uint8_t ReadIo(uint8_t reg) const {
        ++ioAccesses;
        switch (reg) {
            case 0xF0: return test;
            case 0xF1: return control;
            case 0xF2: return dspAddr;
            case 0xF3: return dspRead ? dspRead(dspAddr) : 0;
            case 0xF4: case 0xF5: case 0xF6: case 0xF7:
#ifdef APU_TRACE
                std::fprintf(stderr, "  SPC pc=%04X reads port%c = %02X\n", pc, '0' + (reg - 0xF4), cpuToApu[reg - 0xF4]);
#endif
                return cpuToApu[reg - 0xF4];
            case 0xF8: case 0xF9: return aram[reg];  // plain RAM, not timer state
            case 0xFA: case 0xFB: case 0xFC: return 0;  // targets are write-only
            default: {
                const uint8_t value = timerOut[reg - 0xFD];
                timerOut[reg - 0xFD] = 0;
                return value;
            }
        }
    }
    void WriteIo(uint8_t reg, uint8_t value) {
        ++ioAccesses;
        switch (reg) {
            case 0xF0: test = value; break;
            case 0xF1:
#ifdef APU_TRACE
                std::fprintf(stderr, "  SPC pc=%04X writes F1 = %02X\n", pc, value);
#endif
                for (int i = 0; i < 3; ++i) {
                    if (!(control & (1u << i)) && (value & (1u << i))) {
                        timerCount[i] = 0;
                        timerOut[i] = 0;
                    }
                }
                control = value;
                ipl = (value & 0x80) != 0;
                if (value & 0x10) { cpuToApu[0] = 0; cpuToApu[1] = 0; }
                if (value & 0x20) { cpuToApu[2] = 0; cpuToApu[3] = 0; }
                break;
            case 0xF2: dspAddr = value; break;
            case 0xF3: if (dspWrite) dspWrite(dspAddr, value); break;
            case 0xF4: case 0xF5: case 0xF6: case 0xF7:
#ifdef APU_TRACE
                std::fprintf(stderr, "  SPC pc=%04X writes port%c = %02X\n", pc, '0' + (reg - 0xF4), value);
#endif
                apuToCpu[reg - 0xF4] = value;
                break;
            case 0xF8: case 0xF9: aram[reg] = value; break;
            case 0xFA: case 0xFB: case 0xFC: timerTarget[reg - 0xFA] = value; break;
            default: break;
        }
    }
    uint8_t Read(uint16_t addr) const {
        if (ipl && addr >= 0xFFC0) return kIpl[addr - 0xFFC0];
        if ((addr & 0xFF00) == 0 && addr >= 0xF0) return ReadIo(uint8_t(addr));
        ++ramAccesses;
        return aram[addr];
    }
    void Write(uint16_t addr, uint8_t value) {
        if ((addr & 0xFF00) == 0 && addr >= 0xF0) {
            aram[addr] = value;  // I/O writes also land in the RAM below them
            WriteIo(uint8_t(addr), value);
            return;
        }
        ++ramAccesses;
        aram[addr] = value;
    }

    // TEST bits 4-5 pick a slow test mode: the internal RAM is taken out of the
    // circuit and every access to it costs 2^n clocks instead of one, which is
    // what blargg's timer ROMs measure (notes: "clock_speed", 3/5/9/17 clocks
    // per loop iteration for the four cases).
    int TestWaitStates() const {
        const int speed = (test >> 4) & 3;
        return speed ? (1 << speed) - 1 : 0;
    }
    // TEST bits 6-7 do the same to the I/O registers, four clocks at a time.
    int TestIoWaitStates() const {
        const int speed = (test >> 6) & 3;
        return speed ? 4 * ((1 << speed) - 1) : 0;
    }
    uint16_t Read16(uint16_t addr) const {
        const uint8_t lo = Read(addr);
        const uint8_t hi = Read(uint16_t(addr + 1));
        return uint16_t(lo | (hi << 8));
    }
    void TickTimers(int used) {
        // Timers 0/1 tick every 128 clocks, timer 2 every 16. Each tick steps an
        // 8-bit counter that reloads at the target (0 means 256) and bumps the
        // 4-bit overflow count that $FD-$FF expose.
        for (int i = 0; i < 3; ++i) {
            const uint32_t period = i == 2 ? 16u : 128u;
            timerAcc[i] += uint32_t(used);
            while (timerAcc[i] >= period) {
                timerAcc[i] -= period;
                if (!(control & (1u << i))) continue;
                if (++timerCount[i] == timerTarget[i]) {
                    timerCount[i] = 0;
                    timerOut[i] = uint8_t((timerOut[i] + 1) & 15);
                }
            }
        }
    }

    // Absolute bit instructions pack a 13-bit address and the bit number into
    // two operand bytes: low address, then (bit << 5) | high address.
    uint16_t ReadBitAddress(uint8_t& bit) {
        const uint8_t low = Fetch();
        const uint8_t highAndBit = Fetch();
        bit = uint8_t(highAndBit >> 5);
        return uint16_t(low | ((highAndBit & 0x1F) << 8));
    }
    uint8_t Fetch() { return Read(pc++); }
    uint16_t Fetch16() {
        const uint8_t lo = Fetch();
        const uint8_t hi = Fetch();
        return uint16_t(lo | (hi << 8));
    }
    uint16_t DpBase() const { return (psw & 0x20) ? 0x0100 : 0x0000; }
    uint16_t DpAddr(uint8_t off) const { return uint16_t(DpBase() + off); }
    uint16_t DpX(uint8_t off) const { return uint16_t(DpBase() + uint8_t(off + x)); }
    uint16_t DpY(uint8_t off) const { return uint16_t(DpBase() + uint8_t(off + y)); }
    // 16-bit direct-page operands wrap inside the direct page (dp=$FF reads
    // $FF and $00), which is what the hardware does and what games expect.
    uint16_t ReadDpWord(uint8_t off) const {
        const uint8_t lo = Read(DpAddr(off));
        const uint8_t hi = Read(DpAddr(uint8_t(off + 1)));
        return uint16_t(lo | (hi << 8));
    }
    void WriteDpWord(uint8_t off, uint16_t value) {
        Write(DpAddr(off), uint8_t(value));
        Write(DpAddr(uint8_t(off + 1)), uint8_t(value >> 8));
    }
    uint16_t ReadPtr(uint8_t off) const { return ReadDpWord(off); }
    void Push(uint8_t value) { Write(uint16_t(0x0100 | sp), value); --sp; }
    uint8_t Pop() { ++sp; return Read(uint16_t(0x0100 | sp)); }

    void SetNZ8(uint8_t value) {
        psw = uint8_t((psw & ~0x82) | (value == 0 ? 0x02 : 0x00) | (value & 0x80));
    }
    void SetNZ16(uint16_t value) {
        psw = uint8_t((psw & ~0x82) | (value == 0 ? 0x02 : 0x00) | ((value >> 8) & 0x80));
    }
    void SetC(bool value) { psw = uint8_t((psw & ~0x01) | (value ? 0x01 : 0x00)); }
    bool Carry() const { return (psw & 0x01) != 0; }

    // kind: 0 OR, 1 AND, 2 EOR, 3 CMP, 4 ADC, 5 SBC
    uint8_t AluOp(int kind, uint8_t lhs, uint8_t rhs) {
        switch (kind) {
            case 0: { const uint8_t r = uint8_t(lhs | rhs); SetNZ8(r); return r; }
            case 1: { const uint8_t r = uint8_t(lhs & rhs); SetNZ8(r); return r; }
            case 2: { const uint8_t r = uint8_t(lhs ^ rhs); SetNZ8(r); return r; }
            case 3: {
                const uint8_t r = uint8_t(lhs - rhs);
                SetNZ8(r);
                SetC(lhs >= rhs);
                return r;
            }
            case 4: {
                const unsigned carry = Carry() ? 1u : 0u;
                const unsigned sum = unsigned(lhs) + rhs + carry;
                const bool h = ((lhs & 0x0F) + (rhs & 0x0F) + carry) > 0x0F;
                const bool v = (~(lhs ^ rhs) & (lhs ^ uint8_t(sum)) & 0x80) != 0;
                SetNZ8(uint8_t(sum));
                SetC(sum > 0xFF);
                psw = uint8_t((psw & ~(0x40 | 0x08)) | (v ? 0x40 : 0x00) | (h ? 0x08 : 0x00));
                return uint8_t(sum);
            }
            case 5: {
                const unsigned borrow = Carry() ? 0u : 1u;
                const unsigned diff = unsigned(lhs) - rhs - borrow;
                const bool h = (lhs & 0x0F) >= ((rhs & 0x0F) + borrow);
                const bool v = ((lhs ^ rhs) & (lhs ^ uint8_t(diff)) & 0x80) != 0;
                SetNZ8(uint8_t(diff));
                SetC(diff < 0x100);
                psw = uint8_t((psw & ~(0x40 | 0x08)) | (v ? 0x40 : 0x00) | (h ? 0x08 : 0x00));
                return uint8_t(diff);
            }
        }
        return lhs;
    }
    // kind: 0 ASL, 1 ROL, 2 LSR, 3 ROR, 4 DEC, 5 INC
    uint8_t ShiftOp(int kind, uint8_t value) {
        switch (kind) {
            case 0: { const bool c = (value & 0x80) != 0; const uint8_t r = uint8_t(value << 1); SetC(c); SetNZ8(r); return r; }
            case 1: { const bool c = (value & 0x80) != 0; const uint8_t r = uint8_t((value << 1) | (psw & 0x01)); SetC(c); SetNZ8(r); return r; }
            case 2: { const bool c = (value & 0x01) != 0; const uint8_t r = uint8_t(value >> 1); SetC(c); SetNZ8(r); return r; }
            case 3: { const bool c = (value & 0x01) != 0; const uint8_t r = uint8_t((value >> 1) | ((psw & 0x01) << 7)); SetC(c); SetNZ8(r); return r; }
            case 4: { const uint8_t r = uint8_t(value - 1); SetNZ8(r); return r; }
            case 5: { const uint8_t r = uint8_t(value + 1); SetNZ8(r); return r; }
        }
        return value;
    }
    void Compare(uint8_t lhs, uint8_t rhs) {
        const uint8_t r = uint8_t(lhs - rhs);
        SetNZ8(r);
        SetC(lhs >= rhs);
    }
    void CompareNZ(uint8_t lhs, uint8_t rhs) { SetNZ8(uint8_t(lhs - rhs)); }

    int AluApply(int kind, uint8_t operand, int cyc) {
        const uint8_t r = AluOp(kind, a, operand);
        if (kind != 3) a = r;
        return cyc;
    }
    int AluGroup(uint8_t base, uint8_t sub) {
        const int kind = base >> 5;
        switch (sub) {
            case 0x04: return AluApply(kind, Read(DpAddr(Fetch())), 3);
            case 0x05: return AluApply(kind, Read(Fetch16()), 4);
            case 0x06: return AluApply(kind, Read(x), 3);
            case 0x07: { const uint8_t d = Fetch(); return AluApply(kind, Read(ReadPtr(uint8_t(d + x))), 6); }
            case 0x08: return AluApply(kind, Fetch(), 2);
            case 0x09: {
                const uint8_t src = Fetch();
                const uint8_t dst = Fetch();
                const uint8_t r = AluOp(kind, Read(DpAddr(dst)), Read(DpAddr(src)));
                if (kind != 3) Write(DpAddr(dst), r);
                return 6;
            }
            case 0x14: return AluApply(kind, Read(DpX(Fetch())), 4);
            case 0x15: return AluApply(kind, Read(uint16_t(Fetch16() + x)), 5);
            case 0x16: return AluApply(kind, Read(uint16_t(Fetch16() + y)), 5);
            case 0x17: { const uint8_t d = Fetch(); return AluApply(kind, Read(uint16_t(ReadPtr(d) + y)), 6); }
            case 0x18: {
                const uint8_t imm = Fetch();
                const uint8_t d = Fetch();
                const uint8_t r = AluOp(kind, Read(DpAddr(d)), imm);
                if (kind != 3) Write(DpAddr(d), r);
                return 5;
            }
            case 0x19: {
                const uint8_t r = AluOp(kind, Read(x), Read(y));
                if (kind != 3) Write(x, r);
                return 5;
            }
        }
        return 2;
    }
    int ShiftGroup(uint8_t base, uint8_t sub) {
        const int kind = base >> 5;  // ASL/ROL/LSR/ROR/DEC/INC for bases 0..A0
        switch (sub) {
            case 0x0B: { const uint16_t addr = DpAddr(Fetch()); Write(addr, ShiftOp(kind, Read(addr))); return 4; }
            case 0x0C: { const uint16_t addr = Fetch16(); Write(addr, ShiftOp(kind, Read(addr))); return 5; }
            case 0x1B: { const uint16_t addr = DpX(Fetch()); Write(addr, ShiftOp(kind, Read(addr))); return 5; }
            case 0x1C: a = ShiftOp(kind, a); return 2;
        }
        return 2;
    }

    int Exec() {
        const uint8_t op = Fetch();
        const uint8_t base = uint8_t(op & 0xE0);
        const uint8_t sub = uint8_t(op & 0x1F);

        if (base <= 0xA0) {
            switch (sub) {
                case 0x04: case 0x05: case 0x06: case 0x07: case 0x08: case 0x09:
                case 0x14: case 0x15: case 0x16: case 0x17: case 0x18: case 0x19:
                    return AluGroup(base, sub);
                case 0x0B: case 0x0C: case 0x1B: case 0x1C:
                    return ShiftGroup(base, sub);
                default: break;
            }
        }
        switch (op) {
            case 0x00: return 2;  // NOP
            case 0x1D: x = uint8_t(x - 1); SetNZ8(x); return 2;  // DEC X
            case 0x3D: x = uint8_t(x + 1); SetNZ8(x); return 2;  // INC X
            case 0xDC: y = uint8_t(y - 1); SetNZ8(y); return 2;  // DEC Y
            case 0xFC: y = uint8_t(y + 1); SetNZ8(y); return 2;  // INC Y

            // Register loads
            case 0xE8: a = Fetch(); SetNZ8(a); return 2;
            case 0xCD: x = Fetch(); SetNZ8(x); return 2;
            case 0x8D: y = Fetch(); SetNZ8(y); return 2;
            case 0x7D: a = x; SetNZ8(a); return 2;
            case 0x5D: x = a; SetNZ8(x); return 2;
            case 0xDD: a = y; SetNZ8(a); return 2;
            case 0xFD: y = a; SetNZ8(y); return 2;
            case 0x9D: x = sp; SetNZ8(x); return 2;
            case 0xBD: sp = x; return 2;

            // Memory loads
            case 0xE4: a = Read(DpAddr(Fetch())); SetNZ8(a); return 3;
            case 0xF4: a = Read(DpX(Fetch())); SetNZ8(a); return 4;
            case 0xE5: a = Read(Fetch16()); SetNZ8(a); return 4;
            case 0xF5: a = Read(uint16_t(Fetch16() + x)); SetNZ8(a); return 5;
            case 0xF6: a = Read(uint16_t(Fetch16() + y)); SetNZ8(a); return 5;
            case 0xE6: a = Read(x); SetNZ8(a); return 3;
            case 0xBF: a = Read(x); ++x; SetNZ8(a); return 4;
            case 0xF7: { const uint8_t d = Fetch(); a = Read(uint16_t(ReadPtr(d) + y)); SetNZ8(a); return 6; }
            case 0xE7: { const uint8_t d = Fetch(); a = Read(ReadPtr(uint8_t(d + x))); SetNZ8(a); return 6; }
            case 0xF8: x = Read(DpAddr(Fetch())); SetNZ8(x); return 3;
            case 0xF9: x = Read(DpY(Fetch())); SetNZ8(x); return 4;
            case 0xE9: x = Read(Fetch16()); SetNZ8(x); return 4;
            case 0xEB: y = Read(DpAddr(Fetch())); SetNZ8(y); return 3;
            case 0xFB: y = Read(DpX(Fetch())); SetNZ8(y); return 4;
            case 0xEC: y = Read(Fetch16()); SetNZ8(y); return 4;
            case 0xBA: {
                const uint16_t word = ReadDpWord(Fetch());
                a = uint8_t(word);
                y = uint8_t(word >> 8);
                SetNZ16(word);
                return 5;
            }

            // Memory stores
            case 0x8F: { const uint8_t imm = Fetch(); Write(DpAddr(Fetch()), imm); return 5; }
            case 0xFA: { const uint8_t src = Fetch(); Write(DpAddr(Fetch()), Read(DpAddr(src))); return 5; }
            case 0xC4: Write(DpAddr(Fetch()), a); return 4;
            case 0xD8: Write(DpAddr(Fetch()), x); return 4;
            case 0xCB: Write(DpAddr(Fetch()), y); return 4;
            case 0xD4: Write(DpX(Fetch()), a); return 5;
            case 0xDB: Write(DpX(Fetch()), y); return 5;
            case 0xD9: Write(DpY(Fetch()), x); return 5;
            case 0xC5: Write(Fetch16(), a); return 5;
            case 0xC9: Write(Fetch16(), x); return 5;
            case 0xCC: Write(Fetch16(), y); return 5;
            case 0xD5: Write(uint16_t(Fetch16() + x), a); return 6;
            case 0xD6: Write(uint16_t(Fetch16() + y), a); return 6;
            case 0xAF: Write(x, a); ++x; return 4;
            case 0xC6: Write(x, a); return 4;
            case 0xD7: { const uint8_t d = Fetch(); Write(uint16_t(ReadPtr(d) + y), a); return 7; }
            case 0xC7: { const uint8_t d = Fetch(); Write(ReadPtr(uint8_t(d + x)), a); return 7; }
            case 0xDA: WriteDpWord(Fetch(), uint16_t(a | (y << 8))); return 5;

            // Stack
            case 0x2D: Push(a); return 4;
            case 0x4D: Push(x); return 4;
            case 0x6D: Push(y); return 4;
            case 0x0D: Push(psw); return 4;
            case 0xAE: a = Pop(); return 4;
            case 0xCE: x = Pop(); return 4;
            case 0xEE: y = Pop(); return 4;
            case 0x8E: psw = Pop(); return 4;

            // Compares outside the ALU matrix
            case 0xC8: Compare(x, Fetch()); return 2;
            case 0x3E: Compare(x, Read(DpAddr(Fetch()))); return 3;
            case 0x1E: Compare(x, Read(Fetch16())); return 4;
            case 0xAD: Compare(y, Fetch()); return 2;
            case 0x7E: Compare(y, Read(DpAddr(Fetch()))); return 3;
            case 0x5E: Compare(y, Read(Fetch16())); return 4;

            // 16-bit ALU
            case 0x7A: {  // ADDW YA,dp
                const unsigned lhs = unsigned(a) | (unsigned(y) << 8);
                const unsigned rhs = ReadDpWord(Fetch());
                const unsigned sum = lhs + rhs;
                const bool h = ((lhs & 0xFFF) + (rhs & 0xFFF)) > 0xFFF;
                const bool v = (~(lhs ^ rhs) & (lhs ^ sum) & 0x8000) != 0;
                a = uint8_t(sum);
                y = uint8_t(sum >> 8);
                SetNZ16(uint16_t(sum));
                SetC(sum > 0xFFFF);
                psw = uint8_t((psw & ~(0x40 | 0x08)) | (v ? 0x40 : 0x00) | (h ? 0x08 : 0x00));
                return 5;
            }
            case 0x9A: {  // SUBW YA,dp
                const unsigned lhs = unsigned(a) | (unsigned(y) << 8);
                const unsigned rhs = ReadDpWord(Fetch());
                const unsigned diff = lhs - rhs;
                const bool h = (lhs & 0xFFF) >= (rhs & 0xFFF);
                const bool v = ((lhs ^ rhs) & (lhs ^ diff) & 0x8000) != 0;
                a = uint8_t(diff);
                y = uint8_t(diff >> 8);
                SetNZ16(uint16_t(diff));
                SetC(lhs >= rhs);
                psw = uint8_t((psw & ~(0x40 | 0x08)) | (v ? 0x40 : 0x00) | (h ? 0x08 : 0x00));
                return 5;
            }
            case 0x5A: {  // CMPW YA,dp
                const uint16_t lhs = uint16_t(a | (y << 8));
                const uint16_t rhs = ReadDpWord(Fetch());
                SetNZ16(uint16_t(lhs - rhs));
                SetC(lhs >= rhs);
                return 4;
            }
            case 0x3A: {  // INCW dp
                const uint8_t d = Fetch();
                const uint16_t v = uint16_t(ReadDpWord(d) + 1);
                WriteDpWord(d, v);
                SetNZ16(v);
                return 6;
            }
            case 0x1A: {  // DECW dp
                const uint8_t d = Fetch();
                const uint16_t v = uint16_t(ReadDpWord(d) - 1);
                WriteDpWord(d, v);
                SetNZ16(v);
                return 6;
            }
            case 0x9E: {  // DIV YA,X
                // Hardware long division: nine shift/subtract steps over a
                // 17-bit temporary. This also reproduces the documented overflow
                // and divide-by-zero garbage (e.g. 0xABCD/3 -> A=58 Y=C5).
                const bool h = (x & 0x0F) <= (y & 0x0F);
                uint32_t temp = uint32_t(a) | (uint32_t(y) << 8);
                const uint32_t divisor = uint32_t(x) << 9;
                for (int i = 0; i < 9; ++i) {
                    temp = (temp << 1) & 0x3FFFF;
                    if (temp & 0x20000) {
                        temp ^= 0x20001;
                        temp &= 0x1FFFF;
                    }
                    if (temp >= divisor) temp ^= 1;
                    if (temp & 1) temp = (temp - divisor) & 0x1FFFF;
                }
                a = uint8_t(temp);
                y = uint8_t((temp >> 9) & 0xFF);
                SetNZ8(a);
                const bool v = (temp & 0x100) != 0;
                psw = uint8_t((psw & ~(0x40 | 0x08)) | (v ? 0x40 : 0x00) | (h ? 0x08 : 0x00));
                return 12;
            }
            case 0xCF: {  // MUL YA
                const uint16_t product = uint16_t(y * a);
                a = uint8_t(product);
                y = uint8_t(product >> 8);
                SetNZ8(y);
                return 9;
            }
            case 0xDF: {  // DAA
                unsigned v = a;
                if ((psw & 0x08) || (v & 0x0F) > 9) v += 0x06;
                if ((psw & 0x01) || v > 0x9F) { v += 0x60; psw = uint8_t(psw | 0x01); }
                a = uint8_t(v);
                SetNZ8(a);
                return 3;
            }
            case 0xBE: {  // DAS
                unsigned v = a;
                if (!(psw & 0x01)) {
                    v -= 0x66;
                } else {
                    if ((v & 0x0F) > 9) v -= 0x06;
                    if (v > 0x9F) { v -= 0x60; psw = uint8_t(psw & ~0x01); }
                }
                a = uint8_t(v);
                SetNZ8(a);
                return 3;
            }
            case 0x9F: {  // XCN
                a = uint8_t((a >> 4) | (a << 4));
                SetNZ8(a);
                return 5;
            }

            // 1-bit ALU
            case 0x02: case 0x22: case 0x42: case 0x62:
            case 0x82: case 0xA2: case 0xC2: case 0xE2: {  // SET1 dp.b
                const uint16_t addr = DpAddr(Fetch());
                Write(addr, uint8_t(Read(addr) | (1u << (op >> 5))));
                return 4;
            }
            case 0x12: case 0x32: case 0x52: case 0x72:
            case 0x92: case 0xB2: case 0xD2: case 0xF2: {  // CLR1 dp.b
                const uint16_t addr = DpAddr(Fetch());
                Write(addr, uint8_t(Read(addr) & ~(1u << (op >> 5))));
                return 4;
            }
            case 0x0A: case 0x2A: case 0x4A: case 0x6A: case 0x8A: {  // OR1/AND1/EOR1 C,abs.b
                uint8_t bitIndex = 0;
                const uint16_t addr = ReadBitAddress(bitIndex);
                const bool bit = ((Read(addr) >> bitIndex) & 1) != 0;
                const bool invert = (op == 0x2A || op == 0x6A);
                const bool operand = invert ? !bit : bit;
                bool c = Carry();
                if (op == 0x0A || op == 0x2A) c = c || operand;
                else if (op == 0x4A || op == 0x6A) c = c && operand;
                else c = c != operand;
                SetC(c);
                return (op == 0x4A || op == 0x6A) ? 4 : 5;
            }
            case 0xEA: {  // NOT1 abs.b
                uint8_t bitIndex = 0;
                const uint16_t addr = ReadBitAddress(bitIndex);
                const uint8_t mask = uint8_t(1u << bitIndex);
                Write(addr, uint8_t(Read(addr) ^ mask));
                return 5;
            }
            case 0xAA: {  // MOV1 C,abs.b
                uint8_t bitIndex = 0;
                const uint16_t addr = ReadBitAddress(bitIndex);
                SetC(((Read(addr) >> bitIndex) & 1) != 0);
                return 4;
            }
            case 0xCA: {  // MOV1 abs.b,C
                uint8_t bitIndex = 0;
                const uint16_t addr = ReadBitAddress(bitIndex);
                const uint8_t mask = uint8_t(1u << bitIndex);
                Write(addr, uint8_t((Read(addr) & ~mask) | (Carry() ? mask : 0)));
                return 6;
            }
            case 0x60: psw = uint8_t(psw & ~0x01); return 2;  // CLRC
            case 0x80: psw = uint8_t(psw | 0x01); return 2;   // SETC
            case 0xED: psw = uint8_t(psw ^ 0x01); return 3;   // NOTC
            case 0xE0: psw = uint8_t(psw & ~(0x40 | 0x08)); return 2;  // CLRV
            case 0x20: psw = uint8_t(psw & ~0x20); return 2;  // CLRP
            case 0x40: psw = uint8_t(psw | 0x20); return 2;   // SETP
            case 0xA0: psw = uint8_t(psw | 0x04); return 3;   // EI
            case 0xC0: psw = uint8_t(psw & ~0x04); return 3;  // DI

            case 0x0E: case 0x4E: {  // TSET1/TCLR1 abs
                const uint16_t addr = Fetch16();
                CompareNZ(a, Read(addr));
                if (op == 0x0E) Write(addr, uint8_t(Read(addr) | a));
                else Write(addr, uint8_t(Read(addr) & ~a));
                return 6;
            }

            // Branches
            case 0x10: case 0x30: case 0x50: case 0x70:
            case 0x90: case 0xB0: case 0xD0: case 0xF0: {
                const int8_t rel = int8_t(Fetch());
                bool take = false;
                switch (op) {
                    case 0x10: take = !(psw & 0x80); break;       // BPL
                    case 0x30: take = (psw & 0x80) != 0; break;  // BMI
                    case 0x50: take = !(psw & 0x40); break;       // BVC
                    case 0x70: take = (psw & 0x40) != 0; break;  // BVS
                    case 0x90: take = !(psw & 0x01); break;       // BCC
                    case 0xB0: take = (psw & 0x01) != 0; break;  // BCS
                    case 0xD0: take = !(psw & 0x02); break;       // BNE
                    case 0xF0: take = (psw & 0x02) != 0; break;  // BEQ
                }
                if (take) pc = uint16_t(pc + rel);
                return take ? 4 : 2;
            }
            case 0x03: case 0x23: case 0x43: case 0x63:
            case 0x83: case 0xA3: case 0xC3: case 0xE3: {  // BBS dp.b,rel
                const uint16_t addr = DpAddr(Fetch());
                const int8_t rel = int8_t(Fetch());
                const bool set = ((Read(addr) >> (op >> 5)) & 1) != 0;
                if (set) pc = uint16_t(pc + rel);
                return set ? 7 : 5;
            }
            case 0x13: case 0x33: case 0x53: case 0x73:
            case 0x93: case 0xB3: case 0xD3: case 0xF3: {  // BBC dp.b,rel
                const uint16_t addr = DpAddr(Fetch());
                const int8_t rel = int8_t(Fetch());
                const bool set = ((Read(addr) >> (op >> 5)) & 1) != 0;
                if (!set) pc = uint16_t(pc + rel);
                return set ? 5 : 7;
            }
            case 0x2E: {  // CBNE dp,rel
                const uint16_t addr = DpAddr(Fetch());
                const int8_t rel = int8_t(Fetch());
                if (a != Read(addr)) { pc = uint16_t(pc + rel); return 7; }
                return 5;
            }
            case 0xDE: {  // CBNE dp+X,rel
                const uint16_t addr = DpX(Fetch());
                const int8_t rel = int8_t(Fetch());
                if (a != Read(addr)) { pc = uint16_t(pc + rel); return 8; }
                return 6;
            }
            case 0x6E: {  // DBNZ dp,rel
                const uint16_t addr = DpAddr(Fetch());
                const int8_t rel = int8_t(Fetch());
                const uint8_t v = uint8_t(Read(addr) - 1);
                Write(addr, v);
                if (v != 0) { pc = uint16_t(pc + rel); return 7; }
                return 5;
            }
            case 0xFE: {  // DBNZ Y,rel
                const int8_t rel = int8_t(Fetch());
                y = uint8_t(y - 1);
                if (y != 0) { pc = uint16_t(pc + rel); return 6; }
                return 4;
            }
            case 0x2F: {  // BRA
                const int8_t rel = int8_t(Fetch());
                pc = uint16_t(pc + rel);
                return 4;
            }
            case 0x5F: pc = Fetch16(); return 3;  // JMP abs
            case 0x1F: {  // JMP [abs+X]
                const uint16_t addr = uint16_t(Fetch16() + x);
                pc = Read16(addr);
                return 6;
            }
            case 0x3F: {  // CALL abs
                const uint16_t target = Fetch16();
                Push(uint8_t(pc >> 8));
                Push(uint8_t(pc));
                pc = target;
                return 8;
            }
            case 0x4F: {  // PCALL
                const uint8_t low = Fetch();
                Push(uint8_t(pc >> 8));
                Push(uint8_t(pc));
                pc = uint16_t(0xFF00 | low);
                return 6;
            }
            case 0x6F: {  // RET
                const uint8_t lo = Pop();
                const uint8_t hi = Pop();
                pc = uint16_t(lo | (hi << 8));
                return 5;
            }
            case 0x7F: {  // RET1
                psw = Pop();
                const uint8_t lo = Pop();
                const uint8_t hi = Pop();
                pc = uint16_t(lo | (hi << 8));
                return 6;
            }
            case 0x0F: {  // BRK
                Push(uint8_t(pc >> 8));
                Push(uint8_t(pc));
                Push(psw);
                psw = uint8_t((psw | 0x10) & ~0x04);
                pc = Read16(0xFFDE);
                return 8;
            }
            case 0xEF: stopped = true; return 2;  // SLEEP
            case 0xFF: stopped = true; return 2;  // STOP
            default: break;
        }
        if ((op & 0x0F) == 0x01) {  // TCALL n
            const uint16_t vector = uint16_t(0xFFDE - (op >> 4) * 2);
            Push(uint8_t(pc >> 8));
            Push(uint8_t(pc));
            pc = Read16(vector);
            return 8;
        }
        return 2;
    }
};
