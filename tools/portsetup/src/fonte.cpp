// portsetup - fontes de disco (ver fonte.h).
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#include "fonte.h"

#include "disco.h"

namespace ps {

const ArquivoDisco* FonteDisco::Achar(const std::string& caminho) const {
  const std::string c = pc::Minusc(caminho);
  for (const auto& a : Arquivos())
    if (pc::Minusc(a.caminho) == c) return &a;
  return nullptr;
}

namespace {

class FonteIso : public FonteDisco {
 public:
  explicit FonteIso(const fs::path& p) {
    std::string e;
    if (!iso_.Abrir(p, e)) pc::Erro("this file is not a readable Xbox 360 disc image: " + e);
    tipo_ = iso_.Tipo();
    for (const auto& x : iso_.Entradas())
      if (!x.pasta) {
        arquivos_.push_back({x.caminho, x.tamanho});
        entradas_.push_back(&x);
      }
    tam_img_ = fs::file_size(p);
    pc::Log("image: partition at 0x%08llX (%s), %zu files", (unsigned long long)iso_.Base(), iso_.Tipo(), arquivos_.size());
  }
  const std::vector<ArquivoDisco>& Arquivos() const override { return arquivos_; }
  pc::Bytes Ler(const ArquivoDisco& a) override {
    const disco::Entrada& e = Ent(a);
    Conferir(e);
    pc::Bytes b;
    std::string er;
    if (!iso_.Ler(e, b, er)) pc::Erro(er);
    return b;
  }
  void Extrair(const ArquivoDisco& a, const fs::path& dest) override {
    const disco::Entrada& e = Ent(a);
    Conferir(e);
    std::string er;
    if (!iso_.Extrair(e, dest, er)) pc::Erro(er);
  }
  std::string Descricao() const override { return std::string("disc image (") + tipo_ + ")"; }

 private:
  const disco::Entrada& Ent(const ArquivoDisco& a) const {
    const size_t i = size_t(&a - arquivos_.data());
    if (i >= arquivos_.size()) pc::Erro("internal error: file not from this disc");
    return *entradas_[i];
  }
  // A imagem cortada (download incompleto) so aparece ao ler; avisa antes de extrair.
  void Conferir(const disco::Entrada& e) const {
    if (iso_.Base() + uint64_t(e.setor) * 2048 + e.tamanho > tam_img_)
      pc::Erro("the disc image is incomplete or damaged (cut off inside " + e.caminho + ").");
  }
  mutable disco::Iso iso_;
  const char* tipo_ = "";
  uint64_t tam_img_ = 0;
  std::vector<ArquivoDisco> arquivos_;
  std::vector<const disco::Entrada*> entradas_;
};

class FontePasta : public FonteDisco {
 public:
  explicit FontePasta(const fs::path& p) : raiz_(p) {
    std::error_code ec;
    for (fs::recursive_directory_iterator it(p, ec), fim; !ec && it != fim; it.increment(ec)) {
      if (!it->is_regular_file(ec)) continue;
      std::string rel = pc::U8(fs::relative(it->path(), p, ec));
      for (char& c : rel)
        if (c == '\\') c = '/';
      arquivos_.push_back({rel, it->file_size(ec)});
    }
    pc::Log("folder: %zu files under %s", arquivos_.size(), pc::U8(p).c_str());
  }
  const std::vector<ArquivoDisco>& Arquivos() const override { return arquivos_; }
  pc::Bytes Ler(const ArquivoDisco& a) override { return pc::LerArq(raiz_ / pc::P8(a.caminho)); }
  void Extrair(const ArquivoDisco& a, const fs::path& dest) override {
    std::error_code ec;
    fs::create_directories(dest.parent_path(), ec);
    fs::copy_file(raiz_ / pc::P8(a.caminho), dest, fs::copy_options::overwrite_existing, ec);
    if (ec) pc::Erro("cannot copy " + a.caminho + ": " + ec.message());
  }
  std::string Descricao() const override { return "extracted disc folder"; }

 private:
  fs::path raiz_;
  std::vector<ArquivoDisco> arquivos_;
};

}  // namespace

std::unique_ptr<FonteDisco> AbrirIso(const fs::path& iso) { return std::make_unique<FonteIso>(iso); }
std::unique_ptr<FonteDisco> AbrirPasta(const fs::path& pasta) { return std::make_unique<FontePasta>(pasta); }

}  // namespace ps
