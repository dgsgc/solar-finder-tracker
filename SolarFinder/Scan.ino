// Setup helpers for the page's mount step (/scan): a list of the WiFi networks the finder can see (so the
// owner taps the ASIAIR's hotspot or the home WiFi instead of typing it), and a search of the home network
// for the ASIAIR (port 4400) or an INDI server (port 7624), which fills in its address. Both run in small
// steps from loop(), so the finder never stops answering. Only while it's stopped.
// If the saved ASIAIR address stops answering (the router gave it a new one), the same search runs by itself;
// one ASIAIR found at a new address is saved, and a Find pressed in the last 90 s carries on.
//   /scan?what=wifi&start=1    start a WiFi scan; /scan?what=wifi     the result so far
//   /scan?what=asiair&start=1  start the ASIAIR search; /scan?what=asiair  progress and addresses found
//   /scan?what=indi&start=1    the same for an INDI server
//   /scan?what=mounts&start=1  every kind at once: ASIAIR and INDI ports, and Alpaca discovery (PC)
// Not built for the Mac simulator (tools/sim/run.sh leaves out Panel.ino to Tft.ino); sim_main.cpp has stand-ins.
#include "lwip/sockets.h"
#include <WiFiUdp.h>

static void airRelocateDone();  // below: the ASIAIR search finished while looking for a moved ASIAIR

// ---------------- WiFi networks ----------------
static bool wsRun = false;
static uint32_t wsAt = 0;
static String wsResult = "{\"busy\":false,\"items\":[],\"err\":\"\"}";

static void wifiScanStart() {
  if (wsRun) return;
  // Still trying to join the saved WiFi: let go first, or the search is refused (seen outdoors, 22 Dec 2026).
  if (pc.ssid[0] && WiFi.status() != WL_CONNECTED) pcWifiPause();
  if (!(WiFi.getMode() & WIFI_STA)) WiFi.mode(WIFI_AP_STA);  // scanning needs the station side; the finder's own WiFi stays up
  if (WiFi.scanNetworks(true) == WIFI_SCAN_FAILED) {
    wsResult = "{\"busy\":false,\"items\":[],\"err\":\"The scan didn't start (the finder may be busy joining a network). Try again in a few seconds.\"}";
    return;
  }
  wsRun = true;
  wsAt = millis();
  wsResult = "{\"busy\":true,\"items\":[],\"err\":\"\"}";
}

static void wifiScanCheck() {
  if (!wsRun) return;
  const int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING && millis() - wsAt < 15000) return;
  wsRun = false;
  if (n < 0) {
    wsResult = "{\"busy\":false,\"items\":[],\"err\":\"The scan didn't finish. Try again.\"}";
    WiFi.scanDelete();
    return;
  }
  // Strongest first, each name once, without the finder's own network or hidden ones; at most 15.
  int idx[64], m = 0;
  for (int i = 0; i < n && m < 64; i++) {
    const String s = WiFi.SSID(i);
    if (!s.length() || s.startsWith(AP_SSID)) continue;
    int j = 0;
    for (; j < m; j++) if (WiFi.SSID(idx[j]) == s) break;
    if (j < m) { if (WiFi.RSSI(i) > WiFi.RSSI(idx[j])) idx[j] = i; continue; }
    idx[m++] = i;
  }
  for (int a = 1; a < m; a++)
    for (int b = a; b > 0 && WiFi.RSSI(idx[b]) > WiFi.RSSI(idx[b - 1]); b--) { const int t = idx[b]; idx[b] = idx[b - 1]; idx[b - 1] = t; }
  String out = "{\"busy\":false,\"err\":\"\",\"items\":[";
  for (int k = 0; k < m && k < 15; k++) {
    if (k) out += ',';
    out += "{\"ssid\":"; jsonStr(out, WiFi.SSID(idx[k]).c_str());
    out += ",\"rssi\":"; out += WiFi.RSSI(idx[k]);
    out += ",\"lock\":"; out += WiFi.encryptionType(idx[k]) != WIFI_AUTH_OPEN ? "true" : "false";
    out += '}';
  }
  out += "]}";
  wsResult = out;
  WiFi.scanDelete();
}

