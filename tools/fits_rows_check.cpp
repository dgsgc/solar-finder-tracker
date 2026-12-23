// Mac test for FitsRows.h on a real ASIAIR (reads only): the newest saved Preview's thumbnail and its real pixel values,
// each as a small picture, and what the main camera check makes of them.
//   c++ -std=c++17 -O2 -I../SolarFinder fits_rows_check.cpp ../SolarFinder/SmbMini.cpp ../SolarFinder/MainView.cpp -o /tmp/fitsrows
//   /tmp/fitsrows <ASIAIR IP> OUTFOLDER
#include "FitsRows.h"
#include "MainView.h"
#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <fcntl.h>

struct PosixIo : SmbIo {
  int fd = -1;
  bool connect(const char* host, uint16_t port, uint32_t ms) override {
    addrinfo h{}, *res = nullptr;
    h.ai_family = AF_INET; h.ai_socktype = SOCK_STREAM;
    char ps[8]; snprintf(ps, sizeof ps, "%u", port);
    if (getaddrinfo(host, ps, &h, &res)) return false;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    fcntl(fd, F_SETFL, O_NONBLOCK);
    ::connect(fd, res->ai_addr, res->ai_addrlen);
    freeaddrinfo(res);
    pollfd p{fd, POLLOUT, 0};
    if (poll(&p, 1, ms) != 1) { close(); return false; }
    int e = 0; socklen_t l = sizeof e; getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &l);
    if (e) { close(); return false; }
    fcntl(fd, F_SETFL, 0);
    return true;
  }
  int write(const uint8_t* p, size_t n) override { return (int)::send(fd, p, n, 0); }
  int read(uint8_t* p, size_t n, uint32_t ms) override {
    pollfd q{fd, POLLIN, 0};
    const int r = poll(&q, 1, ms);
    if (r == 0) return 0;
    if (r < 0) return -1;
    const ssize_t k = ::recv(fd, p, n, 0);
    return k > 0 ? (int)k : -1;
  }
  void close() override { if (fd >= 0) ::close(fd); fd = -1; }
};

static double nowMs() { timeval t; gettimeofday(&t, nullptr); return t.tv_sec * 1000.0 + t.tv_usec / 1000.0; }

int main(int argc, char** argv) {
  if (argc < 3) { fprintf(stderr, "fitsrows <ASIAIR IP> OUTFOLDER\n"); return 2; }
  static uint8_t buf[40 * 1024], row[64 * 1024];
  static uint16_t out[400 * 300];
  PosixIo io; SmbMini smb(io, buf, sizeof buf);
  if (!smb.open(argv[1], "EMMC Images")) { printf("open: %s\n", smb.err()); return 1; }
  SmbEntry d, f;
  if (!smb.newest("Preview", "*", true, &d) || !d.name[0]) { printf("no Preview folder %s\n", smb.err()); return 1; }
  char dir[300], path[460], o[600]; snprintf(dir, sizeof dir, "Preview\\%s", d.name);
  if (!smb.newest(dir, "*_thn.jpg", false, &f) || !f.name[0]) { printf("no thumbnail %s\n", smb.err()); return 1; }
  snprintf(path, sizeof path, "%s\\%s", dir, f.name);
  const long n = smb.readFile(path, row, sizeof row);
  if (n > 0) { snprintf(o, sizeof o, "%s/thumb.jpg", argv[2]); FILE* q = fopen(o, "wb"); fwrite(row, 1, n, q); fclose(q); }
  strcpy(strstr(path, "_thn.jpg"), ".fit");
  const double t0 = nowMs();
  const int w = 244, h = 160;
  const bool ok = fitsRows(smb, path, out, w, h, row, sizeof row);
  printf("%s: %s, %.0f ms %s\n", path, ok ? "read" : "FAILED", nowMs() - t0, ok ? "" : smb.err());
  smb.close();
  if (!ok) return 1;
  snprintf(o, sizeof o, "%s/rows.bin", argv[2]); FILE* q = fopen(o, "wb"); fwrite(out, 2, w * h, q); fclose(q);
  MainGrid g; g.begin(w, h);
  for (int i = 0; i < w * h; i++) g.add(out[i]);
  const MainView v = mainAnalyseSub(g, true);
  printf("%s, centre %.1f, %.1f r %.1f, levels %.0f / %.0f / %.0f\n", mainKindName(v.kind), v.cx, v.cy, v.r, v.lo, v.med, v.hi);
  return 0;
}
