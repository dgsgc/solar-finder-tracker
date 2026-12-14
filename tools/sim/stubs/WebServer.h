#pragma once
#include <Arduino.h>
#include <functional>
#include <WiFi.h>
struct SimClient { IPAddress remoteIP() { return IPAddress(192, 168, 4, 2); } };  // a phone on the finder's own WiFi
enum HTTPMethod { HTTP_ANY, HTTP_GET, HTTP_POST };
enum { UPLOAD_FILE_START, UPLOAD_FILE_WRITE, UPLOAD_FILE_END, UPLOAD_FILE_ABORTED };
#define CONTENT_LENGTH_UNKNOWN ((size_t)-1)
struct HTTPUpload { int status = 0; uint8_t buf[16]; size_t currentSize = 0, totalSize = 0; };
// Requests come from the sim (simRequest), so its pages and settings can be exercised too.
class WebServer {
 public:
  std::map<std::string, std::function<void()>> routes;
  std::map<std::string, std::string> args;
  int lastCode = 0;
  std::string lastBody;
  HTTPUpload up;
  WebServer(int) {}
  void on(const char* p, int, std::function<void()> f) { routes[p] = f; }
  void on(const char* p, int, std::function<void()> f, std::function<void()>) { routes[p] = f; }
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
