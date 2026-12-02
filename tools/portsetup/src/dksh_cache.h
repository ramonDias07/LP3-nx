// portsetup - DKSH variant cache (deko3d_shaders.bin): the variants named by a list, compiled by uam from the GLSL after glsl_opt.
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace ps {
// list: "<KEY hex16> <stem> <id>=<value>,..." per line. glsl_dirs: folders with <stem>.glsl. Writes `out` (BDKC, version 1, `tag`,
// records sorted by key). Throws pc::Falha on a variant that does not give its key or that uam cannot compile.
void BuildDkshCache(const std::filesystem::path& list, const std::vector<std::filesystem::path>& glsl_dirs, const std::filesystem::path& uam,
                    const std::string& tag, const std::filesystem::path& out, const std::filesystem::path& tmp, int jobs);
}  // namespace ps