// ---------------- Mounts on the network ----------------
// Tries the mount ports (ASIAIR 4400, INDI 7624, or one of them) on every address of the finder's /24 on the
// second network, a few at a time with non-blocking connects (the S3 has 16 sockets in all and a small ARP
// table; both ports of a host go together, so they share its ARP entry): about 20 s for both ports. A "find
// my mount" search also sends Alpaca discovery (ASCOM Remote on a PC) on both networks and listens meanwhile;
// with no second network joined it only does that (a PC on the finder's own hotspot).
constexpr int      AS_SLOTS = 7;    // of the board's 16 sockets: with more, the page was turned away during a search
constexpr uint32_t AS_WAIT_MS = 400;  // a LAN host answers well within this; no answer = nothing there
constexpr uint32_t AS_DISCOVERY_MS = 1500;
constexpr uint32_t AS_PROBE_MS = 2500;  // an open port must then answer like an ASIAIR or INDI server within this
constexpr int      AS_PROBE_BUF = 128;
constexpr int      AS_MAX_FOUND = 8;
struct ScanHit { uint8_t kind; IPAddress ip; uint16_t port; };  // kind: Drive (ALPACA, ASIAIR, INDI)
static WiFiUDP asUdp;
static struct {
  bool run = false, udp = false;
  uint16_t ports[2] = {AIR_PORT, INDI_PORT};
  int nPorts = 1;
  uint8_t net[3] = {0, 0, 0}, self = 0;
  int next = 0, done = 0, total = 0;  // jobs: host x port
  uint32_t startMs = 0;
  int fd[AS_SLOTS];
  uint8_t host[AS_SLOTS];
  uint16_t port[AS_SLOTS];
  uint32_t at[AS_SLOTS];
  bool probe[AS_SLOTS];  // connected: waiting for its answer
  char pb[AS_SLOTS][AS_PROBE_BUF];
  int pn[AS_SLOTS];
  ScanHit found[AS_MAX_FOUND];
  int nFound = 0;
  char err[120] = "";
} as;

static int scanPct() { return as.total ? as.done * 100 / as.total : (as.run ? min(99, (int)((millis() - as.startMs) * 100 / AS_DISCOVERY_MS)) : 100); }

static void airScanClose(int k) {
  if (as.fd[k] >= 0) lwip_close(as.fd[k]);
  as.fd[k] = -1;
  as.done++;
}

static void scanFound(uint8_t kind, IPAddress ip, uint16_t port) {
  for (int i = 0; i < as.nFound; i++)
    if (as.found[i].kind == kind && (uint32_t)as.found[i].ip == (uint32_t)ip) return;
  if (as.nFound < AS_MAX_FOUND) as.found[as.nFound++] = {kind, ip, port};
}

static uint8_t portKind(uint16_t port) { return port == INDI_PORT ? (uint8_t)Drive::INDI : (uint8_t)Drive::ASIAIR; }

// An open port isn't enough (8 Dec 2026: an INDI simulator in Docker on the Mac was listed as a rig): ask it something
// harmless and list it only if it answers like an ASIAIR (JSON-RPC, a read of its state) or an INDI server (XML).
static void probeStart(int k) {
  const char* q = as.port[k] == INDI_PORT ? "<getProperties version=\"1.7\"/>\n" : "{\"id\":1,\"method\":\"get_app_state\"}\r\n";
  lwip_send(as.fd[k], q, strlen(q), 0);
  as.probe[k] = true; as.pn[k] = 0; as.pb[k][0] = 0; as.at[k] = millis();
}
static bool probeOk(int k) {
  const char* b = as.pb[k];
  if (as.port[k] == INDI_PORT) return strstr(b, "<def") || strstr(b, "<message") || strstr(b, "<set") || strstr(b, "<del");
  return strstr(b, "jsonrpc") || (strstr(b, "\"id\"") && (strstr(b, "\"result\"") || strstr(b, "\"error\"")));
}

// Asks an Alpaca server for its devices: 1 it has a telescope, 0 it hasn't, -1 no clear answer.
static int alpacaHasTelescope(IPAddress ip, uint16_t port) {
  WiFiClient c;
  if (!c.connect(ip, port, 1500)) return -1;
  c.setTimeout(2);
  c.printf("GET /management/v1/configureddevices?ClientID=7&ClientTransactionID=1 HTTP/1.0\r\nHost: %s\r\n\r\n", ip.toString().c_str());
  static char b[1024];
  size_t n = 0;
  const uint32_t until = millis() + 2000;
  while ((int32_t)(until - millis()) > 0 && n + 1 < sizeof(b)) {
    if (c.available()) b[n++] = c.read();
    else if (!c.connected()) break;
    else delay(2);
  }
  b[n] = 0;
  c.stop();
  const char* body = strstr(b, "\r\n\r\n");
  if (!strstr(b, " 200") || !body || !strstr(body, "\"Value\"")) return -1;
  char name[8];
  return apFirstDevice(body + 4, "Telescope", name, sizeof(name)) >= 0 ? 1 : 0;
}

