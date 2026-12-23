// The web server, without its 5 s wait on idle connections. Phones open spare connections ahead of time and send
// nothing on them; the library serves one connection at a time and waits 5 s for each to speak, so the page could
// take 20 s or more to load (22 Dec 2026: 4.9 s for each spare one). Here an idle one is put aside after a moment and
// served when it does speak.
// And without waiting for a phone to take the page: 74 KB doesn't fit the board's send buffer (6 KB), so a phone that
// went quiet half way (a reload, or out of WiFi range) held up the finder, mount moves and all, for 10 s. sendPage()
// passes the page on a piece at a time, only as fast as the phone takes it.
#pragma once
#include <WebServer.h>

#ifdef SFT_SIM
class QuickServer : public WebServer {
 public:
  using WebServer::WebServer;
  void sendPage(const char* type, const char* data, size_t len) { (void)len; send_P(200, type, data); }
};
#else
#include <lwip/sockets.h>
class QuickServer : public WebServer {
 public:
  using WebServer::WebServer;
  // data must stay where it is (flash).
  void sendPage(const char* type, const char* data, size_t len) {
    int k = 0;
    for (int i = 0; i < P; i++) {
      if (!out_[i].left) { k = i; break; }
      if ((int32_t)(out_[i].at - out_[k].at) < 0) k = i;  // none free: the one stuck longest goes
    }
    char h[160];
    const int n = snprintf(h, sizeof h, "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %u\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
                           type, (unsigned)len);
    out_[k].c = _currentClient;
    out_[k].c.write((const uint8_t*)h, n);  // a new connection's buffer is empty: this always fits
    out_[k].p = data; out_[k].left = len; out_[k].at = millis();
  }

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
      if (gone || !o.left) { o.left = 0; o.c = NetworkClient(); }  // sent (what's buffered still goes out), or given up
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
  static constexpr int N = 3;                  // of the board's 16 sockets
  static constexpr uint32_t IDLE_MS = 40, KEEP_MS = 10000;
  static constexpr int P = 3;                  // pages on their way at once
  static constexpr uint32_t STUCK_MS = 8000;
  struct Out { NetworkClient c; const char* p = nullptr; size_t left = 0; uint32_t at = 0; };
  Out out_[P];
  NetworkClient aside_[N];
  uint32_t at_[N] = {0};
};
#endif
