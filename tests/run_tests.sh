#!/bin/sh
# Host tests for the bus and the 65816 core. No Windows, no dependencies.
set -e
cd "$(dirname "$0")/.."
CXX=${CXX:-g++}
$CXX -std=c++17 -Wall -Wextra -O1 -Isrc tests/cpu_tests.cpp -o tests/cpu_tests
./tests/cpu_tests
