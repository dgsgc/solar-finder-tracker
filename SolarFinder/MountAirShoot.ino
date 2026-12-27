// ASIAIR mode: the finder takes the main camera's Preview and saves it itself (port 4700), so the main
// camera check needs no taps in the ASIAIR app. Tried from the Mac on a 2600MC Air on 10 Dec 2026
//
// Port 4700 answers only after ZWO's key handshake: get_verify_str -> sign the string (RSA, PKCS#1 v1.5,
// SHA-1) -> verify_client [signature, string]. The key is inside ZWO's app and isn't ours to ship, so each
// user takes it from their own copy of the app (as for the Plan Sender) and uploads the .pem file on the
// finder's page once. No key: the user takes the Preview and presses Save, as before.
//
// One shot: get_app_state (the app must be on Preview, with nothing running but a plate solve or annotation
// from the last Preview), get_camera_exp_and_bin (refused over SHOOT_MAX_EXP_US: the exposure is the
// user's, set for their filter; owner, 10 Dec 2026), start_exposure ["light"], wait for the Exposure event
// "complete", save_image, wait for SaveImage "complete". Thumbs.ino then reads the saved thumbnail as usual.
// It never runs on any page but Preview. The exposure (owner, 10 Dec 2026): the one set in the app if it's 1 s or
// less; if it's longer (left from a night's imaging, say), the one learned from the last saved Preview that showed
// the Sun (its file name says it: ..._100.0ms_...), set for the shot with set_control_value ["Exposure", us] and
// the user's put back straight after; with nothing learned yet, SHOOT_DEFAULT_US (3 ms: white-light OD 5 film or
// glass, H-alpha and Ca-K all image the disc at a few ms; owner, 10 Dec 2026). If a Preview at the default shows no
// Sun, MainCam.ino asks the user for an exposure instead of searching (shootDefaultFailed), and for the rest of the
// session a long app exposure with nothing learned is refused, as before.

#ifndef SFT_SIM
#include <mbedtls/pk.h>
#include <mbedtls/sha1.h>
#include <mbedtls/base64.h>
#include <esp_random.h>
#endif

constexpr uint16_t AIR_CMD_PORT = 4700;
constexpr uint32_t SHOOT_MAX_EXP_US = 1000000;  // longer app exposures aren't used: the learned or default one is
constexpr uint32_t SHOOT_DEFAULT_US = 3000;      // the starting exposure with nothing learned yet
constexpr uint32_t SHOOT_REPLY_MS = 15000;  // the handshake took 6 s once through the relay (10 Dec 2026)
constexpr uint32_t SHOOT_SAVE_MS = 20000;

static char airKeyPem[2000] = "";
static WiFiClient shC;
static ShSt shSt = ShSt::OFF;
static uint32_t shAt = 0, shBeat = 0, shExpUs = 0;
static char shBuf[2048];
static int shN = 0;
static bool shOver = false;  // the line being read didn't fit: skip to its end
static char shMsg[180] = "";
static bool shLong = false;  // the last shot was refused: exposure too long
static char shFile[96] = "";
static uint32_t shLearnUs = 0;  // learned from a saved Preview that showed the Sun (prefs "shexp"); 0 none
static uint32_t shOrigUs = 0;   // the user's exposure, to put back after a shot at the learned one; 0 none
static bool shAtDefault = false;  // the last shot used SHOOT_DEFAULT_US
// The Moon or a planet (26 Dec 2026): the app's exposure if it suits, else one that does; nothing is learned for the Sun.
static uint32_t shMaxUs = SHOOT_MAX_EXP_US;  // this shot's longest
static void shNightRange(uint32_t* lo, uint32_t* hi, uint32_t* use) {
  if (findBody == SkyBody::MOON) { *lo = 200; *hi = 20000; *use = 3000; }
  else { *lo = 200000; *hi = 2000000; *use = 1000000; }
}
static bool shNoDefault = false;  // a Preview at the default showed no Sun: don't use it again this session

