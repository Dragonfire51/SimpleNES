#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "zip.h"

// ROM container: reads a raw image or a .zip, drops the 512-byte copier header
// some dumps carry, and parses the internal SNES header so the shell can show
// what was loaded and name the save files after it.
class Cartridge {
public:
    // Coprocessors named by the cartridge header ($7FD6). Only the SA-1 has a
    // core behind it; the rest are detected so the frontend can say which chip
    // a game needs instead of showing a black screen.
    enum class Chip {
        None, Dsp1, Dsp2, Dsp3, Dsp4, SuperFx, Sa1, Cx4, SdD1, Spc7110, Obc1,
        St010, St011, St018, Srtc, Other
    };

    static const char* ChipName(Chip chip) {
        switch (chip) {
            case Chip::Dsp1: return "DSP-1";
            case Chip::Dsp2: return "DSP-2";
            case Chip::Dsp3: return "DSP-3";
            case Chip::Dsp4: return "DSP-4";
            case Chip::SuperFx: return "Super FX";
            case Chip::Sa1: return "SA-1";
            case Chip::Cx4: return "Cx4";
            case Chip::SdD1: return "S-DD1";
            case Chip::Spc7110: return "SPC7110";
            case Chip::Obc1: return "OBC1";
            case Chip::St010: return "ST010";
            case Chip::St011: return "ST011";
            case Chip::St018: return "ST018";
            case Chip::Srtc: return "S-RTC";
            case Chip::Other: return "unknown coprocessor";
            case Chip::None: break;
        }
        return "none";
    }

    static constexpr size_t kMaxFileBytes = 32u * 1024u * 1024u;
    static constexpr size_t kMaxSramBytes = 256u * 1024u;

    bool Load(const std::string& path, std::string* error) {
        Reset();
        std::vector<uint8_t> raw = ReadFile(path);
        if (raw.empty()) {
            SetError(error, "Could not read the file.");
            return false;
        }

        std::vector<uint8_t> image;
        if (zip::IsZip(raw)) {
            std::vector<zip::Entry> entries;
            zip::Entry entry;
            if (!zip::ReadCentralDirectory(raw, entries) || !zip::FindRomEntry(entries, entry) ||
                !zip::ExtractEntry(raw, entry, image) || image.empty()) {
                SetError(error, "The ZIP does not contain a readable ROM.");
                return false;
            }
            m_archiveEntry = entry.name;
        } else {
            image = std::move(raw);
        }

        if (image.size() % 1024 == 512) image.erase(image.begin(), image.begin() + 512);
        if (image.size() < 0x8000) {
            SetError(error, "ROM is too small to be a SNES image.");
            return false;
        }
        if (image.size() > kMaxFileBytes) {
            SetError(error, "ROM is too large.");
            return false;
        }

        m_rom = std::move(image);
        m_path = path;
        m_fileName = BaseName(path);
        m_stem = SanitizeStem(Stem(m_fileName));
        m_crc32 = Crc32(m_rom.data(), m_rom.size());
        ParseHeader();
        return true;
    }

    void Reset() {
        m_rom.clear();
        m_sram.clear();
        m_path.clear();
        m_fileName.clear();
        m_archiveEntry.clear();
        m_stem = "rom";
        m_title = "NO ROM";
        m_mapping = "Unknown";
        m_romSizeKb = 0;
        m_crc32 = 0;
        m_sramBytes = 0;
        m_chip = Chip::None;
        m_slowRom = false;
        m_pal = false;
    }

