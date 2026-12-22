# SimpleNES

Esqueleto de emulador de SNES para Win32 (C++17, sin dependencias externas: solo
la API de Windows y OpenGL 1.1). Todavia no hay CPU/PPU: `SnesCore` genera un
patron animado de 256x224 que sirve para poner a punto y comparar los backends
de video.

## Estructura

| Fichero | Contenido |
| --- | --- |
| `src/video_backend.h` | Interfaz `IVideoBackend` (`Init`/`Present`/`Resize`/`Shutdown`). |
| `src/video_gdi.h` | Backend software con `StretchDIBits` (fallback y depuracion). |
| `src/video_opengl.h` | Backend OpenGL 1.1 con textura `GL_BGRA` y `GL_NEAREST`. |
| `src/snes_core.h` | Framebuffer 256x224 y patron de pruebas animado. |
| `src/main.cpp` | Ventana Win32, menu de video y bucle a ~60.0988 Hz. |

El framebuffer es **XRGB8888** (`0x00RRGGBB`, en memoria bytes B, G, R, X), el
mismo orden que esperan `BITMAPINFO` (BI_RGB), `GL_BGRA` y
`DXGI_FORMAT_B8G8R8A8_UNORM`, asi que no hay conversion de color por CPU.

## Compilar

Con MinGW-w64 (64 y 32 bits, enlazado estatico: no hacen falta DLLs de MinGW):

```bash
make                # snes_emu64.exe y snes_emu32.exe
```

O directamente:

```bash
g++ -std=c++17 -O2 -Wall -Wextra src/main.cpp -o snes_emu.exe \
    -mwindows -static -static-libgcc -static-libstdc++ -lgdi32 -lopengl32
```

Con MSVC (Developer Command Prompt):

```bat
cl /std:c++17 /O2 /EHsc /W4 src\main.cpp /Fe:snes_emu.exe ^
   user32.lib gdi32.lib opengl32.lib /link /SUBSYSTEM:WINDOWS
```

## Uso

- `Video` (`Alt+V`) alterna entre **OpenGL** y **GDI (Software)** en caliente.
  El menu deja preparados, deshabilitados, DirectDraw, Direct3D y Vulkan.
- `Archivo > Salir` (`Alt+A`, `S`) cierra la aplicacion.
- La ventana se puede redimensionar: el contenido se escala con `GL_NEAREST` /
  `COLORONCOLOR` para que los pixeles no se emborronen.

Arranca en OpenGL y, si el contexto no se puede crear, cae automaticamente a
GDI.
