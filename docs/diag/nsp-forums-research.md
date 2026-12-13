# NSP / forum / tool research: GPU techniques for LP3 (2026-11-29)

Read-only research. Raw extracts in `trabalho\diagnostico\nsp-pesquisa\` (gears2-nx, ds2-nx NRO strings + descricoes.txt,
gears2-nx PORTING.md, gears1-nx gears-notes.md, Carafe carafe.json of Dead Space / MGR).

## What the share holds (\\RAMON-NOTE\Compartilhada\PORTS)

| Folder | What it is | Useful content |
|---|---|---|
| Gears of War 2 [taodung] | VasilkovND gears2-nx (ReXGlue + own deko3d renderer, UE3) NRO + forwarder | gow2.toml (1 key), NRO cvar strings with Spanish descriptions |
| Dead Space 2 [taodung] | VasilkovND ds2-nx 1.0.4 (same renderer family) | NRO strings; ReadMe_Rus.txt. Local source 1.3.0 in usogeral\referencias\ds2-nx |
| Dead Space Sabotage | Android loader port (libDeadSpace.so), not 360 | config.ini: resolution auto 720/1080, CPU boost while loading |
| Dead Space (11 GB NSP) | Carafe pack (Wine/FEX/DXVK, PC exe) | carafe.json: dxvk, FSR upscaling, sharpness 40 |
| Metal Gear Rising (5 GB NSP) | Carafe pack (PC exe) | carafe.json: dxvk, FSR, frameLimit 30, vsync off |
| LowRes GTA V (NSZ) | PC game in a Wine pack | settings.xml: everything minimum, 1280x720, FXAA |

No NCA was decrypted (no need: the Carafe NSPs carry carafe.json in plain PFS0; the 360 ports are plain NROs).

## Techniques found

| Technique | Source | Evidence | LP3? | How |
|---|---|---|---|---|
| Resolve by image swap instead of copy (whole target -> same size/format texture) | gears2-nx NRO strings (nfsmw_nativo_resolver_sin_copia) | "-2.36 ms of 7.41 ms of copies", default since build 161 | Yes, direct hit on the 4 colour resolves | Swap host images when resolve rect = whole target and format/size match; needs target height = resolve height (ds2 notes: 1280-pitch targets created 1280 tall never match) |
| Swap even when the resolve does not clear the dest; restore if game draws on top | gears2-nx (nfsmw_nativo_intercambiar_sin_borrado) | removed 1600x1600 shadow map copy, 2.4 ms | Yes | Copy-on-write fallback when the source is drawn again without clear |
| Present (Swap) straight from the render target, no copy to texture | gears2-nx (nfsmw_nativo_frontal_perezoso) | build 184, same image | Yes | Skip final resolve-to-frontbuffer copy unless FXAA reads it |
| Fused 7e3 resolve: encode exp-bias straight into dest (1 draw instead of 2) | StevensND Gears-NX docs/gears-notes.md (gears_fused_fp10_resolve) | 3 biased 7e3 resolves 1.26 ms each; 35.7 -> 35.0 ms | Yes (UE3 7e3 scene) | Same on renut base; also renut_format_7e3_rg11b10 (not exact): 30.9 -> 28.0 ms |
| Real occlusion queries, never block: answer "visible" if not ready | Gears-NX (gears_occlusion_real), gears2-nx (gow2_oclusion_sin_esperar_ms), masseffect-nx mode 3 | Gears1: draws 442k->320k/10 s, GPU 28.5->24.1 ms, fps 23->26-27 | Yes | DkCounter SamplesPassed BEGIN/END in render stream; GetData returns END-BEGIN if ready else 1000; never wait |
| Or: occlusion answered visible at once (no GPU waits) | gears2-nx v1.1.0 (gow2_oclusion_real=false), Bourne-NX README | GoW2: 40-60k waits/10 s = 4.5-7 s of wait removed, fight dips <25 fps gone | Yes, if LP3 waits on queries | Cheapest first step; real-query latency 2-4 frames caused flicker in Bourne |
| Skip depth prepass, base pass writes depth | gears2-nx (gow2_sin_prepaso_z), masseffect (skip_prepass) | prepass/base VS depth mismatch + "less GPU" | Yes | Drop depth-only draws at screen pitch, except draws inside an occlusion query |
| EarlyFragmentTests on depth-test-no-write draws (smoke, particles, glass, decals) | gears2-nx (nfsmw_nativo_z_temprana) | build 20/09 | Yes, particles/explosions | Specialise PS with early_fragment_tests when no discard/depth-out |
| Particles/menu smoke at lower res (540) with UI at native | Gears-NX (gears_menu_render_height, gears_menu_ui_native) | menu 22->30 fps; GPU 99->66-75 % | Partly | Only for frames dominated by blended full-screen sprites; NOT exact |
| Cutscene-only lower height (522) via UE3 cinematic flag | Gears-NX (gears_cutscene_render_height, PlayerController +0x2B8) | cutscene 18-24 -> ~30 fps | Yes (UE3) | Find LP3's PlayerController cinematic bits; HUD after composite at native |
| 960x540 scene + bicubic/Catmull-Rom upscale | ds2-nx 1.2.0, gears2-nx 1.1.0, masseffect 960x544, Bourne 640x360+FSR1 | GoW2 fights 15->29 fps stock; ~56 % pixel work | Yes | Patch engine scene size after device create; keep back buffer 1280x720 |
| Handheld GPU 460.8 MHz via official profile 0x92220008 | ds2-nx, ds3-nx, Gears-NX | not an overclock | Yes | apm/pcv performance profile at launch |
| Partial GPU submits every N draws | gears2-nx SDK 0039 (nfsmw_dk_envio_parcial) | GPU waited 9-18 ms/frame for frame close | Yes | Submit every 256 draws |
| Skip redundant clears / draws that change no pixel / PS without colour writes | gears2-nx strings (saltar_borrados_repetidos, saltar_invisibles, sin_ps_sin_color) | exact by construction | Yes | Same in renut fast path |
| Lamp glows/coronas off (debug flag) | gears2-nx sin_resplandor.flag | debug only | Test only | A/B to price lens flares |
| Smaller shadow maps 2/3 | Gears-NX gears_shadow_map_small | 38.7->36.5 ms; acne, kept off | Weak | |
| D3D GPU-wait spin -> yield + 100 us sleep | ds2-nx 5.6, gears2-nx gow2_espera_gpu_us | frees a core for ring thread | Yes (CPU) | Hook CBlocker/BlockOnFence |
| Ship full DKSH variant cache incl. generic variants | Gears-NX | 0 draws waiting for compile; cell 30 fps | Yes (hitches) | deko3d_variant_cache.py --generic |
| DXVK presentInterval=0 at 22-41 fps | fungalspores deadspace-winenx | frames stuck at 20 fixed | Only pacing idea | 25 fps on 60 Hz alternates 33/50 ms: cap 30 or 20 |

## Not accessible / not done

- GBAtemp (403 to WebFetch; only search snippets, no performance content). Reddit/Discord not reached.
- No hactool/prod.keys used: not needed (Carafe NSPs readable as PFS0; 360 ports ship plain NROs).
- Carafe discussions: only Wine/DXVK advice (Coalesced.ini tuning for Deadpool), nothing 360-renderer specific.
- autorun issues: nothing GPU-trick relevant (MSAA request, Gallium Nine idea).
