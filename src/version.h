#pragma once

// Single source of truth for the version shown in the title bar and in
// Help > About. Bump EMU_VERSION, EMU_CODENAME and add the matching changelog
// entries when cutting a release.
#define EMU_VERSION "0.1.0"
#define EMU_CODENAME "Palette"

namespace version {

struct ChangelogEntry {
    const char* version;
    const char* text;
};

inline constexpr ChangelogEntry kChangelog[] = {
    {"0.1.0", "Backends GDI y OpenGL intercambiables en caliente desde el menu Video."},
    {"0.1.0", "Backend OpenGL 1.1 con textura GL_BGRA y escalado GL_NEAREST."},
    {"0.1.0", "Backend GDI de respaldo con escalado COLORONCOLOR (sin emborronar)."},
    {"0.1.0", "Patron de pruebas animado de 256x224 en lugar del PPU."},
    {"0.1.0", "Ventana redimensionable y bucle a 60.0988 Hz (NTSC)."},
    {"0.1.0", "Si el contexto OpenGL no se puede crear, arranca en GDI."},
};

inline constexpr const char* kPending[] = {
    "DirectDraw",
    "Direct3D 11",
    "Vulkan",
};

}  // namespace version
