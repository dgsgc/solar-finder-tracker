// Voice (bench test, 9 Dec 2026): a DFPlayer Mini says what the finder is doing, so you don't need the phone.
// The phrases are MP3s on its microSD card (tools/voice/make_sd.sh makes them from tools/voice/phrases.txt),
// /mp3/0001.mp3 ... ; their lengths are in VoiceTracks.h, so the finder knows when one has finished.
//
// Wiring (S3 board only; the CAM board has no free pin): DFPlayer VCC to 5V, GND to GND, RX to GPIO44
// (through 1 kOhm if you have one), speaker to SPK_1 and SPK_2. Nothing back from the player is needed.
// GPIO44 is the board's "RX" pin, free since the USB port carries the serial (CDCOnBoot).
//
// Off by default: Settings > Voice, or the serial / page commands "say N" and "vol N" (0..30).
// The finder speaks on changes it sees in its own state (voiceUpdate in loop), so nothing else calls it.

#include "VoiceTracks.h"

#if defined(CONFIG_IDF_TARGET_ESP32S3) && !defined(SFT_SIM)
#define VOICE_HW 1
constexpr int PIN_VOICE_TX = 44;
#else
#define VOICE_HW 0
#endif

static bool voiceOn = false;
static int voiceVol = 22;            // 0..30
static uint8_t voiceQ[6];            // phrases waiting
static int voiceQn = 0;
static uint32_t voiceBusyUntil = 0;  // the current phrase ends (estimated from its length)
static bool voiceStarted = false;
static uint32_t voiceLastPlay = 0;   // when the last phrase started

bool voiceHw() { return VOICE_HW; }

static void voiceSend(uint8_t cmd, uint16_t arg) {
#if VOICE_HW
  uint8_t b[10] = {0x7E, 0xFF, 0x06, cmd, 0x00, (uint8_t)(arg >> 8), (uint8_t)arg, 0, 0, 0xEF};
  int16_t sum = 0;
  for (int i = 1; i < 7; i++) sum -= b[i];
  b[7] = (uint8_t)((uint16_t)sum >> 8); b[8] = (uint8_t)sum;
  Serial2.write(b, 10);
#else
  (void)cmd; (void)arg;
#endif
}

static void voiceBegin() {
  if (voiceStarted) return;
  voiceStarted = true;
#if VOICE_HW
  Serial2.begin(9600, SERIAL_8N1, -1, PIN_VOICE_TX);
  delay(20);
  voiceSend(0x06, voiceVol);  // volume
#endif
}

void loadVoice() {
  prefs.begin("solarfinder", true);
  voiceOn = prefs.getBool("voice", false);
  voiceVol = prefs.getInt("voicevol", 22);
  prefs.end();
}

void setVoice(bool on) {
  voiceOn = on && VOICE_HW;
  prefs.begin("solarfinder", false); prefs.putBool("voice", voiceOn); prefs.end();
  logMsg(voiceOn ? "Voice on (DFPlayer on GPIO%d)." : "Voice off.", VOICE_HW ? 44 : -1);
}

void setVoiceVol(int v) {
  voiceVol = constrain(v, 0, 30);
  prefs.begin("solarfinder", false); prefs.putInt("voicevol", voiceVol); prefs.end();
  if (voiceStarted) voiceSend(0x06, voiceVol);
}

constexpr uint32_t VOICE_BOOT_MS = 4000;  // the first phrase waits this long after start-up

// Plays phrase n after the ones waiting (voiceSayNow: at once). A phrase already waiting isn't queued twice.
void voiceSay(int n) {
  if (n < 1 || n > VOICE_TRACKS) return;
  if (!VOICE_HW) return;
  voiceBegin();
  for (int i = 0; i < voiceQn; i++) if (voiceQ[i] == n) return;
  if (voiceQn < (int)sizeof(voiceQ)) voiceQ[voiceQn++] = (uint8_t)n;
}

void voiceSayNow(int n) {
  voiceQn = 0; voiceBusyUntil = 0;
  voiceSay(n);
}

void voiceStatusJson(String& out) {
  out += "{\"hw\":"; out += VOICE_HW ? "true" : "false";
  out += ",\"on\":"; out += voiceOn ? "true" : "false";
  out += ",\"vol\":"; out += voiceVol;
  out += "}";
}

