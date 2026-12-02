// portsetup - backend "nfdk" (X-Men Origins: Wolverine, familia PM4/EDRAM): NAO portado ainda.
// O nome fica registrado so para a receita do X-Men dar um erro claro. Enquanto isso o X-Men usa o proprio xmow_setup.exe
// (trabalho\instalador do projeto do X-Men): ds_hlsl -> DXC -> ds_empaquetar -> ds_dksh (4 arquivos NFDK/dslib).
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include "plugin.h"

namespace ps {
namespace {

struct BackendNfdk : Backend {
  const char* Nome() const override { return "nfdk"; }
  void Traduzir(Contexto&) override {
    pc::Erro("the 'nfdk' backend (X-Men Origins: Wolverine) is not implemented yet in portsetup. Use that port's own xmow_setup.exe.");
  }
  void Empacotar(Contexto& c) override { Traduzir(c); }
};
PS_REGISTRAR_BACKEND("nfdk", BackendNfdk);

}  // namespace
}  // namespace ps
