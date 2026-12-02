# t27 cost diagnosis (2026-11-27, Opus; handheld 460.8 MHz GPU, 960x540 3D)

Heavy windows GPU-bound (~42 ms vs calm ~24 ms). Ranked:
1. Flare veil PS 2798DBD4 (full-screen additive quad, 0.65-0.69 ms/draw) driven by the rig's spotlights: 12-14 draws/f
   = 8-9.5 ms, drawn even with the light hidden (occlusion stale). Explosions/embers have almost no flares. Fix: t28 box
   path; then A/B cvar skipping 2798/E5C7; cull when intensity < 1/255.
2. Shadowed dynamic lights ~1.5-2 ms each: per light UE3 resolves HDR scene BBCAB370 -> 44823E40, shadow depth +
   attenuation BBCAB470, then restores the scene with full-screen BC4654D7 (pure 7e3-decode copy), stencil VS B13B,
   projection PS 7785, additive light. 3-4 lights with spotlights, 7.3 at 22:10:17 (~14.5 ms). Fix: skip the identity
   restore and keep the resolve handed over (draw.cpp resolve path ~17988-18520, banjo_deko3d_color_handover); resolve
   from host-10 image without 77 view sync. Check t16 EDRAM-wipe emulation first.
3. Translucent particles +5.5 ms (08AC48B3 vertex-bound, 440A4F29, 2984EE66, 3411E854, 85C039F4, 71C25927).
4. Expensive single materials ~13 ns/px: D5180C84, 8D4B922E, 05A9CCCC (3.3-3.9 ms each in their scenes).
5. Occlusion GetData waits 150-380 ms/s on the guest render thread when the GPU is behind (no answer can arrive).
   Fix: answer late count at once when query frame > last GPU-completed frame (occlusion.cpp:63-75; or budget_ms 50).
Menu (Select): not caught in t27. Title menu and radar HUD are game-thread (Main XThread ~100%, GFx) bound, not GPU.
Next: capture with the menu open, rex stack sampling on.
Data: scratchpad t27_blk.tsv, t27_table.txt, t27_wait.txt, flare_tbl.txt, agg/cat/blk.awk.
