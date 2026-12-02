// portsetup - port em C++ de tools\lp3_lzx.c (lp3-nx), sobre o lzxd do libmspack (LGPL-2.1, third_party/libmspack).
// XMemCompress: cada quadro tem cabecalho proprio, e o ultimo e vazio:
//   FF <u16 tam. descomprimido> <u16 tam. comprimido>   quadro menor que 32 KiB
//   <u16 tam. comprimido>                               quadro inteiro de 32 KiB
// O lzxd quer so os dados dos quadros, entao o callback de leitura pula os cabecalhos. Diferenca do CAB: depois de um
// bloco "uncompressed" de tamanho impar o XMemCompress nao tem byte de alinhamento; third_party/libmspack/lzxd.c ja vem
// com esse pulo desligado.
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include "lzx_xmem.h"

#include <sys/types.h>

#include <cstdarg>
#include <cstdlib>
#include <cstring>

extern "C" {
#include <lzx.h>
#include <system.h>
}

namespace {

struct MemFile {
  const uint8_t* in;
  size_t in_size, in_pos, frame_left;
  uint8_t* out;
  size_t out_size, out_pos;
};

int MemRead(struct mspack_file* file, void* buffer, int bytes) {
  MemFile* f = reinterpret_cast<MemFile*>(file);
  if (f->frame_left == 0) {
    if (f->in_pos + 2 > f->in_size) return 0;
    if (f->in[f->in_pos] == 0xFF) {
      if (f->in_pos + 5 > f->in_size) return 0;
      f->frame_left = (size_t(f->in[f->in_pos + 3]) << 8) | f->in[f->in_pos + 4];
      f->in_pos += 5;
    } else {
      f->frame_left = (size_t(f->in[f->in_pos]) << 8) | f->in[f->in_pos + 1];
      f->in_pos += 2;
    }
    if (f->frame_left > f->in_size - f->in_pos) f->frame_left = f->in_size - f->in_pos;
  }
  size_t n = size_t(bytes);
  if (n > f->frame_left) n = f->frame_left;
  std::memcpy(buffer, f->in + f->in_pos, n);
  f->in_pos += n;
  f->frame_left -= n;
  return int(n);
}

int MemWrite(struct mspack_file* file, void* buffer, int bytes) {
  MemFile* f = reinterpret_cast<MemFile*>(file);
  if (bytes < 0 || size_t(bytes) > f->out_size - f->out_pos) return -1;
  std::memcpy(f->out + f->out_pos, buffer, size_t(bytes));
  f->out_pos += size_t(bytes);
  return bytes;
}

void* MemAlloc(struct mspack_system*, size_t bytes) { return std::malloc(bytes); }
void MemFree(void* ptr) { std::free(ptr); }
void MemCopy(void* src, void* dest, size_t bytes) { std::memcpy(dest, src, bytes); }
void MemMessage(struct mspack_file*, const char*, ...) {}

mspack_system g_system = {nullptr, nullptr, MemRead, MemWrite, nullptr, nullptr, MemMessage, MemAlloc, MemFree, MemCopy, nullptr};

}  // namespace

namespace ps {

int LzxXmem(const uint8_t* in, size_t in_size, uint8_t* out, size_t out_size, int window_bits) {
  MemFile f = {in, in_size, 0, 0, out, out_size, 0};
  struct lzxd_stream* lzx = lzxd_init(&g_system, reinterpret_cast<mspack_file*>(&f), reinterpret_cast<mspack_file*>(&f), window_bits, 0,
                                      0x10000, off_t(out_size), 0);
  if (!lzx) return -1;
  int err = lzxd_decompress(lzx, off_t(out_size));
  lzxd_free(lzx);
  if (!err && f.out_pos != out_size) err = -2;
  return err;
}

}  // namespace ps
