#pragma once
// Simulator stand-in: the access point's DNS server does nothing here.
enum class DNSReplyCode { NoError = 0, NonExistentDomain = 3 };
class DNSServer {
 public:
  template <class A> bool start(int, const char*, A) { return true; }
  void stop() {}
  void setErrorReplyCode(DNSReplyCode) {}
  void processNextRequest() {}
};
