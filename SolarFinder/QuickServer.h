// The web server, without its 5 s wait on idle connections. Phones open spare connections ahead of time and send
// nothing on them; the library serves one connection at a time and waits 5 s for each to speak, so the page could
// take 20 s or more to load (22 Dec 2026: 4.9 s for each spare one). Here an idle one is put aside after a moment and
// served when it does speak.
// And without waiting for a phone to take the page: 74 KB doesn't fit the board's send buffer (6 KB), so a phone that
// went quiet half way (a reload, or out of WiFi range) held up the finder, mount moves and all, for 10 s. sendPage()
// passes the page on a piece at a time, only as fast as the phone takes it. The live view's pictures go the same way,
// with sendOwned() (24 Dec 2026: a phone that dropped off the WiFi half way through one held the finder up for 28 s).
#pragma once
#include <WebServer.h>

#ifdef SFT_SIM
class QuickServer : public WebServer {
 public:
  using WebServer::WebServer;
  void sendPage(const char* type, const char* data, size_t len, bool gz = false, const char* tag = nullptr) { (void)gz; (void)tag; send_P(200, type, data, len); }
  void sendOwned(const char* type, uint8_t* data, size_t len) { setContentLength(len); send(200, type, ""); sendContent((const char*)data, len); free(data); }
};
#else
#include <lwip/sockets.h>
class QuickServer : public WebServer {
 public:
  // For the USB command "net": asked for (all, and the page), and answers not finished (the phone gone, no progress
  // for STUCK_MS, or the place needed for another).
  uint32_t asked = 0, askedMs = 0, pages = 0, pagesMs = 0, gone_ = 0, stuck = 0, pushed = 0;
  void count() {
    asked++; askedMs = millis();
    if (uri() == "/") { pages++; pagesMs = askedMs; }
  }
  // 12 may wait to be let in, not the library's 4: a browser opens many at once, and one turned away tries again only
  // after 1 s, then 2, 4 and so on (ten idle ones made the page take a second, 24 Dec 2026).
  QuickServer(int port) : WebServer(port) { _server = NetworkServer(port, 12); }
  // data must stay where it is (flash).
  void sendPage(const char* type, const char* data, size_t len, bool gz = false, const char* tag = nullptr) { queue(type, data, len, nullptr, gz, tag); }
  // data is from malloc() or ps_malloc(): freed here once it's sent, or given up.
  void sendOwned(const char* type, uint8_t* data, size_t len) { queue(type, (const char*)data, len, data); }

  void handleClient() override {
    const uint32_t now = millis();
    for (Out& o : out_) {
      if (!o.left) continue;
      const int fd = o.c.fd();
      bool gone = fd < 0;
      while (!gone && o.left) {
        const int n = lwip_send(fd, o.p, o.left < 2800 ? o.left : 2800, MSG_DONTWAIT);
        if (n > 0) { o.p += n; o.left -= n; o.at = now; }
        else { gone = n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK) || now - o.at > STUCK_MS; break; }
      }
      if (gone && o.left) { if (now - o.at > STUCK_MS) stuck++; else gone_++; }
      if (gone || !o.left) { o.left = 0; o.c = NetworkClient(); free(o.own); o.own = nullptr; }  // sent (what's buffered still goes out), or given up
    }
    if (_currentStatus == HC_WAIT_READ && now - _statusChange > IDLE_MS && _currentClient.connected() && !_currentClient.available()) {
      // Aside: into a free place, or the oldest one's (that one is closed; the browser opens another if it wants it).
      int k = 0;
      for (int i = 0; i < N; i++) {
        if (!aside_[i]) { k = i; break; }
        if ((int32_t)(at_[i] - at_[k]) < 0) k = i;
      }
      aside_[k] = _currentClient; at_[k] = now;
      _currentClient = NetworkClient();
      _currentStatus = HC_NONE;
    }
    if (_currentStatus == HC_NONE) {
      for (int i = 0; i < N; i++) {
        if (!aside_[i]) continue;
        if (aside_[i].available()) {
          _currentClient = aside_[i]; aside_[i] = NetworkClient();
          _currentStatus = HC_WAIT_READ; _statusChange = now;
          break;
        }
        if (!aside_[i].connected() || now - at_[i] > KEEP_MS) aside_[i] = NetworkClient();
      }
    }
    WebServer::handleClient();
  }

 private:
  void queue(const char* type, const char* data, size_t len, uint8_t* own, bool gz = false, const char* tag = nullptr) {
    int k = 0;
    for (int i = 0; i < P; i++) {
      if (!out_[i].left) { k = i; break; }
      // None free: a picture goes before a page, and the one stuck longest first.
      if (!out_[k].own != !out_[i].own ? out_[i].own != nullptr : (int32_t)(out_[i].at - out_[k].at) < 0) k = i;
    }
    if (out_[k].left) pushed++;
    char e[48] = "Cache-Control: no-store";
    if (tag) snprintf(e, sizeof e, "Cache-Control: no-cache\r\nETag: %s", tag);  // keep it, but ask each time
    char h[256];
    const int n = snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %u\r\n%s\r\n%sConnection: close\r\n\r\n",
                           type, (unsigned)len, e, gz ? "Content-Encoding: gzip\r\n" : "");
    out_[k].c = _currentClient;
    out_[k].c.write((const uint8_t*)h, n);  // a new connection's buffer is empty: this always fits
    free(out_[k].own);  // the one given up, if any
    out_[k].own = own; out_[k].p = data; out_[k].left = len; out_[k].at = millis();
  }

  static constexpr int N = 3;                  // of the board's 16 sockets
  static constexpr uint32_t IDLE_MS = 40, KEEP_MS = 10000;
  static constexpr int P = 3;                  // pages on their way at once
  static constexpr uint32_t STUCK_MS = 8000;
  struct Out { NetworkClient c; const char* p = nullptr; size_t left = 0; uint32_t at = 0; uint8_t* own = nullptr; };
  Out out_[P];
  NetworkClient aside_[N];
  uint32_t at_[N] = {0};
};
#endif
