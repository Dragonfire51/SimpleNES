#pragma once
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

// SNES pad buttons in the order Nintendo documents them; also the row order of
// the Input dialogs.
enum JoypadButton {
    JB_B = 0,
    JB_Y,
    JB_SELECT,
    JB_START,
    JB_UP,
    JB_DOWN,
    JB_LEFT,
    JB_RIGHT,
    JB_A,
    JB_X,
    JB_L,
    JB_R,
    JB_COUNT,
};

// Everything the shell persists lives here: audio options and the keyboard
// bindings of both pads. Saved as simple_snes.ini next to the executable.
class Config {
public:
    static constexpr int kSampleRates[] = {8000, 11025, 16000, 22050, 32000, 44100, 48000};
    static constexpr int kSampleRateCount = 7;
    static constexpr int kVolumes[] = {0, 50, 100, 150, 200};
    static constexpr int kVolumeCount = 5;

    int sampleRate = 44100;
    int volume = 100;
    std::string videoBackend = "opengl";
    UINT joyKeys[2][JB_COUNT] = {};

    Config() { SetDefaults(); }

    void SetDefaults() {
        sampleRate = 44100;
        volume = 100;
        videoBackend = "opengl";
        const UINT joy1[JB_COUNT] = {  // B, Y, Select, Start, Up, Down, Left, Right, A, X, L, R
            'Z', 'A', VK_RSHIFT, VK_RETURN, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, 'X', 'S', 'Q', 'W'};
        const UINT joy2[JB_COUNT] = {
            'K', 'J', VK_LSHIFT, VK_RETURN, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, 'L', 'I', 'O', 'P'};
        for (int i = 0; i < JB_COUNT; ++i) {
            joyKeys[0][i] = joy1[i];
            joyKeys[1][i] = joy2[i];
        }
    }

    void SetJoyDefaults(int pad) {
        Config defaults;
        for (int i = 0; i < JB_COUNT; ++i) joyKeys[pad][i] = defaults.joyKeys[pad][i];
    }

    bool IsKnownSampleRate(int rate) const {
        for (int candidate : kSampleRates) {
            if (candidate == rate) return true;
        }
        return false;
    }

    static const char* ButtonName(int index) {
        static const char* kNames[JB_COUNT] = {"B", "Y", "Select", "Start", "Up",
                                               "Down", "Left", "Right", "A", "X", "L", "R"};
        return index >= 0 && index < JB_COUNT ? kNames[index] : "?";
    }

    static std::string KeyName(UINT vk) {
        if (vk == 0) return "Unbound";
        if (vk >= 'A' && vk <= 'Z') return std::string(1, static_cast<char>(vk));
        if (vk >= '0' && vk <= '9') return std::string(1, static_cast<char>(vk));
        if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
        if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "Num " + std::to_string(vk - VK_NUMPAD0);

        switch (vk) {
            case VK_LEFT: return "Left";
            case VK_RIGHT: return "Right";
            case VK_UP: return "Up";
            case VK_DOWN: return "Down";
            case VK_RETURN: return "Enter";
            case VK_ESCAPE: return "Esc";
            case VK_SPACE: return "Space";
            case VK_TAB: return "Tab";
            case VK_BACK: return "Backspace";
            case VK_SHIFT: return "Shift";
            case VK_LSHIFT: return "Left Shift";
            case VK_RSHIFT: return "Right Shift";
            case VK_CONTROL: return "Ctrl";
            case VK_LCONTROL: return "Left Ctrl";
            case VK_RCONTROL: return "Right Ctrl";
            case VK_MENU: return "Alt";
            case VK_LMENU: return "Left Alt";
            case VK_RMENU: return "Right Alt";
            case VK_INSERT: return "Insert";
            case VK_DELETE: return "Delete";
            case VK_HOME: return "Home";
            case VK_END: return "End";
            case VK_PRIOR: return "Page Up";
            case VK_NEXT: return "Page Down";
            case VK_OEM_1: return ";";
            case VK_OEM_2: return "/";
            case VK_OEM_3: return "`";
            case VK_OEM_4: return "[";
            case VK_OEM_5: return "\\";
            case VK_OEM_6: return "]";
            case VK_OEM_7: return "'";
            case VK_OEM_PLUS: return "+";
            case VK_OEM_MINUS: return "-";
            case VK_OEM_COMMA: return ",";
            case VK_OEM_PERIOD: return ".";
            case VK_MULTIPLY: return "Num *";
            case VK_ADD: return "Num +";
            case VK_SUBTRACT: return "Num -";
            case VK_DIVIDE: return "Num /";
            case VK_DECIMAL: return "Num .";
            default: break;
        }
        char buffer[24];
        std::snprintf(buffer, sizeof(buffer), "VK 0x%02X", static_cast<unsigned>(vk));
        return buffer;
    }