// Speaks on changes in the finder's state.
void voiceUpdate() {
  if (!VOICE_HW) return;
  const uint32_t now = millis();
  // Play the next phrase once the last has finished (plus a short gap).
  if (voiceQn && (int32_t)(now - voiceBusyUntil) >= 0) {
    const int n = voiceQ[0];
    memmove(voiceQ, voiceQ + 1, --voiceQn);
    // After a quiet spell the player can doze and ignore a play (9 Dec 2026, the owner's DFPlayer after ~10 min):
    // a volume command first wakes it.
    if (now - voiceLastPlay > 60000UL) { voiceSend(0x06, voiceVol); delay(60); }
    voiceLastPlay = millis();
    voiceSend(0x12, n);  // play /mp3/000n.mp3
    voiceBusyUntil = now + VOICE_MS[n] + 400;
  }
  static bool first = true;
  static Mode lastMode = Mode::IDLE;
  static bool lastHeld = false, lastLink = false, lostSaid = false, tooManySaid = false;
  static McSt lastMc = McSt::OFF;
  static int lastStep = 0, lastMove = 0;
  static bool lastAsk = false;
  static uint32_t sunSeenAt = 0;
  if (!voiceOn) {  // keep up with the state so turning it on doesn't replay old news
    first = true;
    return;
  }
  const bool link = al.open;
  const bool held = mode == Mode::CENTRING && centredCount >= 2;
  const bool ask = mc.st == McSt::SUB && mc.asked;
  const int step = mc.phase ? 0 : mc.spiral, move = mc.phase ? mc.tries : 0;
  if (first) {
    // The DFPlayer reads its card for 1-3 s after power-up and ignores commands until then: from a cold plug-in
    // "Solar finder ready" was lost (11 Dec 2026, in the case). Wait before the first phrase (and its volume).
    if (now < VOICE_BOOT_MS) return;
    first = false;
    voiceSay(1);
    lastMode = mode; lastHeld = held; lastLink = link; lastMc = mc.st; lastStep = step; lastMove = move; lastAsk = ask;
    return;
  }
  if (link && !lastLink) voiceSay(17);
  if (mode != lastMode) {
    if ((mode == Mode::FINDING || mode == Mode::WAITING) && lastMode == Mode::IDLE) { voiceSay(2); voiceSay(3); }
    else if (mode == Mode::CALIBRATING) voiceSay(5);
    else if (mode == Mode::CENTRING && (lastMode == Mode::FINDING || lastMode == Mode::WAITING)) voiceSay(4);
    else if (mode == Mode::ERROR) voiceSay(14);
    else if (mode == Mode::IDLE && lastMode != Mode::ERROR) voiceSay(13);
  }
  if (held && !lastHeld && mc.st == McSt::OFF) voiceSay(6);
  // Lost the Sun: holding, then no Sun for 3 s (said once until it's seen again).
  if (lastSun.found) { sunSeenAt = now; lostSaid = false; }
  else if (mode == Mode::CENTRING && !lostSaid && now - sunSeenAt > 3000) { voiceSay(12); lostSaid = true; }
  // The main camera check
  const bool selfShot = mc.autoSrc && airKeySet();  // the finder takes the Previews itself (MountAirShoot.ino)
  if (ask && !lastAsk && step == 0 && move == 0) voiceSay(mc.autoSrc && !mcReadErr[0] ? (selfShot ? 19 : 7) : 8);
  if (step > lastStep) voiceSay(selfShot ? 20 : 9);
  if (move > lastMove) voiceSay(selfShot ? 21 : 10);
  static bool lastLong = false;
  if (shootLongExp() && !lastLong) voiceSay(22);
  lastLong = shootLongExp();
  if (mc.st != lastMc) {
    if (mc.st == McSt::DONE && lastMc != McSt::OFF && mc.phase) voiceSay(11);
    if (mc.st == McSt::FAIL) voiceSay(15);
  }
  const bool tooMany = strstr(al.err, "too many devices") != nullptr;
  if (tooMany && !tooManySaid) voiceSay(16);
  tooManySaid = tooMany;
  lastMode = mode; lastHeld = held; lastLink = link; lastMc = mc.st; lastStep = step; lastMove = move; lastAsk = ask;
}