void loadAirKey() {
  prefs.begin("solarfinder", true);
  prefs.getString("airkey", airKeyPem, sizeof(airKeyPem));
  shLearnUs = prefs.getUInt("shexp", 0);
  prefs.end();
}
uint32_t shootLearnedUs() { return shLearnUs; }
static void shSaveLearn(uint32_t us) { shLearnUs = us; prefs.begin("solarfinder", false); prefs.putUInt("shexp", us); prefs.end(); }
// A saved Preview showed the Sun at this exposure: remembered for when the app is left on a long one.
void shootLearn(uint32_t us) {
  if (!us || us > SHOOT_MAX_EXP_US || us == shLearnUs || findBody != SkyBody::SUN) return;
  shSaveLearn(us);
  logMsg("Sun exposure learned: %.4g s (used when the ASIAIR app is set over 1 s).", us / 1e6);
}
bool shootUsedDefault() { return shAtDefault; }
void shootDefaultFailed() { shNoDefault = true; }
void shootForget() { if (shLearnUs) { shSaveLearn(0); logMsg("Learned Sun exposure forgotten."); } }

// The exposure in an ASIAIR file name ("Preview_Sun_100.0ms_Bin1_..." or "..._30.0s_..."), in us; 0 if none.
uint32_t expFromName(const char* n) {
  for (const char* p = n; *p; p++) {
    if (*p != '_' || !isdigit((unsigned char)p[1])) continue;
    char* e;
    const double v = strtod(p + 1, &e);
    if (!strncmp(e, "us_", 3)) return (uint32_t)v;
    if (!strncmp(e, "ms_", 3)) return (uint32_t)(v * 1000 + 0.5);
    if (!strncmp(e, "s_", 2)) return (uint32_t)(v * 1e6 + 0.5);
  }
  return 0;
}
bool airKeySet() { return airKeyPem[0] != 0; }

#ifndef SFT_SIM
static int shRng(void*, unsigned char* b, size_t n) { esp_fill_random(b, n); return 0; }
// Signs msg with the key: base64 of the RSA signature. False if the key can't be used.
static bool shSign(const char* key, const char* msg, char* out, size_t outN) {
  mbedtls_pk_context pk;
  mbedtls_pk_init(&pk);
  int r = mbedtls_pk_parse_key(&pk, (const unsigned char*)key, strlen(key) + 1, nullptr, 0, shRng, nullptr);
  if (!r && !mbedtls_pk_can_do(&pk, MBEDTLS_PK_RSA)) r = -1;
  uint8_t h[20], sig[512];
  size_t sl = 0, ol = 0;
  if (!r) r = mbedtls_sha1((const unsigned char*)msg, strlen(msg), h);
  if (!r) r = mbedtls_pk_sign(&pk, MBEDTLS_MD_SHA1, h, sizeof(h), sig, sizeof(sig), &sl, shRng, nullptr);
  if (!r) r = mbedtls_base64_encode((unsigned char*)out, outN, &ol, sig, sl);
  mbedtls_pk_free(&pk);
  return !r;
}
#else
static bool shSign(const char* key, const char*, char* out, size_t n) { strlcpy(out, "c2lt", n); return strstr(key, "PRIVATE KEY") != nullptr; }
#endif

// From the page: the .pem file's text. Empty clears it. Returns an error, or nullptr when saved.
const char* setAirKey(const char* pem) {
  if (!pem || !pem[0]) {
    airKeyPem[0] = 0;
    prefs.begin("solarfinder", false); prefs.remove("airkey"); prefs.end();
    logMsg("ASIAIR key removed: take the main camera's Previews in the ASIAIR app.");
    return nullptr;
  }
  if (strlen(pem) >= sizeof(airKeyPem) || !strstr(pem, "-----BEGIN") || !strstr(pem, "PRIVATE KEY-----")) return "That isn't a key file (.pem)";
  char sig[400];
  if (!shSign(pem, "test", sig, sizeof(sig))) return "That key can't be used: it must be the ASIAIR app's RSA key";
  strlcpy(airKeyPem, pem, sizeof(airKeyPem));
  prefs.begin("solarfinder", false); prefs.putString("airkey", airKeyPem); prefs.end();
  logMsg("ASIAIR key saved: the finder takes the main camera's Previews itself.");
  return nullptr;
}

static void shSend(const char* method, const char* params = nullptr) {
  static uint32_t id = 1;
  if (params) shC.printf("{\"id\":%lu,\"method\":\"%s\",\"params\":%s}\r\n", (unsigned long)++id, method, params);
  else shC.printf("{\"id\":%lu,\"method\":\"%s\"}\r\n", (unsigned long)++id, method);
  shBeat = millis();
}

