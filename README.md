# LP3-nx — Lost Planet 3 para Nintendo Switch

Port homebrew não oficial de **Lost Planet 3** para Nintendo Switch, a partir da edição de Xbox 360. O ReXGlue recompila
o código PowerPC do jogo para ARM64, e o desenho usa o **reNut**, um renderizador no nível do Direct3D sobre deko3d, na
versão da [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base).

> [!NOTE]
> **Versão 0.5 lançada: [baixar a release v0.5](https://github.com/ramonDias07/LP3-nx/releases/tag/v0.5).** Novo: resolução
> dinâmica (540p-720p) ligada por padrão no portátil e no dock, boost de GPU que só entra depois que a resolução dinâmica já
> desceu a 540p, opções de resolução e upscalers como nos outros ports, mira por giroscópio com sensibilidade de 50 a 500% e
> novo perfil de treino do PGO. O instalador é novo (v0.4, com 56469 shaders em vez de 33977): não é obrigatório rodar de novo, mas é recomendado, para ter menos travadinhas. Quem já tem a v0.4 troca o `lp3-nx.nro` e o
> `lp3_padrao.toml`; saves e arquivos do jogo continuam os mesmos. Bugs encontrados e reportados por **memeni and friends**
> (obrigado!). Multiplayer online experimental pelo servidor do Xenia Canary Netplay desde a v0.3. Testado até aqui:
> as missões iniciais foram jogadas do começo até a área da caverna do Diaz; as missões seguintes ainda não foram testadas.

[Download v0.5](https://github.com/ramonDias07/LP3-nx/releases/tag/v0.5) · [Instalação](#instalação) · [Estado](#estado-do-port) · [Créditos](#créditos-e-referências) · [English overview](#english-overview)

## Créditos e referências

**Como eu trabalho:** na verdade sou mais um Dr. Frankenstein. Pego técnicas e partes de vários ports, encaixo e crio o que ainda falta para cada jogo rodar. Os maiores ganhos vêm de quem cria do zero: **ChanseyIsTheBest** (a base renut_nx, por trás de quase todos os ports novos de 360) e **StevensND** (NFSMW-NX, LM-NX, Gears-NX e anos de mods e patches de 60 fps para Switch). Sem eles, quase nada aqui rodaria tão bem, nem chegaria aqui tão rápido. Obrigado! Este port é feito sobre a renut_nx_ultimate_base do ChanseyIsTheBest, com a camada Horizon do SDK que veio do NFSMW-NX do StevensND.

> **How I work:** honestly, I'm more of a Dr. Frankenstein. I take techniques and pieces from many ports, fit them together, and create whatever is still missing for each game to run. The biggest gains come from people who build things from scratch: **ChanseyIsTheBest** (the renut_nx base behind almost all the new 360 ports) and **StevensND** (NFSMW-NX, LM-NX, Gears-NX, and years of Switch mods and 60 fps patches). Without them, almost nothing here would run as well as it does, or get here so fast. Thank you! This port is built on ChanseyIsTheBest's renut_nx_ultimate_base, with the Horizon SDK layer from StevensND's NFSMW-NX.

### Jogo original

- **Lost Planet 3** foi desenvolvido pela **Spark Unlimited** e publicado pela **Capcom** (2013). O jogo usa a
  **Unreal Engine 3** da **Epic Games**.

O jogo, os personagens, a arte, a música, as vozes e o design pertencem a essas empresas e às equipes que os criaram. Se
você gosta deste port, apoie as versões oficiais.

### Port e ferramentas

- **ChanseyIsTheBest** pela [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base), a base
  deste port, e pelo [renut-nx](https://github.com/ChanseyIsTheBest/renut-nx). A base reúne as correções e otimizações
  de vários ports (Banjo, Kameo, Halo 3, Viva Piñata, Ridge Racer 6, Sonic & All-Stars Racing Transformed, Blur,
  Dishonored e outros).
- **masterspike52** pelo [reNut](https://github.com/masterspike52/reNut), o renderizador no nível do Direct3D.
- **BanhMi93P** pelo [deadpool-nx](https://github.com/BanhMi93P/deadpool-nx), referência de port de Unreal Engine 3
  sobre o reNut.
- **StevensND** pelo [nfsmw-nx](https://github.com/StevensND/nfsmw-nx), de onde vem a camada Horizon do SDK usada pela
  base, e pela recomendação de usar a renut_nx_ultimate_base.
- **AdrianCassar** pelo [Xenia Canary Netplay](https://github.com/AdrianCassar/xenia-canary) e pelo servidor de salas
  [Xenia-WebServices](https://github.com/AdrianCassar/Xenia-WebServices), base do multiplayer online.
- **3DM** pela tradução chinesa do Lost Planet 3 (o que faltava foi traduzido para este port), e a fonte
  [Noto Sans SC](https://github.com/notofonts/noto-cjk) (SIL Open Font License).
- **Thomas Bernard** pelo [miniupnpc](https://github.com/miniupnp/miniupnp) (licença BSD), usado para abrir as portas no roteador por UPnP.
- **Tom Clay e colaboradores do Xenia** pelo [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), e **hedge-dev** pelo
  [XenosRecomp](https://github.com/hedge-dev/XenosRecomp).
- **Ferramentas do instalador:** [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross),
  [uam](https://github.com/devkitPro/uam), [DirectX Shader Compiler](https://github.com/microsoft/DirectXShaderCompiler),
  [zstd](https://github.com/facebook/zstd), [xxHash](https://github.com/Cyan4973/xxHash),
  [libmspack](https://github.com/kyz/libmspack) e [LLVM-MinGW](https://github.com/mstorsjo/llvm-mingw).

Todos os projetos de origem e suas licenças estão em [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Instalação

A [release v0.5](https://github.com/ramonDias07/LP3-nx/releases/tag/v0.5) tem o port e o chinês; o instalador é o da
[release v0.4](https://github.com/ramonDias07/LP3-nx/releases/tag/v0.4):

| Arquivo | Conteúdo |
| --- | --- |
| `lp3-nx-v0.5.zip` | `switch/lp3-nx/lp3-nx.nro`, `lp3.toml` (configuração recomendada, logs desligados), `lp3_padrao.toml` e CHANGES.txt. |
| `lp3-nx-chinese-v0.5.zip` | `switch/lp3-nx/chinese.dat`: texto e fonte do chinês simplificado. Opcional; depois escolha "Chinese 中文" em LANGUAGE. |
| `lp3-nx-installer-v0.4.zip` | Instalador para Windows (`portsetup.exe`), novo nesta versão, com a lista de shaders maior (56469 em vez de 33977). Não precisa de Python nem de compilar. |

1. Copie a pasta `switch` do `lp3-nx-v0.5.zip` (e, se quiser chinês, a do `lp3-nx-chinese-v0.5.zip`) para a raiz do cartão SD.
2. No PC (Windows 10/11 x64, ~25 GB livres, 8 GB de RAM), rode o `portsetup.exe` com o seu próprio dump do disco de Xbox
   360 (sem title update). Ele gera os arquivos do jogo e os caches de shaders (`shaders_all.pak`, `deko3d_shaders.bin`).
   Leva cerca de 3 a 4 horas. Os passos estão no `README.txt` do instalador.
3. Copie a pasta `switch` gerada para o SD, juntando com a do passo 1.
4. Abra o `lp3-nx.nro` (de preferência por um forwarder).

**Menu do port:** `+` e `−` juntos. Resolução interna (portátil 360p-720p, dock também 900p/1080p), resolução de saída,
resolução dinâmica, SMAA, upscalers (BILINEAR, BICUBIC, CAS e FSR1, com nitidez 0-100), botões no layout do Xbox, limite
de 30/60 FPS, contador de FPS, boost de CPU/GPU, idioma, vibração, mira por giroscópio e aviso de compilação de shaders, separados
por assunto. **RESTORE
DEFAULTS** volta para o `lp3_padrao.toml` (a configuração recomendada) e **FACTORY SETTINGS** para os valores de fábrica;
os dois pedem `A` duas vezes.

**Relatar um bug:** no `lp3.toml`, mude `log_level` para `"info"`, repita o problema e abra uma
[issue](https://github.com/ramonDias07/LP3-nx/issues) com a pasta `switch/lp3-nx/logs`, o seu `lp3.toml` e, se houver,
`crash_reports`/`fatal_reports`. Depois volte `log_level` para `"off"`.

### ⚡ Quer mais desempenho? Use o boost automático

Aperte `+` e `−` juntos para abrir o menu do port. Os boosts só ligam quando o jogo pesa e desligam sozinhos.

| Opção | Padrão | Até |
| --- | --- | --- |
| CPU BOOST | 1428 MHz | 1785 MHz |
| GPU BOOST | 614 MHz | 768 MHz |

Valores maiores gastam mais bateria e esquentam mais o console.

## Estado do port

| Área | Estado (v0.5) |
| --- | --- |
| Progresso | Missões iniciais (local do acidente, primeiras missões da base e dos postos) até a área da caverna do Diaz. As missões seguintes ainda não foram testadas. |
| Desempenho | Resolução dinâmica (540p-720p) ligada por padrão no portátil e no dock: cenas leves sobem a 720p, cenas pesadas descem a 540p. No modo portátil, com o `lp3.toml` da release (limite de 30 FPS): gameplay quase sempre a 30 FPS, com quedas para ~27 em cenas com muitas explosões e luzes; os menus podem ficar um pouco abaixo de 30. O modo dock ainda não foi bem testado. Não precisa de overclock: os clocks de base são os do sistema (portátil CPU 1020 MHz / GPU 460,8 MHz com OFFICIAL GPU BOOST / RAM 1600 MHz; dock CPU 1020 MHz / GPU 768 MHz / RAM 1600 MHz). O boost de GPU (até 614 MHz) só entra depois que a resolução dinâmica já desceu a 540p e a GPU segue a 99% por 1 s; o de CPU (até 1428 MHz) entra com a CPU a 90% por 1 s ou com o jogo abaixo de ~24 fps. Os valores do boost podem ser mudados no menu do port. |
| Save | Salvar, carregar e reiniciar no checkpoint funcionam. |
| Estabilidade | Nenhum travamento nas últimas sessões de teste. |
| Som | OK. |
| Problemas conhecidos | Alguns efeitos de luz e lens flare podem aparecer através das paredes ou piscar. Cenas pesadas de explosão e fogo baixam o FPS. Na primeira vez em cada área pode haver engasgos enquanto os shaders compilam (um aviso aparece na tela, e melhora conforme o cache enche). Carregamentos longos (~15 s ao recarregar um checkpoint). |

[Histórico dos testes](docs/estado.md)

## Compilar a partir do código

Não é necessário para jogar. Para compilar: Windows com a toolchain da renut_nx_ultimate_base (Python, CMake, Ninja, LLVM,
devkitPro) e um dump próprio do disco (`default.xex` SHA-256
`312d31c1f8346fde362f2c61182daa33019f408d57d95ab7bfafc6372cc0c571`, Title ID `43430830`, sem title update). Veja
[docs/building.md](docs/building.md). O código-fonte do instalador está em [tools/portsetup](tools/portsetup) (GPL-3.0).

## O que há no código

| Pasta | Conteúdo |
| --- | --- |
| `app/` | Camada do app e do jogo: manifesto do codegen, ganchos de Direct3D remapeados para o XDK do Lost Planet 3, ajustes do reNut para o jogo, menu do port e a configuração `lp3.toml`. |
| `sdk/` | ReXGlue SDK com a camada Horizon (Switch) da base. |
| `shaders/` | Tradutor de shaders (XenosRecomp) da base. |
| `tools/` | Codegen e passes sobre o código gerado, build, scripts de teste no Switch, censos de diagnóstico e o instalador (`portsetup/`). |
| `docs/` | Estado do port, notas do Lost Planet 3 (`lp3-notes.md`), diagnósticos (`diag/`) e a documentação da base. |

## Capturas no Switch

Capturas tiradas no Switch físico com o comando de captura do port. O jogo está em português porque o console está nesse
idioma.

![Primeira área, com fogo e neve](docs/screenshots/lp3-gameplay-1.jpg)
![Primeira área, outra vista](docs/screenshots/lp3-gameplay-2.jpg)
![Destroços em chamas](docs/screenshots/lp3-gameplay-3.jpg)
![Jim Peyton de perto](docs/screenshots/lp3-gameplay-4.jpg)

## Contribuições

Testes no console, sugestões e pull requests são bem-vindos. Se você testar, conte a versão, a cena e o que aparece na
tela, e anexe os logs (veja "Relatar um bug" acima) e, se tiver, uma captura de tela do Switch.
[Issues](https://github.com/ramonDias07/LP3-nx/issues)

Se o projeto for útil, deixe uma estrela no GitHub para acompanhar o repositório.

## English overview

**LP3-nx** is an unofficial Nintendo Switch homebrew port of **Lost Planet 3** from Xbox 360, built on
[renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) (ReXGlue static recompilation and
the reNut Direct3D-level renderer on deko3d).

**Version 0.5 is out: [download the v0.5 release](https://github.com/ramonDias07/LP3-nx/releases/tag/v0.5).** New: dynamic
resolution (540p-720p) on by default in handheld and docked, GPU boost that only turns on after the dynamic resolution has
stepped down to 540p, resolution options and upscalers as the other ports, gyro aiming with sensitivity 50-500%, and a new
PGO training profile. The installer is new (v0.4, 56469 shaders instead of 33977): running it again is optional, but recommended for fewer stutters. If you have v0.4, replace `lp3-nx.nro` and
`lp3_padrao.toml`; saves and game files stay the same. Bugs found and reported by **memeni and friends** (thank you!).
Experimental online multiplayer over Xenia Canary Netplay's server since v0.3. The opening missions were played up to the Diaz cave area; later missions are not tested yet.

**Install:** copy the `switch` folder from `lp3-nx-v0.5.zip` (plus `lp3-nx-chinese-v0.5.zip` for Chinese) to the SD root. On a Windows 10/11 x64 PC (~25 GB free,
8 GB RAM), run `portsetup.exe` from `lp3-nx-installer-v0.4.zip` with your own Xbox 360 disc dump (no title update). It
builds the game files and the shader caches in about 3–4 hours; copy its `switch` folder to the SD too, merging folders.
Start `lp3-nx.nro` (a forwarder is recommended). No Python or building needed.

**Status (handheld, release `lp3.toml`, 30 FPS cap):** dynamic resolution (540p-720p) on by default in handheld and docked:
light scenes go up to 720p, heavy scenes step down to 540p; gameplay mostly at 30 FPS, dips to ~27 in heavy
explosion/light scenes; docked not fully tested yet. No overclock needed: base clocks are the system defaults (handheld CPU
1020 MHz / GPU 460.8 MHz with OFFICIAL GPU BOOST / RAM 1600 MHz; docked CPU 1020 MHz / GPU 768 MHz / RAM 1600 MHz), and
OFFICIAL GPU BOOST and BOOST WITH RAM 1600 are on by default (port menu). GPU BOOST goes up to 614 MHz, only after the
dynamic resolution has already stepped down to 540p and the GPU is at 99% for 1 s; CPU BOOST up to 1428 MHz when CPU load
is 90% for 1 s or the game is below ~24 fps. Saving, loading and checkpoint restart work. No crashes in the
last test sessions; audio OK. Known issues: some light/lens-flare effects show through walls or pop, heavy fire scenes
drop FPS, first visits to an area may stutter while shaders compile (an on-screen notice shows it), long loads (~15 s for
checkpoint reloads).

### ⚡ Want more performance? Use the auto boost

Press `+` and `−` together to open the port menu. The boosts only turn on when the game is heavy, then turn off by themselves.

| Option | Default | Up to |
| --- | --- | --- |
| CPU BOOST | 1428 MHz | 1785 MHz |
| GPU BOOST | 614 MHz | 768 MHz |

Higher values use more battery and make the console warmer.

**Menu:** press `+` and `−` together. RESTORE DEFAULTS reads `lp3_padrao.toml` (recommended settings), FACTORY SETTINGS
resets everything; both ask for `A` twice.

**Bug reports:** set `log_level = "info"` in `lp3.toml`, reproduce the bug, and open an
[issue](https://github.com/ramonDias07/LP3-nx/issues) with the `switch/lp3-nx/logs` folder, your `lp3.toml` and any
`crash_reports`/`fatal_reports`. Then set it back to `"off"`. Reports are welcome in English or Portuguese.

The installer source is in [tools/portsetup](tools/portsetup) (GPL-3.0). [Test history](docs/estado.md)

**Original game and legal notice.** *Lost Planet 3* was developed by **Spark Unlimited** and published by **Capcom**.
Unreal Engine is a trademark of **Epic Games**. This is a non-commercial fan project. It is **not affiliated with or
endorsed by** Capcom, Spark Unlimited, Epic Games, Microsoft or Nintendo. This repository and its releases contain no
game code or assets: the game files and shaders are generated on your PC from your own disc. Rights holders with a
concern can open an issue, and the material will be reviewed or removed promptly.

## Apoio / Support

Se você curte o projeto e quiser apoiar / If you enjoy my work and want to support me:

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/houndbrramon)

## Aviso legal

Este é um projeto de fãs, não oficial e sem fins lucrativos. **Não tem afiliação, patrocínio nem aprovação** da Capcom,
Spark Unlimited, Epic Games, Microsoft ou Nintendo.

- *Lost Planet* é marca da Capcom. *Unreal Engine* é marca da Epic Games.
- *Xbox 360* é marca da Microsoft Corporation e *Nintendo Switch* é marca da Nintendo. Os nomes aparecem aqui só para
  indicar compatibilidade.
- Este repositório e as releases **não distribuem** o jogo, seus executáveis, arquivos de dados, áudio, vídeo, texturas, shaders,
  código recompilado nem chaves. Para compilar, é preciso um disco original adquirido legalmente e um dump feito pela
  própria pessoa. Não peça nem compartilhe ISOs ou NROs que contenham dados do jogo.
- Titulares de direitos com alguma objeção podem abrir uma [issue](https://github.com/ramonDias07/LP3-nx/issues). O
  material será revisto ou removido prontamente.

## Licenças

O código deste port segue a GPL-3.0, a mesma da renut_nx_ultimate_base. Os componentes de terceiros mantêm suas licenças
(veja [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)). A GPL-3.0 vale apenas para o código deste repositório e não
cobre o jogo original nem os dados extraídos dele. O dump, os executáveis do jogo, a recompilação gerada, os shaders e
caches derivados, os saves e os NROs gerados ficam no computador de quem compila.
