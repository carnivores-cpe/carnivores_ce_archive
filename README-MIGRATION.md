# Carnivores CE — solução Visual Studio moderna

Este pacote adiciona uma solução MSBuild moderna sem substituir os arquivos legados:
- `Carnivores-CE-modern.sln`
- `engine/engine.vcxproj`
- `sound/sound.vcxproj`
- `Build-Windows-x86-modern.ps1`

Os projetos originais `carnivores.sln`, `engine.vcproj` e `sound.vcproj` permanecem intactos.

## Como aplicar

Extraia o conteúdo deste ZIP na **raiz do repositório Carnivores-CE-R36**, preservando as pastas `engine` e `sound`. Aceite mesclar pastas; os novos arquivos têm nomes diferentes dos legados.

Abra `Carnivores-CE-modern.sln` no Visual Studio atual. Selecione `Release` e `Win32`.

## Build pelo PowerShell

Na raiz do repositório:

```powershell
Set-ExecutionPolicy -Scope Process Bypass
.\Build-Windows-x86-modern.ps1
```

O script usa o Visual Studio já instalado, MSBuild e o compilador MSVC x86. Ele não instala outra versão do Visual Studio. Se o DirectX SDK June 2010 não estiver instalado, baixa o instalador oficial da Microsoft e abre a instalação.

## Saída esperada

`artifacts/Windows-x86/`
- `V_GL.REN` — executável OpenGL com extensão histórica (configuração `Release`)
- `Carnivores.exe` — cópia do executável GL para nome convencional
- `V_SOFT.REN` / `CarnivoresSoft.exe` — executável do renderer software (configuração `SoftRelease`)
- `CarnivoresMenu.exe` — launcher/menu completo (projeto `menu/`)
- `A_SOFT.DLL` — módulo de áudio
- `msbuild.log` — log completo

Os arquivos de dados originais do jogo não são gerados nem incluídos.

## Qual configuração usar?

- **`Release` (OpenGL):** `CE_RenderGL.cpp` — renderer OpenGL 1.x
  (immediate mode/vertex arrays), 1024×768 fullscreen. Substitui o
  antigo DX9 (descartado a pedido: sem Vulkan, visando um futuro port
  para Linux). Terreno, céu com textura, modelos, água e HUD.
- **`SoftRelease`:** renderer software/DirectDraw original
  (`CE_RenderSoft.cpp`), 640×480 por padrão. Referência visual do jogo
  de 1999.

Ambos os executáveis do jogo abrem num **menu pré-jogo simples**
(área, arma, dinossauro alvo, horário, ferramentas, brilho e — só no
Soft — resolução; setas/mouse, Enter/clique, Esc sai), mas o menu
completo é o **launcher `CarnivoresMenu.exe`** (projeto `menu/`, do
repositório Carn2-Menu, CC0): contas/registro, estatísticas, tela de
caça completa (localizações, dinossauros, armas, equipamento), opções
de vídeo/som/controles e Trophy Room. Ele grava o `trophyXX.sav`
(formato alinhado ao do engine) e lança `V_GL.REN` (padrão) ou
`V_SOFT.REN` (View → Render) com `reg=/prj=/din=/wep=/dtm=`. Quando
lançado assim, o menu interno do jogo é pulado.

## Controles padrão (sem save de troféu)

O `trophy00.sav` guarda opções e o mapa de teclas; na primeira execução
(sem save) são aplicados padrões: **W/A/S/D** mover/strafe, **Q/E** virar,
setas ↑↓ olhar, **Espaço** pular, **mouse esquerdo** atirar, **mouse
direito** sacar/ocultar arma (clique) e mirar segurando, **Shift**
sprint, **Ctrl** agachar, **C** chamar dinossauro, **V** trocar
chamada, **B** binóculo, **Y** chamar navio de suprimentos. O mouse usa
Raw Input relativo (imune a escala de exibição do Windows). Salves
antigos com `KeyMap` zerado (de builds anteriores a esta branch) são
saneados automaticamente; apagar `trophy00.sav` também volta aos padrões.

Limitações conhecidas do OpenGL nesta branch: modelos próximos de HUD
(bússola, indicador de vento e arma em primeira pessoa) ainda não estão
fiéis ao Soft (escuros/posição aproximada) — o código é compartilhado
com o antigo caminho DX9. O port para Linux ainda precisa trocar a
janela/input/áudio Win32; o renderer em si já é só OpenGL 1.x.

## Como executar

Os dados do jogo (**Carnivores 2**, pasta `HUNTDAT`) não acompanham o
repositório. Copie a pasta `HUNTDAT` do jogo original para a mesma pasta do
executável (ex.: `artifacts\Windows-x86\HUNTDAT`) e execute
`CarnivoresMenu.exe` (menu completo), `Carnivores.exe` (GL) ou
`CarnivoresSoft.exe` (Soft). Os executáveis mudam o diretório de
trabalho para a pasta deles, então atalhos funcionam.

