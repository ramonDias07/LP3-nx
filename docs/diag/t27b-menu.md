# t27b: menu cost (2026-11-27, Opus)

Arm (holographic) menu: GPU-bound, 26-27 -> 21 fps. Cause in the port: the menu frames end with 4D44 (tonemap) ->
BBCA0270 and 2523 -> BBCA0270, no C77695D32754A122 composite and no HUD pass; after kMenuFrames=30 frames without a
composite (surfaces.cpp:81, 745-748) the whole 3D goes from 960x540 to 1280x720 (1.78x pixels; log "Render resolution
1280x720 (1x)" 23:17:33.416; 219 ms hitch at the switch, another expected at close). Hologram drawn inside the scene
(168 draws on BBCAB2F0 with UI shaders 3E55, EABF).
Fix ideas: A) a tonemap PS list (4D44F6C80CA0BDE1) counts as "scene seen" (NoteCompositeLocked) -- but then nothing
upscales the 960x540 image for the present: must verify the present path shows it whole. B) 2523B0EFFEF25784 as a
composite too (moves gameplay's composite point; A/B).
Also: UI target rebuilt every frame in transitions (MakeUiTarget surfaces.cpp:1548-1600 keyed on scene pointer);
occlusion waits double in menu (2441 ms/10 s); 12 blocking run-time variant compiles at first menu open (fold t27b
deko3d_variants.txt into the cache); pause menu cost = flare veil of the scene behind (11.4 ms).
Next menu test: switch_profile_stacks = true, switch_profile_stacks_ms = 5; hold menu 25 s; one L3+R3 in the transition.
