// portsetup - GLSL optimiser (port of lp3-nx tools\deko3d_glsl_opt.py: the passes of its DEFAULT list, same order).
// Copyright (C) 2026 portsetup contributors. GPL-3.0-or-later (see LICENSE).
#pragma once
#include <string>

namespace ps {

// One shader's GLSL through the default passes. `frag`: pixel shader; `hash`: the 16 hex digits of its name (name[3:19]
// of "ps_<HASH>.glsl"), which the per-shader lists (gpr32, lightbranch, ...) are keyed by.
std::string GlslOptimise(const std::string& text, bool frag, const std::string& hash);

}  // namespace ps
