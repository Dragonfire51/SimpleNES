#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

#include "bus.h"
#include "cpu65816_opcodes.h"

// 65816 core: all 256 opcodes, every addressing mode, emulation and native
// modes, NMI/IRQ/BRK/COP vectoring and WAI/STP. Kept free of Windows headers so
// tests/cpu_tests.cpp can run it on the host.
class Cpu65816 {
public:
    static constexpr uint8_t FlagC = 0x01;
    static constexpr uint8_t FlagZ = 0x02;
    static constexpr uint8_t FlagI = 0x04;
    static constexpr uint8_t FlagD = 0x08;
    static constexpr uint8_t FlagX = 0x10;
    static constexpr uint8_t FlagM = 0x20;
    static constexpr uint8_t FlagV = 0x40;
    static constexpr uint8_t FlagN = 0x80;

    uint16_t A = 0;
    uint16_t X = 0;
    uint16_t Y = 0;
    uint16_t S = 0x01FF;
    uint16_t D = 0;
    uint16_t PC = 0;
    uint8_t PB = 0;
    uint8_t DB = 0;
    uint8_t P = FlagI | FlagX | FlagM;
    bool E = true;

    uint64_t TotalCycles() const { return m_cycles; }
    bool Waiting() const { return m_waiting; }
    bool Stopped() const { return m_stopped; }
    uint8_t LastOpcode() const { return m_lastOpcode; }
    const char* LastMnemonic() const { return cpu65816::kMnemonics[m_lastOpcode]; }

    void Reset(Bus& bus) {
        A = X = Y = 0;
        D = 0;
        S = 0x01FF;
        PB = DB = 0;
        P = FlagI | FlagX | FlagM;
        E = true;
        m_waiting = m_stopped = false;
        m_nmiPending = false;
        m_irqLine = false;
        PC = Read16(bus, 0xFFFC);
        // The reset sequence itself is not cycle-accounted; don't hand its
        // fractional dots to the first instruction.
        bus.ClearWaitDots();
    }

    // SA-1 release-from-reset starts at a vector supplied by its I/O port,
    // not at the cartridge's $FFFC vector.
    void ResetAt(uint16_t pc) {
        A = X = Y = 0;
        D = 0;
        S = 0x01FF;
        PB = DB = 0;
        P = FlagI | FlagX | FlagM;
        E = true;
        m_waiting = m_stopped = false;
        m_nmiPending = false;
        m_irqLine = false;
        PC = pc;
    }

    void TriggerNmi() { m_nmiPending = true; }
    void SetIrqLine(bool level) { m_irqLine = level; }

