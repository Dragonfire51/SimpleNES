#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <commdlg.h>
#include <shellapi.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "about.h"
#include "aero_theme.h"
#include "audio_out.h"
#include "cartridge.h"
#include "config.h"
#include "input_dialog.h"
#include "resource.h"
#include "savestate.h"
#include "snes_core.h"
#include "version.h"
#include "video_backend.h"
#include "video_gdi.h"
#include "video_opengl.h"

namespace {

enum MenuID : UINT_PTR {
    ID_FILE_OPEN = 1001,
    ID_FILE_EXIT = 1002,
    ID_STATE_LOAD_FIRST = 1100,  // + slot (0..9)
    ID_STATE_SAVE_FIRST = 1200,  // + slot (0..9)
    ID_EMU_PAUSE = 1301,
    ID_EMU_FRAME_ADVANCE = 1302,
    ID_EMU_RESET = 1303,
    ID_EMU_DEBUG = 1304,
    ID_EMU_PERF = 1305,
    ID_EMU_FF_FIRST = 1310,      // + index into kFastForwardSpeeds
    ID_VIDEO_GDI = 2001,
    ID_VIDEO_OGL = 2002,
    ID_VIDEO_DDRAW = 2003,
    ID_VIDEO_D3D = 2004,
    ID_VIDEO_VK = 2005,
    ID_AUDIO_RATE_FIRST = 2100,  // + index into Config::kSampleRates
    ID_AUDIO_VOL_FIRST = 2200,   // + index into Config::kVolumes
    ID_INPUT_JOY1 = 2301,
    ID_INPUT_JOY2 = 2302,
    ID_HELP_ABOUT = 3001,
};

std::unique_ptr<IVideoBackend> g_video;
HWND g_hwnd = nullptr;
HACCEL g_accel = nullptr;
Config g_config;
std::string g_exeDir;
std::string g_iniPath;
Cartridge g_rom;
SnesCore g_snes;
AudioOut g_audio;
bool g_paused = false;
bool g_frameStep = false;
bool g_fastForward = false;
int g_fastForwardSpeed = 2;
UINT g_ncHotButton = 0;
bool g_ncTracking = false;

constexpr int kFastForwardSpeeds[] = {2, 4, 8};

#ifdef FFMQ_WAV_CAPTURE
// Temporary capture: dump the mixed 32,040 Hz stereo stream to a WAV even when
// no sound card is open, so the recording script can mux real game audio.
static FILE* g_wavCapture = nullptr;
static uint32_t g_wavDataBytes = 0;

static void WavClose();
static void WavOpen(const char* path) {
    if (g_wavCapture) WavClose();
    FILE* f = fopen(path, "wb");
    if (!f) return;
    const uint32_t zero = 0, fmtChunk = 16, rate = AudioResampler::kSourceRate;
    const uint32_t byteRate = rate * 4;
    const uint16_t pcm = 1, ch = 2, bits = 16, blockAlign = 4;
    fwrite("RIFF", 1, 4, f);
    fwrite(&zero, 4, 1, f);
    fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&fmtChunk, 4, 1, f);
    fwrite(&pcm, 2, 1, f);
    fwrite(&ch, 2, 1, f);
    fwrite(&rate, 4, 1, f);
    fwrite(&byteRate, 4, 1, f);
    fwrite(&blockAlign, 2, 1, f);
    fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f);
    fwrite(&zero, 4, 1, f);
    g_wavCapture = f;
}

static void WavClose() {
    if (!g_wavCapture) return;
    const uint32_t dataBytes = g_wavDataBytes;
    const uint32_t fileLen = dataBytes + 36;
    if (fseek(g_wavCapture, 4, SEEK_SET) == 0) fwrite(&fileLen, 4, 1, g_wavCapture);
    if (fseek(g_wavCapture, 40, SEEK_SET) == 0) fwrite(&dataBytes, 4, 1, g_wavCapture);
    fclose(g_wavCapture);
    g_wavCapture = nullptr;
    g_wavDataBytes = 0;
}
#endif

void PushAudio() {
#ifdef FFMQ_WAV_CAPTURE
    if (g_wavCapture) {
        int16_t frames[2048];
        int n = 0;
        int16_t left = 0, right = 0;
        while (g_snes.GetApuMutable().PopSample(left, right)) {
            frames[n * 2] = left;
            frames[n * 2 + 1] = right;
            if (++n == 1024) {
                fwrite(frames, 4, 1024, g_wavCapture);
                g_wavDataBytes += 4096;
                n = 0;
            }
        }
        if (n) {
            fwrite(frames, 4, n, g_wavCapture);
            g_wavDataBytes += uint32_t(n) * 4;
        }
    }
    if (!g_audio.Active()) return;
#endif
    int16_t frames[2048];
    int count = 0;
    int16_t left = 0, right = 0;
    while (g_snes.GetApuMutable().PopSample(left, right)) {
        frames[count * 2] = left;
        frames[count * 2 + 1] = right;
        if (++count == 1024) {
            g_audio.Push(frames, count);
            count = 0;
        }
    }
    if (count) g_audio.Push(frames, count);
}

// Pops the samples the APU has produced and throws them away. Fast forward
// hands over several frames in one pass, so feeding them to the card would
// overflow the ring and drop samples mid-waveform.
void DrainAudio() {
    int16_t left = 0, right = 0;
    while (g_snes.GetApuMutable().PopSample(left, right)) {
    }
}

// A timeline jump (fast forward, state load, reset, another cartridge) leaves
// samples queued for a moment that no longer exists: drop both queues so the
// sound starts again from silence instead of clicking through stale data.
void DiscardAudio() {
    DrainAudio();
    g_audio.DropQueued();
}

int SlotFromStateId(UINT_PTR id) {
    if (id >= ID_STATE_LOAD_FIRST && id < ID_STATE_LOAD_FIRST + SaveState::kSlotCount) {
        return static_cast<int>(id - ID_STATE_LOAD_FIRST);
    }
    if (id >= ID_STATE_SAVE_FIRST && id < ID_STATE_SAVE_FIRST + SaveState::kSlotCount) {
        return static_cast<int>(id - ID_STATE_SAVE_FIRST);
    }
    return -1;
}

std::string RomBasePath() {
    return Config::JoinPath(g_exeDir, g_rom.IsLoaded() ? g_rom.Stem() : std::string("rom"));
}

std::string StatePath(int slot) {
    return RomBasePath() + ".slot" + std::to_string(slot + 1) + ".sst";
}

std::string SramPath() {
    return RomBasePath() + ".srm";
}

double g_displayFps = 0.0;
int g_skippedFrames = 0;      // skipped in the last FPS window
int g_skippedSinceFps = 0;
// Where the frame time goes, averaged over the same window. F11 shows it in
// the title bar: it is the only way to tell an emulation bottleneck from a
// present or audio one on someone else's machine.
bool g_showPerf = false;
double g_emuMs = 0.0;       // RunFrame: CPU, PPU, APU
double g_presentMs = 0.0;   // blit and swap
double g_audioMs = 0.0;     // resample and queue
double g_waitMs = 0.0;      // idle time left in the frame budget
double g_emuMsSum = 0.0, g_presentMsSum = 0.0, g_audioMsSum = 0.0, g_waitMsSum = 0.0;
int g_perfSamples = 0;

std::string ToLowerAscii(std::string text) {
    for (char& c : text)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return text;
}

