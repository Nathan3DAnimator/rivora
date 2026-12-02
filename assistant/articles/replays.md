id: replays
kind: howto
title: Replays: gravar e assistir partidas | Replays: recording and watching matches | Repeticiones: grabar y ver partidas
keys: replay, replays, repeticao, gravar partida, record match, demo, rreplay, assistir partida, watch match, camera livre, free camera, espectador, spectator, killcam, reprodução, playback, pausar replay, velocidade do replay, replay speed
--- pt
```diagram steps
Start Recording Replay (Nome) | Jogue | Stop Recording Replay | Play Replay (Nome): pausa, velocidade, câmera livre
```
## Gravar
- **Start Recording Replay** começa a gravar os atores que se movem (Characters, corpos com física, atores Movable) em `Saved/Replays/<Nome>.rreplay`. **Stop Recording Replay** grava o arquivo.
- No editor: **Ferramentas > Replays > Gravar o Play** durante o Play. Parar o Play também grava o arquivo.
- O arquivo é versionado e pequeno: são 30 quadros por segundo, só dos atores que mudaram, no formato compacto da replicação (cerca de 9 kB/s para 20 atores andando).

## Assistir
- **Play Replay** abre o replay: os atores do nível, achados pelo nome, se movem como foram gravados, interpolados entre os quadros.
- **Set Replay Paused** e **Set Replay Speed** (0,1 a 8) controlam o tempo. No editor, a janela Replays tem a linha do tempo para arrastar, Pausa, Velocidade e Parar Replay.
- **Set Replay Free Camera** troca a visão do jogador por uma câmera livre: mouse para olhar, WASD para voar, Q/E para descer e subir. No editor, a câmera já é livre.
- **Stop Replay** termina e devolve cada ator ao lugar onde estava antes.

## Bom saber
- Um replay toca no mesmo nível em que foi gravado: os atores criados durante a partida (projéteis, por exemplo) não existem no nível e ficam de fora.
--- en
```diagram steps
Start Recording Replay (Name) | Play | Stop Recording Replay | Play Replay (Name): pause, speed, free camera
```
## Recording
- **Start Recording Replay** starts recording the moving actors (Characters, bodies with physics, Movable actors) into `Saved/Replays/<Name>.rreplay`. **Stop Recording Replay** writes the file.
- In the editor: **Tools > Replays > Record the Play** during the Play. Stopping the Play writes the file too.
- The file is versioned and small: 30 frames a second, only the actors that changed, in the replication's compact form (about 9 kB/s for 20 walking actors).

## Watching
- **Play Replay** opens the replay: the level's actors, found by name, move as recorded, interpolated between frames.
- **Set Replay Paused** and **Set Replay Speed** (0.1 to 8) control the time. In the editor, the Replays window has a timeline to drag, Pause, Speed and Stop Replay.
- **Set Replay Free Camera** swaps the player's view for a free camera: the mouse to look, WASD to fly, Q/E down and up. In the editor, the camera is already free.
- **Stop Replay** ends it and puts each actor back where it was before.

## Good to know
- A replay plays in the level it was recorded in: actors spawned during the match (projectiles, for example) don't exist in the level and are left out.
--- es
```diagram steps
Start Recording Replay (Nombre) | Juega | Stop Recording Replay | Play Replay (Nombre): pausa, velocidad, cámara libre
```
## Grabar
- **Start Recording Replay** empieza a grabar los actores que se mueven (Characters, cuerpos con física, actores Movable) en `Saved/Replays/<Nombre>.rreplay`. **Stop Recording Replay** escribe el archivo.
- En el editor: **Herramientas > Repeticiones > Grabar el Play** durante el Play. Detener el Play también escribe el archivo.
- El archivo tiene versión y es pequeño: 30 cuadros por segundo, solo de los actores que cambiaron, en la forma compacta de la replicación (unos 9 kB/s para 20 actores caminando).

## Ver
- **Play Replay** abre la repetición: los actores del nivel, encontrados por su nombre, se mueven como se grabaron, interpolados entre cuadros.
- **Set Replay Paused** y **Set Replay Speed** (0,1 a 8) controlan el tiempo. En el editor, la ventana Repeticiones tiene la línea de tiempo para arrastrar, Pausa, Velocidad y Detener Repetición.
- **Set Replay Free Camera** cambia la vista del jugador por una cámara libre: el ratón para mirar, WASD para volar, Q/E para bajar y subir. En el editor, la cámara ya es libre.
- **Stop Replay** la termina y devuelve cada actor a donde estaba antes.

## Bueno saber
- Una repetición se reproduce en el nivel en que se grabó: los actores creados durante la partida (proyectiles, por ejemplo) no existen en el nivel y quedan fuera.