    // Executes one instruction (or services one pending interrupt) and returns
    // the CPU cycles it took. A halted CPU returns 1 so time still advances.
    int Step(Bus& bus) {
        if (m_stopped) {
            // On real 65816 silicon STP halts the clock until an NMI or RESET
            // restarts it (IRQ alone cannot). Games such as Final Fantasy
            // Mystic Quest idle in a STP/BRA loop and wake every frame on NMI.
            if (!m_nmiPending) return 1;
            m_stopped = false;
        }

        if (m_nmiPending) {
            m_nmiPending = false;
            m_waiting = false;
            bus.BeginInstruction();
            Interrupt(bus, E ? 0xFFFA : 0xFFEA);
            const int extra = bus.TakeWaitCycles();
            bus.EndInstruction(8 + extra);
            m_cycles += uint64_t(8 + extra);
            return 8 + extra;
        }
        if (m_waiting) {
            // WAI resumes on an asserted interrupt even when I is set; the
            // flag only stops the vector from being taken.
            if (!m_irqLine) return 1;
            m_waiting = false;
        }
        if (m_irqLine && !(P & FlagI)) {
            bus.BeginInstruction();
            Interrupt(bus, E ? 0xFFFE : 0xFFEE);
            const int extra = bus.TakeWaitCycles();
            bus.EndInstruction(7 + extra);
            m_cycles += uint64_t(7 + extra);
            return 7 + extra;
        }

        bus.BeginInstruction();
        Bus::g_pcTag = (uint32_t(PB) << 16) | PC;
        const uint8_t opcode = Fetch8(bus);
        m_lastOpcode = opcode;
        const uint16_t tracePc = uint16_t(PC - 1);
        const cpu65816::OpcodeInfo& info = cpu65816::kOpcodes[opcode];
        using cpu65816::Mode;
        using cpu65816::Op;

        int cycles = info.cycles;
        uint32_t ea = 0;
        uint16_t imm = 0;
        bool pageCrossed = false;
        bool direct = false;

        switch (info.mode) {
            case Mode::Imp:
            case Mode::Acc:
                break;
            case Mode::Imm: {
                const int width = ImmediateWidth(info.op);
                imm = (width == 2) ? Fetch16(bus) : Fetch8(bus);
                break;
            }
            case Mode::Dp: {
                const uint8_t offset = Fetch8(bus);
                ea = uint16_t(D + offset);
                direct = true;
                if (D & 0xFF) ++cycles;
                break;
            }
            case Mode::DpX: {
                ea = DpIndexedAddress(Fetch8(bus), X);
                direct = true;
                if (D & 0xFF) ++cycles;
                break;
            }
            case Mode::DpY: {
                ea = DpIndexedAddress(Fetch8(bus), Y);
                direct = true;
                if (D & 0xFF) ++cycles;
                break;
            }
            case Mode::Idp: {
                const uint8_t offset = Fetch8(bus);
                ea = (uint32_t(DB) << 16) | ReadDp16At(bus, uint16_t(D + offset));
                if (D & 0xFF) ++cycles;
                break;
            }
            case Mode::IdpX: {
                // (dp,X) runs its offset through the 8-bit direct-page adder,
                // so the +1 that fetches the high byte wraps inside the page
                // even when D is not page aligned (see the cputest README).
                const uint8_t offset = Fetch8(bus);
                ea = (uint32_t(DB) << 16) |
                     ReadDp16At(bus, DpIndexedAddress(offset, X), true);
                if (D & 0xFF) ++cycles;
                break;
            }
            case Mode::IdpY: {
                const uint8_t offset = Fetch8(bus);
                const uint16_t base = ReadDp16At(bus, uint16_t(D + offset));
                const uint16_t target = uint16_t(base + Y);
                pageCrossed = (base & 0xFF00) != (target & 0xFF00);
                ea = ((uint32_t(DB) << 16) + base + Y) & 0xFFFFFF;
                if (D & 0xFF) ++cycles;
                break;
            }
            case Mode::Idl: {
                const uint8_t offset = Fetch8(bus);
                ea = ReadDp24At(bus, uint16_t(D + offset));
                if (D & 0xFF) ++cycles;
                break;
            }
            case Mode::IdlY: {
                const uint8_t offset = Fetch8(bus);
                ea = (ReadDp24At(bus, uint16_t(D + offset)) + Y) & 0xFFFFFF;
                if (D & 0xFF) ++cycles;
                break;
            }
            case Mode::Sr: {
                const uint8_t offset = Fetch8(bus);
                ea = uint16_t(S + offset);
                break;
            }
            case Mode::SrY: {
                const uint8_t offset = Fetch8(bus);
                const uint16_t base = Read16Banked(bus, uint16_t(S + offset));
                const uint16_t target = uint16_t(base + Y);
                pageCrossed = (base & 0xFF00) != (target & 0xFF00);
                ea = ((uint32_t(DB) << 16) + base + Y) & 0xFFFFFF;
                break;
            }
            case Mode::Abs:
                ea = (uint32_t(DB) << 16) | Fetch16(bus);
                break;
            case Mode::AbsX: {
                const uint16_t base = Fetch16(bus);
                const uint16_t target = uint16_t(base + X);
                pageCrossed = (base & 0xFF00) != (target & 0xFF00);
                ea = ((uint32_t(DB) << 16) + base + X) & 0xFFFFFF;
                break;
            }
            case Mode::AbsY: {
                const uint16_t base = Fetch16(bus);
                const uint16_t target = uint16_t(base + Y);
                pageCrossed = (base & 0xFF00) != (target & 0xFF00);
                ea = ((uint32_t(DB) << 16) + base + Y) & 0xFFFFFF;
                break;
            }
            case Mode::Abl: {
                const uint16_t low = Fetch16(bus);
                ea = (uint32_t(Fetch8(bus)) << 16) | low;
                break;
            }
            case Mode::AblX: {
                const uint16_t low = Fetch16(bus);
                ea = ((uint32_t(Fetch8(bus)) << 16) | low) + X;
                ea &= 0xFFFFFF;
                break;
            }
            case Mode::Ind: {
                const uint16_t pointer = Fetch16(bus);
                // JMP (abs) reads its pointer from bank zero, not from PB or DB
                // (snes9x: S9xGetWord(addr) with no bank). Doraemon keeps its
                // jump table pointer in the direct page and crashed into BRK
                // when the read went to the ROM instead.
                ea = Read16Banked(bus, pointer);
                break;
            }
            case Mode::IndX: {
                const uint16_t pointer = uint16_t(Fetch16(bus) + X);
                ea = Read16Banked(bus, (uint32_t(PB) << 16) | pointer);
                break;
            }
            case Mode::IndL: {
                const uint16_t pointer = Fetch16(bus);
                ea = uint32_t(Read16Banked(bus, pointer)) |
                     (uint32_t(bus.Read(uint16_t(pointer + 2))) << 16);
                break;
            }
            case Mode::Rel: {
                const int8_t displacement = static_cast<int8_t>(Fetch8(bus));
                ea = uint16_t(PC + displacement);
                break;
            }
            case Mode::RelL: {
                const int16_t displacement = static_cast<int16_t>(Fetch16(bus));
                ea = uint16_t(PC + displacement);
                break;
            }
            case Mode::BlockMove: {
                const uint8_t destination = Fetch8(bus);
                const uint8_t source = Fetch8(bus);
                imm = uint16_t((source << 8) | destination);
                break;
            }
        }

        const bool wideA = WideA();
        const bool wideXY = WideXY();
        cycles += WideOperandCycles(info.op, info.mode, wideA, wideXY);

        switch (info.op) {
            case Op::ADC:
                Adc(ReadW(bus, imm, ea, wideA, direct, info), wideA, false);
                break;
            case Op::SBC:
                Adc(ReadW(bus, imm, ea, wideA, direct, info), wideA, true);
                break;
            case Op::AND: {
                const uint16_t value = ReadW(bus, imm, ea, wideA, direct, info);
                A = wideA ? uint16_t(A & value) : KeepB(A & value);
                SetNZ(A, wideA);
                break;
            }
            case Op::ORA: {
                const uint16_t value = ReadW(bus, imm, ea, wideA, direct, info);
                A = wideA ? uint16_t(A | value) : KeepB(A | value);
                SetNZ(A, wideA);
                break;
            }
            case Op::EOR: {
                const uint16_t value = ReadW(bus, imm, ea, wideA, direct, info);
                A = wideA ? uint16_t(A ^ value) : KeepB(A ^ value);
                SetNZ(A, wideA);
                break;
            }
            case Op::CMP: {
                const uint16_t value = ReadW(bus, imm, ea, wideA, direct, info);
                const uint16_t lhs = wideA ? A : uint16_t(A & 0xFF);
                SetNZ(uint16_t(lhs - value), wideA);
                SetFlag(FlagC, lhs >= value);
                break;
            }
            case Op::CPX: {
                const uint16_t value = ReadW(bus, imm, ea, wideXY, direct, info);
                const uint16_t lhs = wideXY ? X : uint16_t(X & 0xFF);
                SetNZ(uint16_t(lhs - value), wideXY);
                SetFlag(FlagC, lhs >= value);
                break;
            }
            case Op::CPY: {
                const uint16_t value = ReadW(bus, imm, ea, wideXY, direct, info);
                const uint16_t lhs = wideXY ? Y : uint16_t(Y & 0xFF);
                SetNZ(uint16_t(lhs - value), wideXY);
                SetFlag(FlagC, lhs >= value);
                break;
            }
            case Op::LDA: {
                const uint16_t value = ReadW(bus, imm, ea, wideA, direct, info);
                A = wideA ? value : KeepB(value);
                SetNZ(A, wideA);
                break;
            }
            case Op::LDX:
                X = ReadW(bus, imm, ea, wideXY, direct, info);
                SetNZ(X, wideXY);
                break;
            case Op::LDY:
                Y = ReadW(bus, imm, ea, wideXY, direct, info);
                SetNZ(Y, wideXY);
                break;
            case Op::STA:
                WriteW(bus, ea, A, wideA, direct);
                break;
            case Op::STX:
                WriteW(bus, ea, X, wideXY, direct);
                break;
            case Op::STY:
                WriteW(bus, ea, Y, wideXY, direct);
                break;
            case Op::STZ:
                WriteW(bus, ea, 0, wideA, direct);
                break;
            case Op::BIT: {
                const uint16_t value = ReadW(bus, imm, ea, wideA, direct, info);
                SetFlag(FlagZ, (A & value) == 0);
                if (info.mode != Mode::Imm) {
                    SetFlag(FlagN, (value & (wideA ? 0x8000 : 0x80)) != 0);
                    SetFlag(FlagV, (value & (wideA ? 0x4000 : 0x40)) != 0);
                }
                break;
            }
            case Op::TSB:
            case Op::TRB: {
                const uint16_t value = ReadW(bus, 0, ea, wideA, direct, info);
                const uint16_t mask = wideA ? A : uint16_t(uint8_t(A));
                SetFlag(FlagZ, (value & mask) == 0);
                const uint16_t result = (info.op == Op::TSB) ? uint16_t(value | mask)
                                                             : uint16_t(value & ~mask);
                WriteW(bus, ea, result, wideA, direct);
                break;
            }
            case Op::ASL:
            case Op::LSR:
            case Op::ROL:
            case Op::ROR:
            case Op::INC:
            case Op::DEC: {
                if (info.mode == Mode::Acc) {
                    const uint16_t result = Shift(info.op, A, wideA);
                    A = wideA ? result : KeepB(result);
                } else {
                    const uint16_t value = ReadW(bus, 0, ea, wideA, direct, info);
                    WriteW(bus, ea, Shift(info.op, value, wideA), wideA, direct);
                }
                break;
            }
            case Op::BPL: case Op::BMI:
            case Op::BVC: case Op::BVS:
            case Op::BCC: case Op::BCS:
            case Op::BNE: case Op::BEQ: {
                bool taken = false;
                switch (info.op) {
                    case Op::BPL: taken = !(P & FlagN); break;
                    case Op::BMI: taken = (P & FlagN) != 0; break;
                    case Op::BVC: taken = !(P & FlagV); break;
                    case Op::BVS: taken = (P & FlagV) != 0; break;
                    case Op::BCC: taken = !(P & FlagC); break;
                    case Op::BCS: taken = (P & FlagC) != 0; break;
                    case Op::BNE: taken = !(P & FlagZ); break;
                    case Op::BEQ: taken = (P & FlagZ) != 0; break;
                    default: break;
                }
                if (taken) {
                    if ((PC & 0xFF00) != (ea & 0xFF00)) ++cycles;
                    ++cycles;
                    PC = uint16_t(ea);
                }
                break;
            }
            case Op::BRA:
                if ((PC & 0xFF00) != (ea & 0xFF00)) ++cycles;
                ++cycles;
                PC = uint16_t(ea);
                break;
            case Op::BRL:
                PC = uint16_t(ea);
                break;
            case Op::JMP:  // JML targets carry their own bank byte
                if (info.mode == Mode::Abl || info.mode == Mode::IndL) {
                    PB = uint8_t(ea >> 16);
                } else if (info.mode == Mode::Abs) {
                    ea = (uint32_t(PB) << 16) | (ea & 0xFFFF);
                }
                PC = uint16_t(ea);
                break;
            case Op::JSR: {
                const uint16_t returnAddress = uint16_t(PC - 1);
                if (info.mode == Mode::Abl) {  // JSL
                    // JSL and JSR (abs,X) push on the raw 16-bit pointer, so an
                    // emulation-mode S=$0100 spills into page 0; plain JSR keeps
                    // its frame in page 1 (cputest 0272 vs 0274).
                    Push8(bus, PB);
                    Push16(bus, returnAddress);
                    PB = uint8_t(ea >> 16);
                } else if (info.mode == Mode::Abs) {
                    Push16W(bus, returnAddress);
                } else {
                    Push16(bus, returnAddress);
                }
                PC = uint16_t(ea);
                break;
            }
            case Op::RTS:
                PC = uint16_t(Pull16W(bus) + 1);
                break;
            case Op::RTL: {
                const uint16_t returnAddress = Pull16(bus);
                PB = Pull8(bus);
                PC = uint16_t(returnAddress + 1);
                break;
            }
            case Op::RTI: {
                P = Pull8W(bus);
                if (E) P |= FlagM | FlagX;
                if (P & FlagX) { X &= 0xFF; Y &= 0xFF; }  // 8-bit index zeroes the high byte
                PC = Pull16W(bus);
                if (!E) PB = Pull8(bus);
                break;
            }
            case Op::BRK:
            case Op::COP: {
                if (info.op == Op::BRK) ++PC;  // consume the signature byte
                const bool brk = info.op == Op::BRK;
                const uint16_t vector = brk ? (E ? 0xFFFE : 0xFFE6) : (E ? 0xFFF4 : 0xFFE4);
                PushInterruptFrame(bus);
                SetFlag(FlagI, true);
                SetFlag(FlagD, false);
                PB = 0;
                PC = Read16(bus, vector);
                break;
            }
            // A 16-bit register costs one more cycle on top of the extra stack
            // access ("add one cycle if m=0" in the 65816 datasheet): the
            // internal cycle the push or pull needs is not free.
            case Op::PHA: PushW(bus, A, wideA); cycles += wideA; break;
            case Op::PHX: PushW(bus, X, wideXY); cycles += wideXY; break;
            case Op::PHY: PushW(bus, Y, wideXY); cycles += wideXY; break;
            case Op::PLA: {
                const uint16_t value = PullW(bus, wideA);
                A = wideA ? value : KeepB(value);
                SetNZ(A, wideA);
                cycles += wideA;
                break;
            }
            case Op::PLX:
                X = PullW(bus, wideXY);
                SetNZ(X, wideXY);
                cycles += wideXY;
                break;
            case Op::PLY:
                Y = PullW(bus, wideXY);
                SetNZ(Y, wideXY);
                cycles += wideXY;
                break;
            case Op::PHP: Push8W(bus, P); break;
            case Op::PLP:
                P = Pull8W(bus);
                if (E) P |= FlagM | FlagX;
                if (P & FlagX) { X &= 0xFF; Y &= 0xFF; }  // 8-bit index zeroes the high byte
                break;
            case Op::PHD: Push16(bus, D); break;
            case Op::PLD:
                D = Pull16(bus);
                SetNZ(D, true);
                break;
            case Op::PHK: Push8W(bus, PB); break;
            case Op::PHB: Push8W(bus, DB); break;
            case Op::PLB:
                DB = Pull8(bus);
                SetNZ(DB, false);  // PLB sets N and Z from the pulled bank
                break;
            case Op::INX:
                X = wideXY ? uint16_t(X + 1) : uint16_t(uint8_t(X + 1));
                SetNZ(X, wideXY);
                break;
            case Op::INY:
                Y = wideXY ? uint16_t(Y + 1) : uint16_t(uint8_t(Y + 1));
                SetNZ(Y, wideXY);
                break;
            case Op::DEX:
                X = wideXY ? uint16_t(X - 1) : uint16_t(uint8_t(X - 1));
                SetNZ(X, wideXY);
                break;
            case Op::DEY:
                Y = wideXY ? uint16_t(Y - 1) : uint16_t(uint8_t(Y - 1));
                SetNZ(Y, wideXY);
                break;
            case Op::PEA: Push16(bus, uint16_t(ea)); break;
            case Op::PEI: {
                // Pushes the word at D+dp; that read never wraps inside the page.
                const uint16_t address = uint16_t(ea);
                Push16(bus, uint16_t(bus.Read(address) |
                                     (uint16_t(bus.Read(uint16_t(address + 1))) << 8)));
                break;
            }
            case Op::PER: Push16(bus, uint16_t(ea)); break;
            case Op::CLC: SetFlag(FlagC, false); break;
            case Op::SEC: SetFlag(FlagC, true); break;
            case Op::CLI: SetFlag(FlagI, false); break;
            case Op::SEI: SetFlag(FlagI, true); break;
            case Op::CLD: SetFlag(FlagD, false); break;
            case Op::SED: SetFlag(FlagD, true); break;
            case Op::CLV: SetFlag(FlagV, false); break;
            case Op::REP:
                P &= uint8_t(~imm);
                if (E) P |= FlagM | FlagX;
                break;
            case Op::SEP:
                P |= uint8_t(imm);
                if (E) P |= FlagM | FlagX;
                if (P & FlagX) { X &= 0xFF; Y &= 0xFF; }  // 8-bit index zeroes the high byte
                break;
            case Op::TAX:
                X = wideXY ? A : uint16_t(uint8_t(A));
                SetNZ(X, wideXY);
                break;
            case Op::TAY:
                Y = wideXY ? A : uint16_t(uint8_t(A));
                SetNZ(Y, wideXY);
                break;
            case Op::TXA:
                A = wideA ? X : KeepB(X);
                SetNZ(A, wideA);
                break;
            case Op::TYA:
                A = wideA ? Y : KeepB(Y);
                SetNZ(A, wideA);
                break;
            case Op::TSX:
                X = wideXY ? S : uint16_t(uint8_t(S));
                SetNZ(X, wideXY);
                break;
            case Op::TXS:
                S = E ? uint16_t(0x0100 | uint8_t(X)) : X;
                break;
            case Op::TCD:
                D = A;
                SetNZ(D, true);
                break;
            case Op::TDC:
                A = D;
                SetNZ(A, true);  // 16-bit transfer: N/Z look at both bytes
                break;
            case Op::TCS:
                S = E ? uint16_t(0x0100 | uint8_t(A)) : A;
                break;
            case Op::TSC:
                // Copies the whole stack pointer, and N/Z come from all 16 bits
                // even when the accumulator is 8 bits wide.
                A = E ? uint16_t(0x0100 | uint8_t(S)) : S;
                SetNZ(A, true);
                break;
            case Op::TXY:
                Y = wideXY ? X : uint16_t(uint8_t(X));
                SetNZ(Y, wideXY);
                break;
            case Op::TYX:
                X = wideXY ? Y : uint16_t(uint8_t(Y));
                SetNZ(X, wideXY);
                break;
            case Op::XBA:
                A = uint16_t(((A & 0xFF) << 8) | (A >> 8));
                SetNZ(uint16_t(A & 0xFF), false);
                break;
            case Op::XCE: {
                const bool carry = (P & FlagC) != 0;
                SetFlag(FlagC, E);
                E = carry;
                if (E) {
                    // Entering emulation forces the flag width and the stack
                    // page, but the program bank is left alone: the test suite
                    // runs XCE from bank 2 and expects the next fetch there.
                    P |= FlagM | FlagX;
                    S = uint16_t(0x0100 | uint8_t(S));
                    X &= 0xFF;
                    Y &= 0xFF;
                }
                break;
            }
            case Op::MVN:
            case Op::MVP: {
                const uint8_t destination = uint8_t(imm);
                const uint8_t source = uint8_t(imm >> 8);
                bus.Write((uint32_t(destination) << 16) | Y,
                          bus.Read((uint32_t(source) << 16) | X));
                DB = destination;
                // The indexes only advance as wide as they are: with 8-bit X/Y
                // the move wraps inside the low byte (X=$FF -> $00) instead of
                // running on into $0100.
                const bool wideXY = WideXY();
                const int delta = info.op == Op::MVN ? 1 : -1;
                const auto advance = [wideXY, delta](uint16_t value) {
                    if (wideXY) return uint16_t(value + delta);
                    return uint16_t((value & 0xFF00) | uint8_t(value + delta));
                };
                X = advance(X);
                Y = advance(Y);
                --A;
                if (A != 0xFFFF) PC = uint16_t(PC - 3);
                break;
            }
            case Op::WAI:
                m_waiting = true;
                break;
            case Op::STP:
                m_stopped = true;
                break;
            case Op::WDM:
                ++PC;  // two bytes on the wire: the opcode and a signature
                break;
            case Op::NOP:
            case Op::Count:
                break;
        }

        if (info.pagePenalty && pageCrossed) {
            if (info.mode != Mode::Rel && info.mode != Mode::RelL) ++cycles;
        }

        cycles += bus.TakeWaitCycles();  // slow-ROM wait states accrued this step
        bus.EndInstruction(cycles);
        m_cycles += uint64_t(cycles);
        // Debug stream: bank:pc opcode cycles, one line per retired instruction.
        if (bus.g_opTrace)
            std::fprintf(bus.g_opTrace,
                         "%02X:%04X %02X %d A=%04X X=%04X Y=%04X D=%04X P=%04X S=%04X\n", PB,
                         tracePc, opcode, cycles, A, X, Y, D, P, S);
        return cycles;
    }

