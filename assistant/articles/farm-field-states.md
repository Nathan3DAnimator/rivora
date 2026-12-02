id: farm-field-states
kind: howto
title: Fazenda: estados do campo, plantação que cresce e colheita | Farm: field states, a growing crop and the harvest | Granja: estados del campo, cultivo que crece y cosecha
keys: fazenda, farm, granja, campo, field, plantação, crop, cultivo, crescer, grow, crecer, maduro, ripe, colher, harvest, cosechar, colheita, restolho, stubble, rastrojo, roçar, mulch, desbrozar, ervas, weeds, malezas, crop field, get field progress, get field main stage, grow field, harvest area, mulch area, farmfieldstates
--- pt
```diagram steps
arar e semear (Campo do Solo) | Crop Field no meio do campo | cresce uma etapa a cada Stage Seconds | Harvest Area colhe | deixado, vira mato | Mulch Area roça
```
## O que traz
O plugin **Farm: Field States** dá vida ao campo sobre o **Campo do Solo**.
- **Componente Crop Field** num ator no meio do campo (Largura × Comprimento em cm):
  - a plantação cresce uma etapa a cada **Stage Seconds**: semeado, brotado, crescendo, maduro;
  - colhida e deixada, vira mato depois de **Weeds After** segundos.
- **Nós**:
  - **Get Field Progress**: as parcelas trabalhada, semeada, madura e colhida;
  - **Get Field Main Stage**: a etapa da maior parte;
  - **Grow Field**: cresce já, por exemplo depois de dormir;
  - **Harvest Area**: colhe o maduro de um retângulo e devolve as células e os kg de grão pela produtividade em t/ha;
  - **Mulch Area**: roça o restolho e o mato.
- **Evento**: On Field Stage Changed.
- O relógio de cada campo vai no **Save Progress**.
--- en
```diagram steps
plow and sow (the Ground Field) | a Crop Field in the middle of the field | it grows a stage every Stage Seconds | Harvest Area harvests | left, it turns weedy | Mulch Area cuts it
```
## What it brings
The **Farm: Field States** plugin brings a field to life on the **Ground Field**.
- **Crop Field** component on an actor in the middle of the field (Width × Length cm):
  - the crop grows a stage every **Stage Seconds**: seeded, sprouted, growing, ripe;
  - harvested and left, it turns weedy after **Weeds After** seconds.
- **Nodes**:
  - **Get Field Progress**: the shares worked, seeded, ripe and harvested;
  - **Get Field Main Stage**: the stage most of it is at;
  - **Grow Field**: grows it now, for example after sleeping;
  - **Harvest Area**: cuts the ripe crop in a rectangle and gives the cells and the grain in kg by the yield in t/ha;
  - **Mulch Area**: cuts the stubble and the weeds.
- **Event**: On Field Stage Changed.
- Each field's clock goes into **Save Progress**.
--- es
```diagram steps
arar y sembrar (el Campo del Suelo) | un Crop Field en el medio del campo | crece una etapa cada Stage Seconds | Harvest Area cosecha | abandonado, se llena de malezas | Mulch Area lo desbroza
```
## Qué trae
El plugin **Farm: Field States** da vida al campo sobre el **Campo del Suelo**.
- **Componente Crop Field** en un actor en el medio del campo (Ancho × Largo en cm):
  - el cultivo crece una etapa cada **Stage Seconds**: sembrado, brotado, creciendo, maduro;
  - cosechado y abandonado, se llena de malezas después de **Weeds After** segundos.
- **Nodos**:
  - **Get Field Progress**: las partes trabajada, sembrada, madura y cosechada;
  - **Get Field Main Stage**: la etapa de la mayor parte;
  - **Grow Field**: lo hace crecer ya, por ejemplo después de dormir;
  - **Harvest Area**: cosecha lo maduro de un rectángulo y da las celdas y los kg de grano por el rendimiento en t/ha;
  - **Mulch Area**: desbroza el rastrojo y las malezas.
- **Evento**: On Field Stage Changed.
- El reloj de cada campo va en el **Save Progress**.
