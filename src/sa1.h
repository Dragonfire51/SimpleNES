#pragma once
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

#include "bus.h"
#include "cpu65816.h"

// Super Accelerator 1: a second 65816 with 2 KiB of I-RAM and a banked view
// of the cartridge ROM/BW-RAM. The S-CPU sees it through $2200-$23FF,
// $3000-$37FF, $6000-$7FFF, $40-$5F and the banked ROM areas.
class Sa1 {
public:
    static constexpr uint32_t kIramBytes = 0x800;
    static constexpr uint32_t kBwRamMax = 256u * 1024u;

    explicit Sa1(Bus& bus) : m_bus(bus) { Reset(); }

    void Configure(const uint8_t* rom, size_t romBytes, std::vector<uint8_t>* bwram) {
        m_rom = rom;
        m_romBytes = romBytes;
        m_bwram = bwram;
        Reset();
    }

    bool Configured() const { return m_rom && m_romBytes != 0; }
    const Cpu65816& Cpu() const { return m_cpu; }
    Cpu65816& Cpu() { return m_cpu; }
    const uint8_t* Iram() const { return m_iram; }
    bool ResetHeld() const { return m_sa1Resb; }
    bool Waiting() const { return m_sa1Rdyb; }

    void Reset() {
        std::memset(m_iram, 0, sizeof(m_iram));
        m_cpu.ResetAt(0);
        m_cpu.SetIrqLine(false);

        m_sa1Irq = false;
        m_sa1Rdyb = false;
        m_sa1Resb = true;
        m_sa1Nmi = false;
        m_smeg = 0;

        m_cpuIrqEn = false;
        m_chdmaIrqEn = false;
        m_cpuIrqCl = false;
        m_chdmaIrqCl = false;
        m_cpuIrqFl = false;
        m_chdmaIrqFl = false;

        m_crv = m_cnv = m_civ = 0;
        m_cpuIrq = false;
        m_cpuIvsw = false;
        m_cpuNvsw = false;
        m_cmeg = 0;

        m_sa1IrqEn = false;
        m_timerIrqEn = false;
        m_dmaIrqEn = false;
        m_sa1NmiEn = false;
        m_sa1IrqCl = false;
        m_timerIrqCl = false;
        m_dmaIrqCl = false;
        m_sa1NmiCl = false;
        m_sa1IrqFl = false;
        m_timerIrqFl = false;
        m_dmaIrqFl = false;
        m_sa1NmiFl = false;

        m_snv = m_siv = 0;
        m_hvselb = false;
        m_ven = false;
        m_hen = false;
        m_hcnt = m_vcnt = 0;
        m_hcounter = m_vcounter = 0;

        m_cbmode = m_dbmode = m_ebmode = m_fbmode = false;
        m_cb = 0;
        m_db = 1;
        m_eb = 2;
        m_fb = 3;
        m_sbm = 0;
        m_sw46 = false;
        m_cbm = 0;
        m_swen = false;
        m_cwen = false;
        m_bwp = 0x0f;
        m_siwp = 0;
        m_ciwp = 0;

        m_dmaen = false;
        m_dprio = false;
        m_cden = false;
        m_cdsel = false;
        m_dd = false;
        m_sd = 0;
        m_dmaLine = 0;
        m_chdend = false;
        m_dmasize = 0;
        m_dmacb = 0;
        m_dsa = m_dda = 0;
        m_dtc = 0;
        m_bwramDma = false;

        m_bbf = false;
        std::memset(m_brf, 0, sizeof(m_brf));
        m_acm = false;
        m_md = false;
        m_ma = m_mb = 0;
        m_mr = 0;
        m_overflow = false;
        m_hl = false;
        m_vb = 16;
        m_va = 0;
        m_vbit = 0;
        m_hcr = m_vcr = 0;
        m_sa1Mode = false;
    }

    void Run(int cycles) {
        if (cycles <= 0) return;
        if (m_sa1Resb || m_sa1Rdyb) {
            Tick(cycles);
            return;
        }
        while (cycles > 0) {
            UpdateSa1Irq();
            int used = 1;
            if (!m_cpu.Stopped()) used = Step();
            if (used <= 0) used = 1;
            Tick(used);
            cycles -= used;
        }
        UpdateSa1Irq();
    }

