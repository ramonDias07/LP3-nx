/* lp3-nx (2026-11-26): the LZX decoder tools/lp3_extract_shaders.py loads (ctypes), on the SDK's libmspack (lzxd).
 * Unreal Engine 3 on Xbox 360 compresses with XMemCompress: an LZX stream (128 KiB window) cut in frames, each with
 * its own header, ended by an empty frame:
 *   FF <u16 uncompressed size> <u16 compressed size>   a frame shorter than 32 KiB (the last one; a whole one too)
 *   <u16 compressed size>                              a whole 32 KiB frame
 * lzxd wants the frames' data alone, so the read callback steps over the headers (as UE Viewer's appDecompress does).
 *
 * One difference from the CAB streams lzxd was written for: after an LZX "uncompressed" block of odd length CAB has a
 * padding byte, which lzxd steps over; XMemCompress has none (Startup.xxx, block 50: a 66075-byte uncompressed block
 * ends inside the third frame and the next block's header follows at once; with the byte skipped lzxd reads block
 * type 5). So this is linked with a copy of the SDK's lzxd.c with that skip taken out, which lp3_extract_shaders.py
 * makes (out/tools/lp3_lzxd_xmem.c) and builds with usogeral's llvm-mingw when out/tools/lp3_lzx.dll is missing or
 * older than this file:
 *   x86_64-w64-mingw32-clang -O2 -shared -Isdk/thirdparty/libmspack/cabextract/mspack tools/lp3_lzx.c
 *       out/tools/lp3_lzxd_xmem.c -o out/tools/lp3_lzx.dll
 * A host tool, not shipped. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "system.h"
#include "lzx.h"

struct mem_file {
  const uint8_t *in;
  size_t in_size, in_pos, frame_left;
  uint8_t *out;
  size_t out_size, out_pos;
};

static int mem_read(struct mspack_file *file, void *buffer, int bytes) {
  struct mem_file *f = (struct mem_file *)file;
  if (f->frame_left == 0) {
    if (f->in_pos + 2 > f->in_size)
      return 0;
    if (f->in[f->in_pos] == 0xFF) {
      if (f->in_pos + 5 > f->in_size)
        return 0;
      f->frame_left = ((size_t)f->in[f->in_pos + 3] << 8) | f->in[f->in_pos + 4];
      f->in_pos += 5;
    } else {
      f->frame_left = ((size_t)f->in[f->in_pos] << 8) | f->in[f->in_pos + 1];
      f->in_pos += 2;
    }
    if (f->frame_left > f->in_size - f->in_pos)
      f->frame_left = f->in_size - f->in_pos;
  }
  size_t n = (size_t)bytes;
  if (n > f->frame_left)
    n = f->frame_left;
  memcpy(buffer, f->in + f->in_pos, n);
  f->in_pos += n;
  f->frame_left -= n;
  return (int)n;
}

static int mem_write(struct mspack_file *file, void *buffer, int bytes) {
  struct mem_file *f = (struct mem_file *)file;
  if (bytes < 0 || (size_t)bytes > f->out_size - f->out_pos)
    return -1;
  memcpy(f->out + f->out_pos, buffer, (size_t)bytes);
  f->out_pos += (size_t)bytes;
  return bytes;
}

static void *mem_alloc(struct mspack_system *self, size_t bytes) {
  (void)self;
  return malloc(bytes);
}
static void mem_free(void *ptr) { free(ptr); }
static void mem_copy(void *src, void *dest, size_t bytes) { memcpy(dest, src, bytes); }
static void mem_message(struct mspack_file *file, const char *format, ...) {
  (void)file;
  (void)format;
}

static struct mspack_system g_system = {NULL, NULL, mem_read, mem_write, NULL, NULL,
                                        mem_message, mem_alloc, mem_free, mem_copy, NULL};

/* One XMemCompress stream of in_size bytes into exactly out_size bytes. 0 on success, else libmspack's error code
 * (or -1: no memory, -2: fewer bytes than asked). */
__declspec(dllexport) int lp3_lzx_decompress(const uint8_t *in, size_t in_size, uint8_t *out, size_t out_size,
                                             int window_bits) {
  struct mem_file f = {in, in_size, 0, 0, out, out_size, 0};
  struct lzxd_stream *lzx = lzxd_init(&g_system, (struct mspack_file *)&f, (struct mspack_file *)&f, window_bits, 0,
                                      0x10000, (off_t)out_size, 0);
  if (!lzx)
    return -1;
  int err = lzxd_decompress(lzx, (off_t)out_size);
  lzxd_free(lzx);
  if (!err && f.out_pos != out_size)
    err = -2;
  return err;
}
