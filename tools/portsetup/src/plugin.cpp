// portsetup - registros de plugins e utilidades de shader comuns.
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include "plugin.h"

#include "xxh.h"

namespace ps {

std::map<std::string, FabricaExtrator>& Extratores() {
  static std::map<std::string, FabricaExtrator> m;
  return m;
}
std::map<std::string, FabricaBackend>& Backends() {
  static std::map<std::string, FabricaBackend> m;
  return m;
}

std::string NomeContainer(const Bytes& c) {
  const bool vs = c.size() > 3 && (c[3] & 1);
  return std::string(vs ? "vs_" : "ps_") + pc::Hex16(XXH3_64bits(c.data(), c.size())) + ".bin";
}

valor::Valor LerJsonArq(const fs::path& p) {
  try {
    return valor::LerJson(pc::LerTexto(p));
  } catch (const valor::ErroSintaxe& e) {
    pc::Erro("data file " + pc::U8(p) + " is damaged: " + e.what());
  }
}

}  // namespace ps