    // S-CPU view.
    uint8_t ReadCpu(uint32_t address) {
        const uint8_t bank = uint8_t(address >> 16);
        const uint16_t offset = uint16_t(address);
        if (bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF)) {
            if (offset >= 0x2200 && offset <= 0x23FF) return ReadIoCpu(address);
            if (offset >= 0x3000 && offset <= 0x37FF) return m_iram[(offset - 0x3000) & 0x7FF];
            if (offset >= 0x6000 && offset <= 0x7FFF) {
                return ReadBwramCpu(uint32_t(m_sbm) * 0x2000 + (offset & 0x1FFF));
            }
            if (offset >= 0x8000) {
                const uint32_t linear = ((address & 0x800000) >> 2) |
                                        ((address & 0x3F0000) >> 1) |
                                        (address & 0x007FFF);
                return RomReadCpu(linear, true);
            }
            return 0xFF;
        }
        if (bank >= 0x40 && bank <= 0x4F) {
            return ReadBwramCpu(uint32_t(bank - 0x40) * 0x10000 + offset);
        }
        if (bank >= 0xC0) return RomReadCpu(address, true);
        return 0xFF;
    }

    void WriteCpu(uint32_t address, uint8_t value) {
        const uint8_t bank = uint8_t(address >> 16);
        const uint16_t offset = uint16_t(address);
        if (bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF)) {
            if (offset >= 0x2200 && offset <= 0x23FF) { WriteIoCpu(address, value); return; }
            if (offset >= 0x3000 && offset <= 0x37FF) {
                const uint32_t i = (offset - 0x3000) & 0x7FF;
                if (m_siwp & (1u << ((i >> 8) & 7))) m_iram[i] = value;
                return;
            }
            if (offset >= 0x6000 && offset <= 0x7FFF) {
                WriteBwramCpu(uint32_t(m_sbm) * 0x2000 + (offset & 0x1FFF), value);
                return;
            }
            return;
        }
        if (bank >= 0x40 && bank <= 0x4F) {
            WriteBwramCpu(uint32_t(bank - 0x40) * 0x10000 + offset, value);
        }
    }

    // SA-1 CPU view. The bus calls these while Bus::m_sa1Mode is set.
    uint8_t ReadSa1(uint32_t address) {
        if (address == 0x00FFEA) return uint8_t(m_cnv);
        if (address == 0x00FFEB) return uint8_t(m_cnv >> 8);
        if (address == 0x00FFEE) return uint8_t(m_civ);
        if (address == 0x00FFEF) return uint8_t(m_civ >> 8);
        if (address == 0x00FFFA) return uint8_t(m_cnv);
        if (address == 0x00FFFB) return uint8_t(m_cnv >> 8);
        if (address == 0x00FFFE) return uint8_t(m_civ);
        if (address == 0x00FFFF) return uint8_t(m_civ >> 8);

        const uint8_t bank = uint8_t(address >> 16);
        const uint16_t offset = uint16_t(address);
        if (bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF)) {
            if (offset <= 0x07FF) return m_iram[offset];
            if (offset >= 0x2200 && offset <= 0x23FF) return ReadIoSa1(address);
            if (offset >= 0x3000 && offset <= 0x37FF) return m_iram[(offset - 0x3000) & 0x7FF];
            if (offset >= 0x6000 && offset <= 0x7FFF) return ReadBwramSa1(offset);
            if (offset >= 0x8000) return RomReadSa1(address);
            return 0xFF;
        }
        if (bank >= 0x40 && bank <= 0x5F) return ReadBwramDirect(BwramDirectAddress(address));
        if (bank >= 0x60 && bank <= 0x6F) return ReadBwramSa1(address);
        if (bank >= 0xC0) return RomReadSa1(address);
        return 0xFF;
    }

    void WriteSa1(uint32_t address, uint8_t value) {
        const uint8_t bank = uint8_t(address >> 16);
        const uint16_t offset = uint16_t(address);
        if (bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF)) {
            if (offset <= 0x07FF) {
                if (m_ciwp & (1u << ((offset >> 8) & 7))) m_iram[offset] = value;
                return;
            }
            if (offset >= 0x2200 && offset <= 0x23FF) { WriteIoSa1(address, value); return; }
            if (offset >= 0x3000 && offset <= 0x37FF) {
                const uint32_t i = (offset - 0x3000) & 0x7FF;
                if (m_ciwp & (1u << ((i >> 8) & 7))) m_iram[i] = value;
                return;
            }
            if (offset >= 0x6000 && offset <= 0x7FFF) { WriteBwramSa1(offset, value); return; }
            return;
        }
        if (bank >= 0x40 && bank <= 0x5F) {
            WriteBwramDirect(BwramDirectAddress(address), value);
            return;
        }
        if (bank >= 0x60 && bank <= 0x6F) { WriteBwramSa1(address, value); return; }
    }

    std::function<void(bool)> onCpuIrq;

