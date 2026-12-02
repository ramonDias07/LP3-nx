// banjo-nx (2026-10-21, internal resolution, the user's request): the 3D image at the internal resolution, the HUD at the
// display's (ui_scale.cpp).
#pragma once

#include <cstdint>  // lp3-nx (2026-11-27, t29): SceneEndPs

namespace renut::gpu {

struct HostSurface;

// Right after the frame's final composite into 'surface' (and SMAA): notes the composite (gameplay frames draw the 3D
// image at the internal resolution) and, when the surface is at another scale than the display's, scales its image into
// its UI target (surfaces.h, UiSurfaceLocked) and redirects the rest of the frame there. True when it recorded the pass:
// the caller binds its targets, pipeline, layout and viewport again.
bool UiScaleAfterCompositeLocked(HostSurface *surface);

// After that, the first draw of the frame that tests depth (or stencil) with the scene's depth target bound (the menus'
// 3D icons on their item bars, drawn after the composite): fills the UI depth target at the display's resolution from
// it (nearest texel; the stencil 0) and redirects the rest of the frame's lookups of it there. The UI depth target, or
// nullptr (no redirect this frame, a multisampled depth target, ...). The caller binds its state again.
HostSurface *UiDepthAfterCompositeLocked(HostSurface *depth);

// lp3-nx (2026-11-27, t29, docs/diag/t27b-menu.md): whether a draw with this pixel shader marks a frame that draws the 3D
// scene (lp3_renut_scene_end_ps; LP3's tone map 4D44F6C80CA0BDE1). A frame with one and no final composite (the arm
// menu's: no HUD pass) stays at the internal resolution without the upscale: its front buffer is resolved from the
// scaled target, and the present stretches it whole to the swapchain (FrontBufferImageLocked takes the texture's scale).
// Read at start; empty: off (such frames count as menu frames, as before).
bool SceneEndPs(uint64_t ps_hash);
bool SceneEndLive();  // lp3-nx (2026-11-28, bench): lp3_renut_scene_end, live (off = as test 28)

}  // namespace renut::gpu
