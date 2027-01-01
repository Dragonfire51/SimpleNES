# Comparación de 8 minutos contra snes9x (0.6.87)

Cada juego corre 28.800 frames (8 minutos) en los dos emuladores con el mismo guion de entrada, sin tocar el mando después del título para que los dos se queden en el mismo estado del juego. Se guarda un checkpoint cada 300 frames (96 por juego) y se compara la imagen al mejor desfase de ±4 frames.

En cada captura, **izquierda** = SimpleNES, **derecha** = snes9x (libretro).

| juego | media | mediana | checkpoints < 0,5 % | nota |
|---|---|---|---|---|
| Super Mario World | 0.00 % | 0.00 % | 96/96 | el demo del título |
| Final Fantasy: Mystic Quest | 0.00 % | 0.00 % | 96/96 | demo de attract |
| Aerobiz | 17.63 % | 0.00 % | 57/96 | menús y el globo |
| Feda: The Emblem of Justice (traducción) | 29.37 % | 15.20 % | 17/96 | intro: el cielo de VRAM falta; la DMA es la misma, el búfer no |
| 4 Nin Shogi | 50.93 % | 52.49 % | 3/96 | idéntico salvo una paleta de 8 entradas un paso adelantada |
## Qué dice la diferencia

Los dos juegos que se separan no fallan en el render: se compara el estado completo en el mismo frame y lo
que sale es que el juego va un paso por delante o por detrás en su propia animación.

- **Feda**: el cielo se sube en trozos de 256 bytes desde `$7E:3000-$4FFF` entre los frames 1540 y 1560, y ese
  bloque ya viene distinto: 11 KiB de `$7E:2000-$4E0F` difieren. En la referencia las dos mitades,
  `$2000-$2FFF` y `$3000-$3FFF`, son idénticas; aquí no lo son. La DMA está bien, el dato que lee no.
- **4 Nin Shogi**: VRAM, OAM, WRAM y los 64 registros `$2100-$213F` coinciden. Toda la diferencia es una paleta
  de ocho entradas (`$80-$87`) que el juego va rotando, y desde el frame 686 la nuestra va exactamente un paso
  por delante. Un fallo de ventana o de matemática de color habría movido el tablero; el tablero no se mueve.
- En una pantalla quieta la comparación da el mismo porcentaje para los desfases 0 a 3, así que el número mide
  el color, no el sincronismo: la geometría está clavada.
- `tools/gameplay.py state --rom R --tag T --frame N` saca todo esto de una tirada: VRAM, WRAM agrupada por
  rangos, CGRAM, OAM y los registros, de los dos núcleos en el mismo frame.

## Super Mario World

media 0.00 % · mediana 0.00 % · 96/96 checkpoints por debajo del 0,5 % · el demo del título

**frame 900** · 0.00 %

![Super Mario World frame 900](img/smw_000900.png)

**frame 6000** · 0.00 % · lag -4

![Super Mario World frame 6000](img/smw_006000.png)

**frame 12000** · 0.00 % · lag -4

![Super Mario World frame 12000](img/smw_012000.png)

**frame 18000** · 0.00 % · lag -4

![Super Mario World frame 18000](img/smw_018000.png)

**frame 28500** · 0.00 % · lag -4

![Super Mario World frame 28500](img/smw_028500.png)

## Final Fantasy: Mystic Quest

media 0.00 % · mediana 0.00 % · 96/96 checkpoints por debajo del 0,5 % · demo de attract

**frame 900** · 0.00 % · lag -1

![Final Fantasy: Mystic Quest frame 900](img/ffmq_000900.png)

**frame 6000** · 0.00 % · lag -4

![Final Fantasy: Mystic Quest frame 6000](img/ffmq_006000.png)

**frame 12000** · 0.00 % · lag -4

![Final Fantasy: Mystic Quest frame 12000](img/ffmq_012000.png)

**frame 18000** · 0.00 % · lag -4

![Final Fantasy: Mystic Quest frame 18000](img/ffmq_018000.png)

**frame 28500** · 0.00 % · lag -4

![Final Fantasy: Mystic Quest frame 28500](img/ffmq_028500.png)

## Aerobiz

media 17.63 % · mediana 0.00 % · 57/96 checkpoints por debajo del 0,5 % · menús y el globo