    static constexpr size_t kSerializedBytes = 19;

    void Serialize(std::vector<uint8_t>& out) const {
        Append(out, A);
        Append(out, X);
        Append(out, Y);
        Append(out, S);
        Append(out, D);
        Append(out, PC);
        out.push_back(PB);
        out.push_back(DB);
        out.push_back(P);
        out.push_back(E ? 1 : 0);
        out.push_back(m_waiting ? 1 : 0);
        out.push_back(m_stopped ? 1 : 0);
        out.push_back(m_lastOpcode);
    }

    bool Deserialize(const uint8_t* data, size_t size) {
        size_t offset = 0;
        if (!ReadAt(data, size, offset, A) || !ReadAt(data, size, offset, X) ||
            !ReadAt(data, size, offset, Y) || !ReadAt(data, size, offset, S) ||
            !ReadAt(data, size, offset, D) || !ReadAt(data, size, offset, PC)) {
            return false;
        }
        if (offset + 7 > size) return false;
        PB = data[offset++];
        DB = data[offset++];
        P = data[offset++];
        E = data[offset++] != 0;
        m_waiting = data[offset++] != 0;
        m_stopped = data[offset++] != 0;
        m_lastOpcode = data[offset++];
        return true;
    }

private:
    uint64_t m_cycles = 0;
    uint8_t m_lastOpcode = 0xEA;
    bool m_waiting = false;
    bool m_stopped = false;
    bool m_nmiPending = false;
    bool m_irqLine = false;