private:
    Bus& m_bus;
    Cpu65816 m_cpu;
    uint8_t m_iram[kIramBytes] = {};
    const uint8_t* m_rom = nullptr;
    size_t m_romBytes = 0;
    std::vector<uint8_t>* m_bwram = nullptr;

    bool m_sa1Irq = false;
    bool m_sa1Rdyb = false;
    bool m_sa1Resb = true;
    bool m_sa1Nmi = false;
    uint8_t m_smeg = 0;

    bool m_cpuIrqEn = false;
    bool m_chdmaIrqEn = false;
    bool m_cpuIrqCl = false;
    bool m_chdmaIrqCl = false;
    bool m_cpuIrqFl = false;
    bool m_chdmaIrqFl = false;

    uint16_t m_crv = 0;
    uint16_t m_cnv = 0;
    uint16_t m_civ = 0;
    bool m_cpuIrq = false;
    bool m_cpuIvsw = false;
    bool m_cpuNvsw = false;
    uint8_t m_cmeg = 0;

    bool m_sa1IrqEn = false;
    bool m_timerIrqEn = false;
    bool m_dmaIrqEn = false;
    bool m_sa1NmiEn = false;
    bool m_sa1IrqCl = false;
    bool m_timerIrqCl = false;
    bool m_dmaIrqCl = false;
    bool m_sa1NmiCl = false;
    bool m_sa1IrqFl = false;
    bool m_timerIrqFl = false;
    bool m_dmaIrqFl = false;
    bool m_sa1NmiFl = false;

    uint16_t m_snv = 0;
    uint16_t m_siv = 0;
    bool m_hvselb = false;
    bool m_ven = false;
    bool m_hen = false;
    uint16_t m_hcnt = 0;
    uint16_t m_vcnt = 0;
    uint16_t m_hcounter = 0;
    uint16_t m_vcounter = 0;

    bool m_cbmode = false;
    bool m_dbmode = false;
    bool m_ebmode = false;
    bool m_fbmode = false;
    uint8_t m_cb = 0;
    uint8_t m_db = 1;
    uint8_t m_eb = 2;
    uint8_t m_fb = 3;
    uint8_t m_sbm = 0;
    bool m_sw46 = false;
    uint8_t m_cbm = 0;
    bool m_swen = false;
    bool m_cwen = false;
    uint8_t m_bwp = 0x0f;
    uint8_t m_siwp = 0;
    uint8_t m_ciwp = 0;

    bool m_dmaen = false;
    bool m_dprio = false;
    bool m_cden = false;
    bool m_cdsel = false;
    bool m_dd = false;
    uint8_t m_sd = 0;
    uint8_t m_dmaLine = 0;
    bool m_chdend = false;
    uint8_t m_dmasize = 0;
    uint8_t m_dmacb = 0;
    uint32_t m_dsa = 0;
    uint32_t m_dda = 0;
    uint16_t m_dtc = 0;
    bool m_bwramDma = false;

    bool m_bbf = false;
    uint8_t m_brf[16] = {};
    bool m_acm = false;
    bool m_md = false;
    uint16_t m_ma = 0;
    uint16_t m_mb = 0;
    uint64_t m_mr = 0;
    bool m_overflow = false;
    bool m_hl = false;
    uint8_t m_vb = 16;
    uint32_t m_va = 0;
    uint8_t m_vbit = 0;
    uint16_t m_hcr = 0;
    uint16_t m_vcr = 0;
    bool m_sa1Mode = false;

    size_t BwramSize() const { return m_bwram ? m_bwram->size() : 0; }

    uint8_t ReadBwramRaw(uint32_t address) const {
        if (!m_bwram || m_bwram->empty()) return 0xFF;
        return (*m_bwram)[address % m_bwram->size()];
    }

    void WriteBwramRaw(uint32_t address, uint8_t value) {
        if (!m_bwram || m_bwram->empty()) return;
        (*m_bwram)[address % m_bwram->size()] = value;
    }

    uint8_t ReadBwramCpu(uint32_t address) {
        if (m_bwramDma) return DmaCC1Read(address);
        return ReadBwramRaw(address);
    }

    // The BWPA window blocks writes only while both CPUs have their BW-RAM write
    // enable off: with either enable set the area stops protecting (SA-1 RAM
    // protection test, TEST ID 0-3 and 64-79).
    bool BwramWriteProtected(uint32_t address) const {
        return !m_swen && !m_cwen && address < (0x100u << m_bwp);
    }

    void WriteBwramCpu(uint32_t address, uint8_t value) {
        if (BwramWriteProtected(address & 0x3FFFF)) return;
        WriteBwramRaw(address, value);
    }

    // Banks $40-$5F of the SA-1 address BW-RAM directly; only the $6000-$7FFF
    // window goes through the CB bank register.
    static uint32_t BwramDirectAddress(uint32_t address) {
        return (uint32_t(uint8_t(address >> 16)) - 0x40) * 0x10000 + uint16_t(address);
    }

    // The SA-1's $40-$5F window is 2 MiB wide and the BW-RAM repeats inside it.
    uint8_t ReadBwramDirect(uint32_t address) const {
        if (!m_bwram || m_bwram->empty()) return 0xFF;
        return (*m_bwram)[address % m_bwram->size()];
    }

    void WriteBwramDirect(uint32_t address, uint8_t value) {
        if (!m_bwram || m_bwram->empty()) return;
        address %= m_bwram->size();
        if (BwramWriteProtected(address)) return;
        (*m_bwram)[address] = value;
    }

    uint8_t ReadBwramSa1(uint32_t address) {
        if (m_sw46) {
            return ReadBitmap(uint32_t(m_cbm) * 0x2000 + (address & 0x1FFF));
        }
        return ReadBwramRaw(uint32_t(m_cbm & 0x1F) * 0x2000 + (address & 0x1FFF));
    }

    void WriteBwramSa1(uint32_t address, uint8_t value) {
        if (m_sw46) {
            WriteBitmap(uint32_t(m_cbm) * 0x2000 + (address & 0x1FFF), value);
            return;
        }
        const uint32_t target = uint32_t(m_cbm & 0x1F) * 0x2000 + (address & 0x1FFF);
        if (BwramWriteProtected(target)) return;
        WriteBwramRaw(target, value);
    }

    uint8_t ReadBitmap(uint32_t address) {
        if (!m_bbf) {
            const uint32_t shift = address & 1;
            return uint8_t((ReadBwramRaw(address >> 1) >> (shift * 4)) & 0x0F);
        }
        const uint32_t shift = address & 3;
        return uint8_t((ReadBwramRaw(address >> 2) >> (shift * 2)) & 0x03);
    }

    void WriteBitmap(uint32_t address, uint8_t value) {
        if (!m_bbf) {
            const uint32_t shift = address & 1;
            uint8_t data = ReadBwramRaw(address >> 1);
            data = uint8_t((data & 0xF0) | ((value & 0x0F) << 0));
            if (shift) data = uint8_t((data & 0x0F) | ((value & 0x0F) << 4));
            WriteBwramRaw(address >> 1, data);
            return;
        }
        const uint32_t shift = address & 3;
        uint8_t data = ReadBwramRaw(address >> 2);
        const uint8_t mask = uint8_t(0x03 << (shift * 2));
        data = uint8_t((data & ~mask) | ((value & 0x03) << (shift * 2)));
        WriteBwramRaw(address >> 2, data);
    }

    uint8_t RomByte(uint32_t offset) const {
        if (!m_rom || m_romBytes == 0) return 0xFF;
        return m_rom[offset % m_romBytes];
    }

    uint8_t RomReadCpu(uint32_t address, bool allowVector) {
        if (allowVector && (address & 0xFFFFE0) == 0x007FE0) {
            if (address == 0x007FEA && m_cpuNvsw) return uint8_t(m_snv);
            if (address == 0x007FEB && m_cpuNvsw) return uint8_t(m_snv >> 8);
            if (address == 0x007FEE && m_cpuIvsw) return uint8_t(m_siv);
            if (address == 0x007FEF && m_cpuIvsw) return uint8_t(m_siv >> 8);
        }
        const bool lo = address < 0x400000;
        uint32_t a = address & 0x3FFFFF;
        if (a < 0x100000) {
            if (lo && !m_cbmode) return RomByte(a);
            return RomByte((uint32_t(m_cb) << 20) | (a & 0x0FFFFF));
        }
        if (a < 0x200000) {
            if (lo && !m_dbmode) return RomByte(a);
            return RomByte((uint32_t(m_db) << 20) | (a & 0x0FFFFF));
        }
        if (a < 0x300000) {
            if (lo && !m_ebmode) return RomByte(a);
            return RomByte((uint32_t(m_eb) << 20) | (a & 0x0FFFFF));
        }
        if (a < 0x400000) {
            if (lo && !m_fbmode) return RomByte(a);
            return RomByte((uint32_t(m_fb) << 20) | (a & 0x0FFFFF));
        }
        return 0xFF;
    }

    uint8_t RomReadSa1(uint32_t address) {
        if ((address & 0x408000) == 0x008000) {
            address = ((address & 0x800000) >> 2) |
                      ((address & 0x3F0000) >> 1) |
                      (address & 0x007FFF);
        }
        return RomReadCpu(address, false);
    }

    uint8_t ReadIoCpu(uint32_t address) {
        switch (0x2200 | (address & 0x1FF)) {
            case 0x2300:
                return uint8_t((m_cpuIrqFl ? 0x80 : 0) | (m_cpuIvsw ? 0x40 : 0) |
                               (m_chdmaIrqFl ? 0x20 : 0) | (m_cpuNvsw ? 0x10 : 0) | (m_cmeg & 0x0F));
            case 0x2302: case 0x2303: case 0x2304: case 0x2305:
            case 0x2306: case 0x2307: case 0x2308: case 0x2309:
            case 0x230A: case 0x230B: case 0x230C: case 0x230D:
                return ReadIoSa1(address);
            case 0x230E:
                return 0x23;
            default:
                return 0xFF;
        }
    }

    uint8_t ReadIoSa1(uint32_t address) {
        switch (0x2200 | (address & 0x1FF)) {
            case 0x2301:
                return uint8_t((m_sa1IrqFl ? 0x80 : 0) | (m_timerIrqFl ? 0x40 : 0) |
                               (m_dmaIrqFl ? 0x20 : 0) | (m_sa1NmiFl ? 0x10 : 0) | (m_smeg & 0x0F));
            case 0x2302:
                m_hcr = m_hcounter >> 2;
                m_vcr = m_vcounter;
                return uint8_t(m_hcr);
            case 0x2303: return uint8_t(m_hcr >> 8);
            case 0x2304: return uint8_t(m_vcr);
            case 0x2305: return uint8_t(m_vcr >> 8);
            case 0x2306: return uint8_t(m_mr);
            case 0x2307: return uint8_t(m_mr >> 8);
            case 0x2308: return uint8_t(m_mr >> 16);
            case 0x2309: return uint8_t(m_mr >> 24);
            case 0x230A: return uint8_t(m_mr >> 32);
            case 0x230B: return uint8_t(m_overflow ? 0x80 : 0);
            case 0x230C: {
                const uint32_t data = ReadVbr(m_va) | (uint32_t(ReadVbr(m_va + 1)) << 8) |
                                      (uint32_t(ReadVbr(m_va + 2)) << 16);
                return uint8_t((data >> m_vbit) & 0xFF);
            }
            case 0x230D: {
                const uint32_t data = ReadVbr(m_va) | (uint32_t(ReadVbr(m_va + 1)) << 8) |
                                      (uint32_t(ReadVbr(m_va + 2)) << 16);
                if (m_hl) {
                    m_vbit = uint8_t(m_vbit + m_vb);
                    m_va += (m_vbit >> 3);
                    m_vbit &= 7;
                }
                return uint8_t((data >> (m_vbit + 8)) & 0xFF);
            }
            default:
                return 0xFF;
        }
    }

    uint8_t ReadVbr(uint32_t address) {
        const uint8_t bank = uint8_t(address >> 16);
        const uint16_t offset = uint16_t(address);
        if (bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF)) {
            if (offset <= 0x07FF) return m_iram[offset];
            if (offset >= 0x3000 && offset <= 0x37FF) return m_iram[(offset - 0x3000) & 0x7FF];
            if (offset >= 0x6000 && offset <= 0x7FFF) return ReadBwramRaw(offset);
            if (offset >= 0x8000) return RomReadSa1(address);
        }
        if (bank >= 0x40 && bank <= 0x6F) return ReadBwramRaw(address);
        if (bank >= 0xC0) return RomReadSa1(address);
        return 0xFF;
    }

    void WriteIoCpu(uint32_t address, uint8_t value) {
        switch (0x2200 | (address & 0x1FF)) {
            case 0x2200:
                if (m_sa1Resb && !(value & 0x20)) {
                    m_cpu.ResetAt(m_crv);
                    m_ciwp = 0;
                }
                m_sa1Irq = (value & 0x80) != 0;
                m_sa1Rdyb = (value & 0x40) != 0;
                m_sa1Resb = (value & 0x20) != 0;
                m_sa1Nmi = (value & 0x10) != 0;
                m_smeg = value & 0x0F;
                if (m_sa1Irq) m_sa1IrqFl = true;
                if (m_sa1Nmi) {
                    m_sa1NmiFl = true;
                    m_cpu.TriggerNmi();
                }
                UpdateSa1Irq();
                return;
            case 0x2201:
                if (!m_cpuIrqEn && (value & 0x80) && m_cpuIrqFl) NotifyCpuIrq(true);
                if (!m_chdmaIrqEn && (value & 0x20) && m_chdmaIrqFl) NotifyCpuIrq(true);
                m_cpuIrqEn = (value & 0x80) != 0;
                m_chdmaIrqEn = (value & 0x20) != 0;
                return;
            case 0x2202:
                m_cpuIrqCl = (value & 0x80) != 0;
                m_chdmaIrqCl = (value & 0x20) != 0;
                if (m_cpuIrqCl) m_cpuIrqFl = false;
                if (m_chdmaIrqCl) m_chdmaIrqFl = false;
                if (!m_cpuIrqFl && !m_chdmaIrqFl) NotifyCpuIrq(false);
                return;
            case 0x2203: m_crv = uint16_t((m_crv & 0xFF00) | value); return;
            case 0x2204: m_crv = uint16_t((value << 8) | (m_crv & 0x00FF)); return;
            case 0x2205: m_cnv = uint16_t((m_cnv & 0xFF00) | value); return;
            case 0x2206: m_cnv = uint16_t((value << 8) | (m_cnv & 0x00FF)); return;
            case 0x2207: m_civ = uint16_t((m_civ & 0xFF00) | value); return;
            case 0x2208: m_civ = uint16_t((value << 8) | (m_civ & 0x00FF)); return;
            case 0x2224: m_sbm = value & 0x1F; return;
            case 0x2226: m_swen = (value & 0x80) != 0; return;
            case 0x2228: m_bwp = value & 0x0F; return;
            case 0x2229: m_siwp = value; return;
            case 0x2231: case 0x2232: case 0x2233: case 0x2234:
            case 0x2235: case 0x2236: case 0x2237:
                WriteIOShared(address, value);
                return;
            case 0x223F: case 0x2240: case 0x2241: case 0x2242:
            case 0x2243: case 0x2244: case 0x2245: case 0x2246:
            case 0x2247: case 0x2248: case 0x2249: case 0x224A:
            case 0x224B: case 0x224C: case 0x224D: case 0x224E:
            case 0x224F:
            case 0x2250: case 0x2251: case 0x2252: case 0x2253:
            case 0x2254:
            case 0x2258: case 0x2259: case 0x225A: case 0x225B:
                WriteIoSa1(address, value);
                return;
            default:
                return;
        }
    }

    void WriteIoSa1(uint32_t address, uint8_t value) {
        switch (0x2200 | (address & 0x1FF)) {
            case 0x2209:
                m_cpuIrq = (value & 0x80) != 0;
                m_cpuIvsw = (value & 0x40) != 0;
                m_cpuNvsw = (value & 0x10) != 0;
                m_cmeg = value & 0x0F;
                if (m_cpuIrq) {
                    m_cpuIrqFl = true;
                    if (m_cpuIrqEn) NotifyCpuIrq(true);
                }
                return;
            case 0x220A:
                if (!m_sa1IrqEn && (value & 0x80) && m_sa1IrqFl) m_sa1IrqCl = false;
                if (!m_timerIrqEn && (value & 0x40) && m_timerIrqFl) m_timerIrqCl = false;
                if (!m_dmaIrqEn && (value & 0x20) && m_dmaIrqFl) m_dmaIrqCl = false;
                if (!m_sa1NmiEn && (value & 0x10) && m_sa1NmiFl) m_sa1NmiCl = false;
                m_sa1IrqEn = (value & 0x80) != 0;
                m_timerIrqEn = (value & 0x40) != 0;
                m_dmaIrqEn = (value & 0x20) != 0;
                m_sa1NmiEn = (value & 0x10) != 0;
                UpdateSa1Irq();
                return;
            case 0x220B:
                m_sa1IrqCl = (value & 0x80) != 0;
                m_timerIrqCl = (value & 0x40) != 0;
                m_dmaIrqCl = (value & 0x20) != 0;
                m_sa1NmiCl = (value & 0x10) != 0;
                if (m_sa1IrqCl) m_sa1IrqFl = false;
                if (m_timerIrqCl) m_timerIrqFl = false;
                if (m_dmaIrqCl) m_dmaIrqFl = false;
                if (m_sa1NmiCl) m_sa1NmiFl = false;
                UpdateSa1Irq();
                return;
            case 0x220C: m_snv = uint16_t((m_snv & 0xFF00) | value); return;
            case 0x220D: m_snv = uint16_t((value << 8) | (m_snv & 0x00FF)); return;
            case 0x220E: m_siv = uint16_t((m_siv & 0xFF00) | value); return;
            case 0x220F: m_siv = uint16_t((value << 8) | (m_siv & 0x00FF)); return;
            case 0x2210:
                m_hvselb = (value & 0x80) != 0;
                m_ven = (value & 0x02) != 0;
                m_hen = (value & 0x01) != 0;
                return;
            case 0x2211: m_hcounter = m_vcounter = 0; return;
            case 0x2212: m_hcnt = uint16_t((m_hcnt & 0xFF00) | value); return;
            case 0x2213: m_hcnt = uint16_t((value << 8) | (m_hcnt & 0x00FF)); return;
            case 0x2214: m_vcnt = uint16_t((m_vcnt & 0xFF00) | value); return;
            case 0x2215: m_vcnt = uint16_t((value << 8) | (m_vcnt & 0x00FF)); return;
            case 0x2220: m_cbmode = (value & 0x80) != 0; m_cb = value & 0x07; return;
            case 0x2221: m_dbmode = (value & 0x80) != 0; m_db = value & 0x07; return;
            case 0x2222: m_ebmode = (value & 0x80) != 0; m_eb = value & 0x07; return;
            case 0x2223: m_fbmode = (value & 0x80) != 0; m_fb = value & 0x07; return;
            case 0x2225: m_sw46 = (value & 0x80) != 0; m_cbm = value & 0x7F; return;
            case 0x2227: m_cwen = (value & 0x80) != 0; return;
            case 0x222A: m_ciwp = value; return;
            case 0x2230:
                m_dmaen = (value & 0x80) != 0;
                m_dprio = (value & 0x40) != 0;
                m_cden = (value & 0x20) != 0;
                m_cdsel = (value & 0x10) != 0;
                m_dd = (value & 0x04) != 0;
                m_sd = value & 0x03;
                if (!m_dmaen) m_dmaLine = 0;
                return;
            case 0x2231: case 0x2232: case 0x2233: case 0x2234:
            case 0x2235: case 0x2236: case 0x2237:
                WriteIOShared(address, value);
                return;
            case 0x2238: m_dtc = uint16_t((m_dtc & 0xFF00) | value); return;
            case 0x2239: m_dtc = uint16_t((value << 8) | (m_dtc & 0x00FF)); return;
            case 0x223F: m_bbf = (value & 0x80) != 0; return;
            case 0x2240: case 0x2241: case 0x2242: case 0x2243:
            case 0x2244: case 0x2245: case 0x2246: case 0x2247:
            case 0x2248: case 0x2249: case 0x224A: case 0x224B:
            case 0x224C: case 0x224D: case 0x224E: case 0x224F: {
                const uint16_t port = uint16_t(0x2200 | (address & 0x1FF));
                m_brf[port - 0x2240] = value;
                if ((port == 0x2247 || port == 0x224F) && m_dmaen && m_cden && !m_cdsel) {
                    DmaCC2();
                }
                return;
            }
            case 0x2250:
                m_acm = (value & 0x02) != 0;
                m_md = (value & 0x01) != 0;
                if (m_acm) m_mr = 0;
                return;
            case 0x2251: m_ma = uint16_t((m_ma & 0xFF00) | value); return;
            case 0x2252: m_ma = uint16_t((value << 8) | (m_ma & 0x00FF)); return;
            case 0x2253: m_mb = uint16_t((m_mb & 0xFF00) | value); return;
            case 0x2254: {
                m_mb = uint16_t((value << 8) | (m_mb & 0x00FF));
                if (!m_acm) {
                    if (!m_md) {
                        m_mr = uint32_t(int32_t(int16_t(m_ma)) * int32_t(int16_t(m_mb)));
                        m_mb = 0;
                    } else {
                        if (m_mb == 0) {
                            m_mr = 0;
                        } else {
                            const int16_t dividend = int16_t(m_ma);
                            const uint16_t divisor = m_mb;
                            const int64_t ext = int64_t(dividend) + int64_t(divisor) * 65536;
                            const uint16_t remainder = uint16_t(ext % divisor);
                            const uint16_t quotient = uint16_t(ext / divisor - 65536);
                            m_mr = (uint64_t(remainder) << 16) | quotient;
                        }
                        m_ma = 0;
                        m_mb = 0;
                    }
                } else {
                    m_mr += uint64_t(int32_t(int16_t(m_ma)) * int32_t(int16_t(m_mb)));
                    m_overflow = (m_mr >> 40) != 0;
                    m_mr &= 0xFFFFFFFFFFULL;
                    m_mb = 0;
                }
                return;
            }
            case 0x2258:
                m_hl = (value & 0x80) != 0;
                m_vb = value & 0x0F;
                if (m_vb == 0) m_vb = 16;
                if (!m_hl) {
                    m_vbit = uint8_t(m_vbit + m_vb);
                    m_va += (m_vbit >> 3);
                    m_vbit &= 7;
                }
                return;
            case 0x2259: m_va = (m_va & 0xFFFF00) | value; return;
            case 0x225A: m_va = (m_va & 0xFF00FF) | (uint32_t(value) << 8); return;
            case 0x225B: m_va = (m_va & 0x00FFFF) | (uint32_t(value) << 16); m_vbit = 0; return;
            default:
                return;
        }
    }

    void WriteIOShared(uint32_t address, uint8_t value) {
        switch (0x2200 | (address & 0x1FF)) {
            case 0x2231:
                m_chdend = (value & 0x80) != 0;
                m_dmasize = (value >> 2) & 0x07;
                m_dmacb = value & 0x03;
                if (m_chdend) m_bwramDma = false;
                if (m_dmasize > 5) m_dmasize = 5;
                if (m_dmacb > 2) m_dmacb = 2;
                return;
            case 0x2232: m_dsa = (m_dsa & 0xFFFF00) | value; return;
            case 0x2233: m_dsa = (m_dsa & 0xFF00FF) | (uint32_t(value) << 8); return;
            case 0x2234: m_dsa = (m_dsa & 0x00FFFF) | (uint32_t(value) << 16); return;
            case 0x2235: m_dda = (m_dda & 0xFFFF00) | value; return;
            case 0x2236:
                m_dda = (m_dda & 0xFF00FF) | (uint32_t(value) << 8);
                if (m_dmaen) {
                    if (!m_cden && !m_dd) DmaNormal();
                    else if (m_cden && m_cdsel) DmaCC1();
                }
                return;
            case 0x2237:
                m_dda = (m_dda & 0x00FFFF) | (uint32_t(value) << 16);
                if (m_dmaen && !m_cden && m_dd) DmaNormal();
                return;
            default:
                return;
        }
    }

    void NotifyCpuIrq(bool line) {
        if (onCpuIrq) onCpuIrq(line);
    }

    void UpdateSa1Irq() {
        const bool line = (m_sa1IrqFl && m_sa1IrqEn) ||
                          (m_timerIrqFl && m_timerIrqEn) ||
                          (m_dmaIrqFl && m_dmaIrqEn);
        m_cpu.SetIrqLine(line);
    }

    void TriggerTimerIrq() {
        m_timerIrqFl = true;
        if (m_timerIrqEn) m_timerIrqCl = false;
    }

    void Tick(int cycles) {
        if (cycles <= 0) return;
        if (!m_hvselb) {
            m_hcounter = uint16_t(m_hcounter + cycles * 2);
            if (m_hcounter >= 1364) {
                m_hcounter = uint16_t(m_hcounter - 1364);
                if (++m_vcounter >= 262) m_vcounter = 0;
            }
        } else {
            m_hcounter = uint16_t(m_hcounter + cycles * 2);
            m_vcounter = uint16_t(m_vcounter + (m_hcounter >> 11));
            m_hcounter &= 0x07FF;
            m_vcounter &= 0x01FF;
        }
        switch ((m_hen ? 1 : 0) | (m_ven ? 2 : 0)) {
            case 0: break;
            case 1: if (m_hcounter == (m_hcnt << 2)) TriggerTimerIrq(); break;
            case 2: if (m_vcounter == m_vcnt && m_hcounter == 0) TriggerTimerIrq(); break;
            case 3:
                if (m_vcounter == m_vcnt && m_hcounter == (m_hcnt << 2)) TriggerTimerIrq();
                break;
            default: break;
        }
    }

    int Step() {
        m_bus.SetSa1Mode(true);
        const int used = m_cpu.Step(m_bus);
        m_bus.SetSa1Mode(false);
        return used;
    }

    void DmaNormal() {
        uint32_t count = m_dtc;
        if (count == 0) count = 0x10000;
        for (uint32_t i = 0; i < count; ++i) {
            uint8_t data = 0xFF;
            const uint32_t source = m_dsa++;
            const uint32_t target = m_dda++;
            switch (m_sd) {
                case 0: data = RomReadSa1(source); break;
                case 1: data = ReadBwramRaw(source); break;
                case 2: data = m_iram[source & 0x7FF]; break;
                default: break;
            }
            if (!m_dd) m_iram[target & 0x7FF] = data;
            else WriteBwramRaw(target, data);
        }
        m_dmaIrqFl = true;
        if (m_dmaIrqEn) m_dmaIrqCl = false;
        UpdateSa1Irq();
    }

    void DmaCC1() {
        m_bwramDma = true;
        m_chdmaIrqFl = true;
        if (m_chdmaIrqEn) {
            m_chdmaIrqCl = false;
            NotifyCpuIrq(true);
        }
    }

    uint8_t DmaCC1Read(uint32_t addr) {
        const uint32_t charmask = (1u << (6 - m_dmacb)) - 1;
        if ((addr & charmask) == 0) {
            const uint32_t bpp = 2u << (2 - m_dmacb);
            const uint32_t bpl = (8u << m_dmasize) >> m_dmacb;
            const uint32_t bwmask = BwramSize() ? uint32_t(BwramSize() - 1) : 0xFFFF;
            const uint32_t tile = ((addr - m_dsa) & bwmask) >> (6 - m_dmacb);
            const uint32_t ty = tile >> m_dmasize;
            const uint32_t tx = tile & ((1u << m_dmasize) - 1);
            uint32_t bwaddr = m_dsa + ty * 8 * bpl + tx * bpp;
            for (uint32_t y = 0; y < 8; ++y) {
                uint64_t data = 0;
                for (uint32_t byte = 0; byte < bpp; ++byte) {
                    data |= uint64_t(ReadBwramRaw((bwaddr + byte) & bwmask)) << (byte * 8);
                }
                bwaddr += bpl;
                uint8_t out[8] = {};
                for (uint32_t x = 0; x < 8; ++x) {
                    out[0] = uint8_t(out[0] | (((data & 1) ? 1 : 0) << (7 - x)));
                    data >>= 1;
                    out[1] = uint8_t(out[1] | (((data & 1) ? 1 : 0) << (7 - x)));
                    data >>= 1;
                    if (m_dmacb == 2) continue;
                    out[2] = uint8_t(out[2] | (((data & 1) ? 1 : 0) << (7 - x)));
                    data >>= 1;
                    out[3] = uint8_t(out[3] | (((data & 1) ? 1 : 0) << (7 - x)));
                    data >>= 1;
                    if (m_dmacb == 1) continue;
                    out[4] = uint8_t(out[4] | (((data & 1) ? 1 : 0) << (7 - x)));
                    data >>= 1;
                    out[5] = uint8_t(out[5] | (((data & 1) ? 1 : 0) << (7 - x)));
                    data >>= 1;
                    out[6] = uint8_t(out[6] | (((data & 1) ? 1 : 0) << (7 - x)));
                    data >>= 1;
                    out[7] = uint8_t(out[7] | (((data & 1) ? 1 : 0) << (7 - x)));
                    data >>= 1;
                }
                for (uint32_t byte = 0; byte < bpp; ++byte) {
                    const uint32_t p = m_dda + (y << 1) + ((byte & 6) << 3) + (byte & 1);
                    m_iram[p & 0x07FF] = out[byte];
                }
            }
        }
        return m_iram[(m_dda + (addr & charmask)) & 0x07FF];
    }

    void DmaCC2() {
        const uint8_t* brf = &m_brf[(m_dmaLine & 1) << 3];
        const uint32_t bpp = 2u << (2 - m_dmacb);
        uint32_t addr = m_dda & 0x07FF;
        addr &= ~((1u << (7 - m_dmacb)) - 1);
        addr += (m_dmaLine & 8) * bpp;
        addr += (m_dmaLine & 7) * 2;
        for (uint32_t byte = 0; byte < bpp; ++byte) {
            uint8_t output = 0;
            for (uint32_t bit = 0; bit < 8; ++bit) {
                output = uint8_t(output | (((brf[bit] >> byte) & 1) << (7 - bit)));
            }
            m_iram[addr + ((byte & 6) << 3) + (byte & 1)] = output;
        }
        m_dmaLine = uint8_t((m_dmaLine + 1) & 15);
    }
};
