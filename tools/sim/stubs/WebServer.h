#pragma once
#include <Arduino.h>
#include <functional>
#include <WiFi.h>
struct SimClient { IPAddress remoteIP() { return IPAddress(192, 168, 4, 2); } };  // a phone on the finder's own WiFi
enum HTTPMethod { HTTP_ANY, HTTP_GET, HTTP_POST, HTTP_OPTIONS };
enum { UPLOAD_FILE_START, UPLOAD_FILE_WRITE, UPLOAD_FILE_END, UPLOAD_FILE_ABORTED };
#define CONTENT_LENGTH_UNKNOWN ((size_t)-1)
struct HTTPUpload { int status = 0; uint8_t buf[16]; size_t currentSize = 0, totalSize = 0; };
// Requests come from the sim (simRequest), so its pages and settings can be exercised too.
class WebServer {
 public:
  std::map<std::string, std::function<void()>> routes;
  std::map<std::string, std::string> args;
  std::map<std::string, std::function<void()>> uploads;
  std::map<std::string, int> methods;
  HTTPMethod nowMethod = HTTP_POST;
  std::string nowOrigin, nowHost = "sft.local";
  bool keepsOrigin = false;  // as the library: a header not asked for is lost
  int lastCode = 0;
  std::string lastBody;
  HTTPUpload up;
  WebServer(int) {}
  void on(const char* p, int m, std::function<void()> f) { routes[p] = f; methods[p] = m; }
  void on(const char* p, int m, std::function<void()> f, std::function<void()> u) { on(p, m, f); uploads[p] = u; }
  void collectHeaders(const char* keys[], size_t n) { for (size_t i = 0; i < n; i++) if (!strcmp(keys[i], "Origin")) keepsOrigin = true; }
  HTTPMethod method() const { return nowMethod; }
  String hostHeader() const { return String(nowHost); }
  String header(const char* k) const { return !strcmp(k, "Origin") && keepsOrigin ? String(nowOrigin) : String(""); }
  // A request, as the library hands it on: the upload's pieces first, then the page. Gives the answer's code.
  int request(HTTPMethod m, const char* p, std::map<std::string, std::string> a, const char* origin, const char* host = "sft.local") {
    nowMethod = m; args = a; nowOrigin = origin; nowHost = host; lastCode = 0; lastBody.clear();
    if (!routes.count(p) || (methods[p] != HTTP_ANY && methods[p] != m)) return lastCode = 404;
    if (m == HTTP_POST && uploads.count(p))
      for (int s : {UPLOAD_FILE_START, UPLOAD_FILE_WRITE, UPLOAD_FILE_END}) { up.status = s; uploads[p](); }
    routes[p]();
    return lastCode;
  }
  void begin() {}
  void handleClient() {}
  bool hasArg(const char* k) { return args.count(k); }
  String arg(const char* k) { return args.count(k) ? String(args[k]) : String(""); }
  void send(int code, const char*, const char* body) { lastCode = code; lastBody = body; }
  void send(int code, const char* t, const String& body) { send(code, t, body.c_str()); }
  void send_P(int code, const char* t, const char* body) { send(code, t, body); }
  void send_P(int code, const char*, const char* body, size_t n) { lastCode = code; lastBody.assign(body, n); }
  void sendHeader(const char*, const char*, bool = false) {}
  void onNotFound(std::function<void()>) {}
  void setContentLength(size_t) {}
  void sendContent(const char* b, size_t n) { lastBody.append(b, n); }
  void sendContent(const char* b) { lastBody += b; }
  void sendContent(const String& b) { lastBody += b.s; }
  HTTPUpload& upload() { return up; }
  SimClient client() { return SimClient(); }
};