void UpdateTitle() {
    char fps[64];
    if (g_skippedFrames > 0) {
        std::snprintf(fps, sizeof(fps), " - %.1f FPS, %d skipped", g_displayFps, g_skippedFrames);
    } else {
        std::snprintf(fps, sizeof(fps), " - %.1f FPS", g_displayFps);
    }
    std::string title = "SimpleNES " EMU_VERSION " \xB7 Aero - Backend: ";
    title += g_video ? g_video->GetName() : "none";
    if (g_rom.IsLoaded()) {
        std::string romTitle = g_rom.Title();
        if (romTitle.size() > 40) romTitle = romTitle.substr(0, 40);
        title += " - " + romTitle;
    }
    if (g_paused) title += " - PAUSED";
    title += fps;
    if (g_showPerf) {
        char perf[160];
        std::snprintf(perf, sizeof(perf),
                      " | emu %.2f + present %.2f + audio %.2f + idle %.2f ms",
                      g_emuMs, g_presentMs, g_audioMs, g_waitMs);
        title += perf;
    }
    SetWindowTextA(g_hwnd, title.c_str());
}

void RefreshBanner() {
    if (!g_rom.IsLoaded()) {
        g_snes.SetBanner("NO CARTRIDGE", "FILE > OPEN ROM...  (CTRL+O)");
        return;
    }
    char line[128];
    std::snprintf(line, sizeof(line), "%d KB  %s  CRC %08X", g_rom.RomSizeKb(), g_rom.Mapping().c_str(),
                  g_rom.Crc32Value());
    g_snes.SetBanner(g_rom.Title(), line);
}

void SaveSram() {
    if (!g_rom.IsLoaded() || !g_rom.HasSram()) return;
    std::FILE* file = std::fopen(SramPath().c_str(), "wb");
    if (!file) return;
    std::fwrite(g_rom.Sram().data(), 1, g_rom.Sram().size(), file);
    std::fclose(file);
    g_snes.ClearSramDirty();
}

// Flush only when the game has actually written something, so an idle session
// does not rewrite the same file every five seconds.
void MaybeSaveSram() {
    if (!g_snes.SramDirty()) return;
    SaveSram();
    g_snes.ClearSramDirty();
}

void LoadSram() {
    if (!g_rom.IsLoaded() || !g_rom.HasSram()) return;
    std::FILE* file = std::fopen(SramPath().c_str(), "rb");
    if (!file) return;
    std::vector<uint8_t>& sram = g_rom.Sram();
    const size_t read = std::fread(sram.data(), 1, sram.size(), file);
    std::fclose(file);
    (void)read;
}

void SaveConfig() {
    if (!g_config.Save(g_iniPath)) {
        MessageBoxA(g_hwnd, "Could not write simple_snes.ini next to the executable.", "SNES Emu",
                    MB_ICONWARNING | MB_OK);
    }
}

void LoadRomPath(const std::string& path, bool showErrors) {
    // The previous game's battery save is still in memory: write it before the
    // cartridge (and its SRAM vector) is replaced.
    if (g_rom.IsLoaded()) SaveSram();
    std::string error;
    if (!g_rom.Load(path, &error)) {
        if (showErrors) MessageBoxA(g_hwnd, error.c_str(), "Open ROM", MB_ICONERROR | MB_OK);
        return;
    }

    g_snes.SetFrameCounter(0);
    g_paused = false;
    g_frameStep = false;
    LoadSram();
    g_snes.AttachCartridge(g_rom.Data().data(), g_rom.Data().size(), g_rom.Mapping(),
                           &g_rom.Sram(), g_rom.IsSlowRom(), g_rom.IsPal(), g_rom.HasSa1());
    DiscardAudio();
    RefreshBanner();
    UpdateTitle();
    g_snes.ShowMessage("Loaded: " + g_rom.Title());
    if (g_rom.NeedsMissingChip()) {
        // Better than a black screen: name the coprocessor the game expects.
        g_snes.ShowMessage(std::string("Needs ") + Cartridge::ChipName(g_rom.Coprocessor()) +
                           " chip (not emulated yet)");
    }
}

void OpenRomDialog() {
    char file[MAX_PATH] = {};
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter =
        "SNES ROMs (*.smc;*.sfc;*.fig;*.swc;*.bin;*.zip)\0*.smc;*.sfc;*.fig;*.swc;*.bin;*.zip\0"
        "All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = "Open ROM";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;

    if (!GetOpenFileNameA(&ofn)) return;
    LoadRomPath(file, true);
}

void SaveStateToSlot(int slot) {
    if (!g_rom.IsLoaded()) {
        MessageBoxA(g_hwnd, "Open a ROM before saving a state.", "Save State", MB_ICONINFORMATION | MB_OK);
        return;
    }
    std::string error;
    if (!SaveState::Save(StatePath(slot), g_snes, g_rom, &error)) {
        MessageBoxA(g_hwnd, error.c_str(), "Save State", MB_ICONERROR | MB_OK);
        return;
    }
    SaveSram();
    g_snes.ShowMessage("State " + std::to_string(slot + 1) + " saved");
}

void LoadStateFromSlot(int slot) {
    if (!g_rom.IsLoaded()) {
        MessageBoxA(g_hwnd, "Open a ROM before loading a state.", "Load State", MB_ICONINFORMATION | MB_OK);
        return;
    }
    std::string error;
    if (!SaveState::Load(StatePath(slot), g_snes, g_rom, &error)) {
        MessageBoxA(g_hwnd, error.c_str(), "Load State", MB_ICONERROR | MB_OK);
        return;
    }
    DiscardAudio();
    g_snes.ShowMessage("State " + std::to_string(slot + 1) + " loaded");
}

void CheckAudioMenus() {
    HMENU menubar = GetMenu(g_hwnd);
    if (!menubar) return;
    HMENU audioMenu = GetSubMenu(menubar, 3);
    if (!audioMenu) return;
    HMENU rateMenu = GetSubMenu(audioMenu, 0);
    HMENU volumeMenu = GetSubMenu(audioMenu, 1);
    for (int i = 0; i < Config::kSampleRateCount; ++i) {
        if (!rateMenu) break;
        CheckMenuItem(rateMenu, static_cast<UINT>(ID_AUDIO_RATE_FIRST) + static_cast<UINT>(i),
                      MF_BYCOMMAND | (Config::kSampleRates[i] == g_config.sampleRate ? MF_CHECKED
                                                                                    : MF_UNCHECKED));
    }
    for (int i = 0; i < Config::kVolumeCount; ++i) {
        if (!volumeMenu) break;
        CheckMenuItem(volumeMenu, static_cast<UINT>(ID_AUDIO_VOL_FIRST) + static_cast<UINT>(i),
                      MF_BYCOMMAND | (Config::kVolumes[i] == g_config.volume ? MF_CHECKED : MF_UNCHECKED));
    }
}

void SetSampleRate(int index) {
    if (index < 0 || index >= Config::kSampleRateCount) return;
    const int wanted = Config::kSampleRates[index];
    g_config.sampleRate = wanted;
    if (!g_audio.SetSampleRate(wanted) && g_audio.Active()) {
        // The device would not open at that rate. Keep the one it is playing
        // so the menu and the config do not claim a rate nothing is using.
        g_config.sampleRate = g_audio.SampleRate();
        g_snes.ShowMessage(std::to_string(wanted) + " Hz is not available on this device, staying at " +
                           std::to_string(g_config.sampleRate) + " Hz");
    } else {
        g_snes.ShowMessage("Sample rate: " + std::to_string(g_config.sampleRate) + " Hz");
    }
    SaveConfig();
    CheckAudioMenus();
}

