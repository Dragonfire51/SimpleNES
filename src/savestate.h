#pragma once
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "cartridge.h"
#include "snes_core.h"

// Savestate files: a small header that ties the file to one ROM plus the core
// state. The core has no CPU yet, so the payload is the frame counter and SRAM;
// the format is versioned so new fields can be appended later.
class SaveState {
public:
    static constexpr uint32_t kMagic = 0x53534E53u;  // 'SNSS'
    static constexpr uint32_t kVersion = 1;
    static constexpr int kSlotCount = 10;

    struct Header {
        uint32_t magic = kMagic;
        uint32_t version = kVersion;
        uint32_t romCrc = 0;
        uint32_t frameCounter = 0;
        uint32_t sramBytes = 0;
        char title[24] = {};
    };

    static bool Save(const std::string& path, const SnesCore& core, const Cartridge& rom,
                     std::string* error) {
        Header header;
        header.romCrc = rom.Crc32Value();
        header.frameCounter = core.GetFrameCounter();
        header.sramBytes = static_cast<uint32_t>(rom.Sram().size());
        std::snprintf(header.title, sizeof(header.title), "%s", rom.Title().c_str());

        const std::string tempPath = path + ".tmp";
        std::FILE* file = std::fopen(tempPath.c_str(), "wb");
        if (!file) {
            SetError(error, "Could not create the state file.");
            return false;
        }

        bool ok = std::fwrite(&header, sizeof(header), 1, file) == 1;
        if (ok && !rom.Sram().empty()) {
            ok = std::fwrite(rom.Sram().data(), 1, rom.Sram().size(), file) == rom.Sram().size();
        }
        std::fclose(file);

        if (!ok) {
            std::remove(tempPath.c_str());
            SetError(error, "Could not write the state file.");
            return false;
        }
        // Rename last so a failed save never truncates a good state.
        if (!MoveFileExA(tempPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            std::remove(tempPath.c_str());
            SetError(error, "Could not replace the state file.");
            return false;
        }
        return true;
    }

    static bool Load(const std::string& path, SnesCore& core, Cartridge& rom, std::string* error) {
        std::FILE* file = std::fopen(path.c_str(), "rb");
        if (!file) {
            SetError(error, "State file not found.");
            return false;
        }

        Header header;
        if (std::fread(&header, sizeof(header), 1, file) != 1 || header.magic != kMagic) {
            std::fclose(file);
            SetError(error, "Not a SimpleSNES state file.");
            return false;
        }
        if (header.version != kVersion) {
            std::fclose(file);
            SetError(error, "Unsupported state version.");
            return false;
        }
        if (rom.IsLoaded() && header.romCrc != rom.Crc32Value()) {
            std::fclose(file);
            SetError(error, "State belongs to a different ROM.");
            return false;
        }

        std::vector<uint8_t> sram(header.sramBytes);
        if (!sram.empty() && std::fread(sram.data(), 1, sram.size(), file) != sram.size()) {
            std::fclose(file);
            SetError(error, "State file is truncated.");
            return false;
        }
        std::fclose(file);

        if (!sram.empty()) rom.Sram() = std::move(sram);
        core.SetFrameCounter(header.frameCounter);
        return true;
    }

private:
    static void SetError(std::string* error, const char* text) {
        if (error) *error = text;
    }
};
