# portsetup - instalador genérico de shaders e dados dos ports de Switch

Um programa C++ estático (`portsetup.exe`, 4 MB, sem Python) que gera, a partir do disco do próprio usuário, o que um release
não pode distribuir: os arquivos do jogo (`game_root`) e os shaders traduzidos. Cada jogo é uma **receita** TOML; o que muda
entre as famílias de renderizador são **extratores** (de onde vêm os containers de shader) e **backends** (formato final).
Mensagens e logs do programa são em inglês; este README e os comentários são em português.

Estado: **compila; B3 testado de ponta a ponta com hashes idênticos; LP3 testado de ponta a ponta (01/12/2026): o `shaders_all.pak`
gerado pela receita `lp3` a partir da ISO é byte a byte o mesmo (SHA-256) do pak testado no console** (ver "O que foi testado").
O Switch ainda não rodou este pak gerado (mas é o mesmo arquivo do t61).

## Uso

```
portsetup --recipe <arquivo.toml | nome> (--iso <imagem.iso> | --disc <pasta extraída>) --out <pasta>
          [--jobs N] [--start S] [--until S] [--keep-work] [--verify] [--extras <pasta>]
```

- Sem argumentos (duplo clique): lista as receitas de `receitas\` e pergunta o número, a ISO (ou pasta) e a saída.
- Etapas (`--start`/`--until`): `entrada`, `extrair`, `traduzir`, `empacotar`, `conferir`, `montar` (também `input`, `extract`,
  `translate`, `pack`, `verify`, `assemble`). Cada etapa lê/grava em `<out>\work\`, então dá para retomar de qualquer uma.
- `--verify`: só confere os hashes `[[expect]]` de uma instalação existente em `<out>\switch\<pasta>`.
- `--extras`: pasta com os arquivos do release citados em `[[extra]]` (NRO, toml...). Padrão: a pasta do programa.
- `--keep-work`: não apaga `<out>\work` no fim (os logs ficam sempre em `work\logs`).
- Log: `<out>\portsetup.log`. Progresso `== N/M etapa`. Códigos de saída: 0 ok, 1 argumentos, 2 erro da instalação.
- Erros amigáveis: ISO errada ou outra versão (hash do XEX), formato de imagem ilegível/cortada, falta de espaço (com o valor
  `need_gb` da receita), receita incompleta, ferramenta faltando (pasta do instalador danificada).

## Arquitetura (`src\`)

| arquivo | papel |
|---|---|
| `main.cpp` | CLI, etapas, entrada (checagem do XEX, cópia com globs), conferência, montagem |
| `comum.*` | log, `Rodar` (processo com ambiente/BANJO_* controlado, job object), `EmParalelo`, `JobsAuto`, glob |
| `valor.h` | leitor TOML mínimo (tabelas, `[[arrays]]`, strings, inteiros, bool, arrays, tabelas em linha) e leitor JSON |
| `disco.*`, `cripto.h`, `fonte.*` | XDVDFS (XGD1/2/3, raw), XEX2 (AES + compressão básica), SHA-256; fonte = ISO ou pasta (copiados do `xmow_setup`) |
| `plugin.*` | interfaces `Extrator` e `Backend`, registro por nome (`PS_REGISTRAR_*`) |
| `extr_xex.cpp` | extrator `xex` (B3) |
| `extr_ue3.cpp` + `lzx_xmem.*` | extrator `ue3-xxx` (LP1/LP2/LP3, UE3) |
| `glslconv.*` | SPIRV-Cross GLSL -> GLSL do uam (port de `deko3d_glsl.py`), comum aos backends Deko |
| `backend_nfsp.cpp` | backend `nfsp` (B3): `b3_shaders.nfsp` + `shadercache_dksh.bin` |
| `backend_renut.cpp` | backend `renut-pak` (LP3): `shaders_all.pak` |
| `early_alpha.*` | passo 1 do LP3 (`translate.early_alpha = "builtin"`): port de `renut_early_alpha.py` + `early_alpha.py` (analisador de HLSL, fatia, cópia early-alpha, auto-verificação em float32 com o gerador Mersenne Twister do Python e a ordem de conjuntos do CPython) |
| `glsl_opt.h`, `glsl_opt_a/b/c.cpp`, `glsl_opt_int.h` | passo 4 do LP3 (`translate.glsl_opt = "builtin"`): port de `deko3d_glsl_opt.py`, os 47 passes da lista `DEFAULT` na mesma ordem (a: helpers e passes simples; b: earlyhoist...twinsel; c: guardsel, lightbranch, aw4, skinonce e a tabela de passes). Ficam de fora, como no Python, `scale1`/`fragscale` (fora da lista padrão) e os 4 passes que só ligam com variável de ambiente (`logrsqabs`, `fixed16bias`, `rcpzero`, `dmc_pwl_fast`) |
| `pyre.*` | pequeno motor de regex com a semântica do `re` do Python (guloso/preguiçoso, grupos, lookahead, lookbehind de largura fixa, referências); os padrões do Python foram copiados como estão |
| `tools_cli.cpp` | ferramentas de desenvolvimento (`portsetup --tool ...`): `glsl-opt <in> <out> [jobs]`, `early-alpha <pasta hlsl> [trials] [jobs]`, `compare-pak <a> <b> [relatório] [pasta de dumps] [--subset]`, `cmp-dirs <a> <b>` |
| `backend_nfdk.cpp` | backend `nfdk` (X-Men): **só o nome registrado**, dá o erro "not implemented yet" |
| `third_party\` | xxHash (BSD-2), zstd 1.5 (BSD), libmspack lzxd (LGPL-2.1, com o pulo de alinhamento desligado, como em `lp3_lzx.c`) |

Fluxo: `entrada` (disco -> `switch\<pasta>\game_root`) -> `extrair` (extrator grava `work\containers\{vs,ps}_<XXH3>.bin`, XXH3
em MAIÚSCULO; o Python do LP3 grava minúsculo) -> `traduzir` (backend: XenosRecomp, SPIRV-Cross, uam...) -> `empacotar`
(arquivos finais em `work\saida`) -> `conferir` (SHA-256 de `[[expect]]`; chave `sha256` vazia = só mostra o hash) -> `montar`
(copia `work\saida` e os `[[extra]]` para `switch\<pasta>`).

## Receitas (`receitas\*.toml`)

```toml
[game]    id, title, folder (vira switch\<folder>), nro_version, need_gb, done_message
[disc]    xex (caminho no disco), xex_sha256 (decide se é o disco certo), hint (texto do erro)
[[copy]]  from = "caminho" | ["a","b"] | "pasta/**"   (sem diferença de maiúsculas; * e ? não cruzam '/', ** cruza)
          to   = "destino" ou "pasta/" (relativo a game_root)   optional = true
