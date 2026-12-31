#!/usr/bin/env bash
# The OLED part of include/screen.h against a simulated I2C bus, on a PC (needs g++).
set -e
cd "$(dirname "$0")/.."
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
g++ -std=c++17 -g -Wall -Wextra -fsanitize=address,undefined -DESP32 -DAGN_BOARD_HELTEC_V4_ESP32S3 -Itest_screen/stub -Iinclude -Ilib/mesh test_screen/test.cpp -o "$OUT/t"
"$OUT/t"
