#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "apu.h"
#include "cartridge.h"

// 65816 address bus: 24 bits, WRAM mirrors, the I/O window, SRAM and the ROM
// mapping. No Windows headers here: the bus and the CPU are testable on the
// host with tests/cpu_tests.cpp.
static FILE* g_apuPwLog = nullptr;
static unsigned long long apuCycleLogBase = 0;
static unsigned long long g_cpuInstr = 0;
static FILE* g_frameLog = nullptr;
static int g_frameIdx = 0;
class Bus {
public:
    static constexpr uint32_t kWramBytes = 0x20000;  // 128 KiB, banks $7E-$7F
    static constexpr uint32_t kSramBytes = 128u * 1024u;
    static constexpr uint32_t kIoWindow = 0x4000;  // $2000-$5FFF register file

    enum class Mapping { LoRom, HiRom, ExHiRom };

    Bus() { Reset(); }

    // The cartridge only supplies the ROM image, SRAM and the header mapping;
    // the bus keeps no pointer, so the ROM can be swapped between loads.
    void SetCartridge(const uint8_t* rom, size_t romBytes, const std::string& mapping,
                      std::vector<uint8_t>* sram, bool slowRom = false) {
        m_rom = rom;
        m_romBytes = rom ? romBytes : 0;
        m_sram = sram;
        m_slowRom = slowRom;
        m_memSel = false;
        m_sramDirty = false;
        m_mapping = Mapping::HiRom;
        if (mapping.find("LoROM") != std::string::npos) m_mapping = Mapping::LoRom;
        if (mapping.find("ExHiROM") != std::string::npos) m_mapping = Mapping::ExHiRom;
        m_sramMask = 0;
        if (m_sram && !m_sram->empty()) {
            size_t bytes = m_sram->size();
            m_sramMask = bytes - 1;
            if (bytes & (bytes - 1)) m_sramMask = 0x1FFF;  // non power of two: keep it sane
        }
    }

    // A fresh .srm is only worth writing once the game has stored something,
    // which lets the frontend flush on a timer instead of every frame.
    bool SramDirty() const { return m_sramDirty; }
    void ClearSramDirty() { m_sramDirty = false; }

    // Master-clock dots charged per 8-bit bus access, following bsnes' CPU::read
    // timing (byte for byte the same tree snes9x uses in memory_speed()):
    // ROM/SRAM windows are slow (8) until the game writes $420D bit 0, WRAM and
    // its low mirrors are always 8, the PPU/APU ports and the internal CPU
    // registers are 6, and the joypad ports $4016/$4017 cost 12.
    //
    // The cartridge header's FastROM bit only says the ROM can run at 6 dots;
    // the hardware powers up slow and MEMSEL is what switches banks $80-$FF
    // over. Treating the header bit as the speed made this core 25% fast on
    // Feda's WRAM clear, which finished four frames ahead of snes9x.
    int AccessDots(uint32_t address) const {
        address &= 0xFFFFFF;
        if (address & 0x408000) {
            if ((address & 0x800000) && m_memSel && !m_slowRom) return 6;
            return 8;
        }
        if ((address + 0x6000) & 0x4000) return 8;
        if ((address - 0x4000) & 0x7E00) return 6;
        return 12;
    }

    // Drops any residual fractional wait so it is not billed to the next
    // instruction (used after the reset/vector fetches).
    void ClearWaitDots() {
        m_waitDots = 0;
        m_dmaDots = 0;
    }

    // A DMA transfer halts the S-CPU for 8 master clocks per byte moved
    // (snes9x charges SLOW_ONE_CYCLE per byte). The blocked time is handed to
    // the engine that started the transfer through TakeWaitCycles().
    void ChargeDmaDots(int dots) {
        m_dmaDots += dots;
        AdvanceCounters(dots);
    }

    int TakeWaitCycles() {
        const int dots = m_waitDots + m_dmaDots;
        m_waitDots = dots % 6;
        m_dmaDots = 0;
        return dots / 6;
    }

    inline static FILE* g_opTrace = nullptr;  // debug: S-CPU instruction stream
    static void SetOpTrace(FILE* f) { g_opTrace = f; }
    inline static FILE* g_ioTrace = nullptr;  // debug: $2100-$43FF accesses
    static void SetIoTrace(FILE* f) { g_ioTrace = f; }

