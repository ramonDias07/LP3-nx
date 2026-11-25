# Estado do LP3-nx

Última atualização: 25/11/2026 (teste 13). **Não é jogável.**

## Resumo

| Área | Estado |
| --- | --- |
| Imagem | Cena 3D completa e com as cores certas no gameplay da primeira área. Menus sem fundo e sem ícones de botão. |
| Desempenho | 4 a 15 FPS no gameplay; GPU de 65 a 137 ms por quadro; 3 a 6 mil desenhos por quadro; latência de cerca de 194 ms. Nada otimizado ainda. |
| Estabilidade | Trava depois de alguns minutos de gameplay e perde o controle. |
| Menu do port | `+` e `−` são detectados no log, mas o menu ainda não aparece na tela. |
| Som e vídeo | Áudio e XMA decodificando; vídeos Bink e WMV com imagem. |
| Shaders | 502 shaders do jogo capturados e traduzidos. |

Próximos passos: desempenho, fundo e ícones dos menus, menu do port na tela e a travada.

## Base

- [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) no commit `55a432d3`, com o
  reNut (renderizador no nível do Direct3D sobre deko3d). O README original da base está em
  [renut-base-README.md](renut-base-README.md).
- Jogo testado: `default.xex` SHA-256 `312d31c1f8346fde362f2c61182daa33019f408d57d95ab7bfafc6372cc0c571`, Title ID
  `43430830`, versão 0.0.0.5, XDK 2.0.21250, sem title update.
- Codegen: 86.097 funções em 620 arquivos. Ganchos de Direct3D da base (XDK 5632) remapeados para o XDK do jogo.
  Detalhes em [lp3-notes.md](lp3-notes.md).

## Histórico dos testes no Switch

| Teste | Data | O que mudou | Resultado |
| --- | --- | --- | --- |
| 1 | 24/11 | Primeiro NRO, sem renderizador | Boot em ~2,5 s, áudio e vídeo de abertura; para por falta de GPU. |
| 2 | 24/11 | Plugin de GPU xenos (Vulkan) | Fecha na hora: o driver Vulkan (NVK) não linka no Switch. Caminho abandonado. |
| 3 | 24/11 | reNut deko3d com os ganchos remapeados | deko3d sobe, logos abrem; crash em ~11 s numa função D3D sem gancho. |
| 4 | 24/11 | Gancho de `D3DVertexShader_Bind` + 245 shaders | Logos, aviso de autosave e loading; depois tela preta sem crash. |
| 5 | 24/11 | Gancho da espera em consultas de oclusão | Chega à tela de título; ao apertar START os quadros param. |
| 6 | 24/11 | Correção do XNotifyListener (fila de comandos do Wwise) | Passa do START; vídeo de introdução; tela em estado desconhecido. |
| 7 | 24/11 | 308 shaders + captura de quadro em `L3 + R3` | Chega ao gameplay; vídeo com imagem; gameplay preto (faltam shaders). |
| 8 | 25/11 | 460 shaders | Quase tudo desenhado, mas o quadro final ainda preto. |
| 9 | 25/11 | Resolve preferindo a vista 7e3 da cena | Mesmo sintoma; a correção age, mas não é a causa principal. |
| 10 | 25/11 | Diagnóstico mostrando a textura da cena | A cena 3D é desenhada; o problema está depois dela. |
| 11 | 25/11 | LUT de cor 16x16x16 lida como textura empilhada | Imagem chega à tela, com vermelho e azul trocados e névoa bege. |
| 12 | 25/11 | Troca de vermelho e azul na LUT | Cores certas; névoa ainda presente. |
| 13 | 25/11 | Clear por outra vista do EDRAM preserva a cena 7e3 | **Imagem 3D completa e correta.** 4–15 FPS, menus sem fundo, travada depois de alguns minutos. |

Os diagnósticos de cada causa estão em [diag/](diag/).