    bool IsLoaded() const { return !m_rom.empty(); }
    const std::vector<uint8_t>& Data() const { return m_rom; }
    const std::string& Path() const { return m_path; }
    const std::string& FileName() const { return m_fileName; }
    const std::string& Title() const { return m_title; }
    const std::string& Stem() const { return m_stem; }
    const std::string& Mapping() const { return m_mapping; }
    // True when the cart declares a slow ROM ($7FD5 bit 4 clear). Slow carts
    // stretch every ROM/SRAM bus access from 6 to 8 master clocks, which is
    // why snes9x retires fewer S-CPU instructions per frame than we do.
    bool IsSlowRom() const { return m_slowRom; }
    // Region byte $7FD9/$FFD9: 0 is Japan and 1 is the USA (both NTSC, 60 Hz);
    // 2 through 13 are the European and Australian carts, which run at 50 Hz.
    bool IsPal() const { return m_pal; }
    int RomSizeKb() const { return m_romSizeKb; }
    uint32_t Crc32Value() const { return m_crc32; }
    size_t SramBytes() const { return m_sramBytes; }
    std::vector<uint8_t>& Sram() { return m_sram; }
    const std::vector<uint8_t>& Sram() const { return m_sram; }
    bool HasSram() const { return m_sramBytes > 0; }
    bool HasSa1() const { return m_chip == Chip::Sa1; }
    Chip Coprocessor() const { return m_chip; }
    // True when the cartridge needs a chip this core does not carry.
    bool NeedsMissingChip() const { return m_chip != Chip::None && m_chip != Chip::Sa1; }

    std::string Describe() const {
        if (!IsLoaded()) return "NO ROM";
        char buffer[160];
        std::snprintf(buffer, sizeof(buffer), "%s (%d KB, %s)", m_title.c_str(), m_romSizeKb,
                      m_mapping.c_str());
        return buffer;
    }

private:
    std::vector<uint8_t> m_rom;
    std::vector<uint8_t> m_sram;
    std::string m_path;
    std::string m_fileName;
    std::string m_archiveEntry;
    std::string m_stem = "rom";
    std::string m_title = "NO ROM";
    std::string m_mapping = "Unknown";
    int m_romSizeKb = 0;
    uint32_t m_crc32 = 0;
    size_t m_sramBytes = 0;
    Chip m_chip = Chip::None;
    bool m_slowRom = false;
    bool m_pal = false;

    static void SetError(std::string* error, const char* text) {
        if (error) *error = text;
    }

    static std::vector<uint8_t> ReadFile(const std::string& path) {
        std::vector<uint8_t> data;
        std::FILE* file = std::fopen(path.c_str(), "rb");
        if (!file) return data;
        std::fseek(file, 0, SEEK_END);
        const long size = std::ftell(file);
        std::fseek(file, 0, SEEK_SET);
        if (size <= 0 || static_cast<size_t>(size) > kMaxFileBytes) {
            std::fclose(file);
            return data;
        }
        data.resize(static_cast<size_t>(size));
        if (std::fread(data.data(), 1, data.size(), file) != data.size()) data.clear();
        std::fclose(file);
        return data;
    }

    static std::string BaseName(const std::string& path) {
        const size_t slash = path.find_last_of("\\/");
        return slash == std::string::npos ? path : path.substr(slash + 1);
    }

    static std::string Stem(const std::string& name) {
        const size_t dot = name.find_last_of('.');
        return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
    }

    // Save files live next to the exe, so keep the name free of separators and
    // of characters Windows rejects.
    static std::string SanitizeStem(const std::string& name) {
        std::string out;
        for (char c : name) {
            const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                            c == '-' || c == '_';
            out.push_back(ok ? c : '_');
        }
        if (out.empty()) out = "rom";
        return out;
    }

