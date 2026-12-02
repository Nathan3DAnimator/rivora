id: ground-field
kind: howto
title: Campo do Solo: arar, sulcos, trilhas de roda e solo molhado | Ground Field: plowing, furrows, ruts and wet soil | Campo del Suelo: arar, surcos, rodadas y suelo mojado
keys: ground field, campo do solo, campo del suelo, solo, soil, suelo, arar, plow, plough, arado, plowed, sulco, furrow, surco, gradear, harrow, semear, sow, seed, plantio, crop, colheita, harvest, trilha de roda, rut, rodada, compactação, compaction, umidade, moisture, humedad, molhado, wet, lama, mud, barro, fertilidade, fertility, fazenda, farm, granja, trator, tractor, apply ground brush, get ground state, get ground stage coverage, rgf
--- pt
```diagram steps
o Landscape | o solo em células de 25 cm | Apply Ground Brush (Arar, Semear, Trilha de Roda, Molhar...) | os sulcos e a lama na tela | Get Ground State (as rodas, a IA, as missões)
```
## O que é
Todo **Landscape** tem por baixo um **Campo do Solo**: o chão dividido em células de 25 cm. Cada célula guarda:
- o **desnível** (uma trilha de roda afunda, a terra arada sobe um pouco);
- a **compactação**, a **umidade** e a **fertilidade** (de 0 a 1);
- o **tipo de solo** (Franco, Argila, Areia, Turfa, Cascalho);
- a **etapa**: Bruto, Arado, Gradeado, Semeado, Brotado, Crescendo, Maduro, Colhido;
- a **direção dos sulcos**.

Na tela, a terra arada fica escura e áspera, com sulcos na direção do pincel. As fileiras da plantação crescem pela etapa, a trilha de roda aparece pelo relevo e o solo molhado fica escuro e brilhante. A malha do Landscape não é refeita. Um chão que ninguém mexeu não custa nada.

## Usar no Grafo
- **Apply Ground Brush**: um retângulo de solo, com o centro em Location, o comprimento ao longo de Direction e a largura de lado. As operações:
  - **Arar** (Value: a profundidade, cm), **Gradear**, **Semear**;
  - **Compactar**, **Trilha de Roda** (Value: a profundidade);
  - **Molhar**, **Secar**, **Adubar** (pela Força);
  - **Aplanar**, **Definir Etapa**, **Definir Tipo de Solo**, **Redefinir**.

  Exemplo: um arado preso ao trator chama o pincel a cada quadro, atrás das rodas.
- **Get Ground State**: o solo num ponto (desnível, compactação, umidade, tipo, etapa). Use para as rodas atolarem, a plantação crescer ou uma missão conferir o campo.
- **Get Ground Stage Coverage**: quanto de uma área está arado, semeado ou maduro (de 0 a 1). É o "arou 80% do campo".

## Salvo
- No editor, o solo trabalhado vai para `<Landscape>.rgf`, ao lado do Landscape, junto com o nível.
- No **Play**, tudo acontece numa cópia: o Stop devolve o solo do editor.
- **Save Progress** guarda só o que mudou no jogo, e **Load Progress** traz de volta.

Plugins usam o mesmo campo pela API v2 (`ground_sample`, `ground_brush`).
--- en
```diagram steps
the Landscape | its soil in 25 cm cells | Apply Ground Brush (Plow, Sow, Rut, Wet...) | the furrows and mud on screen | Get Ground State (the wheels, the AI, the quests)
```
## What it is
Every **Landscape** has a **Ground Field** under it: the ground in 25 cm cells. Each cell keeps:
- its **height offset** (a rut sinks, plowed soil rises a little);
- **compaction**, **moisture** and **fertility** (0 to 1);
- the **soil type** (Loam, Clay, Sand, Peat, Gravel);
- the **stage**: Raw, Plowed, Harrowed, Seeded, Sprouted, Growing, Ripe, Harvested;
- the **furrows' direction**.

