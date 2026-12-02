id: ai-visual-logger
kind: howto
title: Depurar a IA: Visual Logger e Gameplay Debugger | Debugging the AI: Visual Logger and Gameplay Debugger | Depurar la IA: Visual Logger y Gameplay Debugger
keys: visual logger, vlog, rvlog, gameplay debugger, depurar ia, debug ai, por que a ia, why the ai, linha do tempo, timeline, gravar ia, record ai, decisoes, decisions, apostrofo, apostrophe, tecla ', teclado numerico, numpad, categorias, categories
--- pt
```diagram steps
Mostrar > Visual Logger | Gravar Decisões e dê Play | Arraste a linha do tempo: o quadro na viewport | Salvar... (.rvlog)
```
## Visual Logger
**Mostrar > Visual Logger** abre a janela. Com **Gravar Decisões** ligado, cada decisão de cada IA (a tarefa que a árvore começou e como terminou, o comportamento do Brain, o que ela percebeu ou esqueceu, o caminho do AI MoveTo e o resultado) entra no log, quadro a quadro. Arraste a **linha do tempo**: a lista mostra as entradas daquele quadro (e as 30 antes) e a viewport desenha as setas, esferas e caminhos dele. Clique num agente para ver só ele. **Salvar...** grava um `.rvlog` para rever depois; **Abrir...** lê um.

Desligado, não guarda nada nem gasta nada; ligado, custa menos de 0,05 ms por quadro com 20 IAs.

## Gameplay Debugger
No Play, a tecla **'** liga a depuração: caminho, cone de visão, o que cada IA faz e um painel com a IA no centro da tela. O **teclado numérico** liga e desliga as categorias: **0** a Behavior Tree (o ramo que roda e o de fundo), **1** o Brain (as notas), **2** a Percepção (quem, por qual sentido, a idade), **3** o Movimento (o pedido, o resultado, quanto falta).
--- en
```diagram steps
Show > Visual Logger | Record Decisions and Play | Drag the timeline: the frame in the viewport | Save... (.rvlog)
```
## Visual Logger
**Show > Visual Logger** opens the window. With **Record Decisions** on, each decision of each AI (the task its tree started and how it ended, the Brain's behavior, what it perceived or forgot, the AI MoveTo's path and result) goes into the log, frame by frame. Drag the **timeline**: the list shows that frame's entries (and the 30 before) and the viewport draws its arrows, spheres and paths. Click an agent to see it alone. **Save...** writes a `.rvlog` to look at later; **Open...** reads one.

Off, it keeps nothing and spends nothing; on, it costs under 0.05 ms a frame with 20 AIs.

## Gameplay Debugger
In Play, the **'** key turns the debugging on: path, sight cone, what each AI does and a panel with the AI at the screen's center. The **numpad** turns the categories on and off: **0** the Behavior Tree (the running branch and the background one), **1** the Brain (the scores), **2** Perception (who, by which sense, the age), **3** Movement (the request, its result, how far to go).
--- es
```diagram steps
Mostrar > Visual Logger | Grabar decisiones y pulsa Play | Arrastra la línea de tiempo: el fotograma en la viewport | Guardar... (.rvlog)
```
## Visual Logger
**Mostrar > Visual Logger** abre la ventana. Con **Grabar decisiones** activado, cada decisión de cada IA (la tarea que su árbol empezó y cómo terminó, el comportamiento del Brain, lo que percibió u olvidó, el camino del AI MoveTo y su resultado) entra en el registro, fotograma a fotograma. Arrastra la **línea de tiempo**: la lista muestra las entradas de ese fotograma (y las 30 anteriores) y la viewport dibuja sus flechas, esferas y caminos. Haz clic en un agente para verlo solo. **Guardar...** escribe un `.rvlog` para verlo después; **Abrir...** lee uno.

Desactivado, no guarda ni gasta nada; activado, cuesta menos de 0,05 ms por fotograma con 20 IA.

## Gameplay Debugger
En Play, la tecla **'** activa la depuración: camino, cono de visión, qué hace cada IA y un panel con la IA del centro de la pantalla. El **teclado numérico** activa y desactiva las categorías: **0** el Behavior Tree (la rama en curso y la de fondo), **1** el Brain (las puntuaciones), **2** la Percepción (quién, por qué sentido, la edad), **3** el Movimiento (la petición, su resultado, cuánto falta).