static void shTo(ShSt s) { shSt = s; shAt = millis(); }

static void shSetExp(uint32_t us) { char p[40]; snprintf(p, sizeof(p), "[\"Exposure\",%lu]", (unsigned long)us); shSend("set_control_value", p); }

static void shFail(const char* fmt, ...) {
  va_list a; va_start(a, fmt); vsnprintf(shMsg, sizeof(shMsg), fmt, a); va_end(a);
  logMsg("Main camera Preview: %s", shMsg);
  if (shOrigUs && shC.connected()) { shSetExp(shOrigUs); delay(50); logMsg("Your exposure (%.4g s) put back.", shOrigUs / 1e6); }
  shOrigUs = 0;
  shC.stop();
  shTo(ShSt::FAIL);
}

// Starts one Preview and Save. False if there's no key or no ASIAIR (then the user takes it).
bool shootStart() {
  if (!airKeySet() || !airMode() || !(uint32_t)airIp()) return false;
  if (shSt != ShSt::OFF && shSt != ShSt::DONE && shSt != ShSt::FAIL) return true;  // one already going
  shMsg[0] = 0; shFile[0] = 0; shLong = false; shN = 0; shOver = false; shOrigUs = 0; shAtDefault = false;
  IPAddress ip = airIp();
  uint16_t port = AIR_CMD_PORT;
  airCmdRoute(&ip, &port);  // through Astro Rig Monitor's relay when the mount link uses it
  if (!runAside([&] { return shC.connect(ip, port, 3000) || shC.connect(ip, port, 3000); })) {
    shFail("the ASIAIR's command port (%s:%u) didn't answer", ip.toString().c_str(), port);
    shSt = ShSt::OFF;
    return false;
  }
  shSend("test_connection");
  shSend("get_verify_str");
  shTo(ShSt::HELLO);
  logMsg("Main camera Preview: asking the ASIAIR (%s:%u).", ip.toString().c_str(), port);
  return true;
}

void shootStop() {
  if (shSt == ShSt::OFF) return;
  // Stopped part way through: the user's exposure goes back first.
  if (shOrigUs && shC.connected()) { shSetExp(shOrigUs); delay(150); logMsg("Your exposure (%.4g s) put back.", shOrigUs / 1e6); }
  shOrigUs = 0;
  shC.stop(); shSt = ShSt::OFF;
}
bool shootLongExp() { return shLong; }
const char* shootMsg() { return shMsg; }

// The name of the object holding the value at p ("capture" for ..."capture":{..."is_working":true).
static void shOwner(const char* line, const char* p, char* out, size_t n) {
  out[0] = 0;
  int depth = 0;
  for (const char* q = p; q > line; q--) {
    if (*q == '}') depth++;
    else if (*q == '{') {
      if (depth) { depth--; continue; }
      const char* e = q - 1;
      while (e > line && (*e == ' ' || *e == ':')) e--;
      if (*e != '"') return;
      const char* s = e - 1;
      while (s > line && *s != '"') s--;
      const size_t l = min((size_t)(e - s - 1), n - 1);
      memcpy(out, s + 1, l); out[l] = 0;
      return;
    }
  }
}