void SetVolume(int index) {
    if (index < 0 || index >= Config::kVolumeCount) return;
    g_config.volume = Config::kVolumes[index];
    SaveConfig();
    CheckAudioMenus();
    g_audio.SetVolume(g_config.volume);
    g_snes.ShowMessage("Volume: " + std::to_string(g_config.volume) + "%");
}

void ShowInputWindow(int pad) {
    if (input_ui::Show(g_hwnd, pad, g_config, g_iniPath)) {
        g_snes.ShowMessage("Joy " + std::to_string(pad + 1) + " bindings saved");
    }
}

bool SwitchBackend(std::unique_ptr<IVideoBackend> nextBackend) {
    if (!nextBackend) return false;

    if (g_video) {
        g_video->Shutdown();
        g_video.reset();
    }
    if (!nextBackend->Init(g_hwnd, SnesCore::WIDTH, SnesCore::HEIGHT)) {
        UpdateTitle();
        return false;
    }
    g_video = std::move(nextBackend);
    UpdateTitle();
    InvalidateRect(g_hwnd, nullptr, FALSE);
    return true;
}

int CaptionFrameX() {
    int x = GetSystemMetrics(SM_CXSIZEFRAME);
#ifdef SM_CXPADDEDBORDER
    x += GetSystemMetrics(SM_CXPADDEDBORDER);
#endif
    return x;
}

int CaptionFrameY() {
    int y = GetSystemMetrics(SM_CYSIZEFRAME);
#ifdef SM_CXPADDEDBORDER
    y += GetSystemMetrics(SM_CXPADDEDBORDER);
#endif
    return y;
}

// Ask DWM for a glass frame on Vista/7. The custom caption still paints over
// it, but the border and inactive glass follow the system Aero theme.
void EnableAeroGlass(HWND hwnd) {
    struct Margins { int left, right, top, bottom; };
    using ExtendFn = HRESULT(WINAPI*)(HWND, const Margins*);
    static ExtendFn extend = [] {
        HMODULE dwm = LoadLibraryA("dwmapi.dll");
        if (!dwm) return static_cast<ExtendFn>(nullptr);
        return reinterpret_cast<ExtendFn>(
            reinterpret_cast<uintptr_t>(GetProcAddress(dwm, "DwmExtendFrameIntoClientArea")));
    }();
    if (!extend) return;
    const Margins margins{8, 8, 8, 8};
    extend(hwnd, &margins);
}

void PaintTitleBar(HWND hwnd) {
    RECT window{};
    GetWindowRect(hwnd, &window);
    MENUBARINFO menuInfo{};
    menuInfo.cbSize = sizeof(menuInfo);
    int menuTop = 0;
    const bool hasMenu = GetMenuBarInfo(hwnd, OBJID_MENU, 0, &menuInfo) != FALSE;
    RECT client{};
    GetClientRect(hwnd, &client);
    POINT clientOrigin{0, 0};
    ClientToScreen(hwnd, &clientOrigin);
    const int clientTop = clientOrigin.y - window.top;
    if (hasMenu) {
        menuTop = clientTop - GetSystemMetrics(SM_CYMENU);
    } else {
        menuTop = clientTop;
    }
    if (menuTop <= CaptionFrameY() + 4) {
        menuTop = CaptionFrameY() + GetSystemMetrics(SM_CYCAPTION);
    }
    const int frameX = CaptionFrameX();
    RECT title{frameX, CaptionFrameY(), (window.right - window.left) - frameX, menuTop};
    if (title.bottom <= title.top + 4) return;

    HDC dc = GetDCEx(hwnd, nullptr, DCX_WINDOW | DCX_CACHE);
    if (!dc) dc = GetWindowDC(hwnd);
    if (!dc) return;
    const bool active = GetActiveWindow() == hwnd;
    aero::FillGradient(dc, title, active ? RGB(105, 181, 216) : RGB(168, 194, 205),
                       active ? RGB(23, 71, 113) : RGB(91, 119, 132), 22);

    RECT gloss{title.left + 1, title.top + 1, title.right - 1,
               title.top + (title.bottom - title.top) / 2};
    aero::FillGradient(dc, gloss, RGB(220, 248, 255), RGB(73, 151, 190), 16);
    HBRUSH topLine = CreateSolidBrush(RGB(245, 255, 255));
    RECT line{title.left + 1, title.top, title.right - 1, title.top + 2};
    FillRect(dc, &line, topLine);
    DeleteObject(topLine);

    HICON icon = reinterpret_cast<HICON>(reinterpret_cast<LONG_PTR>(SendMessageA(hwnd, WM_GETICON, ICON_SMALL, 0)));
    if (!icon) icon = LoadIconA(GetModuleHandleA(nullptr), MAKEINTRESOURCEA(IDI_APPICON));
    if (icon) {
        const int iconSize = GetSystemMetrics(SM_CXSMICON);
        DrawIconEx(dc, title.left + 6, title.top + (title.bottom - title.top - iconSize) / 2,
                   icon, iconSize, iconSize, 0, nullptr, DI_NORMAL);
    }

    char caption[256] = {};
    GetWindowTextA(hwnd, caption, static_cast<int>(sizeof(caption)));
    RECT textRect{title.left + 30, title.top, title.right - 130, title.bottom};
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    HFONT oldFont = static_cast<HFONT>(SelectObject(dc, aero::CaptionFont()));
    DrawTextA(dc, caption, -1, &textRect, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, oldFont);

    const int buttonW = GetSystemMetrics(SM_CXSIZE);
    const int buttonH = GetSystemMetrics(SM_CYSIZE);
    const int buttonY = title.top + (title.bottom - title.top - buttonH) / 2;
    int buttonX = title.right - buttonW;
    const struct { int kind; UINT hit; } buttons[] = {{2, HTCLOSE}, {1, HTMAXBUTTON}, {0, HTMINBUTTON}};
    for (const auto& button : buttons) {
        RECT buttonRect{buttonX, buttonY, buttonX + buttonW, buttonY + buttonH};
        aero::PaintCaptionButton(dc, buttonRect, button.kind, g_ncHotButton == button.hit, active);
        buttonX -= buttonW;
    }

    RECT frame{0, 0, window.right - window.left, window.bottom - window.top};
    HBRUSH frameBrush = CreateSolidBrush(active ? RGB(70, 140, 180) : RGB(120, 150, 160));
    FrameRect(dc, &frame, frameBrush);
    DeleteObject(frameBrush);
    ReleaseDC(hwnd, dc);
}

void RedrawTitleBar(HWND hwnd) {
    RedrawWindow(hwnd, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE | RDW_UPDATENOW);
}

void AddAeroItem(HMENU menu, UINT_PTR id, const char* text, UINT flags = 0);
void AddAeroSeparator(HMENU menu);
void AddAeroPopup(HMENU parent, HMENU submenu, const char* text, bool ownerDraw = true);

