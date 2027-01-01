#!/bin/sh
# Host tests for the bus, the 65816 core and the PPU. No Windows, no deps.
set -e
cd "$(dirname "$0")/.."
CXX=${CXX:-g++}
for suite in version_tests cartridge_tests cpu_tests ppu_tests apu_tests dma_tests dsp_tests audio_tests bus_tests sa1_tests; do
    $CXX -std=c++17 -Wall -Wextra -O1 -Isrc tests/$suite.cpp -o tests/$suite
    ./tests/$suite
done

# The waveOut path needs Windows, so it runs against a fake device: the fallback
# when the card refuses a rate, and the stream the card would receive at each of
# them (no starvation, no dropped blocks, no growing backlog).
$CXX -std=c++17 -Wall -Wextra -O2 -D_WIN32 -Itests/fakewin -Isrc tests/audio_out_tests.cpp \
    -o tests/audio_out_tests -pthread
./tests/audio_out_tests

# The SPC700 instruction suite is a real cartridge: it uploads three drivers
# through the IPL and reports through the APU ports.
python3 - <<'EOF'
import zipfile
with zipfile.ZipFile('snes-tests.zip') as archive:
    open('/tmp/spctest.sfc', 'wb').write(archive.read('spctest/spctest.sfc'))
EOF
$CXX -std=c++17 -Wall -Wextra -O2 -Isrc tests/spctest_rom.cpp -o tests/spctest_rom
./tests/spctest_rom /tmp/spctest.sfc

# The 65816 suite is a cartridge too, and it is the one that decides whether the
# CPU core is right: every opcode, every addressing mode and the emulation-mode
# stack corners, with the verdict printed into the BG1 tilemap.
python3 - <<'EOF'
import zipfile
with zipfile.ZipFile('snes-tests.zip') as archive:
    for name in ('cputest/cputest-basic.sfc', 'cputest/cputest-full.sfc'):
        open('/tmp/' + name.split('/')[-1], 'wb').write(archive.read(name))
EOF
$CXX -std=c++17 -Wall -Wextra -O2 -Isrc tests/cputest_rom.cpp -o tests/cputest_rom
./tests/cputest_rom /tmp/cputest-basic.sfc
./tests/cputest_rom /tmp/cputest-full.sfc