    // Debug: log every write that lands in [lo, hi] together with the PC that
    // made it, so a corrupted table can be traced back to its writer.
    inline static uint32_t g_pcTag = 0;  // debug: PC of the instruction in flight
    inline static uint32_t g_watchLo = 0;
    inline static uint32_t g_watchHi = 0;
    inline static FILE* g_watchFile = nullptr;
    static void SetWriteWatch(uint32_t lo, uint32_t hi, FILE* f) {
        g_watchLo = lo;
        g_watchHi = hi;
        g_watchFile = f;
    }

    // The multiply/divide unit runs off the master clock, so it has to advance
    // by the instruction's whole length, not just by the cycles spent on the
    // bus: a game that delays with register-only instructions (XBA, PLP) would
    // otherwise read a half-finished product.
    void BeginInstruction() { m_aluStepDots = 0; }
    void EndInstruction(int cycles) {
        const int target = cycles * 6;
        if (m_aluStepDots < target) StepAlu(target - m_aluStepDots);
        m_aluStepDots = 0;
    }

    // One line per bus access to the IO window, tagged with the scanline and
    // the H counter so a poll loop can be told apart from a one-off write.
    void TraceIo(char dir, uint32_t address, uint8_t value) const {
        if (!g_ioTrace) return;
        const uint16_t a = static_cast<uint16_t>(address);
        if (a < 0x2100 || a > 0x43FF) return;
        std::fprintf(g_ioTrace, "%c %d %d %04X %02X\n", dir, m_vCounter, m_hCounter, a, value);
    }

    void Reset() {
        // Power-on WRAM content is undefined on real hardware; snes9x fills it
        // with $55 and carts such as Doraemon read it before writing, so keep
        // the same fill to stay frame-identical with the reference.
        std::memset(m_wram, 0x55, sizeof(m_wram));
        std::memset(m_io, 0, sizeof(m_io));
        m_openBus = 0;
        m_ioWrites = 0;
        m_vblank = false;
        m_irqFlag = false;
        m_hCounter = 0;
        m_prevHCounter = 0;
        m_vCounter = 0;
        m_nmiLatch = false;
        m_sa1Irq = false;
        m_memSel = false;
        m_waitDots = 0;
        m_mulCtr = 0;
        m_divCtr = 0;
        m_aluDots = 0;
        m_mulDivResult = 0;
        m_divQuotient = 0;
        m_sa1Mode = false;
    }

    uint8_t Read(uint32_t address) {
        const int dots = AccessDots(address);
        m_waitDots += dots - 6;
        StepAlu(dots);
        AdvanceCounters(dots);
        const uint8_t value = Peek(address);
        TraceIo('R', address, value);
        m_openBus = value;
        return value;
    }