HMENU CreateMainMenu() {
    HMENU menubar = CreateMenu();

    HMENU fileMenu = CreatePopupMenu();
    AddAeroItem(fileMenu, ID_FILE_OPEN, "&Open ROM...\tCtrl+O");
    AddAeroSeparator(fileMenu);

    HMENU loadMenu = CreatePopupMenu();
    HMENU saveMenu = CreatePopupMenu();
    for (int slot = 0; slot < SaveState::kSlotCount; ++slot) {
        char label[64];
        std::snprintf(label, sizeof(label), "Slot %d\tF%d", slot + 1, slot + 1);
        AddAeroItem(loadMenu, ID_STATE_LOAD_FIRST + static_cast<UINT_PTR>(slot), label);
        std::snprintf(label, sizeof(label), "Slot %d\tShift+F%d", slot + 1, slot + 1);
        AddAeroItem(saveMenu, ID_STATE_SAVE_FIRST + static_cast<UINT_PTR>(slot), label);
    }
    AddAeroPopup(fileMenu, loadMenu, "&Load State");
    AddAeroPopup(fileMenu, saveMenu, "&Save State");
    AddAeroSeparator(fileMenu);
    AddAeroItem(fileMenu, ID_FILE_EXIT, "E&xit");

    HMENU emulationMenu = CreatePopupMenu();
    AddAeroItem(emulationMenu, ID_EMU_PAUSE, "&Pause\tP");
    AddAeroItem(emulationMenu, ID_EMU_FRAME_ADVANCE, "Frame &Advance\tN");
    AddAeroSeparator(emulationMenu);
    AddAeroItem(emulationMenu, ID_EMU_RESET, "&Reset\tCtrl+R");
    AddAeroItem(emulationMenu, ID_EMU_DEBUG, "&Debug Overlay\tF12");
    AddAeroItem(emulationMenu, ID_EMU_PERF, "Frame &Timing\tF11");
    HMENU speedMenu = CreatePopupMenu();
    for (int i = 0; i < 3; ++i) {
        char label[32];
        std::snprintf(label, sizeof(label), "%dx", kFastForwardSpeeds[i]);
        AddAeroItem(speedMenu, ID_EMU_FF_FIRST + static_cast<UINT_PTR>(i), label);
    }
    AddAeroPopup(emulationMenu, speedMenu, "Fast Forward (hold Tab)");

    HMENU videoMenu = CreatePopupMenu();
    AddAeroItem(videoMenu, ID_VIDEO_OGL, "&OpenGL", MF_CHECKED);
    AddAeroItem(videoMenu, ID_VIDEO_GDI, "&GDI (Software)");
    AddAeroItem(videoMenu, ID_VIDEO_DDRAW, "&DirectDraw (Pending)", MF_GRAYED);
    AddAeroItem(videoMenu, ID_VIDEO_D3D, "Direct3D 11 (Pending)", MF_GRAYED);
    AddAeroItem(videoMenu, ID_VIDEO_VK, "&Vulkan (Pending)", MF_GRAYED);

    HMENU rateMenu = CreatePopupMenu();
    for (int i = 0; i < Config::kSampleRateCount; ++i) {
        char label[32];
        std::snprintf(label, sizeof(label), "%d Hz", Config::kSampleRates[i]);
        AddAeroItem(rateMenu, ID_AUDIO_RATE_FIRST + static_cast<UINT_PTR>(i), label);
    }
    HMENU volumeMenu = CreatePopupMenu();
    for (int i = 0; i < Config::kVolumeCount; ++i) {
        char label[16];
        std::snprintf(label, sizeof(label), "%d%%", Config::kVolumes[i]);
        AddAeroItem(volumeMenu, ID_AUDIO_VOL_FIRST + static_cast<UINT_PTR>(i), label);
    }
    HMENU audioMenu = CreatePopupMenu();
    AddAeroPopup(audioMenu, rateMenu, "&Sample Rate");
    AddAeroPopup(audioMenu, volumeMenu, "&Volume");

    HMENU inputMenu = CreatePopupMenu();
    AddAeroItem(inputMenu, ID_INPUT_JOY1, "&Joy 1...");
    AddAeroItem(inputMenu, ID_INPUT_JOY2, "Joy &2...");

    HMENU helpMenu = CreatePopupMenu();
    AddAeroItem(helpMenu, ID_HELP_ABOUT, "&About SNES Emu...");

    AddAeroPopup(menubar, fileMenu, "&File", false);
    AddAeroPopup(menubar, emulationMenu, "&Emulation", false);
    AddAeroPopup(menubar, videoMenu, "&Video", false);
    AddAeroPopup(menubar, audioMenu, "&Audio", false);
    AddAeroPopup(menubar, inputMenu, "&Input", false);
    AddAeroPopup(menubar, helpMenu, "&Help", false);
    return menubar;
}

void ApplyMenuTheme(HMENU menu) {
    if (!menu) return;
    static HBRUSH background = CreateSolidBrush(RGB(235, 250, 255));
    MENUINFO info{};
    info.cbSize = sizeof(info);
    info.fMask = MIM_BACKGROUND | MIM_APPLYTOSUBMENUS;
    info.hbrBack = background;
    SetMenuInfo(menu, &info);
}

struct MenuEntry {
    std::string text;
    UINT_PTR id = 0;
    bool separator = false;
    bool submenu = false;
    bool topLevel = false;
};

std::vector<std::unique_ptr<MenuEntry>> g_menuEntries;

MenuEntry* NewMenuEntry(const std::string& text, bool separator, bool submenu, bool topLevel) {
    auto entry = std::make_unique<MenuEntry>();
    entry->text = text;
    entry->separator = separator;
    entry->submenu = submenu;
    entry->topLevel = topLevel;
    MenuEntry* raw = entry.get();
    g_menuEntries.push_back(std::move(entry));
    return raw;
}

void AddAeroItem(HMENU menu, UINT_PTR id, const char* text, UINT flags) {
    MenuEntry* entry = NewMenuEntry(text, false, false, false);
    entry->id = id;
    AppendMenuA(menu, MF_OWNERDRAW | flags, id, reinterpret_cast<LPCSTR>(entry));
}

void AddAeroSeparator(HMENU menu) {
    MenuEntry* entry = NewMenuEntry("", true, false, false);
    AppendMenuA(menu, MF_OWNERDRAW, 0, reinterpret_cast<LPCSTR>(entry));
}

void AddAeroPopup(HMENU parent, HMENU submenu, const char* text, bool ownerDraw) {
    // The top-level bar stays native so Windows keeps its hit testing and
    // height. Submenu parents must be owner-drawn too: a native MF_POPUP row
    // keeps the short system height inside a menu whose leaves measure 26 px,
    // so "Load State" and "Save State" overlapped each other.
    if (!ownerDraw) {
        AppendMenuA(parent, MF_POPUP, reinterpret_cast<UINT_PTR>(submenu), text);
        return;
    }
    MenuEntry* entry = NewMenuEntry(text, false, true, false);
    MENUITEMINFOA info{};
    info.cbSize = sizeof(info);
    info.fMask = MIIM_FTYPE | MIIM_SUBMENU | MIIM_DATA | MIIM_STRING;
    info.fType = MFT_OWNERDRAW;
    info.hSubMenu = submenu;
    info.dwItemData = reinterpret_cast<ULONG_PTR>(entry);
    info.dwTypeData = const_cast<char*>(text);
    InsertMenuItemA(parent, GetMenuItemCount(parent), TRUE, &info);
}

