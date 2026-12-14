#!/bin/sh
# Makes the DFPlayer's SD card files from phrases.txt, and the lengths table for the firmware.
#
# The finder's voice is Piper's "alba" (owner's choice, 9 Dec 2026): a Scottish woman, natural-sounding, made on
# this Mac with no account. Licence CC BY 4.0 (University of Edinburgh dataset): commercial use is fine with the
# credit in tools/voice/README-SD.txt. Needs:
#   python3 -m venv ~/.piper && ~/.piper/bin/pip install piper-tts
#   the voice from https://huggingface.co/rhasspy/piper-voices (en/en_GB/alba/medium: en_GB-alba-medium.onnx and
#   .onnx.json) in ~/.piper/voices/  (or set PIPER and PIPER_VOICE)
#   lame (brew install lame)
#
#   tools/voice/make_sd.sh                 Piper, alba
#   tools/voice/make_sd.sh say Daniel      the Mac's own voice instead (bench only: Apple's licence is
#                                          personal, non-commercial)
# Slower than normal (Piper: LENGTH=1.1; say: RATE=155) with a pause at each full stop.
# "[pilot]" in a phrase: what follows is said by a fighter pilot over the radio (owner's idea, 9 Dec 2026): Piper's
# "mike" (US man, CC0: no conditions; en/en_US/mike/medium, in ~/.piper/voices/) through a radio effect, with
# crackling key-up and key-down bursts, static under the voice, then three lock beeps and a lock tone.
# Needs ffmpeg (brew install ffmpeg) for that.
# Copy the "mp3" folder it makes to the root of a FAT32 microSD card (32 GB or smaller), and rebuild the firmware.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ENGINE="${1:-piper}"
PIPER="${PIPER:-$HOME/.piper/bin/piper}"
PIPER_VOICE="${PIPER_VOICE:-$HOME/.piper/voices/en_GB-alba-medium.onnx}"
if [ "$ENGINE" = say ]; then VOICE="${2:-Daniel}"; else VOICE="piper $(basename "$PIPER_VOICE" .onnx)"; fi
if [ "$ENGINE" != say ] && { [ ! -x "$PIPER" ] || [ ! -f "$PIPER_VOICE" ]; }; then
  echo "Piper or its voice isn't there ($PIPER, $PIPER_VOICE): see the top of this script." >&2; exit 1