    void Write(uint32_t address, uint8_t value) {
        const int dots = AccessDots(address);
        m_waitDots += dots - 6;
        StepAlu(dots);
        AdvanceCounters(dots);
        TraceIo('W', address, value);
        if (g_watchFile) {
            // A write through the $2180 port lands at the cursor, so report
            // that address: watching $7E1A0E has to see port traffic too.
            // Mask first: callers may hand over an address with bits above 23.
            const uint32_t a = address & 0xFFFFFF;
            const uint32_t eff = (a & 0xFFFF) == 0x2180
                                     ? (0x7E0000u | m_wramPort)
                                     : a;
            if (eff >= g_watchLo && eff <= g_watchHi) {
                std::fprintf(g_watchFile, "%06X <- %02X  pc=%06X\n", eff, value, g_pcTag);
            }
        }
        if (m_sa1Mode) {
            if (m_sa1Write) m_sa1Write(address, value);
            m_openBus = value;
            return;
        }
        if (IsApuAddress(address)) {
            const uint16_t f = static_cast<uint16_t>(address);
            ++m_apuWriteCount[f & 3];
            if (g_apuPwLog && (f & 3) == 0) std::fprintf(g_apuPwLog, "%llu %02X\n", apuCycleLogBase, value);
            if (m_apu) m_apu->WritePort(int(f & 3), value);
            if (m_onApuWrite) m_onApuWrite(int(f & 3), value);
            return;
        }
        m_openBus = value;
        address &= 0xFFFFFF;
        const uint8_t bank = static_cast<uint8_t>(address >> 16);
        const uint16_t offset = static_cast<uint16_t>(address);

        if (m_sa1CpuWrite && IsSa1CpuAddress(address)) {
            m_sa1CpuWrite(address, value);
            return;
        }
        if (bank == 0x7E || bank == 0x7F) {
            m_wram[((bank & 1) << 16) | offset] = value;
            return;
        }
        if (bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF)) {
            if (offset < 0x2000) {
                m_wram[offset & 0x1FFF] = value;
                return;
            }
            if (offset < 0x6000) {
                WriteIo(address, value);
                return;
            }
        }
        WriteSram(address, value);  // ROM and unmapped areas ignore writes
    }

    uint8_t Peek(uint32_t address) const {
        address &= 0xFFFFFF;
        if (m_sa1Mode && m_sa1Read) return m_sa1Read(address);
        if (m_sa1CpuRead && IsSa1CpuAddress(address)) return m_sa1CpuRead(address);
        const uint8_t bank = static_cast<uint8_t>(address >> 16);
        const uint16_t offset = static_cast<uint16_t>(address);

        if (bank == 0x7E || bank == 0x7F) return m_wram[((bank & 1) << 16) | offset];

        if ((bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF))) {
            if (offset < 0x2000) return m_wram[offset & 0x1FFF];
            if (offset < 0x6000) return ReadIo(address);
            if (offset < 0x8000) {
                const uint8_t sram = ReadSram(address);
                if (sram || HasSram(address)) return sram;
                return RomByte(LoRomOffset(bank, offset));
            }
            return RomByte(UpperOffset(bank, offset));
        }

        if (bank >= 0x70 && bank <= 0x7D) {
            if (offset < 0x8000) {
                const uint8_t sram = ReadSram(address);
                if (sram || HasSram(address)) return sram;
                return m_openBus;
            }
            return RomByte(UpperOffset(bank, offset));
        }

        if (bank >= 0xF0 && bank <= 0xFD) {
            if (offset < 0x8000) {
                const uint8_t sram = ReadSram(address);
                if (sram || HasSram(address)) return sram;
                return m_openBus;
            }
            return RomByte(UpperOffset(bank, offset));
        }

        return RomByte(UpperOffset(bank, offset));
    }

    uint8_t OpenBus() const { return m_openBus; }
    uint8_t* Wram() { return m_wram; }
    const uint8_t* Wram() const { return m_wram; }
    Mapping MappingType() const { return m_mapping; }
    bool HasRom() const { return m_rom && m_romBytes > 0; }
    size_t RomBytes() const { return m_romBytes; }

    // I/O register file ($2000-$5FFF). The PPU/APU milestones read it from here.
    uint8_t IoByte(uint32_t address) const { return m_io[address & (kIoWindow - 1)]; }
    void SetIoByte(uint32_t address, uint8_t value) { m_io[address & (kIoWindow - 1)] = value; }
    uint64_t IoWrites() const { return m_ioWrites; }

    // $4210/$4211/$4212 status the shell raises once per frame (no PPU yet).
    void SetButtons(uint16_t buttons) { m_buttons = buttons; }
    void SetApu(Apu* apu) { m_apu = apu; }
    uint64_t ApuReadCount(int i) const { return m_apuReadCount[i & 3]; }
    uint64_t ApuWriteCount(int i) const { return m_apuWriteCount[i & 3]; }
    uint8_t ApuLastRead(int i) const { return m_apuLastRead[i & 3]; }
    uint16_t Buttons() const { return m_buttons; }

    void SetVblankFlag(bool on) {
        if (on && !m_vblank) m_nmiLatch = true;  // $4210 bit 7 latches at vblank
        m_vblank = on;
    }
    bool VblankFlag() const { return m_vblank; }


    void SetHvCounters(int h, int v) {
        m_hCounter = h;
        m_prevHCounter = h;
        m_vCounter = v;
        m_lineDots = h * 4;
        m_hCrossed = false;
    }
    void SetHCounter(int h) {
        m_prevHCounter = m_hCounter;
        m_hCounter = h;
        m_lineDots = h * 4;
    }
    int HCounter() const { return m_hCounter; }

    // H counts PPU dots (the master clock counter shifted down by two) and
    // advances with the bus itself, so $213C/$213D report the beam where the
    // access happened rather than where the instruction started.
    void AdvanceCounters(int dots) {
        m_lineDots += dots;
        const int h = m_lineDots >> 2;
        if (h == m_hCounter) return;
        m_prevHCounter = m_hCounter;
        m_hCounter = h > 340 ? 340 : h;
        // The IRQ check runs once per instruction, but the beam moves on every
        // bus access too, so an instruction that touches memory can step over
        // HTIME between two checks. Latch the crossing here or it is lost: Mega
        // Man X sets HTIME 96 and the $96/$99 jump of a 6-cycle instruction was
        // skipping it, which left its H-IRQ handler (the one that clears the
        // $0BA0 handshake) running zero times a frame and the boot stalled.
        const int target = IoByte(0x4207) | (IoByte(0x4208) << 8);
        if (m_prevHCounter < target && target <= m_hCounter) m_hCrossed = true;
    }

    // The instruction's own take also moves the beam: a WAI stall touches no
    // bus at all, so access dots alone would freeze H for the whole wait.
    void SetHCounterDots(int dots) {
        if (dots > m_lineDots) AdvanceCounters(dots - m_lineDots);
    }

    // The timer IRQ is two one-sided coincidence conditions (bsnes S-CPU model):
    // $4200 bit 5 (V-IRQ) makes it depend on V == VTIME, bit 4 (H-IRQ) on
    // H == HTIME, and either alone is enough to participate. The flag latches
    // on the rising edge of the chosen condition, so V-mode raises once when
    // the beam enters the target line and H-mode raises at HTIME every line.
    bool IrqConditionMet() const {
        const uint8_t enable = IoByte(0x4200);
        const bool hIrq = enable & 0x10;
        const bool vIrq = enable & 0x20;
        if (!hIrq && !vIrq) return false;
        const int hTarget = IoByte(0x4207) | (IoByte(0x4208) << 8);
        const int vTarget = IoByte(0x4209) | (IoByte(0x420A) << 8);
        const bool hMatch = (m_hCounter == hTarget || m_hCrossed ||
                             (m_prevHCounter < hTarget && hTarget <= m_hCounter));
        return (!vIrq || m_vCounter == vTarget) && (!hIrq || hMatch);
    }
    void CheckIrq() {
        const bool met = IrqConditionMet();
        if (met && !m_prevIrqCondition) m_irqFlag = true;  // rising edge
        m_prevIrqCondition = met;
        m_hCrossed = false;  // the crossing belongs to the line it happened on
    }
    bool IrqAsserted() const {
        // The flag latches until $4211 is read or $4200 disables both IRQ
        // bits. Sa-1 raises its own asynchronous line.
        return m_irqFlag || m_sa1Irq;
    }
    bool IrqFlag() const { return m_irqFlag; }
    void ClearIrq() { m_irqFlag = false; }
    void SetSa1Irq(bool on) { m_sa1Irq = on; }
    void SetSa1Mode(bool on) { m_sa1Mode = on; }
    bool Sa1Irq() const { return m_sa1Irq; }