[extract] extractor = "xex" | "ue3-xxx" + parâmetros do extrator
[translate] backend = "nfsp" | "renut-pak" | "nfdk" + ferramentas (caminhos relativos à pasta do programa);
            renut-pak: early_alpha / glsl_opt = "builtin" (portes em C++) ou o caminho de uma ferramenta externa
[pack]    parâmetros do formato final
[[expect]] file, sha256 (vazio = não confere), size (opcional)
[[extra]]  from (relativo a --extras), to (padrão = from)   -> copiados para switch\<pasta>
```

Parâmetros por plugin estão no comentário de cabeçalho do `.cpp` correspondente e nas duas receitas de exemplo.
`translate.ram_per_job_mb` (padrão 1500) regula o `--jobs` automático.

### Como adicionar

- **Jogo novo numa família que já existe:** copiar `receitas\b3deko.toml` ou `lp3.toml`, trocar `[game]`, `[disc]`, `[[copy]]`,
  os parâmetros do extrator e os `[[expect]]`. Nada de C++.
- **Extrator novo:** `src\extr_<nome>.cpp` com `struct X : Extrator { Nome(); Executar(Contexto&) }` e
  `PS_REGISTRAR_EXTRATOR("nome", X);`. Lê `ctx.game_root`, grava `ctx.containers\{vs,ps}_<XXH3 maiúsculo>.bin`
  (use `NomeContainer()`). O `build.ps1` compila todo `src\*.cpp` sozinho.
- **Backend novo:** `src\backend_<nome>.cpp` com `Traduzir(Contexto&)` (containers -> intermediário em `ctx.work`) e
  `Empacotar(Contexto&)` (arquivos finais em `ctx.saida`); `PS_REGISTRAR_BACKEND("nome", X);`. `Contexto::Ferramenta("chave")`
  resolve o programa externo citado na receita e dá o erro amigável se faltar; `pc::Rodar` aceita variáveis de ambiente
  (`pc::Ambiente`, que remove `BANJO_*` herdados).

## Build e pacote

- `build.ps1` (llvm-mingw de `usogeral`, `-static`, C++20; zstd e lzxd em C, objetos em `obj\`): gera `bin\portsetup.exe`.
  Em ~15 s com 8 jobs. Para tarefas longas, use a fila comum.
- `empacotar.ps1`: monta `dist\portsetup\` com o exe, `tools\` (XenosRecomp + `dxcompiler.dll`, spirv-cross, uam, DLLs do
  llvm-mingw copiados da instalação do B3; `tools\renut\` com o XenosRecomp do LP3), `data\`, `receitas\`, `licenses\`.
  **Não gera zip de release.** Antes de publicar: conferir as licenças dos binários copiados (XenosRecomp, DXC, SPIRV-Cross,
  uam) e o aviso de código GPL do projeto.

## O que foi testado (28/11/2026)

- **Compilação:** sem erros (clang 23, llvm-mingw 20261020).
- **B3 (receita `b3deko`), ISO `Dragon Ball Z Budokai HD Collection (USA, Japan).iso`, ponta a ponta: OK em 82 s.**
  `b3_shaders.nfsp` = `eb178b1d0eede65a29117d14cdd85461a4fd1829290eab9425b7702199a3e185` e `shadercache_dksh.bin` =
  `398bed1fa867b5cac70f829296b242b241c4a10e3bcf7a15a2a15354f46bd943`: **idênticos à instalação de referência** (a mesma da
  aceitação do instalador em Python). `game_root` (13 arquivos) com os mesmos nomes/tamanhos da referência; `--verify`
  idem; ISO europeia e ISO de outro jogo dão a mensagem de erro esperada (hash do XEX / arquivo ausente).
- **LP3, extrator `ue3-xxx` em 3 arquivos** (`A_Scenario_1.xxx`, `ABB_A1_D21_WSAirLock.xxx`, `GlobalShaderCache-Xbox360.bin`
  + a imagem do `default.xex`): 571 shaders únicos (224 vs, 347 ps), 0 erros de decodificação; o conjunto de nomes é
  **exatamente** o do `membership.tsv` de `diagnostico\shaders-extraidos` para esses arquivos (571 = 571, 0 a mais, 0 a menos).
  Isso cobre LZX (XMemCompress), pacotes por chunks, GSMB, a busca por padrão e a busca de containers soltos.
- **LP3, backend `renut-pak` nesses 571 shaders, sem `early_alpha` e sem `glsl_opt` (28/11):** `.pak` gerado e lido de volta
  (571 de 571 iguais à fonte). Os 224 vertex shaders iguais ao lote de referência; dos 347 pixel shaders, 105 iguais e 242
  diferentes exatamente onde o LP3 aplica a cópia early-alpha.

## O que foi testado em 01/12/2026 (portes de `early_alpha` e `glsl_opt` + LP3 completo)

Tabelas completas em `teste\logs\` (`glslopt-all.txt`, `lp3-full*.txt`, `b3-run1*.txt`). Referência = o que o LP3 usou no
console (`Lost Planet 3\switch\lp3-nx\shaders_all.pak`, 81969 shaders; lotes `out\shaders_all_batches\bNN\{glsl,glsl_opt}` do
`Meuprojeto360`, só leitura).

| Teste | Resultado |
|---|---|
| `early_alpha` (C++) contra o Python (`renut_early_alpha.py`) em 347 `ps_*.hlsl` do mini-teste | 347 de 347 arquivos byte a byte iguais (242 copied, 47 little, 58 unsupported nos dois) |
| `glsl_opt` (C++) contra os `glsl_opt` do Python nos 14 lotes (81969 shaders) | 81969 de 81969 byte a byte iguais (13 min na fila) |
| Mini-teste LP3 (571 shaders de 3 pacotes), `early_alpha` + `glsl_opt` builtin, `.pak` comparado com o de referência | 571 de 571 iguais (GLSL, linha da tabela e estágio) |
| LP3 completo (ISO `Lost Planet 3.iso`, XGD3, 2769 arquivos, 6,98 GB; fila, 8 jobs) | OK em 218,7 min: entrada 237 s, extrair 409 s, traduzir 12076 s, empacotar 397 s |
| Extração | 81969 shaders únicos (3168 vs, 78801 ps), 0 erros: o mesmo número da referência |
| `early_alpha` nos 14 lotes | por shader, mesmo resultado (copied/little/unsupported) que os `renut_early_alpha.txt` do Python: 73195 / 1703 / 3903 |
| `.pak` completo contra o de referência | 81969 de 81969 shaders iguais (GLSL, linha da tabela, estágio); 0 hashes a mais ou a menos; **SHA-256 do arquivo igual**: `68a52720c8498025f2606802b7fc7b2650a2a1306545bbb25fe86bbc6ff2df6a` (282216440 bytes) |
| Pico de memória | processos filhos 1,53 GB; `portsetup` 4,16 GB (etapa `empacotar`); pasta de saída 16,3 GB |
| `empacotar` repetido com `--jobs 3` | mesmo SHA-256 do pak (o treino do dicionário zstd não depende do número de threads) |

Como repetir (sempre pela fila): `scripts\lp3_full.ps1 -Clean` (rodada completa: pak + `deko3d_shaders.bin` + comparação com as
referências; ~16 GB livres) e `scripts\teste_b3.ps1`. Os scripts dos mini-testes foram apagados na limpeza de 02/12/2026.
As saídas grandes foram apagadas depois da comparação: `teste\` guarda só os logs.

## O que NÃO foi testado / pendências (TODO)

1. **`early_alpha` e `glsl_opt` do LP3: portados e validados** (tabela acima). O que o Python faz e o port não: `strip` de um
   arquivo que uma versão antiga do `early_alpha.py` já tinha processado (um dump novo do XenosRecomp nunca tem cópia) e os
   passes só-com-variável-de-ambiente (desligados por padrão no Python também). O GLSL é só conferido nos shaders do LP3:
   passes que não disparam no LP3 (os das listas de outros jogos: `gpr32`, `lightbranch`, `nullps`, `skinonce`, `twinsel`,
   `nofxaa`...) estão portados mas só foram exercitados onde a lista casa; os 81969 shaders do LP3 saíram iguais.
2. **Teste no Switch do pak gerado pelo `portsetup`:** não feito. O arquivo é idêntico (SHA-256) ao testado no console
   (t61), então vale o teste que já existe; o que falta é rodar a instalação inteira (ISO -> cartão) num cartão de verdade.
3. **`deko3d_shaders.bin`** (cache DKSH do LP3): a receita `lp3` o gera a partir de `data\lp3_variants.txt` (31895 linhas: chave, shader,
   constantes). Referência atual (cache do SD do console, 02/12/2026, `Meuprojeto360\Lost Planet 3\trabalho\diagnostico\sd-cache-20261202\`):
   318289964 bytes, SHA-256 `4E85433B...6E7F`, tag `uam110-sw8-bnx5` (a antiga era bnx4, 276884268 bytes). Resultado de `compare-dksh`
   (teste de 02/12, 27 min na fila; saída apagada depois): **31895 chaves iguais, 0 só de um lado, 31727 DKSH idênticos, 168 com bytes
   diferentes** (uam não determinístico; mesma chave, DKSH válido); saída de 318313260 bytes, SHA-256 `9cf9c4a9...3a8b`, portanto **não é byte a byte**.
   A lista foi regerada com `deko3d_variant_cache.py --export-variants` do LP3 (`Meuprojeto360\Lost Planet 3\trabalho\lp3-nx\tools`), mais um filtro pelas chaves do cache; a cópia ajustada foi apagada na limpeza (refazer se o cache do SD crescer).
4. **Hash do `.pak`:** o pak completo é **reproduzível byte a byte** (mesmo SHA-256 com 8 jobs e com 3 jobs, e igual ao testado
   no console), ao contrário do que se supunha do treino `fastCover` com threads. `lp3.toml` agora confere o SHA-256.
   Hash do `nro_version` do LP3 segue vazio (preencher quando o NRO que usa este pak for o release). `need_gb = 25` é folga:
   o pico medido foi 16,3 GB (jogo copiado 7 GB + `work` ~8 GB + pak 0,3 GB) com `--keep-work`.
5. **Backend `nfdk` (X-Men):** não portado, só o nome registrado. Receita `xmow` ainda não existe. O XMOW continua com o
   próprio `xmow_setup.exe`. Ele usa extrator `.xxx` por um `xmow_extract_shaders.exe` externo; o `ue3-xxx` deve servir
   (pacote UE3 versão/licensee diferentes: ajustar `package_version`/`licensee`; o extrator só avisa se divergir).
6. XEX só com compressão nula/básica (como o `disco.cpp` do X-Men): vale para B3 e LP3. Compressão LZX normal dá erro claro.
7. Sem interface gráfica: duplo clique abre o console e pergunta. Versão web/WASM: não avaliada.
8. Não testado: disco em pasta (`--disc`) com o jogo completo, imagens XGD1, `--jobs` manual, cartão sem espaço (a checagem
   existe, mas não foi provocada), retomada com `--start` além do caso `traduzir`/`empacotar` do LP3.
9. O `uam`/`spirv-cross` do pacote vêm do B3 (uam 1.1.0 patches 1-7). O LP3 originalmente usava `out\deko3d_tools`: não
   comparado se os binários são iguais (para o pak só importa o GLSL, que não passa pelo uam).
10. Os valores `need_gb`, `ram_per_job_mb` e `compiler_id` do B3 vêm do instalador em Python; `compiler_id` precisa continuar
    igual ao `IdCompilador()` do NRO (mudou o NRO, mude a receita).