    bool WideA() const { return (P & FlagM) == 0; }
    bool WideXY() const { return (P & FlagX) == 0; }

    // A 16-bit operand is a second bus access, and the 65816 charges it on top
    // of the 8-bit count the opcode table carries: one cycle for the loads,
    // stores, arithmetic and push/pull group, two for read-modify-write (the
    // high byte is read and written again). Without this a 16-bit `STA $2118`
    // costs 4 cycles instead of 5 and tight port loops run a few percent fast:
    // UMK3's 131072-iteration VRAM clear took 21 frames against the
    // reference's 24.
    static int WideOperandCycles(cpu65816::Op op, cpu65816::Mode mode, bool wideA,
                                 bool wideXY) {
        using cpu65816::Mode;
        using cpu65816::Op;
        switch (op) {
            case Op::ADC: case Op::AND: case Op::BIT: case Op::CMP: case Op::EOR:
            case Op::LDA: case Op::ORA: case Op::SBC: case Op::STA: case Op::STZ:
                return wideA ? 1 : 0;
            case Op::ASL: case Op::DEC: case Op::INC: case Op::LSR:
            case Op::ROL: case Op::ROR: case Op::TRB: case Op::TSB:
                if (mode == Mode::Acc || mode == Mode::Imp) return 0;
                return wideA ? 2 : 0;
            case Op::CPX: case Op::CPY: case Op::LDX: case Op::LDY:
            case Op::STX: case Op::STY:
                return wideXY ? 1 : 0;
            default:
                return 0;
        }
    }
    bool TestFlag(uint8_t flag) const { return (P & flag) != 0; }

