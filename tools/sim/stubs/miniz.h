// Stand-in for the ESP32 ROM's miniz inflater (tinfl), on the Mac's zlib, so the sim unpacks zipped subs
// through the same calls as the board (MainCam.ino). Only what MainCam.ino uses.
#pragma once
#include <zlib.h>
#include <stdint.h>
#include <stddef.h>
typedef unsigned char mz_uint8;
typedef uint32_t mz_uint32;
#define TINFL_LZ_DICT_SIZE 32768
enum { TINFL_FLAG_PARSE_ZLIB_HEADER = 1, TINFL_FLAG_HAS_MORE_INPUT = 2 };
typedef enum {
  TINFL_STATUS_BAD_PARAM = -3, TINFL_STATUS_ADLER32_MISMATCH = -2, TINFL_STATUS_FAILED = -1,
  TINFL_STATUS_DONE = 0, TINFL_STATUS_NEEDS_MORE_INPUT = 1, TINFL_STATUS_HAS_MORE_OUTPUT = 2
} tinfl_status;
struct tinfl_decompressor { z_stream z; int m_state; bool started; };
#define tinfl_init(r) do { (r)->m_state = 0; (r)->started = false; } while (0)
// Raw deflate in, into a 32 KB circular buffer as tinfl does (the caller passes the free part of it).
inline tinfl_status tinfl_decompress(tinfl_decompressor* r, const mz_uint8* in, size_t* inSz, mz_uint8*, mz_uint8* out,
                                     size_t* outSz, const mz_uint32) {
  if (!r->started) { r->z = z_stream(); if (inflateInit2(&r->z, -15) != Z_OK) return TINFL_STATUS_FAILED; r->started = true; }
  r->z.next_in = (Bytef*)in; r->z.avail_in = (uInt)*inSz;
  r->z.next_out = out; r->z.avail_out = (uInt)*outSz;
  const int e = inflate(&r->z, Z_NO_FLUSH);
  *inSz -= r->z.avail_in; *outSz -= r->z.avail_out;
  if (e == Z_STREAM_END) { inflateEnd(&r->z); r->started = false; return TINFL_STATUS_DONE; }
  if (e != Z_OK && e != Z_BUF_ERROR) return TINFL_STATUS_FAILED;
  return r->z.avail_out == 0 ? TINFL_STATUS_HAS_MORE_OUTPUT : TINFL_STATUS_NEEDS_MORE_INPUT;
}