// One whole line from the ASIAIR.
static void shLine(const char* l) {
  if (strstr(l, "maximum number of connections")) { shFail("the ASIAIR has too many devices connected"); return; }
  char method[40] = "", ev[24] = "", st[24] = "";
  const bool isEvent = apString(l, "Event", ev, sizeof(ev));
  if (!isEvent) apString(l, "method", method, sizeof(method));
  double code = 0;
  apNumber(l, "code", &code);
  switch (shSt) {
    case ShSt::HELLO:
      if (strcmp(method, "get_verify_str")) return;
      {
        char ch[80] = "";
        const char* r = apFind(l, "result");
        if (!apStringAt(r, ch, sizeof(ch))) apString(l, "str", ch, sizeof(ch));
        if (!ch[0]) { shFail("the ASIAIR didn't send its handshake"); return; }
        char sig[400], params[520];
        if (!shSign(airKeyPem, ch, sig, sizeof(sig))) { shFail("the ASIAIR key can't be used: upload it again under Settings"); return; }
        snprintf(params, sizeof(params), "[\"%s\",\"%s\"]", sig, ch);
        shSend("verify_client", params);
        shTo(ShSt::VERIFY);
      }
      return;
    case ShSt::VERIFY:
      if (strcmp(method, "verify_client")) return;
      if (code) { shFail("the ASIAIR didn't accept the key (code %d): it may be from another version of the app", (int)code); return; }
      shSend("get_app_state");
      shTo(ShSt::CHECK);
      return;
    case ShSt::CHECK: {
      if (strcmp(method, "get_app_state")) return;
      char page[24] = "";
      apString(l, "page", page, sizeof(page));
      if (strcmp(page, "preview")) { shFail("the ASIAIR app is on %s, not Preview: switch it to Preview", page[0] ? page : "another page"); return; }
      // Anything running, except a plate solve or annotation still going from the last Preview (a new one stops those).
      for (const char* p = strstr(l, "\"is_working\""); p; p = strstr(p + 1, "\"is_working\"")) {
        bool on = false;
        if (!apBool(p, "is_working", &on) || !on) continue;
        char who[24];
        shOwner(l, p, who, sizeof(who));
        if (!strcmp(who, "solve") || !strcmp(who, "annotate")) continue;
        shFail("the ASIAIR is busy (%s)", who[0] ? who : "working");
        return;
      }
      shSend("get_camera_exp_and_bin");
      shTo(ShSt::EXP);
      return;
    }
    case ShSt::EXP: {
      if (strcmp(method, "get_camera_exp_and_bin")) return;
      double us = -1;
      if (code == 318) { shFail("the main camera isn't connected in the ASIAIR app"); return; }
      if (code || !apNumber(l, "exposure", &us) || us < 0) { shFail("the ASIAIR didn't say its exposure (code %d)", (int)code); return; }
      shExpUs = (uint32_t)us;
      shMaxUs = SHOOT_MAX_EXP_US;
      if (findBody != SkyBody::SUN) {
        uint32_t lo, hi, use;
        shNightRange(&lo, &hi, &use);
        shMaxUs = hi;
        if (shExpUs < lo || shExpUs > hi) {
          logMsg("Main camera Preview: the app is set to %.4g s; using %.4g s for %s (yours is put back after).", shExpUs / 1e6, use / 1e6, bodyThe());
          shOrigUs = shExpUs;
          shExpUs = use;
          shSetExp(use);
          shTo(ShSt::SETEXP);
          return;
        }
      }
      if (shExpUs > shMaxUs && (shLearnUs || !shNoDefault)) {
        shAtDefault = !shLearnUs;
        if (shAtDefault) logMsg("Main camera Preview: the app is set to %.4g s; using the starting exposure, %.4g s (yours is put back after).", shExpUs / 1e6, SHOOT_DEFAULT_US / 1e6);
        else logMsg("Main camera Preview: the app is set to %.4g s; using %.4g s from the last Preview that showed the Sun (yours is put back after).", shExpUs / 1e6, shLearnUs / 1e6);
        shOrigUs = shExpUs;
        shExpUs = shAtDefault ? SHOOT_DEFAULT_US : shLearnUs;
        shSetExp(shExpUs);
        shTo(ShSt::SETEXP);
        return;
      }
      if (shExpUs > shMaxUs) {
        shLong = true;
        if (shExpUs >= 10000000) shFail("Your Preview exposure is %lu s: too long for the Sun. Set a short one in the ASIAIR app (under 1 s), then take a Preview and press Save.", (unsigned long)(shExpUs / 1000000));
        else shFail("Your Preview exposure is %.1f s: too long for the Sun. Set a short one in the ASIAIR app (under 1 s), then take a Preview and press Save.", shExpUs / 1e6);
        return;
      }
      shSend("start_exposure", "[\"light\"]");
      shTo(ShSt::START);
      return;
    }
    case ShSt::SETEXP:
      if (strcmp(method, "set_control_value")) return;
      if (code) { shOrigUs = 0; shFail("the ASIAIR didn't take the exposure (code %d)", (int)code); return; }
      shSend("start_exposure", "[\"light\"]");
      shTo(ShSt::START);
      return;
    case ShSt::START:
      if (!strcmp(method, "start_exposure")) {
        if (code) { shFail("the ASIAIR didn't start the Preview (code %d)", (int)code); return; }
        shTo(ShSt::EXPOSING);
      }
      [[fallthrough]];
    case ShSt::EXPOSING:
      if (strcmp(ev, "Exposure")) return;
      apString(l, "state", st, sizeof(st));
      if (!strcmp(st, "start")) {
        double us = 0;
        if (apNumber(l, "exp_us", &us) && us > shMaxUs) {  // in case the exposure changed meanwhile
          shSend("stop_exposure");
          shLong = true;
          shFail("Your Preview exposure is %.1f s: too long for the Sun. Set a short one in the ASIAIR app (under 1 s), then take a Preview and press Save.", us / 1e6);
        }
      } else if (!strcmp(st, "fail")) shFail("the Preview failed (code %d)", (int)code);
      else if (!strcmp(st, "complete")) { shSend("save_image"); shTo(ShSt::SAVING); }
      return;
    case ShSt::SAVING:
      if (!strcmp(method, "save_image") && code) { shFail("the ASIAIR didn't save the Preview (code %d)", (int)code); return; }
      if (strcmp(ev, "SaveImage")) return;
      apString(l, "state", st, sizeof(st));
      if (!strcmp(st, "fail")) { shFail("the ASIAIR couldn't save the Preview (code %d)", (int)code); return; }
      if (!strcmp(st, "complete")) {
        apString(l, "filename", shFile, sizeof(shFile));
        logMsg("Main camera Preview taken and saved (%.4g s): %s.", shExpUs / 1e6, shFile);
        if (shOrigUs) { shSetExp(shOrigUs); shTo(ShSt::RESTORE); return; }
        shC.stop();
        shTo(ShSt::DONE);
      }
      return;
    case ShSt::RESTORE:
      if (strcmp(method, "set_control_value")) return;
      if (code) logMsg("Main camera Preview: your exposure (%.4g s) couldn't be put back (code %d): set it in the ASIAIR app.", shOrigUs / 1e6, (int)code);
      else logMsg("Your exposure (%.4g s) put back.", shOrigUs / 1e6);
      shOrigUs = 0;
      shC.stop();
      shTo(ShSt::DONE);
      return;
    default: return;
  }
}