    void SetFlag(uint8_t flag, bool on) {
        if (on) P |= flag; else P &= uint8_t(~flag);
    }

    void SetNZ(uint16_t value, bool wide) {
        if (wide) {
            SetFlag(FlagN, (value & 0x8000) != 0);
            SetFlag(FlagZ, value == 0);
        } else {
            SetFlag(FlagN, (value & 0x80) != 0);
            SetFlag(FlagZ, (value & 0xFF) == 0);
        }
    }

    int ImmediateWidth(cpu65816::Op op) const {
        switch (op) {
            case cpu65816::Op::LDA: case cpu65816::Op::ADC: case cpu65816::Op::AND:
            case cpu65816::Op::CMP: case cpu65816::Op::EOR: case cpu65816::Op::ORA:
            case cpu65816::Op::SBC: case cpu65816::Op::BIT:
                return WideA() ? 2 : 1;
            case cpu65816::Op::LDX: case cpu65816::Op::LDY:
            case cpu65816::Op::CPX: case cpu65816::Op::CPY:
                return WideXY() ? 2 : 1;
            default:
                return 1;
        }
    }

    uint8_t Fetch8(Bus& bus) {
        const uint8_t value = bus.Read((uint32_t(PB) << 16) | PC);
        PC = uint16_t(PC + 1);
        return value;
    }

