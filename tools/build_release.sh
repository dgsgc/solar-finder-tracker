#!/bin/bash
# Build the SFT release firmware for the web installer (ESP Web Tools).
#   tools/build_release.sh
# One ESP32-S3 image (8 MB flash, OPI PSRAM, USB CDC on boot) WITHOUT secrets.h: the finder's own WiFi is
# SolarFinder / solarfinder and everything else is set on the phone. Writes docs/install/firmware/:
#   sft-<version>-esp32s3-{bootloader,partitions,boot_app0,app}.bin: the four parts at their own offsets
#   (not the merged image, which is padded to 8 MB and would wipe the saved settings when used as an update)
#   manifest.json  (for ESP Web Tools; no WiFi question in the install window: the phone page asks)
# Older images in that folder are removed.
set -euo pipefail
cd "$(dirname "$0")/.."

CLI="/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli"
FQBN="esp32:esp32:esp32s3:PSRAM=opi,CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB"
OUT="${OUT_DIR:-docs/install/firmware}"   # OUT_DIR=build/release-x: a release being prepared, the public files left alone
VER="$(sed -n 's/^#define FW_VERSION "\([^"]*\)".*/\1/p' SolarFinder/Config.h)"
[ -n "$VER" ] || { echo "FW_VERSION not found"; exit 1; }

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$WORK/SolarFinder"
cp SolarFinder/*.ino SolarFinder/*.h SolarFinder/*.cpp "$WORK/SolarFinder/"
rm -f "$WORK/SolarFinder/secrets.h"   # never in a release
SECRETS="$(awk -F'"' '/^#define (AP_SSID|AP_PASSWORD|WIFI_SSID|WIFI_PASS|OTA_PASSWORD) /{ if (length($2) > 3) print $2 }' \
  SolarFinder/secrets.h 2>/dev/null || true)"
has_secret() {
  [ -n "$SECRETS" ] || return 1
  while IFS= read -r v; do grep -rqaF -- "$v" "$1" && return 0; done <<< "$SECRETS"
  return 1
}
if has_secret "$WORK/SolarFinder"; then echo "A value from secrets.h is in the sources: no release"; exit 1; fi

mkdir -p "$OUT"
rm -f "$OUT"/sft-*.bin
BOOT_APP0="$(ls ~/Library/Arduino15/packages/esp32/hardware/esp32/*/tools/partitions/boot_app0.bin | tail -1)"
o="$WORK/out"; p="$OUT/sft-$VER-esp32s3"
# NIGHT_TEST=0: the night camera bench commands stay out of the release (Config.h). The Moon and planets are in.
map="-DNIGHT_TEST=0 -ffile-prefix-map=$HOME=~ -ffile-prefix-map=$WORK=."   # keep this computer's folder names out of the image
"$CLI" compile --clean --fqbn "$FQBN" --output-dir "$o" \
  --build-property "compiler.c.extra_flags=$map" --build-property "compiler.cpp.extra_flags=$map" "$WORK/SolarFinder" >/dev/null
if grep -qaF -- "$HOME" "$o/SolarFinder.ino.bin"; then echo "The image still has a home folder path: no release"; exit 1; fi
if has_secret "$o/SolarFinder.ino.bin"; then echo "A secret is in the image: no release"; exit 1; fi
cp "$o/SolarFinder.ino.bootloader.bin" "$p-bootloader.bin"
cp "$o/SolarFinder.ino.partitions.bin" "$p-partitions.bin"
cp "$BOOT_APP0" "$p-boot_app0.bin"
cp "$o/SolarFinder.ino.bin" "$p-app.bin"
mkdir -p "build/release-$VER"; cp "$o/SolarFinder.ino.elf" "$o/SolarFinder.ino.map" "build/release-$VER/" 2>/dev/null || cp "$o/SolarFinder.ino.elf" "build/release-$VER/"  # to read a crash report later; not published
echo "ESP32-S3: app $(wc -c < "$p-app.bin" | tr -d ' ') bytes"

cat > "$OUT/manifest.json" <<JSON
{
  "name": "SFT Solar Finder & Tracker",
  "version": "$VER",
  "home_assistant_domain": "",
  "new_install_prompt_erase": true,
  "new_install_improv_wait_time": 0,
  "builds": [
    { "chipFamily": "ESP32-S3", "parts": [
      { "path": "sft-$VER-esp32s3-bootloader.bin", "offset": 0 },
      { "path": "sft-$VER-esp32s3-partitions.bin", "offset": 32768 },
      { "path": "sft-$VER-esp32s3-boot_app0.bin", "offset": 57344 },
      { "path": "sft-$VER-esp32s3-app.bin", "offset": 65536 } ] }
  ]
}
JSON
echo "Wrote $OUT/manifest.json for version $VER"
