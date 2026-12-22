#!/bin/sh
# Host tests for the bus, the 65816 core and the PPU. No Windows, no deps.
set -e
cd "$(dirname "$0")/.."
CXX=${CXX:-g++}
for suite in cpu_tests ppu_tests apu_tests dma_tests; do
    $CXX -std=c++17 -Wall -Wextra -O1 -Isrc tests/$suite.cpp -o tests/$suite
    ./tests/$suite
done