**frame 900** · 1.81 % · lag -3

![Aerobiz frame 900](img/aerobiz_000900.png)

**frame 6000** · 0.00 % · lag -1

![Aerobiz frame 6000](img/aerobiz_006000.png)

**frame 9000** · 0.00 % · lag -3

![Aerobiz frame 9000](img/aerobiz_009000.png)

**frame 10500** · 99.98 % · lag -4

![Aerobiz frame 10500](img/aerobiz_010500.png)

**frame 12000** · 46.11 %

![Aerobiz frame 12000](img/aerobiz_012000.png)

**frame 18000** · 0.00 % · lag -4

![Aerobiz frame 18000](img/aerobiz_018000.png)

**frame 28500** · 34.95 %

![Aerobiz frame 28500](img/aerobiz_028500.png)

## Feda: The Emblem of Justice (traducción)

media 29.37 % · mediana 15.20 % · 17/96 checkpoints por debajo del 0,5 % · intro: el cielo de VRAM falta; la DMA es la misma, el búfer no

**frame 900** · 3.53 %

![Feda: The Emblem of Justice (traducción) frame 900](img/feda_000900.png)

**frame 6000** · 53.19 % · lag +2

![Feda: The Emblem of Justice (traducción) frame 6000](img/feda_006000.png)

**frame 12000** · 60.10 % · lag +1

![Feda: The Emblem of Justice (traducción) frame 12000](img/feda_012000.png)

**frame 18000** · 99.94 % · lag -2

![Feda: The Emblem of Justice (traducción) frame 18000](img/feda_018000.png)

**frame 28500** · 6.01 % · lag -1

![Feda: The Emblem of Justice (traducción) frame 28500](img/feda_028500.png)

## 4 Nin Shogi

media 50.93 % · mediana 52.49 % · 3/96 checkpoints por debajo del 0,5 % · idéntico salvo una paleta de 8 entradas un paso adelantada

**frame 900** · 54.35 %

![4 Nin Shogi frame 900](img/shogi_000900.png)

**frame 3000** · 52.49 % · lag -2

![4 Nin Shogi frame 3000](img/shogi_003000.png)

**frame 6000** · 52.49 % · lag -4

![4 Nin Shogi frame 6000](img/shogi_006000.png)

**frame 12000** · 52.49 % · lag -4

![4 Nin Shogi frame 12000](img/shogi_012000.png)

**frame 18000** · 52.49 % · lag -4

![4 Nin Shogi frame 18000](img/shogi_018000.png)

**frame 27000** · 52.49 % · lag -4

![4 Nin Shogi frame 27000](img/shogi_027000.png)

**frame 28500** · 52.49 % · lag -4

![4 Nin Shogi frame 28500](img/shogi_028500.png)

---

Generado con `tools/gameplay.py` (`record`, `compare`, `montage`). La versión HTML de esta galería está en [`index.html`](index.html).

## Verified on 2026-12-30 (0.6.88)

* **Feda, the sky**: the block the 256-byte transfers copy is rebuilt several
  times and agrees again after each rebuild (frames 552, 577, 828, 864, 1002 are
  transient). The first permanent difference is **frame 1271**: at `$7E:2082`
  this core writes `01 02 03 04 DC DD 07 08` where the reference keeps zeroes,
  and from there the two never agree again, 11.6 KiB apart by frame 1399.
* **4 Nin Shogi, the palette**: the game's frame counter at `$090E` stops for
  six frames while the board is set up and resumes at **686 here against 688 in
  the reference**. Both then count at the same rate, so the animation is two
  frames early forever. A wait loop that finishes early, not a renderer bug.
* **Sound**: a constant four-sample (0.125 ms) offset, no drift over 1,800
  frames, residual 45-53 dB below the reference while the title music plays.
  After the demo song starts one voice sits 1-2 % off in pitch (494.8 vs
  488.9 Hz).
* **Sample rates**: the DSP runs at a fixed 32,040 Hz, so the card rate does not
  change the emulation cost; the resampler itself costs 0.75 us per frame at
  8 kHz and 4.7 us at 48 kHz. 8 kHz used to erase past the end of its buffer
  (heap corruption) and no longer does.