    static uint32_t Crc32(const uint8_t* data, size_t size) {
        static uint32_t table[256];
        static bool ready = false;
        if (!ready) {
            for (uint32_t i = 0; i < 256; ++i) {
                uint32_t value = i;
                for (int bit = 0; bit < 8; ++bit) {
                    value = (value & 1) ? (value >> 1) ^ 0xEDB88320u : value >> 1;
                }
                table[i] = value;
            }
            ready = true;
        }
        uint32_t crc = 0xFFFFFFFFu;
        for (size_t i = 0; i < size; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
        return crc ^ 0xFFFFFFFFu;
    }

    int ScoreHeader(size_t base) const {
        if (base + 0x20 > m_rom.size()) return -100;
        const uint8_t mapMode = m_rom[base + 0x15];
        const uint8_t romSize = m_rom[base + 0x17];
        const uint8_t ramSize = m_rom[base + 0x18];
        const uint16_t complement = static_cast<uint16_t>(m_rom[base + 0x1C] | (m_rom[base + 0x1D] << 8));
        const uint16_t checksum = static_cast<uint16_t>(m_rom[base + 0x1E] | (m_rom[base + 0x1F] << 8));

        int score = 0;
        if (static_cast<uint16_t>(checksum + complement) == 0xFFFF) score += 4;
        if ((mapMode & 0x0F) <= 5) score += 2; else score -= 2;
        if (romSize <= 0x0D) score += 2; else score -= 2;
        if (ramSize <= 0x08) score += 1;

        int printable = 0;
        for (int i = 0; i < 21; ++i) {
            const uint8_t c = m_rom[base + static_cast<size_t>(i)];
            if (c == 0) break;
            if (c >= 0x20 && c < 0x7F) ++printable;
        }
        if (printable >= 8) score += 2;
        return score;
    }

    // $7FD5 (map mode) 0x23 and $7FD6 (cartridge type) 0x1A both mean SA-1.
    // 0x34/0x35 is the Cx4 of Mega Man X2/X3, which used to be taken for an
    // SA-1 cart here.
    static Chip ChipFromHeader(uint8_t mapMode, uint8_t type) {
        if (mapMode == 0x23 || type == 0x1A) return Chip::Sa1;
        switch (type) {
            case 0x13: case 0x14: case 0x15: return Chip::SuperFx;
            case 0x03: case 0x05: return Chip::Dsp1;
            case 0x06: return Chip::Dsp2;
            case 0x07: return Chip::Dsp3;
            case 0x0F: return Chip::Dsp4;
            case 0x34: case 0x35: return Chip::Cx4;
            case 0x43: case 0x45: return Chip::SdD1;
            case 0xF3: case 0xF5: case 0xF6: case 0xF9: return Chip::Spc7110;
            case 0x25: return Chip::Obc1;
            case 0xE3: case 0xE5: return Chip::St010;
            case 0xE4: return Chip::St011;
            case 0xF8: return Chip::St018;
            case 0x55: return Chip::Srtc;
            case 0x02: case 0x04: case 0x10: case 0x20: case 0x30:
            case 0x40: case 0x50: case 0x60: case 0x70: case 0x80:
            case 0x90: case 0xA0: case 0xB0: case 0x00: case 0x01:
                return Chip::None;
            default: break;
        }
        return Chip::Other;
    }

    void ParseHeader() {
        const size_t loRom = 0x7FC0;
        const size_t hiRom = 0xFFC0;
        const int loScore = ScoreHeader(loRom);
        const int hiScore = ScoreHeader(hiRom);
        const size_t base = hiScore > loScore ? hiRom : loRom;
        const bool hi = base == hiRom;

        const uint8_t mapMode = m_rom[base + 0x15];
        const uint8_t cartridgeType = m_rom[base + 0x16];
        m_chip = ChipFromHeader(mapMode, cartridgeType);
        // $7FD5 bit 4 selects fast ROM on real carts; FFMQ (0x20) is slow.
        m_slowRom = (mapMode & 0x10) == 0;
        m_mapping = hi ? "HiROM" : "LoROM";
        const uint8_t region = m_rom[base + 0x19];
        m_pal = region >= 2 && region <= 13;
        if (m_chip != Chip::None) m_mapping += std::string("+") + ChipName(m_chip);
        m_romSizeKb = static_cast<int>((m_rom.size() + 1023) / 1024);

        std::string title;
        for (int i = 0; i < 21; ++i) {
            const uint8_t c = m_rom[base + static_cast<size_t>(i)];
            if (c == 0) break;
            title.push_back(c >= 0x20 && c < 0x7F ? static_cast<char>(c) : ' ');
        }
        while (!title.empty() && title.back() == ' ') title.pop_back();
        while (!title.empty() && title.front() == ' ') title.erase(title.begin());
        m_title = title.empty() ? m_stem : title;

        const uint8_t ramSize = m_rom[base + 0x18];
        m_sramBytes = ramSize == 0 ? 0 : std::min<size_t>(kMaxSramBytes, size_t{1} << (ramSize + 10));
        // The header cannot express the SA-1's BW-RAM, which is 256 KiB on every
        // board; games and the RAM protection test use the whole range.
        if (m_mapping.find("SA-1") != std::string::npos || m_mapping.find("SA1") != std::string::npos)
            m_sramBytes = kMaxSramBytes;
        m_sram.assign(m_sramBytes, 0xFF);
    }
};