// ports: the TCP ports to try (1 or 2). alpaca: also Alpaca discovery.
static void airScanStart(const uint16_t* ports, int nPorts, bool alpaca) {
  if (as.run || mcBusy()) return;  // not while the check reads the ASIAIR's saved subs
  as.err[0] = 0;
  as.nFound = 0;
  if (mode != Mode::IDLE || tc.active) { snprintf(as.err, sizeof(as.err), "Stop the finder first."); return; }
  const bool sta = WiFi.status() == WL_CONNECTED;
  if (!sta && !alpaca) { snprintf(as.err, sizeof(as.err), "Join the Wi-Fi the mount is on first (Wi-Fi to join, then its password)."); return; }
  as.nPorts = sta ? nPorts : 0;
  for (int i = 0; i < nPorts && i < 2; i++) as.ports[i] = ports[i];
  const IPAddress me = WiFi.localIP();
  as.net[0] = me[0]; as.net[1] = me[1]; as.net[2] = me[2]; as.self = me[3];
  as.next = 0; as.done = 0; as.total = 254 * as.nPorts;
  for (int k = 0; k < AS_SLOTS; k++) { as.fd[k] = -1; as.probe[k] = false; }
  as.udp = false;
  if (alpaca && asUdp.begin(32229)) {
    if (sta) { asUdp.beginPacket(WiFi.broadcastIP(), 32227); asUdp.print("alpacadiscovery1"); asUdp.endPacket(); }
    asUdp.beginPacket(WiFi.softAPBroadcastIP(), 32227); asUdp.print("alpacadiscovery1"); asUdp.endPacket();
    as.udp = true;
  }
  as.startMs = millis();
  as.run = true;
  if (sta) logMsg("Looking for mounts on %u.%u.%u.x…", as.net[0], as.net[1], as.net[2]);
  else logMsg("Looking for a PC (Alpaca) on the finder's own Wi-Fi…");
}
static void airScanStart(uint16_t port) { airScanStart(&port, 1, false); }

