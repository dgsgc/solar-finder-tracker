#!/bin/sh
# Builds the finder's firmware for the Mac (pretend hardware in stubs/) and runs the mount scenarios.
#   ./run.sh                all scenarios
#   ./run.sh NAME [-v]      one scenario; -v shows the finder's log
# Needs the Arduino IDE (its arduino-cli merges the .ino files the same way as for the board).
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
SKETCH="$HERE/../../SolarFinder"
OUT="${TMPDIR:-/tmp}/sft-sim"
mkdir -p "$OUT"
CLI="${ARDUINO_CLI:-/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli}"

# The sketch merged into one file with its function prototypes, as the Arduino build does it.
"$CLI" compile --preprocess --fqbn esp32:esp32:esp32cam --library "$HERE/../../lib/st4" "$SKETCH" > "$OUT/merged.cpp"
# Leave out Panel.ino (the OLED: U8g2 isn't on the Mac) and Scan.ino (lwIP sockets), which sort between
# Panel.ino and Tft.ino; sim_main.cpp stands in for them.
awk '/^#line 1 ".*Panel.ino"/{skip=1} /^#line 1 ".*Tft.ino"/{skip=0} !skip' "$OUT/merged.cpp" > "$OUT/merged_sketch.cpp"

# NIGHT_TEST=0: leaves out the camera register commands (NightBench.ino). The Moon runs either way; the scenarios set planetsReady.
c++ -std=c++17 -O2 -w -DSFT_SIM -DNIGHT_TEST=0 -include sys/wait.h -include unistd.h \
  -I "$HERE/stubs" -I "$SKETCH" -I "$OUT" \
  "$HERE/sim_main.cpp" "$SKETCH/SunDetect.cpp" "$SKETCH/MainView.cpp" "$SKETCH/MoonLimb.cpp" "$SKETCH/PointFind.cpp" -lz -o "$OUT/sim"
"$OUT/sim" "$@"