    uint16_t Fetch16(Bus& bus) {
        const uint16_t low = Fetch8(bus);
        return uint16_t(low | (uint16_t(Fetch8(bus)) << 8));
    }

    // A 16-bit access at an absolute address carries into the next bank: the
    // 65816 puts the whole 24-bit address on the bus and increments it there,
    // so `adc $FFFF` with DBR=$7E reads its high byte from $7F0000. snes-tests
    // test 0007 is exactly that case.
    uint16_t Read16(Bus& bus, uint32_t address) {
        const uint16_t low = bus.Read(address);
        const uint32_t next = (address + 1) & 0xFFFFFF;
        return uint16_t(low | (uint16_t(bus.Read(next)) << 8));
    }

    // The stack and the JMP pointer tables are addressed with a 16-bit offset
    // inside one bank (bank zero, or PB for JMP (abs,X)), and there the
    // increment of the offset wraps inside the bank instead of carrying.
    uint16_t Read16Banked(Bus& bus, uint32_t address) {
        const uint16_t low = bus.Read(address);
        const uint32_t next = (address & 0xFF0000) | uint16_t(address + 1);
        return uint16_t(low | (uint16_t(bus.Read(next)) << 8));
    }

    // Direct page reads wrap inside the page while DL is zero, like the 6502.
    // Native mode adds the full 16-bit index to the direct page; emulation
    // mode with D low byte zero only adds XL/YL, wrapping inside the page.
    uint16_t DpIndexedAddress(uint8_t offset, uint16_t index) const {
        if (E && (D & 0xFF) == 0) return uint16_t(D + uint8_t(offset + uint8_t(index)));
        return uint16_t(D + offset + index);
    }

