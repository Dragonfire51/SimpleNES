#pragma once
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "cartridge.h"
#include "snes_core.h"

// Savestate files: a small header that ties the file to one ROM, then SRAM and
// the machine state (WRAM, the 65816 registers and the whole APU). Version 1
// files (payload: frame counter and SRAM only) still load; everything written
// now is version 3, and a state from another version is refused outright
// instead of being half-loaded.
class SaveState {
public:
    static constexpr uint32_t kMagic = 0x53534E53u;  // 'SNSS'
    static constexpr uint32_t kVersion = 3;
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

        std::vector<uint8_t> state;
        core.SerializeState(state);

        bool ok = std::fwrite(&header, sizeof(header), 1, file) == 1;
        if (ok && !rom.Sram().empty()) {
            ok = std::fwrite(rom.Sram().data(), 1, rom.Sram().size(), file) == rom.Sram().size();
        }
        if (ok) ok = std::fwrite(state.data(), 1, state.size(), file) == state.size();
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
        if (header.version != kVersion && header.version != 1) {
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

        std::vector<uint8_t> state;
        if (header.version >= 2) {
            const long position = std::ftell(file);
            std::fseek(file, 0, SEEK_END);
            const long end = std::ftell(file);
            std::fseek(file, position, SEEK_SET);
            if (end > position) {
                state.resize(size_t(end - position));
                if (std::fread(state.data(), 1, state.size(), file) != state.size()) {
                    std::fclose(file);
                    SetError(error, "State file is truncated.");
                    return false;
                }
            }
        }
        std::fclose(file);

        if (!sram.empty()) rom.Sram() = std::move(sram);
        core.SetFrameCounter(header.frameCounter);
        if (!state.empty() && !core.DeserializeState(state.data(), state.size())) {
            SetError(error, "State payload is not valid.");
            return false;
        }
        return true;
    }

private:
    static void SetError(std::string* error, const char* text) {
        if (error) *error = text;
    }
};