fi
PILOT_VOICE="${PILOT_VOICE:-$HOME/.piper/voices/en_US-mike-medium.onnx}"
OUT="$HERE/sd/mp3"
H="$HERE/../../SolarFinder/VoiceTracks.h"
mkdir -p "$OUT"
rm -f "$OUT"/*.mp3
TMP=$(mktemp -d)
{
  echo "// Made by tools/voice/make_sd.sh from tools/voice/phrases.txt (voice: $VOICE). Don't edit by hand."
  echo "#pragma once"
  echo "// Length of each phrase in ms (index = track number; 0 unused), so the finder knows when one has finished."
  printf "static const uint16_t VOICE_MS[] = {0"
} > "$H"
# Says "$1" in the main voice into "$2" (22.05 kHz mono wav).
speak() {
  if [ "$ENGINE" = say ]; then
    spoken=$(printf '%s' "$1" | sed 's/\. /. [[slnc 450]] /g; s/, /, [[slnc 150]] /g')
    say -v "$VOICE" -r "${RATE:-155}" -o "$2.aiff" "$spoken"
    ffmpeg -nostdin -loglevel error -y -i "$2.aiff" -af "$FMT" "$2"
  else
    printf '%s\n' "$1" | "$PIPER" -m "$PIPER_VOICE" -f "$2.raw.wav" --sentence-silence 0.4 --length-scale "${LENGTH:-1.1}" 2>/dev/null
    ffmpeg -nostdin -loglevel error -y -i "$2.raw.wav" -af "$FMT" "$2"
  fi
}
FMT="aresample=22050,aformat=channel_layouts=mono"

# The pilot: "$1" over the radio, then the lock tone, into "$2".
pilot() {
  t="$TMP/pilot"
  printf '%s\n' "$1" | "$PIPER" -m "$PILOT_VOICE" -f "$t-v.wav" --length-scale 1.3 2>/dev/null
  d=$(afinfo "$t-v.wav" | awk '/estimated duration/{print $3+0.3}')
  ffmpeg -nostdin -loglevel error -y -i "$t-v.wav" -af "apad=pad_dur=0.3,highpass=f=450,lowpass=f=2800,acompressor=threshold=-24dB:ratio=8:attack=2:release=60,volume=6dB,acrusher=bits=10:mix=0.3,$FMT" "$t-pv.wav"
  ffmpeg -nostdin -loglevel error -y -f lavfi -i "anoisesrc=d=${d}:c=pink:a=0.5:seed=3" -af "highpass=f=600,lowpass=f=3200,tremolo=f=5:d=0.8,volume=-22dB,$FMT" "$t-hiss.wav"
  ffmpeg -nostdin -loglevel error -y -f lavfi -i "anoisesrc=d=${d}:c=velvet:a=0.9:density=0.0015:seed=5" -af "highpass=f=1000,lowpass=f=5000,volume=-6dB,$FMT" "$t-pops.wav"
  ffmpeg -nostdin -loglevel error -y -i "$t-pv.wav" -i "$t-hiss.wav" -i "$t-pops.wav" -filter_complex "[0][1][2]amix=inputs=3:normalize=0:duration=first,$FMT" "$t-radio.wav"
  ffmpeg -nostdin -loglevel error -y -f lavfi -i "anoisesrc=d=0.22:c=white:a=0.4:seed=7" -f lavfi -i "anoisesrc=d=0.22:c=velvet:a=1:density=0.004:seed=9" -filter_complex "[0]highpass=f=700,lowpass=f=3800,afade=t=out:st=0.04:d=0.18[a];[1]highpass=f=1200,volume=-4dB[b];[a][b]amix=inputs=2:normalize=0,$FMT" "$t-sq1.wav"
  ffmpeg -nostdin -loglevel error -y -f lavfi -i "anoisesrc=d=0.12:c=white:a=0.35:seed=11" -af "highpass=f=900,lowpass=f=3500,afade=t=out:st=0.02:d=0.1,$FMT" "$t-sq2.wav"
  ffmpeg -nostdin -loglevel error -y -f lavfi -i "anullsrc=r=22050:cl=mono" -t 0.45 "$t-gap.wav"
  ffmpeg -nostdin -loglevel error -y -f lavfi -i "anullsrc=r=22050:cl=mono" -t 0.08 "$t-g.wav"
  ffmpeg -nostdin -loglevel error -y -f lavfi -i "sine=f=1250:d=0.07" -af "volume=-8dB,$FMT" "$t-b.wav"
  ffmpeg -nostdin -loglevel error -y -f lavfi -i "sine=f=1250:d=0.55" -af "volume=-8dB,afade=t=out:st=0.45:d=0.1,$FMT" "$t-bl.wav"
  for x in gap sq1 radio sq2 g b g b g b g bl; do echo "file '$t-$x.wav'"; done > "$t-list.txt"
  ffmpeg -nostdin -loglevel error -y -f concat -safe 0 -i "$t-list.txt" -af "$FMT" "$2"
}

grep -v '^#' "$HERE/phrases.txt" | grep '|' | while IFS='|' read -r n text; do
  n=$(echo $n); text=$(echo "$text" | sed 's/^ *//')
  f=$(printf "%04d" "$n")
  src="$TMP/$f.wav"
  case "$text" in
    *"[pilot]"*)
      speak "$(printf '%s' "$text" | sed 's/ *\[pilot\].*//')" "$TMP/$f-a.wav"
      pilot "$(printf '%s' "$text" | sed 's/.*\[pilot\] *//')" "$TMP/$f-p.wav"
      printf "file '%s'\nfile '%s'\n" "$TMP/$f-a.wav" "$TMP/$f-p.wav" > "$TMP/$f-list.txt"
      ffmpeg -nostdin -loglevel error -y -f concat -safe 0 -i "$TMP/$f-list.txt" -af "$FMT" "$src" ;;
    *) speak "$text" "$src" ;;
  esac
  lame --quiet -b 64 -m m "$src" "$OUT/$f.mp3"
  ms=$(afinfo "$src" | awk '/estimated duration/{printf "%d", $3*1000}')
  printf ", %s" "$ms" >> "$H"
  echo "$f.mp3  ${ms} ms  $text"
done
echo "};" >> "$H"
echo "static constexpr int VOICE_TRACKS = sizeof(VOICE_MS) / sizeof(VOICE_MS[0]) - 1;" >> "$H"
rm -rf -- "${TMP:?}"
echo "Done: $OUT"