static void airScanStep() {
  if (!as.run) return;
  if (mode != Mode::IDLE) {  // started meanwhile: give up the search
    for (int k = 0; k < AS_SLOTS; k++) if (as.fd[k] >= 0) airScanClose(k);
    if (as.udp) { asUdp.stop(); as.udp = false; }
    as.run = false;
    snprintf(as.err, sizeof(as.err), "Stopped: the finder started.");
    return;
  }
  const uint32_t now = millis();
  // Alpaca discovery answers
  while (as.udp && asUdp.parsePacket()) {
    char b[80];
    const int len = asUdp.read(b, sizeof(b) - 1);
    b[len > 0 ? len : 0] = 0;
    double port;
    if (apNumber(b, "AlpacaPort", &port)) scanFound((uint8_t)Drive::ALPACA, asUdp.remoteIP(), (uint16_t)port);
  }
  // Check the ones in flight: connected, refused, or no answer in time.
  fd_set wr;
  FD_ZERO(&wr);
  int maxFd = -1;
  // Connected ones: read their answer
  for (int k = 0; k < AS_SLOTS; k++) {
    if (as.fd[k] < 0 || !as.probe[k]) continue;
    const int n = lwip_recv(as.fd[k], as.pb[k] + as.pn[k], AS_PROBE_BUF - 1 - as.pn[k], MSG_DONTWAIT);
    if (n > 0) {
      as.pn[k] += n; as.pb[k][as.pn[k]] = 0;
      if (probeOk(k)) { scanFound(portKind(as.port[k]), IPAddress(as.net[0], as.net[1], as.net[2], as.host[k]), as.port[k]); as.probe[k] = false; airScanClose(k); }
      else if (as.pn[k] >= AS_PROBE_BUF - 1) { as.probe[k] = false; airScanClose(k); }
    } else if (n == 0 || (errno != EWOULDBLOCK && errno != EAGAIN) || now - as.at[k] > AS_PROBE_MS) { as.probe[k] = false; airScanClose(k); }
  }
  for (int k = 0; k < AS_SLOTS; k++) if (as.fd[k] >= 0 && !as.probe[k]) { FD_SET(as.fd[k], &wr); maxFd = max(maxFd, as.fd[k]); }
  if (maxFd >= 0) {
    timeval tv = {0, 0};
    if (lwip_select(maxFd + 1, nullptr, &wr, nullptr, &tv) < 0) FD_ZERO(&wr);
    for (int k = 0; k < AS_SLOTS; k++) {
      if (as.fd[k] < 0 || as.probe[k]) continue;
      if (FD_ISSET(as.fd[k], &wr)) {
        int e = 0;
        socklen_t l = sizeof(e);
        if (lwip_getsockopt(as.fd[k], SOL_SOCKET, SO_ERROR, &e, &l) == 0 && e == 0) probeStart(k);
        else airScanClose(k);
      } else if (now - as.at[k] > AS_WAIT_MS) {
        airScanClose(k);
      }
    }
  }
  // Start more: job j is host j / nPorts + 1, port j % nPorts.
  for (int k = 0; k < AS_SLOTS && as.next < as.total; k++) {
    if (as.fd[k] >= 0) continue;
    const uint8_t h = as.next / as.nPorts + 1;
    const uint16_t pt = as.ports[as.next % as.nPorts];
    as.next++;
    if (h == as.self) { as.done++; continue; }
    const int s = lwip_socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) { as.next--; break; }  // out of sockets for now: try again next pass
    lwip_fcntl(s, F_SETFL, lwip_fcntl(s, F_GETFL, 0) | O_NONBLOCK);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(pt);
    a.sin_addr.s_addr = (uint32_t)IPAddress(as.net[0], as.net[1], as.net[2], h);
    as.fd[k] = s; as.host[k] = h; as.port[k] = pt; as.at[k] = now;
    const int r = lwip_connect(s, (sockaddr*)&a, sizeof(a));
    if (r == 0) probeStart(k);
    else if (errno != EINPROGRESS) airScanClose(k);
  }
  bool busy = as.next < as.total || (as.udp && now - as.startMs < AS_DISCOVERY_MS);
  for (int k = 0; k < AS_SLOTS; k++) busy |= as.fd[k] >= 0;
  if (!busy) {
    as.run = false;
    if (as.udp) { asUdp.stop(); as.udp = false; }
    // An ASIAIR also runs an Alpaca server (port 32323, cameras only: 9 Dec 2026, 2600MC Air). When its own port 4400
    // turns the probe away (the ASIAIR allows few devices at once, and the finder may already hold a link), it
    // would be listed as a PC and chosen. An Alpaca server at the address of a known ASIAIR is that ASIAIR.
    for (int i = 0; i < as.nFound; i++) {
      if (as.found[i].kind != (uint8_t)Drive::ALPACA) continue;
      // ...or the saved one: right after a start-up or a WiFi change the link hasn't opened, so airIp() is still empty
      // (11 Dec 2026: a WiFi change on the page found only the ASIAIR's Alpaca server and switched to PC mode).
      IPAddress saved;
      bool air = airMode() && ((uint32_t)airIp() == (uint32_t)as.found[i].ip ||
                               (saved.fromString(pc.host) && (uint32_t)saved == (uint32_t)as.found[i].ip));
      for (int j = 0; j < as.nFound && !air; j++)
        air = as.found[j].kind == (uint8_t)Drive::ASIAIR && (uint32_t)as.found[j].ip == (uint32_t)as.found[i].ip;
      if (!air) continue;
      as.found[i].kind = (uint8_t)Drive::ASIAIR; as.found[i].port = AIR_PORT;
      for (int j = 0; j < as.nFound; j++)  // drop the duplicate
        if (j != i && as.found[j].kind == (uint8_t)Drive::ASIAIR && (uint32_t)as.found[j].ip == (uint32_t)as.found[i].ip) {
          as.found[j] = as.found[--as.nFound];
          if (j < i) i--;
          break;
        }
    }
    // An Alpaca server with no telescope (mount) device isn't a mount (11 Dec 2026: the dew controller, and an ASIAIR's
    // camera-only server, were listed as PCs). Asked once each, with a short wait.
    for (int i = 0; i < as.nFound; i++) {
      if (as.found[i].kind != (uint8_t)Drive::ALPACA) continue;
      if (alpacaHasTelescope(as.found[i].ip, as.found[i].port) != 0) continue;  // yes, or couldn't tell: keep it
      logMsg("Left out %s:%u: an Alpaca server with no mount (telescope) device.", as.found[i].ip.toString().c_str(), as.found[i].port);
      as.found[i--] = as.found[--as.nFound];
    }
    if (!as.nFound) logMsg("No mount found.");
    for (int i = 0; i < as.nFound; i++)
      logMsg("Found %s at %s:%u", as.found[i].kind == (uint8_t)Drive::ASIAIR ? "an ASIAIR" : as.found[i].kind == (uint8_t)Drive::INDI ? "an INDI server" : "a PC (Alpaca)",
             as.found[i].ip.toString().c_str(), as.found[i].port);
    airRelocateDone();
  }
}

