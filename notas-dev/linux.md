# Linux (lote 3 geral, 26/11/2026)

O editor (`rivora`), o jogo (`rivora_game`), a ponte MCP (`rivora_mcp`) e os plugins (`.so`) compilam no Linux com gcc ou
clang, Vulkan 1.3 e o GLFW 3.4 do `external/` (X11 e Wayland juntos; o GLFW escolhe o backend ao abrir, e
`GLFW_PLATFORM` força um). O Windows não mudou: todo código novo está fora do `_WIN32`, e o atualizador e a assinatura
continuam só no Windows por enquanto.

## A camada
- `src/re_compat.h`: os nomes do MSVC no gcc/clang (`_stricmp`, `_atoi64`, `_strtoui64`, `localtime_s`, `_putenv(_s)`...),
  já usado pelo Android.
- `src/win_posix.h`: os nomes do Win32 que a rede, o MCP e alguns testes usam, sobre POSIX: SOCKET e WSA (SIGPIPE
  ignorado), CRITICAL_SECTION em pthread recursivo, Interlocked*, eventos e threads como HANDLE (contagem de
  referência, `WaitForSingleObject` com `pthread_cond_timedwait`), `GetTickCount`, `Sleep`.
- Threads, átomos, tempo e arquivos: os de `platform_win32.c` na parte POSIX (a mesma do Android).
- Diálogos de arquivo: `zenity --file-selection` (GNOME e o portal) ou `kdialog` (KDE), pelo `popen`; sem nenhum dos
  dois, "cancelado" (dito uma vez no log). Caixas de erro do `main.c`: `zenity --error`, senão stderr.
- Processos: `fork` + `sh -c`, cada filho com `PR_SET_PDEATHSIG` (como o job do Windows: nada sobrevive ao editor);
  `re_run_capture` por `popen` com `2>&1`.
- Áudio: ALSA por `dlopen("libasound.so.2")` (PipeWire e PulseAudio respondem por ele): float estéreo a 48 kHz,
  ~30 ms, período de 480 quadros; underrun recuperado, aparelho sumido reaberto a cada 1-2 s, senão o ritmo
  silencioso (o mesmo do Windows sem aparelho). Sem dependência de build.
- Imagens: PNG por um decodificador próprio (`src/img_png.c`, 8 e 16 bits, sem entrelaçado); o resto (JPEG, WebP,
  BMP...) pelo gdk-pixbuf em `dlopen`. Heightmaps de 16 bits pelo PNG direto.
- Importar áudio: o Media Foundation vira `ffmpeg -f s16le -ac 2 -ar 48000` (instalado no sistema).
- Só no Windows (stubs no Linux): ícone e identidade do executável empacotado (`package_res.c`), as janelas filhas
  por HWND (`ui_viewports.c`: no Linux os viewports do ImGui ficam como janelas GLFW comuns), os testes de acoplamento
  por mensagens do Win32 (`dock_test_docs.c`), o teste `mcp` e o `realengine_legacy`.

## Build
- CMake: `if(UNIX AND NOT ANDROID)` liga `_GNU_SOURCE` e PIC; executáveis em `build/<Config>/` e cada plugin em
  `build/<Config>/Plugins/<nome>/` (`LIBRARY_OUTPUT_DIRECTORY`, o lugar que o editor procura); `re_core` liga
  `glfw dl pthread m`.
- Dependências (Ubuntu 24.04): `cmake ninja-build gcc clang libvulkan-dev glslc libx11-dev libxrandr-dev
  libxinerama-dev libxcursor-dev libxi-dev libxkbcommon-dev libwayland-dev wayland-protocols`.
- `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build`.
- CI: `.github/workflows/linux.yml` (gcc e clang, só compila e confere os executáveis; o runner não tem GPU).
- Local, sem Linux: `python tools/linux_check.py` compila cada `src/*.c` com o clang do NDK como x86_64 Linux
  (`--target=x86_64-linux-android34 -U__ANDROID__ -fsyntax-only`). Não pega erros de link nem cabeçalhos que só
  existem no sysroot do Android (a armadilha está no GOTCHAS).

## O que falta
- Rodar o editor numa máquina Linux de verdade (não há WSL nem Linux aqui: 26/11/2026), atualizador e pacotes
  (AppImage ou .tar.gz), o Empacotar Jogo para Linux, o Steam pela `.so`.

## Medidas
- Nenhuma ainda (sem máquina Linux). A build do Windows não mudou de tempo.
