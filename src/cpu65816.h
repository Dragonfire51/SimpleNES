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
            Interrupt(bus, E ? 0xFFFA : 0xFFEA);
            const int extra = bus.TakeWaitCycles();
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
            Interrupt(bus, E ? 0xFFFE : 0xFFEE);
            const int extra = bus.TakeWaitCycles();
            m_cycles += uint64_t(7 + extra);
            return 7 + extra;
        }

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
                ea = (uint32_t(DB) << 16) |
                     ReadDp16At(bus, DpIndexedAddress(Fetch8(bus), X));
                if (D & 0xFF) ++cycles;
                break;
            }
            case Mode::IdpY: {
                const uint8_t offset = Fetch8(bus);
                const uint16_t base = ReadDp16At(bus, uint16_t(D + offset));
                const uint16_t target = uint16_t(base + Y);
                pageCrossed = (base & 0xFF00) != (target & 0xFF00);
                ea = (uint32_t(DB) << 16) | target;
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
                const uint16_t base = Read16(bus, uint16_t(S + offset));
                const uint16_t target = uint16_t(base + Y);
                pageCrossed = (base & 0xFF00) != (target & 0xFF00);
                ea = (uint32_t(DB) << 16) | target;
                break;
            }
            case Mode::Abs:
                ea = (uint32_t(DB) << 16) | Fetch16(bus);
                break;
            case Mode::AbsX: {
                const uint16_t base = Fetch16(bus);
                const uint16_t target = uint16_t(base + X);
                pageCrossed = (base & 0xFF00) != (target & 0xFF00);
                ea = (uint32_t(DB) << 16) | target;
                break;
            }
            case Mode::AbsY: {
                const uint16_t base = Fetch16(bus);
                const uint16_t target = uint16_t(base + Y);
                pageCrossed = (base & 0xFF00) != (target & 0xFF00);
                ea = (uint32_t(DB) << 16) | target;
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
                // JMP (abs) reads its pointer from the program bank, not DB.
                ea = Read16(bus, (uint32_t(PB) << 16) | pointer);
                break;
            }
            case Mode::IndX: {
                const uint16_t pointer = uint16_t(Fetch16(bus) + X);
                ea = Read16(bus, (uint32_t(PB) << 16) | pointer);
                break;
            }
            case Mode::IndL: {
                const uint16_t pointer = Fetch16(bus);
                ea = uint32_t(Read16(bus, pointer)) | (uint32_t(bus.Read(uint32_t(pointer) + 2)) << 16);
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
                    Push8(bus, PB);
                    Push16(bus, returnAddress);
                    PB = uint8_t(ea >> 16);
                } else {
                    if (info.mode == Mode::Abs) {
                        ea = (uint32_t(PB) << 16) | (ea & 0xFFFF);
                    }
                    Push16(bus, returnAddress);
                }
                PC = uint16_t(ea);
                break;
            }
            case Op::RTS:
                PC = uint16_t(Pull16(bus) + 1);
                break;
            case Op::RTL: {
                const uint16_t returnAddress = Pull16(bus);
                PB = Pull8(bus);
                PC = uint16_t(returnAddress + 1);
                break;
            }
            case Op::RTI: {
                P = Pull8(bus);
                if (E) P |= FlagM | FlagX;
                if (P & FlagX) { X &= 0xFF; Y &= 0xFF; }  // 8-bit index zeroes the high byte
                PC = Pull16(bus);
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
            case Op::PHA: PushW(bus, A, wideA); break;
            case Op::PHX: PushW(bus, X, wideXY); break;
            case Op::PHY: PushW(bus, Y, wideXY); break;
            case Op::PLA: {
                const uint16_t value = PullW(bus, wideA);
                A = wideA ? value : KeepB(value);
                SetNZ(A, wideA);
                break;
            }
            case Op::PLX:
                X = PullW(bus, wideXY);
                SetNZ(X, wideXY);
                break;
            case Op::PLY:
                Y = PullW(bus, wideXY);
                SetNZ(Y, wideXY);
                break;
            case Op::PHP: Push8(bus, P); break;
            case Op::PLP:
                P = Pull8(bus);
                if (E) P |= FlagM | FlagX;
                if (P & FlagX) { X &= 0xFF; Y &= 0xFF; }  // 8-bit index zeroes the high byte
                break;
            case Op::PHD: Push16(bus, D); break;
            case Op::PLD:
                D = Pull16(bus);
                SetNZ(D, true);
                break;
            case Op::PHK: Push8(bus, PB); break;
            case Op::PHB: Push8(bus, DB); break;
            case Op::PLB:
                DB = Pull8(bus);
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
            case Op::PEI: Push16(bus, uint16_t(ea)); break;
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
                SetNZ(A, wideA);
                break;
            case Op::TCS:
                S = E ? uint16_t(0x0100 | uint8_t(A)) : A;
                break;
            case Op::TSC:
                A = E ? uint16_t(0x0100 | uint8_t(S)) : S;
                SetNZ(A, wideA);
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
                    P |= FlagM | FlagX;
                    S = uint16_t(0x0100 | uint8_t(S));
                    PB = 0;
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
                if (info.op == Op::MVN) {
                    X = uint16_t(X + 1);
                    Y = uint16_t(Y + 1);
                } else {
                    X = uint16_t(X - 1);
                    Y = uint16_t(Y - 1);
                }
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
            case Op::NOP:
            case Op::WDM:
            case Op::Count:
                break;
        }

        if (info.pagePenalty && pageCrossed) {
            if (info.mode != Mode::Rel && info.mode != Mode::RelL) ++cycles;
        }

        cycles += bus.TakeWaitCycles();  // slow-ROM wait states accrued this step
        m_cycles += uint64_t(cycles);
        // Debug stream: bank:pc opcode cycles, one line per retired instruction.
        if (bus.g_opTrace)
            std::fprintf(bus.g_opTrace, "%02X:%04X %02X %d\n", PB, tracePc, opcode, cycles);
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

    uint16_t Read16(Bus& bus, uint32_t address) {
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

    uint16_t ReadDp16At(Bus& bus, uint16_t address) {
        const uint16_t low = bus.Read(address);
        const uint16_t next = (D & 0xFF) ? uint16_t(address + 1)
                                         : uint16_t((address & 0xFF00) | uint8_t(address + 1));
        return uint16_t(low | (uint16_t(bus.Read(next)) << 8));
    }

    uint32_t ReadDp24At(Bus& bus, uint16_t address) {
        const uint32_t low = ReadDp16At(bus, address);
        const uint16_t next = (D & 0xFF) ? uint16_t(address + 2)
                                         : uint16_t((address & 0xFF00) | uint8_t(address + 2));
        return low | (uint32_t(bus.Read(next)) << 16);
    }

    // In 8-bit accumulator mode the B byte is a separate register: operations on
    // A must leave it untouched instead of zero-extending the byte result.
    uint16_t KeepB(uint16_t value) const { return uint16_t((A & 0xFF00) | (value & 0xFF)); }

    void Write16(Bus& bus, uint32_t address, uint16_t value) {
        bus.Write(address, uint8_t(value));
        const uint32_t next = (address & 0xFF0000) | uint16_t(address + 1);
        bus.Write(next, uint8_t(value >> 8));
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

    void Push8(Bus& bus, uint8_t value) {
        bus.Write(S, value);
        S = uint16_t(S - 1);
        if (E) S = uint16_t(0x0100 | uint8_t(S));
    }

    uint8_t Pull8(Bus& bus) {
        S = uint16_t(S + 1);
        if (E) S = uint16_t(0x0100 | uint8_t(S));
        return bus.Read(S);
    }

    void Push16(Bus& bus, uint16_t value) {
        Push8(bus, uint8_t(value >> 8));
        Push8(bus, uint8_t(value));
    }

    uint16_t Pull16(Bus& bus) {
        const uint8_t low = Pull8(bus);
        return uint16_t(low | (uint16_t(Pull8(bus)) << 8));
    }

    void PushW(Bus& bus, uint16_t value, bool wide) {
        if (wide) Push16(bus, value); else Push8(bus, uint8_t(value));
    }

    uint16_t PullW(Bus& bus, bool wide) {
        if (wide) return Pull16(bus);
        return Pull8(bus);
    }

    void PushInterruptFrame(Bus& bus) {
        if (!E) {
            Push8(bus, PB);
            Push16(bus, PC);
            Push8(bus, P);
        } else {
            Push16(bus, PC);
            Push8(bus, P | FlagM | FlagX);
        }
    }

    void Interrupt(Bus& bus, uint16_t vector) {
        PushInterruptFrame(bus);
        SetFlag(FlagI, true);
        SetFlag(FlagD, false);
        PB = 0;
        PC = Read16(bus, vector);
    }

    void Adc(uint16_t value, bool wide, bool subtract) {
        if (P & FlagD) {
            if (wide) {
                bool carry = false;
                const uint8_t low = BcdByte(uint8_t(A), uint8_t(value), subtract, carry);
                bool highCarry = false;
                const uint8_t high = BcdByte(uint8_t(A >> 8), uint8_t(value >> 8), subtract,
                                            highCarry, carry);
                SetFlag(FlagC, highCarry);
                const uint16_t result = uint16_t((uint16_t(high) << 8) | low);
                SetFlag(FlagV, ((A ^ result) & ~(A ^ value) & 0x8000) != 0);
                A = result;
                SetFlag(FlagZ, result == 0);
                SetFlag(FlagN, (result & 0x8000) != 0);
            } else {
                bool carry = false;
                const uint8_t result = BcdByte(uint8_t(A), uint8_t(value), subtract, carry);
                const uint16_t binary = subtract
                    ? uint16_t(uint8_t(A) - uint8_t(value) - (TestFlag(FlagC) ? 0 : 1))
                    : uint16_t(uint8_t(A) + uint8_t(value) + (TestFlag(FlagC) ? 1 : 0));
                SetFlag(FlagC, carry);
                SetFlag(FlagV, ((uint8_t(A) ^ result) & ~(uint8_t(A) ^ uint8_t(value)) & 0x80) != 0);
                A = KeepB(result);
                SetFlag(FlagZ, (binary & 0xFF) == 0);
                SetFlag(FlagN, (result & 0x80) != 0);
            }
            return;
        }

        const uint16_t carryIn = TestFlag(FlagC) ? 1 : 0;
        if (wide) {
            const uint16_t operand = subtract ? uint16_t(~value) : value;
            const uint32_t sum = uint32_t(A) + operand + carryIn;
            const uint16_t result = uint16_t(sum);
            SetFlag(FlagC, sum > 0xFFFF);
            SetFlag(FlagV, ((A ^ result) & (operand ^ result) & 0x8000) != 0);
            A = result;
            SetNZ(A, true);
        } else {
            const uint8_t a = uint8_t(A);
            const uint8_t operand = subtract ? uint8_t(~value) : uint8_t(value);
            const uint16_t sum = uint16_t(uint16_t(a) + operand + carryIn);
            const uint8_t result = uint8_t(sum);
            SetFlag(FlagC, sum > 0xFF);
            SetFlag(FlagV, ((a ^ result) & (operand ^ result) & 0x80) != 0);
            A = KeepB(result);
            SetNZ(A, false);
        }
    }

    // One BCD byte. Decimal mode on the 65816 is not fully understood publicly;
    // this follows the usual fix-up algorithm.
    uint8_t BcdByte(uint8_t a, uint8_t b, bool subtract, bool& carryOut, bool carryIn = false) {
        int carry = carryIn || TestFlag(FlagC) ? 1 : 0;
        if (subtract && !carryIn) carry = TestFlag(FlagC) ? 1 : 0;
        int low = (a & 0x0F);
        int high = (a >> 4);
        if (subtract) {
            low -= (b & 0x0F) + (carry ? 0 : 1);
            high -= (b >> 4);
            if (low < 0) { low -= 6; --high; }
            if (high < 0) high -= 6;
            carryOut = high >= 0;
            return uint8_t(((high & 0x0F) << 4) | (low & 0x0F));
        }
        low += (b & 0x0F) + carry;
        high += (b >> 4);
        if (low > 0x09) { low += 0x06; ++high; }
        carryOut = high > 0x09;
        if (carryOut) high += 0x06;
        return uint8_t(((high & 0x0F) << 4) | (low & 0x0F));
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