    static std::string ExeDir() {
        char path[MAX_PATH] = {};
        GetModuleFileNameA(nullptr, path, MAX_PATH);
        std::string full(path);
        const size_t slash = full.find_last_of("\\/");
        return slash == std::string::npos ? std::string(".") : full.substr(0, slash);
    }

    static std::string JoinPath(const std::string& dir, const std::string& name) {
        return dir.empty() ? name : dir + "\\" + name;
    }

    bool Load(const std::string& path) {
        std::FILE* file = std::fopen(path.c_str(), "rb");
        if (!file) return false;

        std::string section;
        char line[512];
        while (std::fgets(line, sizeof(line), file)) {
            std::string text = Trim(line);
            if (text.empty() || text[0] == ';' || text[0] == '#') continue;
            if (text.front() == '[' && text.back() == ']') {
                section = ToLower(text.substr(1, text.size() - 2));
                continue;
            }
            const size_t eq = text.find('=');
            if (eq == std::string::npos) continue;
            const std::string key = ToLower(Trim(text.substr(0, eq)));
            const std::string value = Trim(text.substr(eq + 1));
            Apply(section, key, value);
        }
        std::fclose(file);
        return true;
    }

    bool Save(const std::string& path) const {
        std::FILE* file = std::fopen(path.c_str(), "wb");
        if (!file) return false;

        std::fprintf(file, "; SimpleSNES configuration\n");
        std::fprintf(file, "[audio]\n");
        std::fprintf(file, "sample_rate=%d\n", sampleRate);
        std::fprintf(file, "volume=%d\n\n", volume);

        std::fprintf(file, "[video]\n");
        std::fprintf(file, "backend=%s\n\n", videoBackend.c_str());

        for (int pad = 0; pad < 2; ++pad) {
            std::fprintf(file, "[joy%d]\n", pad + 1);
            for (int i = 0; i < JB_COUNT; ++i) {
                std::fprintf(file, "%s=%u\n", ToLower(ButtonName(i)).c_str(), joyKeys[pad][i]);
            }
            std::fprintf(file, "\n");
        }

        std::fclose(file);
        return true;
    }

private:
    static std::string Trim(const std::string& text) {
        size_t begin = 0;
        size_t end = text.size();
        while (begin < end && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r' ||
                               text[begin] == '\n')) {
            ++begin;
        }
        while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r' ||
                               text[end - 1] == '\n')) {
            --end;
        }
        return text.substr(begin, end - begin);
    }

    static std::string ToLower(std::string text) {
        for (char& c : text) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        return text;
    }

    void Apply(const std::string& section, const std::string& key, const std::string& value) {
        const long number = std::strtol(value.c_str(), nullptr, 10);

        if (section == "video") {
            if (key == "backend") {
                const std::string backend = ToLower(value);
                if (backend == "gdi" || backend == "opengl") videoBackend = backend;
            }
            return;
        }

        if (section == "audio") {
            if (key == "sample_rate" && IsKnownSampleRate(static_cast<int>(number))) {
                sampleRate = static_cast<int>(number);
            } else if (key == "volume") {
                volume = SnapVolume(static_cast<int>(number));
            }
            return;
        }

        int pad = -1;
        if (section == "joy1") pad = 0;
        if (section == "joy2") pad = 1;
        if (pad < 0) return;

        for (int i = 0; i < JB_COUNT; ++i) {
            if (key == ToLower(ButtonName(i)) && number > 0 && number < 256) {
                const UINT bound = static_cast<UINT>(number);
                // A key can only drive one button: the last entry in the file
                // wins instead of leaving two rows sharing it.
                for (int j = 0; j < JB_COUNT; ++j) {
                    if (j != i && joyKeys[pad][j] == bound) joyKeys[pad][j] = 0;
                }
                joyKeys[pad][i] = bound;
                return;
            }
        }
    }

    static int SnapVolume(int percent) {
        int best = kVolumes[0];
        int bestDelta = 1000;
        for (int candidate : kVolumes) {
            const int delta = percent > candidate ? percent - candidate : candidate - percent;
            if (delta < bestDelta) {
                bestDelta = delta;
                best = candidate;
            }
        }
        return best;
    }
};