Sem o argumento histórico `prj=`, o jogo abre o menu interno simples
começando na primeira área (`HUNTDAT\AREAS\AREA1`); lançado pelo
`CarnivoresMenu.exe` (com `prj=/din=/wep=/dtm=`), o menu interno é
pulado. Na primeira execução (sem save `trophy00.sav`), a resolução
padrão do renderer software é 640×480.

**Modo janela:** acrescente `-window` à linha de comando dos
executáveis do jogo (GL e Soft), ex.:
`Carnivores.exe -window` ou `CarnivoresSoft.exe -window`. No GL a
janela é 1024×768 centralizada sem trocar a resolução do PC; no Soft
ela usa a resolução configurada (OptRes) em modo DirectDraw normal.
Para lançar já em janela pelo menu completo, ative **View → Windowed**
(no item ao lado de Render/Resolution) ou defina a variável de
ambiente `CARNIVORES_WINDOWED=1` antes de abrir o `CarnivoresMenu.exe`
(a opção do menu vale só para a sessão; não é gravada no save).

Arquivos de dados do build CE que não existem nos dados de varejo do
Carnivores 2 (`sship1.car`, `bag1.car`, `MENU\console.tga`) são opcionais:
se ausentes, a funcionalidade correspondente (navio de suprimentos/bolsa de
munição/console) fica desativada e o jogo continua. Não use os dados do
Carnivores 1 — este build espera os arquivos do Carnivores 2.

## Notas técnicas

- Plataforma Win32/x86.
- Engine GL: Application / Windows GUI, macro `_gl`, `opengl32.lib`.
- Engine Soft: macro `_soft`, `ddraw.lib`/`winmm.lib`.
- Áudio: DLL, macro `SOUND_EXPORTS`, exportações definidas por `dsdll.def`.
- Dependência de áudio: `dsound.lib` (DirectX SDK June 2010).
- Os projetos usam o toolset v145, correspondente ao Visual Studio 18 (MSVC 14.5x). Não é necessário instalar as ferramentas antigas v100 do Visual Studio 2010.
- A configuração `Release` mantém o runtime estático `/MT`, como no build legado.

Compilação confirmada no Windows 11 com Visual Studio 18 (toolset v145) e o
DirectX SDK (June 2010). Correções aplicadas nesta branch em relação ao
código original:

- **Áudio (`A_SOFT.DLL`):** todas as exportações passaram a `__stdcall`
  (`WINAPI`), combinando com os ponteiros de função do engine em
  `Audio_DLL.cpp`. Antes, `SetAmbient`/`SetAmbient3d`/`AddVoice3dv`/
  `AudioSetCameraPos`/`Audio_SetEnvironment` eram `__cdecl` chamados via
  ponteiros `WINAPI`, corrompendo a pilha a cada chamada de som/câmera.
  `ProcessAudio` também ganhou guarda contra `iBufferLength == 0`
  (divisão por zero) e logs únicos de diagnóstico (tamanho do buffer,
  primeira falha/sucesso de `Lock`), sem o log a cada ciclo da thread.
- **Heap:** `_HeapAlloc` voltou a alocar no heap criado com `HeapCreate`
  (o mesmo de `_HeapFree`); antes alocava no heap do processo e liberava
  em outro, corrompendo o heap (`0xC0000374`) — inclusive os `new[]` do
  caminho DX9 em `CE_Resources.cpp` foram convertidos para `_HeapAlloc`.
- **Startup:** diretório de trabalho = pasta do executável, área padrão
  `AREA1` quando `prj=` não é passado, resolução padrão 640×480 na
  primeira execução, e `sship1.car`/`bag1.car`/`console.tga` opcionais.
- **Padrões de primeira execução:** brilho 128 (fator 1.0), horário
  "Day", mapa de teclas WASD (o save de troféu antigo com tudo zerado é
  saneado), mouse via Raw Input + DPI awareness por monitor.
- **Menu pré-jogo** equivalente ao launcher original (ver acima).
- **Renderer OpenGL** implementado em `CE_RenderGL.cpp` (malha de
  triângulos imediata com texturas, domo de céu, água translúcida,
  texto GDI do HUD através de overlay do DIB), substituindo o DX9.
- **Launcher completo** (`menu/`, Carn2-Menu CC0) integrado à solution:
  `CarnivoresMenu.exe` com perfil/save alinhados ao engine.
- **Mouse/foco:** Raw Input relativo + fallback por `WM_MOUSEMOVE`,
  limpeza de deltas/teclas ao trocar de foco, contexto GL preservado
  ao desativar (sem crash ao clicar para fora/alt-tab), mouse no menu
  interno.
