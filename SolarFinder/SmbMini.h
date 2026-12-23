// SmbMini: the smallest SMB2 client that reads one file from a guest share (the ASIAIR's "EMMC Images").
// SMB 2.0.2 / 2.1 only, guest or anonymous sign-in (NTLMSSP in SPNEGO), no signing, no encryption.
// Lists a folder (newest entry matching a pattern) and reads a small file. Portable: the transport is
// passed in (WiFiClient on the finder, POSIX sockets for tests on the Mac).
#pragma once
#include <stdint.h>
#include <stddef.h>

struct SmbIo {
  virtual bool connect(const char* host, uint16_t port, uint32_t timeoutMs) = 0;
  virtual int write(const uint8_t* p, size_t n) = 0;                       // bytes written, <0 error
  virtual int read(uint8_t* p, size_t n, uint32_t timeoutMs) = 0;          // bytes read (>0), 0 timeout, <0 closed
  virtual void close() = 0;
  virtual ~SmbIo() {}
};

struct SmbEntry {
  char name[128];       // UTF-8 (ASCII kept, others as '?')
  uint64_t mtime = 0;   // Windows FILETIME (100 ns since 1601)
  uint64_t size = 0;
  bool dir = false;
};

class SmbMini {
 public:
  SmbMini(SmbIo& io, uint8_t* buf, size_t bufSize) : io_(io), buf_(buf), cap_(bufSize) {}
  // Connects, signs in as guest (anonymous if that fails) and opens the share. host: an IP or name.
  bool open(const char* host, const char* share, uint32_t timeoutMs = 4000);
  // The newest entry (by last write) in dir ("" = the share's top) whose name matches pattern ("*", "*_thn.jpg").
  // dirsOnly: only folders ("." and ".." skipped). Returns false on error, or with out->name empty if none.
  bool newest(const char* dir, const char* pattern, bool dirsOnly, SmbEntry* out);
  // Reads a whole file (path relative to the share, '\' or '/' separators) into dst. Returns its size,
  // or -1 on error (or if it's bigger than max).
  long readFile(const char* path, uint8_t* dst, size_t max);
  // Parts of a big file (the saved sub itself): open it, read len bytes at an offset (len up to partMax()), close it.
  bool openFile(const char* path, uint8_t fid[16], uint64_t* size) { return ready() && create(path, false, fid, size); }
  long readAt(const uint8_t fid[16], uint64_t at, uint8_t* dst, size_t len);  // bytes read, -1 on error
  bool closeFile(const uint8_t fid[16]) { return closeFid(fid); }
  size_t partMax() const { const size_t room = cap_ - 4 - 64 - 16 - 64; return room < maxRead_ ? room : maxRead_; }
  void close();
  const char* err() const { return err_; }
  uint16_t dialect() const { return dialect_; }
  bool guest() const { return guestFlag_; }

 private:
  bool exchange(uint16_t cmd, size_t bodyLen);           // send buf_[4..] header+body, receive the reply into buf_
  void header(uint16_t cmd);
  uint32_t status() const;
  bool sessionSetup(bool anonymous);
  bool create(const char* path, bool dir, uint8_t fid[16], uint64_t* eof);
  bool closeFid(const uint8_t fid[16]);
  int putUtf16(uint8_t* p, const char* s, bool slashes);
  bool fail(const char* fmt, ...);
  bool ready() { return (connected_ && treeId_) || fail("not connected"); }

  SmbIo& io_;
  uint8_t* buf_;
  size_t cap_;
  size_t rlen_ = 0;          // reply length (SMB2 message, from buf_[4])
  uint64_t msgId_ = 0, sessionId_ = 0;
  uint32_t treeId_ = 0;
  uint16_t dialect_ = 0;
  uint32_t maxRead_ = 65536;
  bool guestFlag_ = false;
  bool connected_ = false;
  uint32_t timeout_ = 4000;
  char host_[64] = "";
  char err_[96] = "";
};
