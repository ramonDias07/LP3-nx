// portsetup - SPIRV-Cross (GLSL Vulkan) -> GLSL que o uam aceita. Port de tools\deko3d_glsl.py (banjo-nx / Renut).
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#pragma once
#include <map>
#include <string>

namespace ps {

// O shader tem algo que a conversao nao trata (listado, nunca adivinhado).
struct GlslNaoSuportado {
  std::string msg;
};

// stage: "vert" | "frag". ubo_map: set -> binding de UBO (padrao {5:0, 6:1, 7:2}).
// sampler_handle: true = palavras de sampler ja em forma de handle (shaders do jogo, 'handle' no Python), com as
// texturas ligadas a slots (linha "// banjo-dk ... texb=...").
std::string ConverterGlslDeko(const std::string& vk_glsl, const std::string& stage, const std::map<int, int>& ubo_map, bool sampler_handle);

}  // namespace ps
