// portsetup - LZX de XMemCompress (UE3 no Xbox 360): um fluxo LZX de 128 KiB de janela cortado em quadros.
#pragma once
#include <cstddef>
#include <cstdint>

namespace ps {
// Um fluxo de in_size bytes em exatamente out_size bytes. 0 = ok; senao codigo do libmspack (-1 sem memoria, -2 curto).
int LzxXmem(const uint8_t* in, size_t in_size, uint8_t* out, size_t out_size, int window_bits = 17);
}  // namespace ps
