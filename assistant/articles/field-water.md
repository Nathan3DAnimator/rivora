id: field-water
kind: howto
title: Água e lama no campo | Water and mud on the field | Agua y barro en el campo
keys: água no campo, agua no campo, poça, poças, poça no sulco, puddle, puddles, charco, charcos, sulco, furrow, surco, rastro de pneu, wheel rut, huella de rueda, leira, ridge, lama, mud, barro, solo molhado, wet soil, suelo mojado, chuva na lavoura, rain on the field, lluvia en el campo, secar, drying, secado, encharcado, waterlogged, encharcamiento, campo do solo, ground field, terra molhada, poça na terra
--- pt
```diagram steps
trabalhe o solo (arar, gradear) ou passe com uma máquina (rastros) | coloque um ator Chuva no nível | a água junta nos sulcos, nos buracos entre torrões e nos rastros | a chuva para e o campo seca: as cristas primeiro, os rastros por último
```
## O que é
Com um ator **Chuva** (Adicionar Rápido > Chuva), o solo trabalhado do Campo do Solo guarda água no relevo de verdade. Não há nada novo para ligar.
- **Onde junta:** no fundo dos sulcos do arado, entre os torrões e nos rastros de pneu. As cristas ficam de fora, e a borda da poça acompanha o relevo.
- **Para onde escorre:** a água desce para os rastros e lugares baixos. O solo arado segura a água nos próprios sulcos; o solo gradeado e o compactado deixam escorrer.
- **Aparência:** a água é barrenta, reflete o céu e mostra os anéis da chuva. Em volta dela a terra fica escura e lisa (lama). Argila e terra franca fazem lama brilhante; areia e cascalho quase não.
- **Secar:** quando a chuva para, a água baixa pela **Infiltração** e **Evaporação**, e o brilho some no **Tempo para Secar**. As cristas secam primeiro e os rastros fundos por último.

## Ajustes no ator Chuva
- **Poças:** quanto a água aparece (0 = só a terra molhada).
- **Molhado:** quanto a terra escurece e brilha.
- **Água Inicial** (mm): o campo já começa com água. **Ganho de Água** acelera o acúmulo (1 = real).
- **Cor das Poças** e **Transparência das Poças:** a cor do barro na água.

## Escalabilidade
- **Baixo:** a água segue sulcos e rastros só pela simulação (células de uns 19 cm).
- **Médio** em diante: a água preenche o relevo miúdo pixel a pixel. Do **Alto** em diante os torrões menores também aparecem fora da água.

## Limites
- Precisa de placa com ray tracing para a água seguir o relevo do campo.
- A chuva não muda a **Umidade** gravada nas células: para as rodas sentirem lama, molhe o solo com o pincel **Molhar** (nó **Apply Ground Brush**).
- A roda ainda não empurra água nem faz respingo.
--- en
```diagram steps
work the soil (plow, harrow) or drive a machine over it (ruts) | put a Rain actor in the level | the water gathers in the furrows, between the clods and in the ruts | the rain stops and the field dries: crests first, ruts last
```
## What it is
With a **Rain** actor (Quick Add > Rain), the worked soil of the Ground Field holds water on its real relief. There is nothing new to turn on.
- **Where it gathers:** at the bottom of the plow's furrows, between the clods and in wheel ruts. The crests stay out, and the puddle's edge follows the relief.
- **Where it runs:** water goes down into ruts and low places. Plowed soil keeps water in its own furrows; harrowed and packed soil let it run off.
- **Look:** the water is muddy, reflects the sky and shows the rain's rings. Around it the soil is dark and smooth (mud). Clay and loam make glossy mud; sand and gravel hardly any.
- **Drying:** when the rain stops, the water drops by **Infiltration** and **Evaporation**, and the shine goes away over the **Dry Time**. Crests dry first and deep ruts last.

## Settings on the Rain actor
- **Puddles:** how much the water shows (0 = wet soil only).
- **Wetness:** how much the soil darkens and shines.
- **Start Water** (mm): the field starts with water on it. **Water Gain** speeds up the build-up (1 = real).
- **Puddle Color** and **Puddle Clarity:** the color of the mud in the water.

## Scalability
- **Low:** the water follows furrows and ruts by the simulation alone (cells about 19 cm).
- **Medium** and up: the water fills the small relief pixel by pixel. From **High** up the smaller clods stand out of the water too.

## Limits
- It needs a ray tracing graphics card for the water to follow the field's relief.
- Rain does not change the **Moisture** stored in the cells: for the wheels to feel mud, wet the soil with the **Wet** brush (the **Apply Ground Brush** node).
- Wheels do not push water or splash yet.
--- es
```diagram steps
trabaja el suelo (arar, rastrillar) o pasa con una máquina (huellas) | pon un actor Lluvia en el nivel | el agua se junta en los surcos, entre los terrones y en las huellas | la lluvia para y el campo se seca: las crestas primero, las huellas al final
```
## Qué es
Con un actor **Lluvia** (Añadir Rápido > Lluvia), el suelo trabajado del Campo del Suelo guarda agua en su relieve real. No hay nada nuevo que activar.
- **Dónde se junta:** en el fondo de los surcos del arado, entre los terrones y en las huellas de rueda. Las crestas quedan fuera, y el borde del charco sigue el relieve.
- **Hacia dónde corre:** el agua baja a las huellas y a los lugares bajos. El suelo arado retiene el agua en sus surcos; el rastrillado y el compactado la dejan correr.
- **Aspecto:** el agua es barrosa, refleja el cielo y muestra los anillos de la lluvia. A su alrededor la tierra queda oscura y lisa (barro). La arcilla y la tierra franca hacen barro brillante; la arena y la grava casi no.
- **Secado:** cuando la lluvia para, el agua baja por la **Infiltración** y la **Evaporación**, y el brillo se va en el **Tiempo de secado**. Las crestas se secan primero y las huellas profundas al final.

## Ajustes en el actor Lluvia
- **Charcos:** cuánto se ve el agua (0 = solo la tierra mojada).
- **Humedad** (Wetness): cuánto se oscurece y brilla la tierra.
- **Agua inicial** (mm): el campo empieza con agua. **Ganancia de agua** acelera la acumulación (1 = real).
- **Color de los charcos** y **Transparencia de los charcos:** el color del barro en el agua.

## Escalabilidad
- **Bajo:** el agua sigue surcos y huellas solo por la simulación (celdas de unos 19 cm).
- **Medio** en adelante: el agua llena el relieve pequeño píxel a píxel. De **Alto** en adelante los terrones menores también sobresalen.

## Límites
- Necesita una tarjeta con trazado de rayos para que el agua siga el relieve del campo.
- La lluvia no cambia la **Humedad** guardada en las celdas: para que las ruedas sientan barro, moja el suelo con el pincel **Mojar** (nodo **Apply Ground Brush**).
- La rueda todavía no empuja agua ni salpica.
