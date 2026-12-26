# LP3-nx — Lost Planet 3 for Nintendo Switch

Unofficial homebrew port of **Lost Planet 3** for Nintendo Switch, made from the Xbox 360 edition. ReXGlue recompiles the
game's PowerPC code to ARM64, and drawing uses **reNut**, a Direct3D-level renderer on deko3d, in the version from
[renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base).

> [!NOTE]
> **Version 0.5 is out: [download the v0.5 release](https://github.com/ramonDias07/LP3-nx/releases/tag/v0.5).** New: dynamic
> resolution (540p-720p) on by default in handheld and docked, GPU boost that only turns on after the dynamic resolution has
> stepped down to 540p, resolution options and upscalers as in the other ports, gyro aiming with sensitivity from 50 to 500%,
> and a new PGO training profile. The installer is new (v0.4, with 56469 shaders instead of 33977): running it again is
> optional, but recommended for fewer stutters. If you have v0.4, replace `lp3-nx.nro` and `lp3_padrao.toml`; saves and game
> files stay the same. Bugs found and reported by **memeni and friends** (thank you!). Experimental online multiplayer over
> Xenia Canary Netplay's server since v0.3. Tested so far: the opening missions were played from the start up to the Diaz
> cave area; later missions are not tested yet.

[Download v0.5](https://github.com/ramonDias07/LP3-nx/releases/tag/v0.5) · [Install](#install) · [Status](#status) · [Report a bug](#reporting-a-bug) · [Credits](#credits-and-references) · [Legal notice](#legal-notice)

## Credits and references

**How I work:** honestly, I'm more of a Dr. Frankenstein. I take techniques and pieces from many ports, fit them together, and create whatever is still missing for each game to run. The biggest gains come from people who build things from scratch: **ChanseyIsTheBest** (the renut_nx base behind almost all the new 360 ports) and **StevensND** (NFSMW-NX, LM-NX, Gears-NX, and years of Switch mods and 60 fps patches). Without them, almost nothing here would run as well as it does, or get here so fast. Thank you! This port is built on ChanseyIsTheBest's renut_nx_ultimate_base, with the Horizon SDK layer from StevensND's NFSMW-NX.

### Original game

- **Lost Planet 3** was developed by **Spark Unlimited** and published by **Capcom** (2013). It runs on **Unreal Engine 3**
  from **Epic Games**.

The game, characters, art, music, voices and design belong to these companies and the teams who made them. If you like this
port, please support the official versions.

### Port and tools

- **ChanseyIsTheBest** for [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base), the base
  of this port, and for [renut-nx](https://github.com/ChanseyIsTheBest/renut-nx). The base brings together fixes and
  optimizations from many ports (Banjo, Kameo, Halo 3, Viva Piñata, Ridge Racer 6, Sonic & All-Stars Racing Transformed,
  Blur, Dishonored and others).
- **masterspike52** for [reNut](https://github.com/masterspike52/reNut), the Direct3D-level renderer.
- **BanhMi93P** for [deadpool-nx](https://github.com/BanhMi93P/deadpool-nx), a reference for porting an Unreal Engine 3 game
  on reNut.
- **StevensND** for [nfsmw-nx](https://github.com/StevensND/nfsmw-nx), the source of the SDK's Horizon layer used by the
  base, and for recommending renut_nx_ultimate_base.
- **AdrianCassar** for [Xenia Canary Netplay](https://github.com/AdrianCassar/xenia-canary) and the
  [Xenia-WebServices](https://github.com/AdrianCassar/Xenia-WebServices) room server, the base of the online multiplayer.
- **3DM** for the Chinese translation of Lost Planet 3 (what was missing was translated for this port), and the
  [Noto Sans SC](https://github.com/notofonts/noto-cjk) font (SIL Open Font License).
- **Thomas Bernard** for [miniupnpc](https://github.com/miniupnp/miniupnp) (BSD license), used to open the router ports
  over UPnP.
- **Tom Clay and the Xenia contributors** for the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), and
  **hedge-dev** for [XenosRecomp](https://github.com/hedge-dev/XenosRecomp).
- **Installer tools:** [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross),
  [uam](https://github.com/devkitPro/uam), [DirectX Shader Compiler](https://github.com/microsoft/DirectXShaderCompiler),
  [zstd](https://github.com/facebook/zstd), [xxHash](https://github.com/Cyan4973/xxHash),
  [libmspack](https://github.com/kyz/libmspack) and [LLVM-MinGW](https://github.com/mstorsjo/llvm-mingw).

All source projects and their licenses are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Install

The [v0.5 release](https://github.com/ramonDias07/LP3-nx/releases/tag/v0.5) has the port and the Chinese files; the installer
is the one from the [v0.4 release](https://github.com/ramonDias07/LP3-nx/releases/tag/v0.4):

| File | Contents |
| --- | --- |
| `lp3-nx-v0.5.zip` | `switch/lp3-nx/lp3-nx.nro`, `lp3.toml` (recommended settings, logs off), `lp3_padrao.toml` and CHANGES.txt. |
| `lp3-nx-chinese-v0.5.zip` | `switch/lp3-nx/chinese.dat`: Simplified Chinese text and font. Optional; afterwards pick "Chinese 中文" in LANGUAGE. |
| `lp3-nx-installer-v0.4.zip` | Windows installer (`portsetup.exe`), with the larger shader list (56469 instead of 33977). No Python or building needed. |

1. Copy the `switch` folder from `lp3-nx-v0.5.zip` (and, if you want Chinese, the one from `lp3-nx-chinese-v0.5.zip`) to the
   root of the SD card.
2. On a PC (Windows 10/11 x64, ~25 GB free, 8 GB RAM), run `portsetup.exe` with your own Xbox 360 disc dump (no title
   update). It builds the game files and the shader caches (`shaders_all.pak`, `deko3d_shaders.bin`). It takes about 3 to 4
   hours. The steps are in the installer's `README.txt`.
3. Copy the `switch` folder it creates to the SD card, merging it with the one from step 1.
4. Start `lp3-nx.nro` (a forwarder is recommended).

**Port menu:** press `+` and `−` together. Internal resolution (handheld 360p-720p, docked also 900p/1080p), output resolution,
dynamic resolution, SMAA, upscalers (BILINEAR, BICUBIC, CAS and FSR1, with sharpness 0-100), Xbox button layout, 30/60 FPS
cap, FPS counter, CPU/GPU boost, language, rumble, gyro aiming and the shader compile notice, grouped by subject. **RESTORE
DEFAULTS** goes back to `lp3_padrao.toml` (the recommended settings) and **FACTORY SETTINGS** to the factory values; both ask
for `A` twice.

### ⚡ Want more performance? Use the auto boost

Press `+` and `−` together to open the port menu. The boosts only turn on when the game is heavy, then turn off by themselves.

| Option | Default | Up to |
| --- | --- | --- |
| CPU BOOST | 1428 MHz | 1785 MHz |
| GPU BOOST | 614 MHz | 768 MHz |

Higher values use more battery and make the console warmer.

## Reporting a bug

Set `log_level = "info"` in `lp3.toml`, reproduce the bug and open an
[issue](https://github.com/ramonDias07/LP3-nx/issues) with the `switch/lp3-nx/logs` folder, your `lp3.toml` and any
`crash_reports`/`fatal_reports`. Then set `log_level` back to `"off"`. English or Portuguese are both fine.

## Status

| Area | Status (v0.5) |
| --- | --- |
| Progress | Opening missions (crash site, first missions at the base and the outposts) up to the Diaz cave area. Later missions are not tested yet. |
| Performance | Dynamic resolution (540p-720p) on by default in handheld and docked: light scenes go up to 720p, heavy scenes step down to 540p. In handheld, with the release `lp3.toml` (30 FPS cap): gameplay almost always at 30 FPS, with dips to ~27 in scenes with many explosions and lights; menus may stay slightly below 30. Docked mode is not fully tested yet. No overclock needed: the base clocks are the system's (handheld CPU 1020 MHz / GPU 460.8 MHz with OFFICIAL GPU BOOST / RAM 1600 MHz; docked CPU 1020 MHz / GPU 768 MHz / RAM 1600 MHz). OFFICIAL GPU BOOST and BOOST WITH RAM 1600 are on by default. The GPU boost (up to 614 MHz) only turns on after the dynamic resolution has already stepped down to 540p and the GPU stays at 99% for 1 s; the CPU boost (up to 1428 MHz) turns on with the CPU at 90% for 1 s or the game below ~24 fps. The boost values can be changed in the port menu. |
| Saves | Saving, loading and checkpoint restart work. |
| Stability | No crashes in the last test sessions. |
| Audio | OK. |
| Known issues | Some light and lens flare effects can show through walls or flicker. Heavy explosion and fire scenes drop the FPS. The first visit to each area may stutter while shaders compile (a notice shows on screen, and it gets better as the cache fills). Long loads (~15 s when reloading a checkpoint). |

[Test history](docs/estado.md) (in Portuguese)

## Building from source

Not needed to play. To build: Windows with the renut_nx_ultimate_base toolchain (Python, CMake, Ninja, LLVM, devkitPro) and
your own disc dump (`default.xex` SHA-256 `312d31c1f8346fde362f2c61182daa33019f408d57d95ab7bfafc6372cc0c571`, Title ID
`43430830`, no title update). See [docs/building.md](docs/building.md). The installer source is in
[tools/portsetup](tools/portsetup) (GPL-3.0).

## What's in the code

| Folder | Contents |
| --- | --- |
| `app/` | App and game layer: codegen manifest, Direct3D hooks remapped to Lost Planet 3's XDK, reNut adjustments for the game, port menu and the `lp3.toml` settings. |
| `sdk/` | ReXGlue SDK with the base's Horizon (Switch) layer. |
| `shaders/` | The base's shader translator (XenosRecomp). |
| `tools/` | Codegen and passes over the generated code, build, Switch test scripts, diagnostic censuses and the installer (`portsetup/`). |
| `docs/` | Port status, Lost Planet 3 notes (`lp3-notes.md`), diagnostics (`diag/`) and the base's documentation. |

## Screenshots on the Switch

Taken on a physical Switch with the port's capture command. The game is in Portuguese because the console is set to that
language.

![First area, with fire and snow](docs/screenshots/lp3-gameplay-1.jpg)
![First area, another view](docs/screenshots/lp3-gameplay-2.jpg)
![Burning wreckage](docs/screenshots/lp3-gameplay-3.jpg)
![Jim Peyton up close](docs/screenshots/lp3-gameplay-4.jpg)

## Contributing

Console tests, suggestions and pull requests are welcome. If you test it, tell us the version, the scene and what shows on
screen, and attach the logs (see [Reporting a bug](#reporting-a-bug)) and, if you have one, a Switch screenshot.
[Issues](https://github.com/ramonDias07/LP3-nx/issues)

If you find the project useful, leave a star on GitHub to follow the repository.

## Support

If you enjoy my work and want to support me:

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/houndbrramon)

## Legal notice

This is an unofficial, non-commercial fan project. It is **not affiliated with, sponsored or endorsed by** Capcom, Spark
Unlimited, Epic Games, Microsoft or Nintendo.

- *Lost Planet* is a trademark of Capcom. *Unreal Engine* is a trademark of Epic Games.
- *Xbox 360* is a trademark of Microsoft Corporation and *Nintendo Switch* is a trademark of Nintendo. The names appear here
  only to indicate compatibility.
- This repository and its releases **do not distribute** the game, its executables, data files, audio, video, textures,
  shaders, recompiled code or keys. The game files and shaders are generated on your PC from your own disc. You need a legally
  acquired original disc and a dump you made yourself. Do not ask for or share ISOs or NROs that contain game data.
- Rights holders with a concern can open an [issue](https://github.com/ramonDias07/LP3-nx/issues), and the material will be
  reviewed or removed promptly.

## Licenses

This port's code is under GPL-3.0, the same as renut_nx_ultimate_base. Third-party components keep their licenses (see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)). GPL-3.0 applies only to the code in this repository and does not cover the
original game or data extracted from it. The dump, game executables, generated recompilation, derived shaders and caches,
saves and generated NROs stay on the PC of whoever builds it.
