# LP3-nx — Lost Planet 3 para Nintendo Switch

Port homebrew não oficial de **Lost Planet 3** para Nintendo Switch, a partir da edição de Xbox 360. O ReXGlue recompila
o código PowerPC do jogo para ARM64, e o desenho usa o **reNut**, um renderizador no nível do Direct3D sobre deko3d, na
versão da [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base).

> [!WARNING]
> **Em desenvolvimento, bem no começo: não é jogável.** No Switch físico o jogo já chega ao gameplay com a imagem 3D
> completa e correta (teste 13, 25/11/2026), mas roda a **4–15 FPS**, os menus aparecem sem fundo e sem ícones, e o
> jogo trava depois de alguns minutos. Não há release. [Estado e histórico dos testes](docs/estado.md)

[Estado atual](docs/estado.md) · [Capturas](#capturas-no-switch) · [Créditos](#créditos-e-referências) · [English overview](#english-overview)

## Estado do port

| Área | Estado |
| --- | --- |
| Switch físico | 13 testes no console entre 24 e 25/11. Boot, logos e vídeos Bink, tela de título, menus (só com texto), vídeo de introdução e gameplay da primeira área. |
| Imagem | Cena 3D completa e com as cores certas desde o teste 13: neve, personagem, fogo, luz e HUD. Faltam o fundo e os ícones dos menus. O menu rápido do port (`+` e `−`) é detectado, mas ainda não aparece na tela. |
| Desempenho | 4 a 15 FPS no gameplay, com a GPU entre 65 e 137 ms por quadro e 3 a 6 mil desenhos por quadro. Ainda sem nenhuma otimização. |
| Estabilidade | Trava depois de alguns minutos de gameplay e perde o controle. Em investigação. |
| Shaders | 502 shaders do jogo capturados e traduzidos até agora. Novos aparecem a cada área. |
| Som | Áudio e XMA decodificando. Os vídeos WMV aparecem com imagem. |

## O que você precisa

- Um dump próprio do disco de **Lost Planet 3** de Xbox 360. O `default.xex` testado tem SHA-256
  `312d31c1f8346fde362f2c61182daa33019f408d57d95ab7bfafc6372cc0c571` (Title ID `43430830`), sem title update.
- Nintendo Switch com acesso ao Homebrew Menu em modo aplicativo (ou um forwarder NSP) e cerca de 7,6 GB livres no SD
  para os arquivos do jogo.
- Para compilar: Windows com a toolchain da renut_nx_ultimate_base (Python, CMake, Ninja, LLVM, devkitPro). O guia
  específico do Lost Planet 3 ainda está sendo escrito; por enquanto, [docs/building.md](docs/building.md) é o da base.

A recompilação, os shaders e o NRO são gerados localmente a partir do seu dump. Este repositório não traz nada do jogo.

## O que há no código

| Pasta | Conteúdo |
| --- | --- |
| `app/` | Camada do app e do jogo: manifesto do codegen, ganchos de Direct3D remapeados para o XDK do Lost Planet 3, ajustes do reNut para o jogo e a configuração `lp3.toml`. |
| `sdk/` | ReXGlue SDK com a camada Horizon (Switch) da base. |
| `shaders/` | Tradutor de shaders (XenosRecomp) da base. |
| `tools/` | Codegen e passes sobre o código gerado, build, scripts de teste no Switch e censos de diagnóstico. |
| `docs/` | Estado do port, notas do Lost Planet 3 (`lp3-notes.md`), diagnósticos (`diag/`) e a documentação da base. |

## Capturas no Switch

Capturas tiradas no Switch físico no teste 13 (25/11/2026), com o comando de captura do port. O jogo está em português
porque o console está nesse idioma.

![Primeira área, com fogo e neve](docs/screenshots/lp3-gameplay-1.jpg)
![Primeira área, outra vista](docs/screenshots/lp3-gameplay-2.jpg)
![Destroços em chamas](docs/screenshots/lp3-gameplay-3.jpg)
![Jim Peyton de perto](docs/screenshots/lp3-gameplay-4.jpg)

## Contribuições

Testes no console, sugestões e pull requests são bem-vindos. Se você testar, conte o commit, a cena e o que aparece na
tela, e anexe a pasta `logs/` e, se tiver, uma captura `L3 + R3`.
[Issues](https://github.com/ramonDias07/LP3-nx/issues)

Se o projeto for útil, deixe uma estrela no GitHub para acompanhar o repositório.

## Créditos e referências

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
- **Tom Clay e colaboradores do Xenia** pelo [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk), e **hedge-dev** pelo
  [XenosRecomp](https://github.com/hedge-dev/XenosRecomp).

Todos os projetos de origem e suas licenças estão em [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## English overview

**LP3-nx** is an unofficial Nintendo Switch homebrew port of **Lost Planet 3** from Xbox 360, built on
[renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) (ReXGlue static recompilation and
the reNut Direct3D-level renderer on deko3d). **It is at a very early stage and not playable.** On a physical Switch it
reaches gameplay with the complete, correctly coloured 3D image (test 13, 25 Nov 2026), but it runs at **4–15 FPS**, the
menus have no background or icons, and it freezes after a few minutes. There is no release.

You need your own Xbox 360 disc dump (tested `default.xex` SHA-256 `312d31c1…c0c571`, Title ID `43430830`, no title
update). The recompiled code, the shaders and the NRO are made locally from your dump. A build guide for this game is
still being written. Test reports and fixes are welcome in English or Portuguese. [Test history](docs/estado.md) ·
[Issues](https://github.com/ramonDias07/LP3-nx/issues)

**Original game and legal notice.** *Lost Planet 3* was developed by **Spark Unlimited** and published by **Capcom**.
Unreal Engine is a trademark of **Epic Games**. This is a non-commercial fan project. It is **not affiliated with or
endorsed by** Capcom, Spark Unlimited, Epic Games, Microsoft or Nintendo. This repository contains no game code or assets.
You must own the original disc and make your own dump. Rights holders with a concern can open an issue, and the material
will be reviewed or removed promptly.

## Apoio / Support

Se você curte o projeto e quiser apoiar / If you enjoy my work and want to support me:

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/houndbrramon)

## Aviso legal

Este é um projeto de fãs, não oficial e sem fins lucrativos. **Não tem afiliação, patrocínio nem aprovação** da Capcom,
Spark Unlimited, Epic Games, Microsoft ou Nintendo.

- *Lost Planet* é marca da Capcom. *Unreal Engine* é marca da Epic Games.
- *Xbox 360* é marca da Microsoft Corporation e *Nintendo Switch* é marca da Nintendo. Os nomes aparecem aqui só para
  indicar compatibilidade.
- Este repositório **não distribui** o jogo, seus executáveis, arquivos de dados, áudio, vídeo, texturas, shaders,
  código recompilado nem chaves. Para compilar, é preciso um disco original adquirido legalmente e um dump feito pela
  própria pessoa. Não peça nem compartilhe ISOs ou NROs que contenham dados do jogo.
- Titulares de direitos com alguma objeção podem abrir uma [issue](https://github.com/ramonDias07/LP3-nx/issues). O
  material será revisto ou removido prontamente.

## Licenças

O código deste port segue a GPL-3.0, a mesma da renut_nx_ultimate_base. Os componentes de terceiros mantêm suas licenças
(veja [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)). A GPL-3.0 vale apenas para o código deste repositório e não
cobre o jogo original nem os dados extraídos dele. O dump, os executáveis do jogo, a recompilação gerada, os shaders e
caches derivados, os saves e os NROs gerados ficam no computador de quem compila.
