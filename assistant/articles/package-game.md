id: package-game
kind: howto
title: Empacotar o jogo | Package the game | Empaquetar el juego
keys: assinatura, signing, firma, rivora_pak, package the game, package game, packaging, empacotar o jogo, shipping, content.rpak, pacote unico, single file, arquivo unico, empacotar, exportar, exe, executavel, distribuir, publicar, build final, package, ship, jogo pronto, steam, plataforma, platform, escolher plataforma
--- pt
```diagram steps
Compilar > Empacotar Jogo | Escolher a pasta de saída | Package Game | Cartão no canto (Cancelar) | A pasta abre com o .exe
```
1. **Compilar > Empacotar Jogo...** abre a janela com todas as opções (nome, ícone, versão, resolução, tela cheia). [Abrir](open:package) [Mostrar onde](show:Build>Package Game...)
2. Escolha a **pasta de saída** e clique em **Package Game**.
3. A cópia roda em segundo plano (um cartão no canto inferior direito, com Cancelar); a pasta abre no Explorer quando termina.

O resultado é uma pasta com o `.exe` do jogo, o nível, a luz assada e os assets usados.

**Shipping:** marcado, o pacote sai sem o Debug Viewer e com todo o conteúdo num arquivo só, `Content.rpak` (comprimido e conferido ao abrir: um arquivo alterado não abre). Fica mais limpo para distribuir e o jogo lê tudo de lá.
- **Plataforma:** no topo da janela **Empacotar Jogo** escolha **Windows (64 bits)**, **Android (APK)** ou **Android (Google Play)**. A janela já abre com as configurações do projeto (e a plataforma usada da última vez; um projeto com nome de pacote Android ou controles de toque abre no Android). No Android aparecem o nome do pacote, a orientação, a versão, a qualidade e os controles de toque; **Mais Configurações do Android...** abre o resto.

**Assinatura (Content.rpak v2):** o pacote usa chunks de 256 KiB em zstd, cada um com SHA-256; o jogo confere o índice e a assinatura ECDSA ao abrir e cada chunk na primeira leitura (um byte mudado: aquela leitura falha). Em Configurações do Projeto > Build escolha o **Arquivo da chave de assinatura** (feito por `rivora_updater --keygen`; só o caminho é salvo, a chave nunca vai ao projeto, ao log ou ao pacote), a política do **Content Signature** e do **Mods Signature** (Desenvolvimento: tudo abre; Opcional: sem assinatura abre, chave errada é recusada; Obrigatória: só chave confiável) e até 4 **Trusted Key** (chaves públicas hex). `Mods/<Nome>/` do projeto e o conteúdo de plugins viram `Mods/<Nome>.rpak` e `Plugins/<Nome>.rpak`. A ferramenta `rivora_pak` faz `pack`, `verify`, `list` e `extract`.
--- en
```diagram steps
Build > Package Game | Pick the output folder | Package Game | A card at the corner (Cancel) | The folder opens with the .exe
```
1. **Build > Package Game...** opens the window with every option (name, icon, version, resolution, fullscreen). [Open it](open:package) [Show me where](show:Build>Package Game...)
2. Pick the **output folder** and click **Package Game**.
3. The copy runs in the background (a card at the bottom right, with Cancel); the folder opens in Explorer when it's done.

The result is a folder with the game's `.exe`, the level, its baked light and the assets used.

**Shipping:** checked, the package comes without the Debug Viewer and with all its content in a single file, `Content.rpak` (compressed and checked when it opens: a tampered file won't open). Cleaner to distribute, and the game reads everything from it.
- **Platform:** at the top of the **Package Game** window choose **Windows (64-bit)**, **Android (APK)** or **Android (Google Play)**. The window opens with the project's settings (and the platform used last time; a project with an Android package name or touch controls opens on Android). On Android it shows the package name, orientation, version, quality and touch controls; **More Android Settings...** opens the rest.

**Signing (Content.rpak v2):** the pack uses 256 KiB zstd chunks, each with its SHA-256; the game checks the index and the ECDSA signature when it opens and each chunk on its first read (a changed byte: that read fails). In Project Settings > Build choose the **Signing Key File** (made by `rivora_updater --keygen`; only its path is saved, the key never goes to the project, the log or the package), the **Content Signature** and **Mods Signature** policy (Development: anything opens; Optional: unsigned opens, a wrong key is refused; Required: only a trusted key) and up to 4 **Trusted Key** (hex public keys). The project's `Mods/<Name>/` and the plugins' content become `Mods/<Name>.rpak` and `Plugins/<Name>.rpak`. The `rivora_pak` tool does `pack`, `verify`, `list` and `extract`.
--- es
```diagram steps
Build > Package Game | Elige la carpeta de salida | Package Game | Una tarjeta en la esquina (Cancelar) | Se abre la carpeta con el .exe
```
1. **Build > Package Game...** abre la ventana con todas las opciones (nombre, ícono, versión, resolución, pantalla completa). [Ábrela](open:package) [Muéstrame dónde](show:Build>Package Game...)
2. Elige la **carpeta de salida** y pulsa **Package Game**.
3. La copia se ejecuta en segundo plano (una tarjeta abajo a la derecha, con Cancelar); la carpeta se abre en el Explorador al terminar.

El resultado es una carpeta con el `.exe` del juego, el nivel, su luz precalculada y los assets usados.

**Shipping:** si lo marcas, el paquete sale sin el Debug Viewer y con todo su contenido en un solo archivo, `Content.rpak` (comprimido y verificado al abrirlo: un archivo manipulado no se abre). Más limpio para distribuir, y el juego lee todo desde él.
- **Plataforma:** arriba en la ventana **Package Game** elige **Windows (64-bit)**, **Android (APK)** o **Android (Google Play)**. La ventana se abre con los ajustes del proyecto (y la plataforma usada la última vez; un proyecto con nombre de paquete Android o controles táctiles se abre en Android). En Android muestra el nombre del paquete, la orientación, la versión, la calidad y los controles táctiles; **More Android Settings...** abre el resto.

**Firma (Content.rpak v2):** el paquete usa trozos de 256 KiB en zstd, cada uno con su SHA-256; el juego comprueba el índice y la firma ECDSA al abrir y cada trozo en su primera lectura (un byte cambiado: esa lectura falla). En Ajustes del proyecto > Build elige el **Archivo de la clave de firma** (creado por `rivora_updater --keygen`; solo se guarda su ruta, la clave nunca va al proyecto, al log ni al paquete), la política de **Content Signature** y **Mods Signature** (Desarrollo: todo se abre; Opcional: sin firma se abre, una clave errónea se rechaza; Obligatoria: solo clave de confianza) y hasta 4 **Trusted Key** (claves públicas hex). El `Mods/<Nombre>/` del proyecto y el contenido de los plugins pasan a ser `Mods/<Nombre>.rpak` y `Plugins/<Nombre>.rpak`. La herramienta `rivora_pak` hace `pack`, `verify`, `list` y `extract`.