// ---------------- The ASIAIR moved ----------------
static struct { bool on = false; char oldHost[40] = ""; } rl;

bool airRelocating() { return rl.on; }
int airRelocatePct() { return rl.on ? scanPct() : -1; }

// After a connection got no answer: search this WiFi if the saved address is a plain address on it.
static void airRelocateCheck() {
  if (!airNoAnswer) return;
  airNoAnswer = false;
  if (!airMode() || !pc.host[0] || as.run || mode != Mode::IDLE || WiFi.status() != WL_CONNECTED) return;
  IPAddress h;
  if (!h.fromString(pc.host)) return;  // a name, not an address
  const IPAddress me = WiFi.localIP();
  if (h[0] != me[0] || h[1] != me[1] || h[2] != me[2]) return;  // not on this WiFi's /24
  strlcpy(rl.oldHost, pc.host, sizeof(rl.oldHost));
  logMsg("No answer from the ASIAIR at %s: looking for it on this Wi-Fi (its address may have changed).", pc.host);
  airScanStart(AIR_PORT);
  rl.on = as.run;
}

static void airRelocateDone() {
  if (!rl.on) return;
  rl.on = false;
  char b[24];
  if (as.nFound == 1) strlcpy(b, as.found[0].ip.toString().c_str(), sizeof(b));
  if (as.nFound == 1 && strcmp(b, rl.oldHost)) {
    strlcpy(pc.host, b, sizeof(pc.host));
    pcSave();
    al.open = false;
    al.err[0] = 0;
    logMsg("Found the ASIAIR at a new address, %s: saved.", b);
    if (findPressedMs && millis() - findPressedMs < 90000 && mode == Mode::IDLE) {
      logMsg("Carrying on with Find.");
      nextBody = askedBody;  // the Moon if that was asked for, never the Sun instead
      startFinder();
    }
  } else if (as.nFound == 0) {
    snprintf(al.err, sizeof(al.err), "No answer from the ASIAIR at %s, and no ASIAIR found on this Wi-Fi. Is it switched on, and on this Wi-Fi?", rl.oldHost);
  } else if (as.nFound > 1) {
    snprintf(al.err, sizeof(al.err), "No answer from the ASIAIR at %s, and more than one ASIAIR is on this Wi-Fi: pick yours under Settings, Mount and Wi-Fi", rl.oldHost);
  }
}

// ---------------- Web ----------------
void scanUpdate() {
  wifiScanCheck();
  airRelocateCheck();
  airScanStep();
}

void handleScan() {
  const bool start = server.hasArg("start");
  String out;
  const String what = server.arg("what");
  if (what == "mounts" || what == "asiair" || what == "indi") {
    if (start) {
      if (what == "mounts") { const uint16_t p[2] = {AIR_PORT, INDI_PORT}; airScanStart(p, 2, true); }
      else airScanStart(what == "indi" ? INDI_PORT : AIR_PORT);
    }
    out = "{\"busy\":";
    out += as.run ? "true" : "false";
    out += ",\"pct\":"; out += scanPct();
    out += ",\"err\":"; jsonStr(out, as.err);
    out += ",\"net\":";
    char b[48];
    snprintf(b, sizeof(b), "%u.%u.%u.x", as.net[0], as.net[1], as.net[2]);
    jsonStr(out, b);
    // Each mount: kind (1 PC/Alpaca, 2 ASIAIR, 3 INDI), address, port, and gw when it's the network's gateway
    // (the ASIAIR on its own hotspot: the page leaves the address blank then, so it follows the hotspot).
    const IPAddress gw = WiFi.status() == WL_CONNECTED ? WiFi.gatewayIP() : IPAddress();
    out += ",\"items\":[";
    for (int i = 0; i < as.nFound; i++) {
      if (i) out += ',';
      out += "{\"kind\":"; out += as.found[i].kind;
      out += ",\"addr\":"; jsonStr(out, as.found[i].ip.toString().c_str());
      out += ",\"port\":"; out += as.found[i].port;
      out += ",\"gw\":"; out += (uint32_t)as.found[i].ip == (uint32_t)gw ? "true" : "false";
      out += '}';
    }
    out += "]}";
  } else {
    if (start) {
      if (mode != Mode::IDLE || tc.active) wsResult = "{\"busy\":false,\"items\":[],\"err\":\"Stop the finder first.\"}";
      else wifiScanStart();
    }
    out = wsResult;
  }
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", out);
}