void SplitMenuText(const std::string& source, std::string* label, std::string* shortcut) {
    const std::size_t tab = source.find('	');
    *shortcut = tab == std::string::npos ? std::string() : source.substr(tab + 1);
    std::string visible = tab == std::string::npos ? source : source.substr(0, tab);
    label->clear();
    for (std::size_t i = 0; i < visible.size(); ++i) {
        if (visible[i] == '&' && i + 1 < visible.size() && visible[i + 1] == '&') {
            label->push_back('&');
            ++i;
        } else if (visible[i] != '&') {
            label->push_back(visible[i]);
        }
    }
}

void MeasureAeroMenu(MEASUREITEMSTRUCT* measure) {
    if (!measure || measure->CtlType != ODT_MENU) return;
    auto* entry = reinterpret_cast<MenuEntry*>(measure->itemData);
    if (!entry) return;
    if (entry->separator) {
        measure->itemHeight = 8;
        measure->itemWidth = 120;
        return;
    }
    std::string label;
    std::string shortcut;
    SplitMenuText(entry->text, &label, &shortcut);
    HDC dc = GetDC(g_hwnd);
    HFONT old = static_cast<HFONT>(SelectObject(dc, aero::BodyFont()));
    SIZE labelSize{};
    SIZE shortcutSize{};
    GetTextExtentPoint32A(dc, label.c_str(), static_cast<int>(label.size()), &labelSize);
    GetTextExtentPoint32A(dc, shortcut.c_str(), static_cast<int>(shortcut.size()), &shortcutSize);
    SelectObject(dc, old);
    ReleaseDC(g_hwnd, dc);
    const int left = entry->topLevel ? 10 : 26;
    const int right = entry->submenu ? 26 : 18;
    measure->itemWidth = static_cast<UINT>(left + labelSize.cx + shortcutSize.cx + right +
                                           (shortcut.empty() ? 0 : 24));
    measure->itemHeight = entry->topLevel ? 24 : 26;
}

