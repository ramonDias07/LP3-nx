// portsetup - fonte dos arquivos do disco: imagem ISO (XDVDFS) ou pasta ja extraida.
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "comum.h"

namespace ps {

struct ArquivoDisco {
  std::string caminho;  // relativo a raiz do disco, '/' como separador, maiusculas como no disco
  uint64_t tamanho = 0;
};

class FonteDisco {
 public:
  virtual ~FonteDisco() = default;
  virtual const std::vector<ArquivoDisco>& Arquivos() const = 0;
  virtual pc::Bytes Ler(const ArquivoDisco& a) = 0;                       // Erro() se falhar
  virtual void Extrair(const ArquivoDisco& a, const fs::path& dest) = 0;  // Erro() se falhar
  virtual std::string Descricao() const = 0;
  const ArquivoDisco* Achar(const std::string& caminho) const;  // sem diferenca de maiusculas
};

std::unique_ptr<FonteDisco> AbrirIso(const fs::path& iso);
std::unique_ptr<FonteDisco> AbrirPasta(const fs::path& pasta);

}  // namespace ps
