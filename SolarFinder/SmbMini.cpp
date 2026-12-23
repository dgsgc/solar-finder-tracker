// SmbMini: see SmbMini.h. Message layouts from [MS-SMB2] and [MS-NLMP].
#include "SmbMini.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>

// ---------------- MD5 / HMAC-MD5 (RFC 1321, RFC 2104), for the NTLMv2 response ----------------
namespace {
struct Md5 {
  uint32_t a = 0x67452301, b = 0xefcdab89, c = 0x98badcfe, d = 0x10325476;
  uint8_t blk[64]; size_t n = 0; uint64_t len = 0;
  static uint32_t rol(uint32_t x, int s) { return x << s | x >> (32 - s); }
  void block(const uint8_t* p) {
    static const uint32_t K[64] = {
      0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
      0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
      0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
      0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
      0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
      0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
      0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
      0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    static const int S[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
    uint32_t m[16];
    for (int i = 0; i < 16; i++) m[i] = p[i * 4] | p[i * 4 + 1] << 8 | p[i * 4 + 2] << 16 | (uint32_t)p[i * 4 + 3] << 24;
    uint32_t A = a, B = b, C = c, D = d;
    for (int i = 0; i < 64; i++) {
      uint32_t f; int g;
      if (i < 16) { f = (B & C) | (~B & D); g = i; }
      else if (i < 32) { f = (D & B) | (~D & C); g = (5 * i + 1) & 15; }
      else if (i < 48) { f = B ^ C ^ D; g = (3 * i + 5) & 15; }
      else { f = C ^ (B | ~D); g = (7 * i) & 15; }
      const uint32_t t = D; D = C; C = B;
      B = B + rol(A + f + K[i] + m[g], S[(i >> 4) * 4 + (i & 3)]);
      A = t;
    }
    a += A; b += B; c += C; d += D;
  }
  void add(const uint8_t* p, size_t k) {
    len += k;
    while (k--) { blk[n++] = *p++; if (n == 64) { block(blk); n = 0; } }
  }
  void done(uint8_t out[16]) {
    const uint64_t bits = len * 8;
    const uint8_t one = 0x80, zero = 0;
    add(&one, 1);
    while (n != 56) add(&zero, 1);
    uint8_t l[8]; for (int i = 0; i < 8; i++) l[i] = (uint8_t)(bits >> (8 * i));
    add(l, 8);
    const uint32_t v[4] = {a, b, c, d};
    for (int i = 0; i < 16; i++) out[i] = (uint8_t)(v[i / 4] >> (8 * (i % 4)));
  }
};

void hmacMd5(const uint8_t* key, size_t kl, const uint8_t* m1, size_t l1, const uint8_t* m2, size_t l2, uint8_t out[16]) {
  uint8_t k[64] = {0};
  if (kl > 64) { Md5 h; h.add(key, kl); h.done(k); } else memcpy(k, key, kl);
  uint8_t ip[64], op[64];
  for (int i = 0; i < 64; i++) { ip[i] = k[i] ^ 0x36; op[i] = k[i] ^ 0x5c; }
  uint8_t inner[16];
  Md5 h1; h1.add(ip, 64); h1.add(m1, l1); if (l2) h1.add(m2, l2); h1.done(inner);
  Md5 h2; h2.add(op, 64); h2.add(inner, 16); h2.done(out);
}

void put16(uint8_t* p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
void put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = v >> (8 * i); }
void put64(uint8_t* p, uint64_t v) { for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (8 * i)); }
uint16_t get16(const uint8_t* p) { return p[0] | p[1] << 8; }
uint32_t get32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
uint64_t get64(const uint8_t* p) { return get32(p) | (uint64_t)get32(p + 4) << 32; }

// DER length bytes for n; returns how many.
int derLen(uint8_t* p, size_t n) {
  if (n < 128) { p[0] = n; return 1; }
  if (n < 256) { p[0] = 0x81; p[1] = n; return 2; }
  p[0] = 0x82; p[1] = n >> 8; p[2] = n & 255; return 3;
}
// Wraps [p, p+n) in tag/length, in place (shifts it right). Returns the new length.
size_t derWrap(uint8_t* p, size_t n, uint8_t tag) {
  uint8_t h[4]; h[0] = tag;
  const int k = 1 + derLen(h + 1, n);
  memmove(p + k, p, n); memcpy(p, h, k);
  return n + k;
}

// Simple case-insensitive wildcard match ('*' and '?'), for filtering what the server sends back.
bool wild(const char* pat, const char* s) {
  if (!*pat) return !*s;
  if (*pat == '*') { for (;; s++) { if (wild(pat + 1, s)) return true; if (!*s) return false; } }
  if (!*s) return false;
  char a = *pat, b = *s;
  if (a >= 'A' && a <= 'Z') a += 32;
  if (b >= 'A' && b <= 'Z') b += 32;
  return (a == '?' || a == b) && wild(pat + 1, s + 1);
}

const uint32_t ST_OK = 0, ST_MORE = 0xC0000016, ST_PENDING = 0x00000103, ST_NO_MORE_FILES = 0x80000006,
               ST_END_OF_FILE = 0xC0000011;
enum : uint16_t { NEGOTIATE = 0, SESSION_SETUP = 1, LOGOFF = 2, TREE_CONNECT = 3, TREE_DISCONNECT = 4, CREATE = 5,
                  CLOSE = 6, READ = 8, QUERY_DIRECTORY = 0x0E };
const uint8_t OID_SPNEGO[] = {0x2b, 0x06, 0x01, 0x05, 0x05, 0x02};
const uint8_t OID_NTLMSSP[] = {0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x02, 0x02, 0x0a};
}  // namespace

bool SmbMini::fail(const char* fmt, ...) {
  va_list a; va_start(a, fmt); vsnprintf(err_, sizeof(err_), fmt, a); va_end(a);
  return false;
}

uint32_t SmbMini::status() const { return get32(buf_ + 4 + 8); }

// The 64-byte SMB2 header at buf_+4.
void SmbMini::header(uint16_t cmd) {
  uint8_t* h = buf_ + 4;
  memset(h, 0, 64);
  h[0] = 0xFE; h[1] = 'S'; h[2] = 'M'; h[3] = 'B';
  put16(h + 4, 64);
  put16(h + 12, cmd);
  put16(h + 14, 8);                 // credits asked for
  put64(h + 24, msgId_++);
  put32(h + 36, treeId_);
  put64(h + 40, sessionId_);
}

// Sends 64 + bodyLen bytes from buf_+4 (with the 4-byte session header), reads the reply into buf_+4.
bool SmbMini::exchange(uint16_t cmd, size_t bodyLen) {
  (void)cmd;
  const size_t n = 64 + bodyLen;
  buf_[0] = 0; buf_[1] = n >> 16; buf_[2] = n >> 8; buf_[3] = n;
  if (io_.write(buf_, n + 4) != (int)(n + 4)) { connected_ = false; return fail("send failed"); }
  for (;;) {
    size_t got = 0;
    while (got < 4) {
      const int r = io_.read(buf_ + got, 4 - got, timeout_);
      if (r <= 0) { connected_ = false; return fail(r == 0 ? "no reply" : "connection closed"); }
      got += r;
    }
    const size_t len = (size_t)buf_[1] << 16 | buf_[2] << 8 | buf_[3];
    if (len + 4 > cap_) {
      connected_ = false; return fail("reply too big (%u bytes)", (unsigned)len);
    }
    got = 0;
    while (got < len) {
      const int r = io_.read(buf_ + 4 + got, len - got, timeout_);
      if (r <= 0) { connected_ = false; return fail(r == 0 ? "reply cut short" : "connection closed"); }
      got += r;
    }
    rlen_ = len;
    if (len < 64 || buf_[4] != 0xFE || buf_[5] != 'S') { connected_ = false; return fail("not an SMB2 reply"); }
    // An interim "pending" reply (async): the real one follows.
    if (status() == ST_PENDING && (get32(buf_ + 4 + 16) & 2)) continue;
    return true;
  }
}

int SmbMini::putUtf16(uint8_t* p, const char* s, bool slashes) {
  int n = 0;
  for (; *s; s++) {
    char c = *s;
    if (slashes && c == '/') c = '\\';
    p[n++] = (uint8_t)c; p[n++] = 0;
  }
  return n;
}

bool SmbMini::open(const char* host, const char* share, uint32_t timeoutMs) {
  close();
  timeout_ = timeoutMs;
  msgId_ = sessionId_ = 0; treeId_ = 0; guestFlag_ = false;
  strncpy(host_, host, sizeof(host_) - 1);
  if (cap_ < 2048) return fail("buffer too small");
  if (!io_.connect(host, 445, timeoutMs)) return fail("no answer on port 445");
  connected_ = true;

  // NEGOTIATE: 2.0.2 and 2.1 only (3.x needs signing/preauth we don't do).
  header(NEGOTIATE);
  uint8_t* b = buf_ + 4 + 64;
  memset(b, 0, 40);
  put16(b, 36);
  put16(b + 2, 2);        // dialect count
  put16(b + 4, 1);        // signing enabled (not required)
  for (int i = 0; i < 16; i++) b[12 + i] = (uint8_t)(0x53 + i * 7);  // client GUID
  put16(b + 36, 0x0202);
  put16(b + 38, 0x0210);
  if (!exchange(NEGOTIATE, 40)) return false;
  if (status() != ST_OK) return fail("negotiate refused (0x%08x)", (unsigned)status());
  const uint8_t* r = buf_ + 4 + 64;
  dialect_ = get16(r + 4);
  const uint16_t secMode = get16(r + 2);
  maxRead_ = get32(r + 32);
  if (maxRead_ > 65536) maxRead_ = 65536;
  if (dialect_ != 0x0202 && dialect_ != 0x0210) return fail("server picked dialect 0x%04x", dialect_);
  if (secMode & 2) {
    // Signing required: guest sessions can't sign, but servers allow unsigned guest. Carry on.
  }

  if (!sessionSetup(false)) {
    char first[96]; strncpy(first, err_, sizeof(first)); first[95] = 0;
    if (!sessionSetup(true)) { char second[96]; strncpy(second, err_, sizeof(second)); second[95] = 0; return fail("%s; %s", first, second); }
  }

  // TREE_CONNECT \\host\share
  header(TREE_CONNECT);
  b = buf_ + 4 + 64;
  memset(b, 0, 8);
  put16(b, 9);
  char path[200];
  snprintf(path, sizeof(path), "\\\\%s\\%s", host, share);
  const int pl = putUtf16(b + 8, path, false);
  put16(b + 4, 64 + 8);
  put16(b + 6, pl);
  if (!exchange(TREE_CONNECT, 8 + pl)) return false;
  if (status() != ST_OK) return fail("share \"%s\" refused (0x%08x)", share, (unsigned)status());
  treeId_ = get32(buf_ + 4 + 36);
  return true;
}

// Two legs of NTLMSSP in SPNEGO. Guest: user "guest", empty password (a server that maps unknown users to
// guest accepts it); anonymous: empty user and responses.
bool SmbMini::sessionSetup(bool anonymous) {
  if (!connected_) return false;
  sessionId_ = 0;
  // Leg 1: NegTokenInit with NTLMSSP NEGOTIATE.
  header(SESSION_SETUP);
  uint8_t* b = buf_ + 4 + 64;
  memset(b, 0, 24);
  put16(b, 25);
  b[3] = 1;                                     // signing enabled
  uint8_t* t = b + 24;
  const uint32_t flags = 0x00000001 | 0x00000004 | 0x00000200 | 0x00008000 | 0x00080000 | 0x20000000 | 0x80000000 |
                         (anonymous ? 0x00000800 : 0);
  uint8_t ntlm[32] = {'N', 'T', 'L', 'M', 'S', 'S', 'P', 0};
  put32(ntlm + 8, 1);
  put32(ntlm + 12, flags);
  // domain and workstation fields: empty, offset 32
  put32(ntlm + 20, 32); put32(ntlm + 28, 32);
  // Build the token inside out: OCTET STRING ntlm, [2], mechTypes SEQ{OID} in [0], SEQ, [0], then the app tag.
  size_t n = 0;
  memcpy(t, ntlm, 32); n = derWrap(t, 32, 0x04); n = derWrap(t, n, 0xA2);
  uint8_t mech[32]; size_t m = 0;
  mech[m++] = 0x06; mech[m++] = sizeof(OID_NTLMSSP); memcpy(mech + m, OID_NTLMSSP, sizeof(OID_NTLMSSP)); m += sizeof(OID_NTLMSSP);
  m = derWrap(mech, m, 0x30); m = derWrap(mech, m, 0xA0);
  memmove(t + m, t, n); memcpy(t, mech, m); n += m;
  n = derWrap(t, n, 0x30); n = derWrap(t, n, 0xA0);
  uint8_t oid[16]; oid[0] = 0x06; oid[1] = sizeof(OID_SPNEGO); memcpy(oid + 2, OID_SPNEGO, sizeof(OID_SPNEGO));
  memmove(t + 2 + sizeof(OID_SPNEGO), t, n); memcpy(t, oid, 2 + sizeof(OID_SPNEGO)); n += 2 + sizeof(OID_SPNEGO);
  n = derWrap(t, n, 0x60);
  put16(b + 12, 64 + 24);
  put16(b + 14, n);
  if (!exchange(SESSION_SETUP, 24 + n)) return false;
  if (status() != ST_MORE) return fail("sign-in step 1 refused (0x%08x)", (unsigned)status());
  sessionId_ = get64(buf_ + 4 + 40);

  // Find the CHALLENGE in the reply's security blob.
  const uint8_t* r = buf_ + 4 + 64;
  const size_t so = get16(r + 4), sl = get16(r + 6);
  if (so + sl > rlen_) return fail("bad sign-in reply");
  const uint8_t* sb = buf_ + 4 + so;
  const uint8_t* ch = nullptr;
  for (size_t i = 0; i + 8 <= sl; i++) if (!memcmp(sb + i, "NTLMSSP\0", 8)) { ch = sb + i; break; }
  if (!ch || get32(ch + 8) != 2) return fail("no NTLM challenge");
  const size_t chLen = sl - (ch - sb);
  uint8_t serverChal[8]; memcpy(serverChal, ch + 24, 8);
  const uint16_t tiLen = get16(ch + 40); const uint32_t tiOff = get32(ch + 44);
  if (tiOff + tiLen > chLen) return fail("bad NTLM challenge");
  static uint8_t ti[512];
  const size_t til = tiLen < sizeof(ti) ? tiLen : 0;
  if (til) memcpy(ti, ch + tiOff, til);
  uint64_t stamp = 0;
  for (size_t i = 0; i + 4 <= til;) {  // MsvAvTimestamp (7)
    const uint16_t id = get16(ti + i), l = get16(ti + i + 2);
    if (id == 0) break;
    if (id == 7 && l == 8) stamp = get64(ti + i + 4);
    i += 4 + l;
  }

  // Leg 2: AUTHENTICATE in NegTokenResp.
  static uint8_t au[768];
  memset(au, 0, 64);
  memcpy(au, "NTLMSSP\0", 8);
  put32(au + 8, 3);
  size_t p = 64;
  const char* user = anonymous ? "" : "guest";
  const char* ws = "SFT";
  uint8_t lm[24] = {0};
  uint8_t nt[16 + 28 + 512 + 4];
  size_t ntl = 0, lml = anonymous ? 1 : 24;
  if (!anonymous) {
    // NTLMv2 with an empty password: NT hash = MD4("") (a constant).
    static const uint8_t ntHash[16] = {0x31, 0xd6, 0xcf, 0xe0, 0xd1, 0x6a, 0xe9, 0x31, 0xb7, 0x3c, 0x59, 0xd7, 0xe0, 0xc0, 0x89, 0xc0};
    uint8_t ud[64]; int ul = 0;
    for (const char* s = user; *s; s++) { char c = *s; if (c >= 'a' && c <= 'z') c -= 32; ud[ul++] = c; ud[ul++] = 0; }
    uint8_t key[16];
    hmacMd5(ntHash, 16, ud, ul, nullptr, 0, key);
    // temp = 01 01, 6 zero, timestamp, client challenge, 4 zero, target info, 4 zero
    uint8_t* tmp = nt + 16;
    memset(tmp, 0, 28);
    tmp[0] = 1; tmp[1] = 1;
    put64(tmp + 8, stamp);
    for (int i = 0; i < 8; i++) tmp[16 + i] = (uint8_t)(0xA5 ^ (i * 29) ^ serverChal[i]);  // client challenge
    memcpy(tmp + 28, ti, til);
    memset(tmp + 28 + til, 0, 4);
    const size_t k = 28 + til + 4;
    hmacMd5(key, 16, serverChal, 8, tmp, k, nt);
    ntl = 16 + k;
  }
  auto field = [&](int at, const uint8_t* d, size_t l) {
    put16(au + at, l); put16(au + at + 2, l); put32(au + at + 4, p);
    if (l) memcpy(au + p, d, l);
    p += l;
  };
  field(12, lm, lml);
  field(20, nt, ntl);
  field(28, nullptr, 0);                                    // domain
  uint8_t u16[64]; const int u16l = putUtf16(u16, user, false);
  field(36, u16, u16l);
  uint8_t w16[16]; const int w16l = putUtf16(w16, ws, false);
  field(44, w16, w16l);
  field(52, nullptr, 0);                                    // session key
  put32(au + 60, (flags & ~0x00000800u) | (anonymous ? 0x00000800u : 0));

  header(SESSION_SETUP);
  b = buf_ + 4 + 64;
  memset(b, 0, 24);
  put16(b, 25);
  b[3] = 1;
  t = b + 24;
  memcpy(t, au, p);
  n = derWrap(t, p, 0x04); n = derWrap(t, n, 0xA2); n = derWrap(t, n, 0x30); n = derWrap(t, n, 0xA1);
  put16(b + 12, 64 + 24);
  put16(b + 14, n);
  if (!exchange(SESSION_SETUP, 24 + n)) return false;
  if (status() != ST_OK) return fail("%s sign-in refused (0x%08x)", anonymous ? "anonymous" : "guest", (unsigned)status());
  guestFlag_ = get16(buf_ + 4 + 64 + 2) & 1;
  return true;
}

bool SmbMini::create(const char* path, bool dir, uint8_t fid[16], uint64_t* eof) {
  header(CREATE);
  uint8_t* b = buf_ + 4 + 64;
  memset(b, 0, 56);
  put16(b, 57);
  put32(b + 4, 2);                                  // impersonation
  put32(b + 24, 0x00100081);                        // read data / list, read attributes, synchronize
  put32(b + 32, 7);                                 // share read, write, delete
  put32(b + 36, 1);                                 // FILE_OPEN
  put32(b + 40, dir ? 0x00000001 : 0x00000040);     // directory / non-directory
  while (*path == '/' || *path == '\\') path++;
  const int nl = putUtf16(b + 56, path, true);
  put16(b + 44, 64 + 56);
  put16(b + 46, nl);
  memset(b + 56 + nl, 0, 8);                        // at least one byte of buffer, even with no name
  if (!exchange(CREATE, 56 + (nl ? nl : 8))) return false;
  if (status() != ST_OK) return fail("can't open \"%s\" (0x%08x)", path, (unsigned)status());
  const uint8_t* r = buf_ + 4 + 64;
  if (eof) *eof = get64(r + 48);
  memcpy(fid, r + 64, 16);
  return true;
}

bool SmbMini::closeFid(const uint8_t fid[16]) {
  header(CLOSE);
  uint8_t* b = buf_ + 4 + 64;
  memset(b, 0, 24);
  put16(b, 24);
  memcpy(b + 8, fid, 16);
  return exchange(CLOSE, 24);
}

bool SmbMini::newest(const char* dir, const char* pattern, bool dirsOnly, SmbEntry* out) {
  out->name[0] = 0; out->mtime = 0; out->size = 0; out->dir = false;
  if (!connected_ || !treeId_) return fail("not connected");
  uint8_t fid[16];
  if (!create(dir, true, fid, nullptr)) return false;
  bool first = true, ok = true;
  const size_t outLen = (cap_ - 4 - 64 - 8 - 64) < 16384 ? (cap_ - 4 - 64 - 8 - 64) : 16384;
  for (;;) {
    header(QUERY_DIRECTORY);
    uint8_t* b = buf_ + 4 + 64;
    memset(b, 0, 32);
    put16(b, 33);
    b[2] = 0x01;                                    // FileDirectoryInformation
    b[3] = first ? 0x01 : 0;                        // restart scans
    memcpy(b + 8, fid, 16);
    const int pl = putUtf16(b + 32, pattern, false);
    put16(b + 24, 64 + 32);
    put16(b + 26, pl);
    put32(b + 28, outLen);
    first = false;
    if (!exchange(QUERY_DIRECTORY, 32 + pl)) { ok = false; break; }
    const uint32_t st = status();
    if (st == ST_NO_MORE_FILES) break;
    if (st != ST_OK) { ok = fail("can't list \"%s\" (0x%08x)", dir, (unsigned)st); break; }
    const uint8_t* r = buf_ + 4 + 64;
    const size_t off = get16(r + 2), len = get32(r + 4);
    if (off + len > rlen_) { ok = fail("bad listing"); break; }
    const uint8_t* e = buf_ + 4 + off;
    const uint8_t* end = e + len;
    for (;;) {
      if (e + 64 > end) break;
      const uint32_t next = get32(e);
      const uint64_t mt = get64(e + 24), sz = get64(e + 40);
      const uint32_t attr = get32(e + 56), nl = get32(e + 60);
      const bool isDir = attr & 0x10;
      char name[128]; size_t k = 0;
      for (uint32_t i = 0; i + 1 < nl && e + 64 + i + 1 < end && k < sizeof(name) - 1; i += 2) {
        const uint16_t c = get16(e + 64 + i);
        name[k++] = c < 128 ? (char)c : '?';
      }
      name[k] = 0;
      const bool dots = !strcmp(name, ".") || !strcmp(name, "..");
      if (!dots && (!dirsOnly || isDir) && wild(pattern, name) && mt >= out->mtime) {
        strcpy(out->name, name); out->mtime = mt; out->size = sz; out->dir = isDir;
      }
      if (!next) break;
      e += next;
    }
  }
  const bool live = connected_;
  if (live) closeFid(fid);
  return ok;
}

long SmbMini::readAt(const uint8_t fid[16], uint64_t at, uint8_t* dst, size_t want) {
  if (!ready()) return -1;
  if (want > partMax()) want = partMax();
  header(READ);
  uint8_t* b = buf_ + 4 + 64;
  memset(b, 0, 49);
  put16(b, 49);
  b[2] = 0x50;
  put32(b + 4, want);
  put64(b + 8, at);
  memcpy(b + 16, fid, 16);
  if (!exchange(READ, 49)) return -1;
  const uint32_t st = status();
  if (st == ST_END_OF_FILE) return 0;
  if (st != ST_OK) { fail("read failed (0x%08x)", (unsigned)st); return -1; }
  const uint8_t* r = buf_ + 4 + 64;
  const size_t off = r[2], len = get32(r + 4);
  if (!len || len > want || off + len > rlen_) { fail("bad read reply"); return -1; }
  memcpy(dst, buf_ + 4 + off, len);
  return (long)len;
}

long SmbMini::readFile(const char* path, uint8_t* dst, size_t max) {
  uint8_t fid[16]; uint64_t eof = 0;
  if (!openFile(path, fid, &eof)) return -1;
  if (eof > max) { closeFid(fid); fail("file too big (%lu bytes)", (unsigned long)eof); return -1; }
  size_t got = 0;
  while (got < eof) {
    const long n = readAt(fid, got, dst + got, eof - got);
    if (n < 0) { if (connected_) { char e[96]; snprintf(e, sizeof e, "%s", err_); closeFid(fid); fail("%s", e); } return -1; }
    if (!n) break;
    got += n;
  }
  closeFid(fid);
  return (long)got;
}

void SmbMini::close() {
  if (connected_) {
    if (treeId_) { header(TREE_DISCONNECT); uint8_t* b = buf_ + 4 + 64; memset(b, 0, 4); put16(b, 4); exchange(TREE_DISCONNECT, 4); }
    if (sessionId_ && connected_) { header(LOGOFF); uint8_t* b = buf_ + 4 + 64; memset(b, 0, 4); put16(b, 4); exchange(LOGOFF, 4); }
  }
  io_.close();
  connected_ = false;
  treeId_ = 0; sessionId_ = 0;
}