    // An emulation-mode direct page with a zero low byte wraps at $xxFF. With a
    // low byte in D the increment carries, except for (dp,X), which keeps
    // wrapping (see the cputest README): `wrapPage` forces it there.
    bool DpPointerWraps() const { return E && (D & 0xFF) == 0; }

    uint16_t ReadDp16At(Bus& bus, uint16_t address, bool wrapPage = false) {
        const uint16_t low = bus.Read(address);
        const bool wrap = wrapPage || DpPointerWraps();
        const uint16_t next = wrap ? uint16_t((address & 0xFF00) | uint8_t(address + 1))
                                   : uint16_t(address + 1);
        return uint16_t(low | (uint16_t(bus.Read(next)) << 8));
    }

    // [dp] always walks three consecutive bytes, page boundary or not.
    uint32_t ReadDp24At(Bus& bus, uint16_t address) {
        const uint32_t low = uint32_t(bus.Read(address)) |
                             (uint32_t(bus.Read(uint16_t(address + 1))) << 8);
        return low | (uint32_t(bus.Read(uint16_t(address + 2))) << 16);
    }

    // In 8-bit accumulator mode the B byte is a separate register: operations on
    // A must leave it untouched instead of zero-extending the byte result.
    uint16_t KeepB(uint16_t value) const { return uint16_t((A & 0xFF00) | (value & 0xFF)); }

    void Write16(Bus& bus, uint32_t address, uint16_t value) {
        bus.Write(address, uint8_t(value));
        bus.Write((address + 1) & 0xFFFFFF, uint8_t(value >> 8));
    }

    void WriteDp16At(Bus& bus, uint16_t address, uint16_t value) {
        bus.Write(address, uint8_t(value));
        const uint16_t next = (D & 0xFF) ? uint16_t(address + 1)
                                         : uint16_t((address & 0xFF00) | uint8_t(address + 1));
        bus.Write(next, uint8_t(value >> 8));
    }

    uint16_t ReadW(Bus& bus, uint16_t imm, uint32_t ea, bool wide, bool direct,
                   const cpu65816::OpcodeInfo& info) {
        if (info.mode == cpu65816::Mode::Imm) return imm;
        if (!wide) return bus.Read(ea);
        if (direct) return ReadDp16At(bus, uint16_t(ea));
        return Read16(bus, ea);
    }

    void WriteW(Bus& bus, uint32_t ea, uint16_t value, bool wide, bool direct) {
        if (!wide) {
            bus.Write(ea, uint8_t(value));
            return;
        }
        if (direct) {
            WriteDp16At(bus, uint16_t(ea), value);
            return;
        }
        Write16(bus, ea, value);
    }

    // The stack pointer is a plain 16-bit counter, and the CPU is split between
    // two behaviours at the page-1 boundary: the byte-sized stack instructions
    // pin S to page 1 on every access, while the 16-bit and long ones use the
    // raw pointer. cputest 0272/0274, 03d4/03d9 and 03e3/03e5 pin down which is
    // which: PHA/PHX/PHY/PHB/PHK/PHP/PLA/PLX/PLY/PLP/RTS and the interrupt frame
    // wrap, JSL/JSR (abs,X)/PEA/PEI/PER/PHD/PLD/PLB/RTL/RTI do not.
    void Push8(Bus& bus, uint8_t value) {
        bus.Write(S, value);
        S = uint16_t(S - 1);
    }

    uint8_t Pull8(Bus& bus) {
        S = uint16_t(S + 1);
        return bus.Read(S);
    }

    void Push8W(Bus& bus, uint8_t value) {
        if (E) S = uint16_t(0x0100 | uint8_t(S));
        bus.Write(S, value);
        S = uint16_t(S - 1);
    }

    uint8_t Pull8W(Bus& bus) {
        S = uint16_t(S + 1);
        if (E) S = uint16_t(0x0100 | uint8_t(S));
        return bus.Read(S);
    }

    void Push16(Bus& bus, uint16_t value) {
        Push8(bus, uint8_t(value >> 8));
        Push8(bus, uint8_t(value));
    }

    uint16_t Pull16(Bus& bus) {
        const uint16_t low = Pull8(bus);
        return uint16_t(low | (uint16_t(Pull8(bus)) << 8));
    }

    void Push16W(Bus& bus, uint16_t value) {
        Push8W(bus, uint8_t(value >> 8));
        Push8W(bus, uint8_t(value));
    }

    uint16_t Pull16W(Bus& bus) {
        const uint16_t low = Pull8W(bus);
        return uint16_t(low | (uint16_t(Pull8W(bus)) << 8));
    }

    void PushW(Bus& bus, uint16_t value, bool wide) {
        if (wide) Push16W(bus, value); else Push8W(bus, uint8_t(value));
    }

    uint16_t PullW(Bus& bus, bool wide) {
        if (wide) return Pull16W(bus);
        return Pull8W(bus);
    }

