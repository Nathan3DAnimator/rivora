id: linux-build
kind: howto
title: Compilar e rodar no Linux | Building and running on Linux | Compilar y ejecutar en Linux
keys: linux, ubuntu, debian, fedora, arch, x11, wayland, gcc, clang, cmake, ninja, alsa, pipewire, pulseaudio, zenity, kdialog, ffmpeg, glslc, vulkan, compilar, build, compile, compilación
--- pt
```diagram steps
Instalar as dependências | cmake -G Ninja | cmake --build | build/Release/rivora | plugins em Plugins/<nome>
```
## O que roda
O editor (`rivora`), o jogo (`rivora_game`), a ponte MCP (`rivora_mcp`) e os plugins (`.so`) compilam no Linux com gcc ou clang e Vulkan 1.3. A janela abre em X11 ou Wayland (escolha a força com `GLFW_PLATFORM=x11` ou `wayland`). O atualizador automático ainda é só do Windows.

## Compilar (Ubuntu 24.04)
`sudo apt install cmake ninja-build gcc clang libvulkan-dev glslc libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxkbcommon-dev libwayland-dev wayland-protocols`, depois `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release` e `cmake --build build`. Os executáveis ficam em `build/Release/`.

## O que o sistema precisa ter
O som sai pelo ALSA (PipeWire e PulseAudio funcionam por ele). As janelas de abrir e salvar usam o `zenity` (ou o `kdialog` no KDE): sem eles, o diálogo não abre. Importar MP3, OGG e outros sons usa o `ffmpeg`. PNG abre sempre; JPEG e WebP pelo gdk-pixbuf, que os desktops já têm.
--- en
```diagram steps
Install the dependencies | cmake -G Ninja | cmake --build | build/Release/rivora | plugins in Plugins/<name>
```
## What runs
The editor (`rivora`), the game (`rivora_game`), the MCP bridge (`rivora_mcp`) and the plugins (`.so`) build on Linux with gcc or clang and Vulkan 1.3. The window opens on X11 or Wayland (force one with `GLFW_PLATFORM=x11` or `wayland`). The auto-updater is still Windows only.

## Building (Ubuntu 24.04)
`sudo apt install cmake ninja-build gcc clang libvulkan-dev glslc libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxkbcommon-dev libwayland-dev wayland-protocols`, then `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release` and `cmake --build build`. The executables land in `build/Release/`.

## What the system needs
Sound goes out through ALSA (PipeWire and PulseAudio work through it). The open and save dialogs use `zenity` (or `kdialog` on KDE): without them, the dialog does not open. Importing MP3, OGG and other sounds uses `ffmpeg`. PNG always opens; JPEG and WebP through gdk-pixbuf, which desktops already have.
--- es
```diagram steps
Instalar las dependencias | cmake -G Ninja | cmake --build | build/Release/rivora | plugins en Plugins/<nombre>
```
## Qué funciona
El editor (`rivora`), el juego (`rivora_game`), el puente MCP (`rivora_mcp`) y los plugins (`.so`) compilan en Linux con gcc o clang y Vulkan 1.3. La ventana abre en X11 o Wayland (fuerce uno con `GLFW_PLATFORM=x11` o `wayland`). El actualizador automático todavía es solo de Windows.

## Compilar (Ubuntu 24.04)
`sudo apt install cmake ninja-build gcc clang libvulkan-dev glslc libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libxkbcommon-dev libwayland-dev wayland-protocols`, luego `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release` y `cmake --build build`. Los ejecutables quedan en `build/Release/`.

## Qué necesita el sistema
El sonido sale por ALSA (PipeWire y PulseAudio funcionan a través de él). Las ventanas de abrir y guardar usan `zenity` (o `kdialog` en KDE): sin ellos, el diálogo no abre. Importar MP3, OGG y otros sonidos usa `ffmpeg`. PNG siempre abre; JPEG y WebP por gdk-pixbuf, que los escritorios ya tienen.