void DrawAeroMenu(const DRAWITEMSTRUCT* item) {
    if (!item || item->CtlType != ODT_MENU) return;
    auto* entry = reinterpret_cast<MenuEntry*>(item->itemData);
    if (!entry) return;
    HDC dc = item->hDC;
    const RECT rect = item->rcItem;
    if (entry->separator) {
        const int y = rect.top + (rect.bottom - rect.top) / 2;
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(111, 173, 196));
        HGDIOBJ old = SelectObject(dc, pen);
        MoveToEx(dc, rect.left + 10, y, nullptr);
        LineTo(dc, rect.right - 10, y);
        SelectObject(dc, old);
        DeleteObject(pen);
        return;
    }

    const bool selected = (item->itemState & (ODS_SELECTED | ODS_HOTLIGHT)) != 0;
    const bool disabled = (item->itemState & ODS_GRAYED) != 0;
    aero::FillGradient(dc, rect,
                       selected ? RGB(218, 249, 255) : RGB(241, 252, 255),
                       selected ? RGB(101, 196, 222) : RGB(191, 231, 245), 12);
    HBRUSH gloss = CreateSolidBrush(RGB(255, 255, 255));
    RECT shine{rect.left + 2, rect.top + 1, rect.right - 2, rect.top + 3};
    FillRect(dc, &shine, gloss);
    DeleteObject(gloss);

    std::string label;
    std::string shortcut;
    SplitMenuText(entry->text, &label, &shortcut);

    const int checkLeft = rect.left + 8;
    if (item->itemState & ODS_CHECKED) {
        RECT check{checkLeft, rect.top + (rect.bottom - rect.top - 14) / 2,
                   checkLeft + 14, rect.top + (rect.bottom - rect.top + 14) / 2};
        DrawFrameControl(dc, &check, DFC_MENU, DFCS_MENUCHECK | (disabled ? DFCS_INACTIVE : 0));
    }

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, disabled ? RGB(125, 144, 152) : aero::kInk);
    HFONT old = static_cast<HFONT>(SelectObject(dc, aero::BodyFont()));
    RECT textRect = rect;
    textRect.left += entry->topLevel ? 10 : 26;
    textRect.right -= entry->submenu ? 24 : 8;
    DrawTextA(dc, label.c_str(), -1, &textRect,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    if (!shortcut.empty()) {
        SetTextColor(dc, disabled ? RGB(135, 153, 160) : aero::kInkSoft);
        RECT shortcutRect = rect;
        shortcutRect.left = rect.right - 118;
        shortcutRect.right -= entry->submenu ? 22 : 10;
        DrawTextA(dc, shortcut.c_str(), -1, &shortcutRect,
                  DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    SelectObject(dc, old);
}

HACCEL CreateAccelerators() {
    ACCEL entries[4 + 2 * SaveState::kSlotCount] = {};
    int count = 0;
    entries[count++] = {static_cast<BYTE>(FVIRTKEY | FCONTROL), 'O', ID_FILE_OPEN};
    entries[count++] = {static_cast<BYTE>(FVIRTKEY), 'P', ID_EMU_PAUSE};
    entries[count++] = {static_cast<BYTE>(FVIRTKEY), 'N', ID_EMU_FRAME_ADVANCE};
    entries[count++] = {static_cast<BYTE>(FVIRTKEY | FCONTROL), 'R', ID_EMU_RESET};
    for (int slot = 0; slot < SaveState::kSlotCount; ++slot) {
        entries[count++] = {static_cast<BYTE>(FVIRTKEY),
                            static_cast<WORD>(VK_F1 + slot),
                            static_cast<WORD>(ID_STATE_LOAD_FIRST + slot)};
    }
    for (int slot = 0; slot < SaveState::kSlotCount; ++slot) {
        entries[count++] = {static_cast<BYTE>(FVIRTKEY | FSHIFT),
                            static_cast<WORD>(VK_F1 + slot),
                            static_cast<WORD>(ID_STATE_SAVE_FIRST + slot)};
    }
    return CreateAcceleratorTableA(entries, count);
}

void CheckMenuRadio(UINT_PTR id) {
    HMENU menubar = GetMenu(g_hwnd);
    if (!menubar) return;
    // The radio items live in the Video popup; the bar itself does not know
    // their IDs, so CheckMenuRadioItem on the bar would be a no-op.
    HMENU videoMenu = GetSubMenu(menubar, 2);
    if (!videoMenu) return;
    CheckMenuRadioItem(videoMenu, ID_VIDEO_GDI, ID_VIDEO_VK, static_cast<UINT>(id), MF_BYCOMMAND);
}

MenuEntry* FindMenuEntry(UINT_PTR id) {
    for (const auto& entry : g_menuEntries) {
        if (entry->id == id) return entry.get();
    }
    return nullptr;
}

void SetAeroMenuText(HMENU menu, UINT_PTR id, const std::string& text) {
    MenuEntry* entry = FindMenuEntry(id);
    if (!entry) return;
    entry->text = text;
    ModifyMenuA(menu, id, MF_BYCOMMAND | MF_OWNERDRAW, id,
                reinterpret_cast<LPCSTR>(entry));
    if (g_hwnd) DrawMenuBar(g_hwnd);
}

void RefreshEmulationMenu() {
    HMENU menubar = GetMenu(g_hwnd);
    if (!menubar) return;
    HMENU emulationMenu = GetSubMenu(menubar, 1);
    if (!emulationMenu) return;
    SetAeroMenuText(emulationMenu, ID_EMU_PAUSE, g_paused ? "&Resume\tP" : "&Pause\tP");
    // The fast-forward popup is the last item; an index would shift whenever
    // a plain item is added above it.
    HMENU speedMenu = GetSubMenu(emulationMenu, GetMenuItemCount(emulationMenu) - 1);
    if (!speedMenu) return;
    for (int i = 0; i < 3; ++i) {
        const UINT id = static_cast<UINT>(ID_EMU_FF_FIRST) + static_cast<UINT>(i);
        const bool current = kFastForwardSpeeds[i] == g_fastForwardSpeed;
        CheckMenuItem(speedMenu, id, MF_BYCOMMAND | (current ? MF_CHECKED : MF_UNCHECKED));
    }
    CheckMenuItem(emulationMenu, ID_EMU_DEBUG, MF_BYCOMMAND |
                  (g_snes.DebugStrip() ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(emulationMenu, ID_EMU_PERF, MF_BYCOMMAND |
                  (g_showPerf ? MF_CHECKED : MF_UNCHECKED));
}

void TogglePause() {
    if (!g_rom.IsLoaded()) return;
    g_paused = !g_paused;
    g_frameStep = false;
    RefreshEmulationMenu();
    UpdateTitle();
}

void StepFrame() {
    if (!g_rom.IsLoaded()) return;
    g_paused = true;
    g_frameStep = true;
    RefreshEmulationMenu();
    UpdateTitle();
}

void ResetMachine() {
    if (!g_rom.IsLoaded()) return;
    g_snes.ResetMachine();
    DiscardAudio();
    g_paused = false;
    g_frameStep = false;
    RefreshEmulationMenu();
    UpdateTitle();
    g_snes.ShowMessage("Console reset");
}

namespace {
// SNES pad bits as the 16-bit auto-joypad value stores them.
uint16_t g_buttons = 0;

uint16_t ButtonForVk(WPARAM vk, LPARAM lParam) {
    // WM_KEYDOWN reports VK_SHIFT for both sides; the extra bit says which.
    UINT key = static_cast<UINT>(vk);
    if (key == VK_SHIFT) key = (lParam & 0x01000000) ? VK_RSHIFT : VK_LSHIFT;
    static const uint16_t kBits[JB_COUNT] = {
        0x8000, 0x4000, 0x2000, 0x1000,  // B, Y, Select, Start ($4219)
        0x0800, 0x0400, 0x0200, 0x0100,  // Up, Down, Left, Right ($4219)
        0x0080, 0x0040, 0x0020, 0x0010,  // A, X, L, R ($4218)
    };
    for (int i = 0; i < JB_COUNT; ++i) {
        const UINT bound = g_config.joyKeys[0][i];
        if (bound == key || bound == static_cast<UINT>(vk)) return kBits[i];
    }
    return 0;
}
}  // namespace

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_NCPAINT:
            DefWindowProcA(hwnd, msg, wParam, lParam);
            PaintTitleBar(hwnd);
            return 0;

        case WM_NCACTIVATE:
            DefWindowProcA(hwnd, msg, wParam, lParam);
            PaintTitleBar(hwnd);
            return TRUE;

        case WM_NCMOUSEMOVE: {
            if (!g_ncTracking) {
                TRACKMOUSEEVENT track{};
                track.cbSize = sizeof(track);
                track.dwFlags = TME_LEAVE | TME_NONCLIENT;
                track.hwndTrack = hwnd;
                TrackMouseEvent(&track);
                g_ncTracking = true;
            }
            const UINT hot = static_cast<UINT>(wParam);
            if (hot != g_ncHotButton) {
                g_ncHotButton = hot;
                RedrawTitleBar(hwnd);
            }
            return 0;
        }

        case WM_NCMOUSELEAVE:
            g_ncTracking = false;
            g_ncHotButton = 0;
            RedrawTitleBar(hwnd);
            return 0;

        case WM_SETTEXT:
            DefWindowProcA(hwnd, msg, wParam, lParam);
            RedrawTitleBar(hwnd);
            return TRUE;

        case WM_SIZE:
            if (g_video) {
                g_video->Resize(LOWORD(lParam), HIWORD(lParam));
            }
            RedrawTitleBar(hwnd);
            return 0;

        // Both backends repaint every frame, so the background never needs
        // erasing and skipping it removes the grey flash on resize.
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT paint{};
            BeginPaint(hwnd, &paint);
            if (g_video) {
                g_video->Present(g_snes.GetFramebuffer(), SnesCore::WIDTH, g_snes.VisibleHeight());
            }
            EndPaint(hwnd, &paint);
            return 0;
        }

        case WM_KILLFOCUS:
            g_buttons = 0;
            g_fastForward = false;
            g_snes.SetButtons(0);
            return 0;

        case WM_KEYDOWN: {
            if (wParam == VK_F11) {
                g_showPerf = !g_showPerf;
                RefreshEmulationMenu();
                UpdateTitle();
                return 0;
            }
            if (wParam == VK_F12) {
                g_snes.ToggleDebugStrip();
                RefreshEmulationMenu();
                return 0;
            }
            if (wParam == VK_TAB) {
                g_fastForward = true;
                return 0;
            }
            const uint16_t bit = ButtonForVk(wParam, lParam);
            if (bit) {
                g_buttons = uint16_t(g_buttons | bit);
                g_snes.SetButtons(g_buttons);
                return 0;
            }
            break;
        }

        case WM_KEYUP: {
            if (wParam == VK_TAB) {
                g_fastForward = false;
                return 0;
            }
            const uint16_t bit = ButtonForVk(wParam, lParam);
            if (bit) {
                g_buttons = uint16_t(g_buttons & ~bit);
                g_snes.SetButtons(g_buttons);
                return 0;
            }
            break;
        }

        case WM_CLOSE:
            SaveSram();
            DestroyWindow(hwnd);
            return 0;

        case WM_DROPFILES: {
            HDROP drop = reinterpret_cast<HDROP>(wParam);
            char path[MAX_PATH] = {};
            if (DragQueryFileA(drop, 0, path, MAX_PATH) > 0) LoadRomPath(path, true);
            DragFinish(drop);
            return 0;
        }

        case WM_MEASUREITEM:
            MeasureAeroMenu(reinterpret_cast<MEASUREITEMSTRUCT*>(lParam));
            return TRUE;

        case WM_DRAWITEM:
            DrawAeroMenu(reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
            return TRUE;

        case WM_COMMAND: {
            const UINT_PTR id = LOWORD(wParam);
            const int slot = SlotFromStateId(id);
            if (slot >= 0) {
                if (id < ID_STATE_SAVE_FIRST) {
                    LoadStateFromSlot(slot);
                } else {
                    SaveStateToSlot(slot);
                }
                return 0;
            }
            if (id >= ID_EMU_FF_FIRST && id < ID_EMU_FF_FIRST + 3) {
                g_fastForwardSpeed = kFastForwardSpeeds[id - ID_EMU_FF_FIRST];
                RefreshEmulationMenu();
                return 0;
            }
            if (id >= ID_AUDIO_RATE_FIRST && id < ID_AUDIO_RATE_FIRST + Config::kSampleRateCount) {
                SetSampleRate(static_cast<int>(id - ID_AUDIO_RATE_FIRST));
                return 0;
            }
            if (id >= ID_AUDIO_VOL_FIRST && id < ID_AUDIO_VOL_FIRST + Config::kVolumeCount) {
                SetVolume(static_cast<int>(id - ID_AUDIO_VOL_FIRST));
                return 0;
            }

            switch (id) {
                case ID_FILE_OPEN:
                    OpenRomDialog();
                    break;
                case ID_FILE_EXIT:
                    PostQuitMessage(0);
                    break;
                case ID_EMU_PAUSE:
                    TogglePause();
                    break;
                case ID_EMU_FRAME_ADVANCE:
                    StepFrame();
                    break;
                case ID_EMU_RESET:
                    ResetMachine();
                    break;
                case ID_EMU_DEBUG:
                    g_snes.ToggleDebugStrip();
                    RefreshEmulationMenu();
                    break;
                case ID_EMU_PERF:
                    g_showPerf = !g_showPerf;
                    RefreshEmulationMenu();
                    UpdateTitle();
                    break;
                case ID_VIDEO_GDI:
                    if (SwitchBackend(std::make_unique<VideoGDI>())) {
                        CheckMenuRadio(ID_VIDEO_GDI);
                        g_config.videoBackend = "gdi";
                        SaveConfig();
                    }
                    break;
                case ID_VIDEO_OGL:
                    if (SwitchBackend(std::make_unique<VideoOpenGL>())) {
                        CheckMenuRadio(ID_VIDEO_OGL);
                        g_config.videoBackend = "opengl";
                        SaveConfig();
                    }
                    break;
                case ID_INPUT_JOY1:
                    ShowInputWindow(0);
                    break;
                case ID_INPUT_JOY2:
                    ShowInputWindow(1);
                    break;
                case ID_HELP_ABOUT: {
                    char audio[80];
                    std::snprintf(audio, sizeof(audio), "%d Hz, %d%% (%s)", g_config.sampleRate,
                                  g_config.volume, g_audio.Active() ? "waveOut" : "silent");
                    const std::string romText = g_rom.Describe();
                    about::Info info;
                    info.backend = g_video ? g_video->GetName() : nullptr;
                    info.rom = romText.c_str();
                    info.audio = audio;
                    about::Show(g_hwnd, info);
                    break;
                }
                default:
                    break;
            }
            return 0;
        }

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

}  // namespace

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR lpCmdLine, int nCmdShow) {
    WNDCLASSEXA wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = "SnesEmuWin32Class";
    wc.hIcon = LoadIconA(hInstance, MAKEINTRESOURCEA(IDI_APPICON));
    wc.hIconSm = static_cast<HICON>(LoadImageA(hInstance, MAKEINTRESOURCEA(IDI_APPICON), IMAGE_ICON,
                                              GetSystemMetrics(SM_CXSMICON),
                                              GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));

    if (!RegisterClassExA(&wc)) return -1;

    g_exeDir = Config::ExeDir();
    g_iniPath = Config::JoinPath(g_exeDir, "simple_snes.ini");
    if (!g_config.Load(g_iniPath)) {
        // First run: write the defaults so the file exists and can be edited.
        g_config.Save(g_iniPath);
    }

    RECT rc{0, 0, SnesCore::WIDTH * 2 + 64, SnesCore::HEIGHT * 2 + 64};
    const DWORD style = WS_OVERLAPPEDWINDOW;
    AdjustWindowRect(&rc, style, TRUE);

    g_hwnd = CreateWindowExA(
        0, wc.lpszClassName, "SimpleNES", style,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, CreateMainMenu(), hInstance, nullptr);
    if (!g_hwnd) return -1;
    EnableAeroGlass(g_hwnd);

    g_accel = CreateAccelerators();
    ApplyMenuTheme(GetMenu(g_hwnd));
    DragAcceptFiles(g_hwnd, TRUE);
    ShowWindow(g_hwnd, nCmdShow);
    CheckAudioMenus();
    RefreshEmulationMenu();
    RefreshBanner();
    UpdateTitle();
#ifdef FFMQ_WAV_CAPTURE
    if (const char* wavPath = getenv("FFMQ_WAV_PATH")) WavOpen(wavPath);
#endif

    const bool preferGdi = g_config.videoBackend == "gdi";
    const UINT preferredId = preferGdi ? ID_VIDEO_GDI : ID_VIDEO_OGL;
    const UINT fallbackId = preferGdi ? ID_VIDEO_OGL : ID_VIDEO_GDI;
    auto makePreferred = [preferGdi]() -> std::unique_ptr<IVideoBackend> {
        return preferGdi ? std::unique_ptr<IVideoBackend>(std::make_unique<VideoGDI>())
                         : std::unique_ptr<IVideoBackend>(std::make_unique<VideoOpenGL>());
    };
    auto makeFallback = [preferGdi]() -> std::unique_ptr<IVideoBackend> {
        return preferGdi ? std::unique_ptr<IVideoBackend>(std::make_unique<VideoOpenGL>())
                         : std::unique_ptr<IVideoBackend>(std::make_unique<VideoGDI>());
    };
    if (SwitchBackend(makePreferred())) {
        CheckMenuRadio(preferredId);
    } else if (SwitchBackend(makeFallback())) {
        CheckMenuRadio(fallbackId);
        g_config.videoBackend = preferGdi ? "opengl" : "gdi";
        SaveConfig();
    } else {
        MessageBoxA(g_hwnd, "Could not initialize any video backend.", "SNES Emu",
                    MB_ICONERROR | MB_OK);
        DestroyWindow(g_hwnd);
        return -1;
    }

    // Silence until a ROM runs; a missing sound device must not stop the app.
    // A saved rate the device no longer accepts falls back rather than leaving
    // the emulator mute with the menu still showing the old choice.
    if (!g_audio.Start(g_hwnd, g_config.sampleRate, g_config.volume) &&
        g_config.sampleRate != 44100) {
        g_config.sampleRate = 44100;
        g_audio.Start(g_hwnd, g_config.sampleRate, g_config.volume);
    }

    // Dropping a ROM on the exe (or passing one on the command line) is the
    // quickest way in; the File menu covers the rest.
    if (lpCmdLine && *lpCmdLine) {
        std::string path(lpCmdLine);
        if (path.size() >= 2 && path.front() == '"' && path.back() == '"') {
            path = path.substr(1, path.size() - 2);
        }
        // A windowed app has no console, so the flags answer in a dialog and
        // then say whether a ROM still needs loading.
        const std::string arg = ToLowerAscii(path);
        if (arg == "--version" || arg == "-v") {
            MessageBoxA(g_hwnd, "SimpleNES " EMU_VERSION "\n\nA SNES emulator for Windows.",
                        "SimpleNES", MB_ICONINFORMATION | MB_OK);
            return 0;
        }
        if (arg == "--help" || arg == "-h" || arg == "/?" || arg == "-?") {
            MessageBoxA(g_hwnd,
                        "SimpleNES " EMU_VERSION "\n\n"
                        "  snes_emu64.exe game.sfc      open a ROM (a .zip works too)\n"
                        "  snes_emu64.exe --version     print the version\n"
                        "  snes_emu64.exe --help        this text\n\n"
                        "Keys: arrows move, Z A, X B, A Y, S X, Q L, W R, Enter Start,\n"
                        "Right Shift Select, P pause, N step, Tab fast forward,\n"
                        "F1..F10 load state, Shift+F1..F10 save state, Ctrl+R reset.",
                        "SimpleNES", MB_ICONINFORMATION | MB_OK);
            return 0;
        }
        LoadRomPath(path, true);
    }

    LARGE_INTEGER freq{}, lastTime{}, now{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&lastTime);
    // 60.0988 Hz on NTSC carts, 50.0 Hz on the European and Australian ones.
    const double targetFrameSec = 1.0 / (g_snes.IsPal() ? 50.0 : 60.0988);
    // Without this Sleep(1) is rounded up to the 15.6 ms timer tick, which
    // makes the loop miss every other frame (~30 fps) on many systems.
    timeBeginPeriod(1);
    double accumulator = 0.0;
    double sramSeconds = 0.0;
    LARGE_INTEGER fpsTime{};
    QueryPerformanceCounter(&fpsTime);
    int framesSinceFps = 0;
    bool ffWas = false;
    int emuSamples = 0;
    auto msBetween = [&](const LARGE_INTEGER& a, const LARGE_INTEGER& b) {
        return static_cast<double>(b.QuadPart - a.QuadPart) * 1000.0 /
               static_cast<double>(freq.QuadPart);
    };
    auto runFrame = [&](bool render) {
        LARGE_INTEGER a{}, b{};
        QueryPerformanceCounter(&a);
        g_snes.RunFrame(render);
        QueryPerformanceCounter(&b);
        g_emuMsSum += msBetween(a, b);
        ++emuSamples;
    };

    MSG msg{};
    bool running = true;
    while (running) {
        while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running = false;
                break;
            }
            if (g_accel && TranslateAcceleratorA(g_hwnd, g_accel, &msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (!running) break;
        // Tab can lose its WM_KEYUP when the window is deactivated; polling the
        // key state keeps a stuck fast-forward from running the game at 2x.
        if (g_fastForward && !(GetAsyncKeyState(VK_TAB) & 0x8000)) g_fastForward = false;
        if (g_fastForward != ffWas) {
            ffWas = g_fastForward;
            DiscardAudio();
        }

        QueryPerformanceCounter(&now);
        double elapsed =
            static_cast<double>(now.QuadPart - lastTime.QuadPart) / static_cast<double>(freq.QuadPart);
        lastTime = now;
        if (elapsed > 0.25) elapsed = 0.25;  // do not spiral after a long stall
        // Battery saves are only written on exit and on state save, so a crash
        // or a power cut used to cost hours of play. Flush a dirty save every
        // five seconds instead.
        sramSeconds += elapsed;
        if (sramSeconds >= 5.0) {
            sramSeconds = 0.0;
            MaybeSaveSram();
        }

        bool drew = false;
        if (g_paused) {
            accumulator = 0.0;
            if (g_frameStep && g_rom.IsLoaded()) {
                runFrame(true);
                g_frameStep = false;
                ++framesSinceFps;
                drew = true;
            } else {
                Sleep(10);
            }
        } else {
            const int speed = g_fastForward ? g_fastForwardSpeed : 1;
            const double frameSec = targetFrameSec / speed;
            accumulator += elapsed;

            int ran = 0;
            if (speed > 1) {
                // Fast forward may consume several ticks, but still bounded.
                while (accumulator >= frameSec && ran < 4 * speed) {
                    runFrame(true);
                    accumulator -= frameSec;
                    ++ran;
                    ++framesSinceFps;
                }
            } else if (accumulator >= frameSec) {
                // More than a whole frame behind (a slow host, a heavy scene):
                // run the machine without redrawing so the backlog clears
                // instead of growing. The picture lags a frame or two, which
                // beats the sound and the input running late.
                int skipped = 0;
                while (accumulator >= frameSec * 2.0 && skipped < 3) {
                    runFrame(false);
                    accumulator -= frameSec;
                    ++skipped;
                    ++framesSinceFps;
                    ++g_skippedSinceFps;
                }
                if (skipped) UpdateTitle();
                // Run one frame per pass. Running a second frame immediately
                // after a stall presents two frames in a row and then a long
                // gap, which looks like irregular FPS; drop the excess backlog
                // instead so the cadence stays even.
                runFrame(true);
                accumulator -= frameSec;
                ++ran;
                ++framesSinceFps;
                if (accumulator > frameSec) accumulator = 0.0;
            }

            if (ran) {
                drew = true;
            } else {
                LARGE_INTEGER idleStart{};
                QueryPerformanceCounter(&idleStart);
                const double waitMs = (frameSec - accumulator) * 1000.0;
                if (waitMs > 2.0) Sleep(static_cast<DWORD>(waitMs - 1.0));
                // Sleep rounds up to the timer tick, which is enough to lose
                // a frame per second. Spin for the last millisecond instead.
                for (;;) {
                    QueryPerformanceCounter(&now);
                    const double slice =
                        static_cast<double>(now.QuadPart - lastTime.QuadPart) /
                        static_cast<double>(freq.QuadPart);
                    lastTime = now;
                    accumulator += slice;
                    if (accumulator >= frameSec) break;
                    if (slice > 0.002) Sleep(0);
                }
                LARGE_INTEGER idleEnd{};
                QueryPerformanceCounter(&idleEnd);
                g_waitMsSum += msBetween(idleStart, idleEnd);
            }
        }

        if (drew) {
            LARGE_INTEGER audioStart{}, presentStart{}, presentEnd{};
            QueryPerformanceCounter(&audioStart);
            if (g_fastForward)
                DrainAudio();
            else
                PushAudio();
            QueryPerformanceCounter(&presentStart);
            if (g_video) {
                g_video->Present(g_snes.GetFramebuffer(), SnesCore::WIDTH, g_snes.VisibleHeight());
            }
            QueryPerformanceCounter(&presentEnd);
            g_audioMsSum += msBetween(audioStart, presentStart);
            g_presentMsSum += msBetween(presentStart, presentEnd);
            ++g_perfSamples;
        }

        LARGE_INTEGER fpsNow{};
        QueryPerformanceCounter(&fpsNow);
        const double fpsSeconds =
            static_cast<double>(fpsNow.QuadPart - fpsTime.QuadPart) / static_cast<double>(freq.QuadPart);
        if (fpsSeconds >= 0.5) {
            g_displayFps = double(framesSinceFps) / fpsSeconds;
            g_skippedFrames = g_skippedSinceFps;
            g_skippedSinceFps = 0;
            g_emuMs = emuSamples ? g_emuMsSum / emuSamples : 0.0;
            g_audioMs = g_perfSamples ? g_audioMsSum / g_perfSamples : 0.0;
            g_presentMs = g_perfSamples ? g_presentMsSum / g_perfSamples : 0.0;
            g_waitMs = framesSinceFps ? g_waitMsSum / framesSinceFps : 0.0;
            g_emuMsSum = g_audioMsSum = g_presentMsSum = g_waitMsSum = 0.0;
            emuSamples = 0;
            g_perfSamples = 0;
            framesSinceFps = 0;
            fpsTime = fpsNow;
            UpdateTitle();
        }
    }

    timeEndPeriod(1);
    SaveSram();
#ifdef FFMQ_WAV_CAPTURE
    WavClose();
#endif
    g_audio.Stop();
    if (g_accel) DestroyAcceleratorTable(g_accel);
    if (g_video) {
        g_video->Shutdown();
        g_video.reset();
    }
    return 0;
}
