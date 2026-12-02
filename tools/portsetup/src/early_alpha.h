// portsetup - early-alpha pass of the renut pixel shaders (port of lp3-nx tools\renut_early_alpha.py + early_alpha.py).
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#pragma once
#include <filesystem>
#include <string>

namespace ps {

// Runs the pass over every ps_*.hlsl of `folder` (rewriting in place the ones that get an early-alpha copy) and writes
// <folder>\..\renut_early_alpha.txt. Returns the one-line summary ("copied N, little N, ...").
std::string EarlyAlphaFolder(const std::filesystem::path& folder, int trials, int jobs);

}  // namespace ps