    void PushInterruptFrame(Bus& bus) {
        if (!E) {
            Push8(bus, PB);
            Push16(bus, PC);
            Push8(bus, P);
        } else {
            Push16W(bus, PC);
            Push8W(bus, P | FlagM | FlagX);
        }
    }

    void Interrupt(Bus& bus, uint16_t vector) {
        PushInterruptFrame(bus);
        SetFlag(FlagI, true);
        SetFlag(FlagD, false);
        PB = 0;
        PC = Read16(bus, vector);
    }

    // ADC and SBC, in binary and in decimal. Decimal mode is not the textbook
    // BCD fix-up: the ALU works one nibble at a time, the overflow flag is taken
    // from the value before the high-nibble adjustment, and the carry of each
    // nibble feeds the next. SBC complements the operand and runs the same path.
    // bsnes' algorithmADC8/16 and algorithmSBC8/16 are the reference.
    void Adc(uint16_t value, bool wide, bool subtract) {
        const int mask = wide ? 0xFFFF : 0x00FF;
        const int signBit = wide ? 0x8000 : 0x0080;
        const uint16_t a = wide ? A : uint16_t(A & 0x00FF);
        // SBC complements the operand, and the complement has to be the same
        // width as the accumulator or the carry out comes from the wrong bit.
        if (subtract) value = uint16_t(~value & mask);

        const bool decimal = (P & FlagD) != 0;
        int result;
        int carry = TestFlag(FlagC) ? 1 : 0;
        if (!decimal) {
            result = int(a) + int(value) + carry;
        } else if (wide) {
            result = (a & 0x000F) + (value & 0x000F) + carry;
            if (subtract) { if (result <= 0x000F) result -= 0x0006; }
            else if (result > 0x0009) result += 0x0006;
            carry = result > 0x000F;
            result = (a & 0x00F0) + (value & 0x00F0) + (carry << 4) + (result & 0x000F);
            if (subtract) { if (result <= 0x00FF) result -= 0x0060; }
            else if (result > 0x009F) result += 0x0060;
            carry = result > 0x00FF;
            result = (a & 0x0F00) + (value & 0x0F00) + (carry << 8) + (result & 0x00FF);
            if (subtract) { if (result <= 0x0FFF) result -= 0x0600; }
            else if (result > 0x09FF) result += 0x0600;
            carry = result > 0x0FFF;
            result = (a & 0xF000) + (value & 0xF000) + (carry << 12) + (result & 0x0FFF);
        } else {
            result = (a & 0x0F) + (value & 0x0F) + carry;
            if (subtract) { if (result <= 0x0F) result -= 0x06; }
            else if (result > 0x09) result += 0x06;
            carry = result > 0x0F;
            result = (a & 0xF0) + (value & 0xF0) + (carry << 4) + (result & 0x0F);
        }

        SetFlag(FlagV, (~(a ^ value) & (a ^ result) & signBit) != 0);
        if (decimal) {
            // The high nibble fix-up also decides the carry out.
            if (subtract) {
                if (result <= mask) result -= wide ? 0x6000 : 0x60;
            } else if (result > (wide ? 0x9FFF : 0x9F)) {
                result += wide ? 0x6000 : 0x60;
            }
        }
        SetFlag(FlagC, result > mask);
        const uint16_t out = uint16_t(result & mask);
        A = wide ? out : KeepB(out);
        SetFlag(FlagZ, out == 0);
        SetFlag(FlagN, (out & signBit) != 0);
    }

    uint16_t Shift(cpu65816::Op op, uint16_t value, bool wide) {
        const uint16_t signBit = wide ? 0x8000 : 0x0080;
        const uint16_t mask = wide ? 0xFFFF : 0x00FF;
        uint16_t result = value & mask;
        switch (op) {
            case cpu65816::Op::ASL:
                SetFlag(FlagC, (result & signBit) != 0);
                result = uint16_t((result << 1) & mask);
                break;
            case cpu65816::Op::LSR:
                SetFlag(FlagC, (result & 1) != 0);
                result = uint16_t(result >> 1);
                break;
            case cpu65816::Op::ROL: {
                const bool carry = TestFlag(FlagC);
                SetFlag(FlagC, (result & signBit) != 0);
                result = uint16_t(((result << 1) | (carry ? 1 : 0)) & mask);
                break;
            }
            case cpu65816::Op::ROR: {
                const bool carry = TestFlag(FlagC);
                SetFlag(FlagC, (result & 1) != 0);
                result = uint16_t((result >> 1) | (carry ? signBit : 0));
                break;
            }
            case cpu65816::Op::INC:
                result = uint16_t((result + 1) & mask);
                break;
            case cpu65816::Op::DEC:
                result = uint16_t((result - 1) & mask);
                break;
            default:
                break;
        }
        SetNZ(result, wide);
        return result;
    }

    static void Append(std::vector<uint8_t>& out, uint16_t value) {
        out.push_back(uint8_t(value));
        out.push_back(uint8_t(value >> 8));
    }

    static bool ReadAt(const uint8_t* data, size_t size, size_t& offset, uint16_t& value) {
        if (offset + 2 > size) return false;
        value = uint16_t(data[offset] | (uint16_t(data[offset + 1]) << 8));
        offset += 2;
        return true;
    }
};