On screen, plowed soil turns dark and rough, with furrows along the brush. The crop's rows grow with the stage, a rut shows by its relief, and wet soil turns dark and shiny. The Landscape's mesh is never rebuilt. Ground nobody worked costs nothing.

## In a Graph
- **Apply Ground Brush**: a rectangle of soil, centered at Location, its Length along Direction and its Width across. The operations:
  - **Plow** (Value: the depth, cm), **Harrow**, **Sow**;
  - **Compact**, **Rut** (Value: its depth);
  - **Wet**, **Dry**, **Fertilize** (by Strength);
  - **Flatten**, **Set Stage**, **Set Soil Type**, **Reset**.

  Example: a plow on a tractor calls the brush every frame behind its wheels.
- **Get Ground State**: the soil at a point (height, compaction, moisture, type, stage). Use it so wheels sink in mud, a crop grows or a quest checks the field.
- **Get Ground Stage Coverage**: how much of an area is plowed, seeded or ripe (0 to 1). That is "80% of the field plowed".

## Saved
- In the editor, the worked soil goes to `<Landscape>.rgf`, next to the Landscape, with the level.
- In **Play**, everything happens on a copy: Stop gives back the editor's soil.
- **Save Progress** keeps only what changed in the game, and **Load Progress** brings it back.

Plugins use the same field through API v2 (`ground_sample`, `ground_brush`).
--- es
```diagram steps
el Landscape | su suelo en celdas de 25 cm | Apply Ground Brush (Arar, Sembrar, Rodada, Mojar...) | los surcos y el barro en pantalla | Get Ground State (las ruedas, la IA, las misiones)
```
## Qué es
Todo **Landscape** tiene debajo un **Campo del Suelo**: el suelo en celdas de 25 cm. Cada celda guarda:
- su **desnivel** (una rodada se hunde, la tierra arada sube un poco);
- la **compactación**, la **humedad** y la **fertilidad** (de 0 a 1);
- el **tipo de suelo** (Franco, Arcilla, Arena, Turba, Grava);
- la **etapa**: Virgen, Arado, Rastrillado, Sembrado, Brotado, Creciendo, Maduro, Cosechado;
- la **dirección de los surcos**.

En pantalla, la tierra arada se ve oscura y áspera, con surcos a lo largo del pincel. Las hileras del cultivo crecen con la etapa, la rodada se ve por su relieve y el suelo mojado se ve oscuro y brillante. La malla del Landscape no se rehace. Un suelo que nadie trabajó no cuesta nada.

## En el Grafo
- **Apply Ground Brush**: un rectángulo de suelo, con el centro en Location, el largo a lo largo de Direction y el ancho de lado. Las operaciones:
  - **Arar** (Value: la profundidad, cm), **Rastrillar**, **Sembrar**;
  - **Compactar**, **Rodada** (Value: su profundidad);
  - **Mojar**, **Secar**, **Abonar** (por la Intensidad);
  - **Aplanar**, **Definir Etapa**, **Definir Tipo de Suelo**, **Restablecer**.

  Ejemplo: un arado en un tractor llama al pincel cada cuadro, detrás de las ruedas.
- **Get Ground State**: el suelo en un punto (desnivel, compactación, humedad, tipo, etapa). Úselo para que las ruedas se hundan en el barro, crezca un cultivo o una misión revise el campo.
- **Get Ground Stage Coverage**: cuánto de un área está arado, sembrado o maduro (de 0 a 1). Es el "aró el 80% del campo".

## Guardado
- En el editor, el suelo trabajado va a `<Landscape>.rgf`, junto al Landscape, con el nivel.
- En el **Play**, todo pasa en una copia: Stop devuelve el suelo del editor.
- **Save Progress** guarda solo lo que cambió en el juego, y **Load Progress** lo trae de vuelta.

Los plugins usan el mismo campo con la API v2 (`ground_sample`, `ground_brush`).