// Each loop while a shot runs: 1 saved, -1 failed (shootMsg() says why), 0 still going, -2 none running.
int shootPoll() {
  if (shSt == ShSt::OFF) return -2;
  if (shSt == ShSt::DONE) { shSt = ShSt::OFF; return 1; }
  if (shSt == ShSt::FAIL) { shSt = ShSt::OFF; return -1; }
  for (int k = 0; k < 4096 && shC.available(); k++) {
    const char c = shC.read();
    if (c == '\r') continue;
    if (c != '\n') { if (shN + 1 < (int)sizeof(shBuf)) shBuf[shN++] = c; else shOver = true; continue; }
    shBuf[shN] = 0;
    const bool skip = shOver;
    shN = 0; shOver = false;
    if (!skip) shLine(shBuf);
    if (shSt == ShSt::DONE) { shSt = ShSt::OFF; return 1; }
    if (shSt == ShSt::FAIL) { shSt = ShSt::OFF; return -1; }
  }
  const uint32_t now = millis();
  if (!shC.connected() && !shC.available()) { shFail("the ASIAIR closed the command link"); return 0; }
  const uint32_t limit = shSt == ShSt::EXPOSING || shSt == ShSt::START ? shExpUs / 1000 + SHOOT_SAVE_MS
                       : shSt == ShSt::SAVING ? SHOOT_SAVE_MS : SHOOT_REPLY_MS;
  if (now - shAt > limit) {
    if (shSt == ShSt::RESTORE) { logMsg("Main camera Preview: no answer putting your exposure back: check it in the ASIAIR app."); shOrigUs = 0; shC.stop(); shTo(ShSt::OFF); return 1; }
    if (shSt == ShSt::VERIFY || shSt == ShSt::CHECK) shFail("the ASIAIR didn't answer: it may not accept this key");
    else shFail("no answer from the ASIAIR");
    return 0;
  }
  if (now - shBeat > 3000) shSend("test_connection");
  return 0;
}
