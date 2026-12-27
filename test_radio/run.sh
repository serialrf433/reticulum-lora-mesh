#!/usr/bin/env bash
# The radio set-up of every board (src/radio_hal.cpp) against a simulated radio, on a PC (needs g++).
set -e
cd "$(dirname "$0")/.."
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
# Every board that platformio.ini builds, so a new one cannot be forgotten here.
BOARDS=$(sed -n 's/^\[env:\([a-z0-9]*-[a-z0-9]*-\(nrf\|esp\)[a-z0-9]*\)\]$/\1/p' platformio.ini)
[ "$(wc -w <<<"$BOARDS")" -ge 14 ] || { echo "found only: $BOARDS"; exit 1; }
export ASAN_OPTIONS=detect_leaks=0      # the firmware makes its radio object once and keeps it
bad=0
one() {
    local def; def=$(tr 'a-z-' 'A-Z_' <<<"$1")
    local esp=; [[ $1 == *-esp32* ]] && esp=-DESP32
    g++ -std=c++17 -g -Wall -Wextra -Werror -fsanitize=address,undefined $esp -DARDUINO=1 "-DAGN_BOARD_$def" \
        -Itest_radio/stub -Iinclude -Ilib/mesh test_radio/test.cpp src/radio_hal.cpp -o "$OUT/$1" && "$OUT/$1"
}
for b in $BOARDS; do
    while [ "$(jobs -rp | wc -l)" -ge 4 ]; do sleep 0.05; done
    ( one "$b" > "$OUT/$b.log" 2>&1 && touch "$OUT/$b.ok" || true ) &
done
wait
for b in $BOARDS; do
    if [ -e "$OUT/$b.ok" ]; then echo "$b: ok"; else echo "$b: FAILED"; bad=1; fi
    cat "$OUT/$b.log"
done
exit $bad