private:
    uint8_t m_wram[kWramBytes];
    Apu* m_apu = nullptr;
    mutable uint64_t m_apuReadCount[4] = {};
    mutable uint64_t m_apuWriteCount[4] = {};
    mutable uint8_t m_apuLastRead[4] = {};
    mutable uint32_t m_wramPort = 0;  // $2181-$2183 address for the $2180 data port
    uint8_t m_io[kIoWindow];
    uint8_t m_mulA = 0;
    uint16_t m_mulDivResult = 0;
    uint8_t m_mulB = 0;
    uint8_t m_divB = 0;
    uint8_t m_mulCtr = 0;
    uint8_t m_divCtr = 0;
    uint16_t m_mulShift = 0;
    uint32_t m_divShift = 0;
    int m_aluDots = 0;
    uint16_t m_divDividend = 0;
    uint16_t m_divQuotient = 0;
    const uint8_t* m_rom = nullptr;
    size_t m_romBytes = 0;
    std::vector<uint8_t>* m_sram = nullptr;
    bool m_sramDirty = false;
    size_t m_sramMask = 0;
    Mapping m_mapping = Mapping::LoRom;
    bool m_slowRom = false;
    bool m_memSel = false;
    // Slow-access wait states owed to the S-CPU, in master-clock dots. int, not
    // uint8_t, because a single $420B transfer can block the CPU for 64 KiB.
    // Multiply/divide ALU, measured in master dots like the rest of the bus.
    void StepAlu(int dots) {
        m_aluStepDots += dots;
        if (!m_mulCtr && !m_divCtr) {
            m_aluDots = 0;
            return;
        }
        m_aluDots += dots;
        while (m_aluDots >= 6 && (m_mulCtr || m_divCtr)) {
            m_aluDots -= 6;
            if (m_mulCtr) {
                --m_mulCtr;
                if (m_divQuotient & 1) m_mulDivResult = uint16_t(m_mulDivResult + m_mulShift);
                m_divQuotient >>= 1;
                m_mulShift = uint16_t(m_mulShift << 1);
            } else {
                --m_divCtr;
                m_divQuotient <<= 1;
                m_divShift >>= 1;
                if (m_mulDivResult >= m_divShift) {
                    m_mulDivResult = uint16_t(m_mulDivResult - m_divShift);
                    m_divQuotient |= 1;
                }
            }
        }
        if (!m_mulCtr && !m_divCtr) m_aluDots = 0;
    }

    int m_lineDots = 0;
    int m_waitDots = 0;
    int m_aluStepDots = 0;
    int m_dmaDots = 0;
    uint8_t m_openBus = 0;
    uint64_t m_ioWrites = 0;
    bool m_vblank = false;
    mutable bool m_irqFlag = false;
    bool m_prevIrqCondition = false;
    bool m_hCrossed = false;
    int m_hCounter = 0;
    int m_prevHCounter = 0;
    int m_vCounter = 0;
    mutable bool m_nmiLatch = false;
    mutable bool m_sa1Mode = false;
    bool m_sa1Irq = false;
    // Auto-joypad 16-bit order: B,Y,Select,Start,Up,Down,Left,Right in the
    // high byte ($4219) and A,X,L,R in the low byte ($4218).
    uint16_t m_buttons = 0;
    mutable int m_padIndex = 0;

    static bool IsApuAddress(uint32_t address) {
        const uint8_t bank = static_cast<uint8_t>(address >> 16);
        const uint16_t offset = static_cast<uint16_t>(address);
        const bool ioBank = bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF);
        return ioBank && offset >= 0x2140 && offset <= 0x217F;
    }

    bool IsSa1CpuAddress(uint32_t address) const {
        const uint8_t bank = static_cast<uint8_t>(address >> 16);
        const uint16_t offset = static_cast<uint16_t>(address);
        if (bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF)) {
            return (offset >= 0x2200 && offset <= 0x23FF) ||
                   (offset >= 0x3000 && offset <= 0x37FF) ||
                   offset >= 0x6000;
        }
        if (bank >= 0x40 && bank <= 0x5F) return true;
        return bank >= 0xC0;
    }

    size_t LoRomOffset(uint8_t bank, uint16_t offset) const {
        return (static_cast<size_t>(bank & 0x7F) << 15) | (offset & 0x7FFF);
    }

    size_t UpperOffset(uint8_t bank, uint16_t offset) const {
        if (m_mapping == Mapping::LoRom) {
            // LoROM uses the full 7-bit bank number: a 2.5 MB cart such as
            // Super Famista 5 has banks up to $CF, and masking with $3F
            // mirrored every bank above $BF back into the first 2 MB.
            return (static_cast<size_t>(bank & 0x7F) << 15) | (offset & 0x7FFF);
        }
        // HiROM and ExHiROM: whole 64 KiB banks.
        return (static_cast<size_t>(bank & 0x3F) << 16) | offset;
    }

    uint8_t RomByte(size_t offset) const {
        if (!m_rom || m_romBytes == 0) return m_openBus;
        return m_rom[offset % m_romBytes];
    }

    bool HasSram(uint32_t address) const {
        const uint8_t bank = static_cast<uint8_t>(address >> 16);
        if (!m_sram || m_sram->empty()) return false;
        if ((address & 0xFFFF) >= 0x8000) return false;
        if (bank >= 0x70 && bank <= 0x7F) return true;
        if (bank >= 0xF0) return true;
        if (bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF)) return (address & 0xFFFF) >= 0x6000;
        return m_mapping != Mapping::HiRom;
    }

    size_t SramOffset(uint32_t address) const {
        const uint8_t bank = static_cast<uint8_t>(address >> 16);
        size_t offset;
        if (bank >= 0x70 && bank <= 0x7D) {
            offset = static_cast<size_t>(bank & 0x0F) * 0x8000 + (address & 0x7FFF);
        } else if (bank >= 0xF0 && bank <= 0xFD) {
            offset = static_cast<size_t>(bank & 0x0F) * 0x8000 + (address & 0x7FFF);
        } else {
            offset = address & 0x7FFF;
        }
        return offset & m_sramMask;
    }

    uint8_t ReadSram(uint32_t address) const {
        if (!HasSram(address)) return 0;
        return (*m_sram)[SramOffset(address)];
    }

    bool WriteSram(uint32_t address, uint8_t value) {
        if (!HasSram(address)) return false;
        (*m_sram)[SramOffset(address)] = value;
        m_sramDirty = true;
        return true;
    }

    uint8_t ReadIo(uint32_t address) const {
        const uint16_t full = static_cast<uint16_t>(address);
        if (full >= 0x2140 && full <= 0x217F) {
            const uint8_t v = m_apu ? m_apu->ReadPort(int(full & 3)) : 0;
            if (m_onApuRead) m_onApuRead(int(full & 3), v);
            ++m_apuReadCount[full & 3];
            m_apuLastRead[full & 3] = v;
            return v;
        }
        if (full == 0x4218) return uint8_t(m_buttons & 0xFF);        // JOY1L
        if (full == 0x4219) return uint8_t((m_buttons >> 8) & 0xFF); // JOY1H
        if (full == 0x4214) return uint8_t(m_divQuotient & 0xFF);     // RDDIVL
        if (full == 0x4215) return uint8_t(m_divQuotient >> 8);       // RDDIVH
        if (full == 0x4216) return uint8_t(m_mulDivResult & 0xFF);    // RDMPYL / remainder
        if (full == 0x4217) return uint8_t(m_mulDivResult >> 8);      // RDMPYH / remainder
        if (full == 0x2180) {                     // WMDATA: read and step
            const uint8_t value = m_wram[m_wramPort & (kWramBytes - 1)];
            m_wramPort = (m_wramPort + 1) & (kWramBytes - 1);
            return value;
        }
        // The CPU registers below are selected by the full address, not by
        // the low five bits: $2137 has the same low bits as $4016, and a
        // low-bit match made the PPU latch unreachable.
        if (full >= 0x4200 && full <= 0x43FF) {
            const uint16_t offset = static_cast<uint16_t>(full) & 0x001F;
            switch (offset) {
                case 0x10: {  // $4210 RDNMI: bit 7 latches and clears on read
                    const uint8_t value = uint8_t((m_nmiLatch ? 0x80 : 0x00) | 0x02);
                    m_nmiLatch = false;
                    return value;
                }
                case 0x11: {  // $4211 TIMEUP: bit 0 is set, bit 7 mirrors the flag
                    const uint8_t value = uint8_t((m_irqFlag ? 0x80 : 0x00) | 0x01);
                    m_irqFlag = false;
                    return value;
                }
                case 0x12:  // $4212 HVBJOY: bit 7 = vblank, bit 6 = hblank
                    // HBlank covers dots 0-2 and 274-340 of the line (bsnes
                    // compares the master clock counter with 2 and 1096), and
                    // the counter now tracks the beam, so this is exact for
                    // the instruction that reads it.
                    return uint8_t((m_vblank ? 0x80 : 0x00) |
                                   ((m_hCounter <= 2 || m_hCounter >= 274) ? 0x40 : 0x00));
                default:
                    break;
            }
        }
        if (full == 0x4016) {  // JOY1 shift register, B first
            static const uint16_t order[12] = {0x8000, 0x4000, 0x2000, 0x1000,
                                               0x0800, 0x0400, 0x0200, 0x0100,
                                               0x0080, 0x0040, 0x0020, 0x0010};
            const uint8_t bit = m_padIndex < 12 ? uint8_t((m_buttons & order[m_padIndex]) ? 1 : 0) : 0;
            ++m_padIndex;
            return bit;
        }
        if (m_onIoRead && full >= 0x2100 && full <= 0x213F) {
            const uint8_t value = m_onIoRead(address);
            if (value != 0xFF) return value;
        }
        return m_io[address & (kIoWindow - 1)];
    }

    void WriteIo(uint32_t address, uint8_t value) {
        // One register file for $2000-$5FFF, indexed by address & 0x3FFF, so the
        // $21xx PPU, $4016 pad and $42xx CPU blocks keep separate cells.
        const uint16_t io = static_cast<uint16_t>(address) & 0xFFFF;
        if (io >= 0x2140 && io <= 0x217F) {
            if (m_apu) m_apu->WritePort(int(io & 3), value);
            return;
        }
        if (io == 0x4016) {  // latch the pads: 1 then 0 restarts the shift order
            m_padIndex = 0;
            return;
        }
        if (io == 0x2180) {                       // WMDATA: write and step
            m_wram[m_wramPort & (kWramBytes - 1)] = value;
            m_wramPort = (m_wramPort + 1) & (kWramBytes - 1);
            return;
        }
        if (io >= 0x2181 && io <= 0x2183) {       // WMADD low/mid/high
            const int shift = (io - 0x2181) * 8;
            m_wramPort = (m_wramPort & ~(0xFFu << shift)) | (uint32_t(value) << shift);
            m_wramPort &= (kWramBytes - 1);
            return;
        }
        if (io == 0x420D) {  // MEMSEL: bit 0 moves banks $80-$FF to 6 dots
            m_memSel = (value & 0x01) != 0;
        } else if (io == 0x4202) {
            m_mulA = value;
        } else if (io == 0x4203) {
            // The product is shifted into RDMPY over eight cycles, and RDDIV
            // holds WRMPYB:WRMPYA while that runs. A write that lands while the
            // ALU is busy is dropped, but it still clears RDMPY.
            m_mulDivResult = 0;
            if (!m_mulCtr && !m_divCtr) {
                m_mulB = value;
                m_divQuotient = uint16_t((uint16_t(m_mulB) << 8) | m_mulA);
                m_mulShift = m_mulB;
                m_mulCtr = 8;
                m_aluDots = 0;
            }
        } else if (io == 0x4204) {
            m_divDividend = uint16_t((m_divDividend & 0xFF00) | value);
        } else if (io == 0x4205) {
            m_divDividend = uint16_t((m_divDividend & 0x00FF) | (uint16_t(value) << 8));
        } else if (io == 0x4206) {
            // RDMPY takes the dividend at once; the sixteen-cycle shift register
            // turns it into the remainder and leaves the quotient in RDDIV.
            m_mulDivResult = m_divDividend;
            if (!m_mulCtr && !m_divCtr) {
                m_divB = value;
                m_divShift = uint32_t(m_divB) << 16;
                m_divCtr = 16;
                m_aluDots = 0;
            }
        }
        m_io[address & (kIoWindow - 1)] = value;
        if (io == 0x4200 && !(value & 0x30)) {
            // Disabling both IRQ timer bits drops the line (bsnes S-CPU).
            m_irqFlag = false;
            m_prevIrqCondition = false;
        }
        ++m_ioWrites;
        if (m_onIoWrite) m_onIoWrite(address, value);
    }

public:
    std::function<void(uint32_t, uint8_t)> m_onIoWrite;
    std::function<uint8_t(uint32_t)> m_sa1Read;
    std::function<void(uint32_t, uint8_t)> m_sa1Write;
    std::function<uint8_t(uint32_t)> m_sa1CpuRead;
    std::function<void(uint32_t, uint8_t)> m_sa1CpuWrite;
    std::function<void(int, uint8_t)> m_onApuRead;
    std::function<void(int, uint8_t)> m_onApuWrite;
    std::function<uint8_t(uint32_t)> m_onIoRead;
};
