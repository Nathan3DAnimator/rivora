id: crop-field-edge
kind: howto
title: Beira de campo: a borda natural da lavoura | Field edge: the crop's natural border | Borde de campo: la orilla natural del cultivo
keys: beira de campo, borda do campo, bordadura, beirada da lavoura, borda reta, field edge, field border, crop edge, straight cut, borde del campo, orilla del cultivo, lindero, mato na borda, weeds at the edge, maleza en el borde, Set Crop Edge, crop_edge_set, Crop Types
--- pt
```diagram steps
Contorno do campo (solo cru, arado ou gradeado ao lado) | contorno irregular, solo à mostra | plantas ralas, mais baixas, com mato | lavoura cheia
```
Perto do contorno, a lavoura (de semeada a madura) fica mais rala e mais baixa, com mato e solo à mostra entre os pés, ao longo de uma linha irregular. Vale para os talos perto, para a sombra deles e para o dossel ao longe. Não há nada para ligar: aparece sozinho em todos os campos. É calculado a partir das células do Ground Field, então não muda nenhum arquivo salvo.

## O que conta como fora do campo
Chão nunca trabalhado, o que passa do Landscape e as células nos estágios cru, arado ou gradeado. Restolho (colhido) e triturado não contam: o corte da colheitadeira continua uma parede reta, como na vida real.

## Ajustar por tipo de cultura
Cada aparência de cultura (0 a 15) tem seis valores. O padrão é 120, 0.55, 0.55, 0.25, 45 e 220.
- **Width**: largura da faixa em cm (0 desliga; até 300).
- **Sparse**: parte das plantas que some no contorno (0 a 1).
- **Height**: altura das plantas no contorno, em relação à normal (0.1 a 1).
- **Weeds**: parte das plantas que vira mato no contorno (0 a 1).
- **Jag**: quanto o contorno entra no campo de forma irregular, em cm (até Width).
- **Jag Scale**: o comprimento das ondas do contorno, em cm (50 a 2000).

No Blueprint, ligue o plugin **Farm: Crop Types** e use o nó **Set Crop Edge** (Crop é um nome de Crops.txt) no Begin Play. Preencha todos os valores. Em um plugin em C, use `crop_edge_set` e `crop_edge_get`; `crop_edge_set` também escolhe os estágios que contam como fora do campo (os estágios de pé nunca contam). O ajuste não é salvo: aplique de novo a cada execução.

## Custo e qualidade
O interior dos campos custa quase nada. No preset Baixo o contorno tem uma irregularidade mais simples.
--- en
```diagram steps
Field outline (raw, plowed or harrowed soil beside it) | ragged outline, bare soil | thin, lower plants with weeds | full crop
```
Near its outline, the crop (seeded to ripe) grows thinner and lower, with weeds and bare soil between the plants, along a ragged line. It applies to the stalks nearby, to their shadow and to the far canopy. There is nothing to turn on: every field has it. It is worked out from the Ground Field's cells, so no saved file changes.

## What counts as outside the field
Ground never worked, anything past the Landscape, and cells in the raw, plowed or harrowed stages. Stubble (harvested) and mulched cells do not count: the combine's cut stays a straight wall, as in real life.

## Tuning each crop type
Each crop look (0 to 15) has six values. The defaults are 120, 0.55, 0.55, 0.25, 45 and 220.
- **Width**: the band's width in cm (0 turns it off; up to 300).
- **Sparse**: the share of plants gone at the outline (0 to 1).
- **Height**: the plants' height at the outline, relative to normal (0.1 to 1).
- **Weeds**: the share of plants that are weeds at the outline (0 to 1).
- **Jag**: how far the ragged outline wanders into the field, in cm (up to Width).
- **Jag Scale**: the length of the outline's waves, in cm (50 to 2000).

In Blueprint, enable the **Farm: Crop Types** plugin and call the **Set Crop Edge** node (Crop is a name from Crops.txt) on Begin Play. Fill in every value. From a C plugin, use `crop_edge_set` and `crop_edge_get`; `crop_edge_set` also picks the stages that count as outside the field (standing stages never do). The setting is not saved: apply it again on every run.

## Cost and quality
A field's inside costs almost nothing. The Low preset draws a simpler ragged outline.
--- es
```diagram steps
Contorno del campo (suelo crudo, arado o gradado al lado) | contorno irregular, suelo a la vista | plantas ralas, más bajas, con maleza | cultivo pleno
```
Cerca del contorno, el cultivo (de sembrado a maduro) queda más ralo y bajo, con maleza y suelo a la vista entre las plantas, a lo largo de una línea irregular. Vale para los tallos cercanos, su sombra y el dosel lejano. No hay nada que activar: aparece en todos los campos. Se calcula a partir de las celdas del Ground Field, así que no cambia ningún archivo guardado.

## Qué cuenta como fuera del campo
El suelo nunca trabajado, lo que pasa del Landscape y las celdas en las etapas cruda, arada o gradada. El rastrojo (cosechado) y lo triturado no cuentan: el corte de la cosechadora sigue siendo una pared recta, como en la realidad.

## Ajustar cada tipo de cultivo
Cada apariencia de cultivo (0 a 15) tiene seis valores. Por defecto: 120, 0.55, 0.55, 0.25, 45 y 220.
- **Width**: ancho de la franja en cm (0 la apaga; hasta 300).
- **Sparse**: parte de las plantas que falta en el contorno (0 a 1).
- **Height**: altura de las plantas en el contorno respecto a la normal (0.1 a 1).
- **Weeds**: parte de las plantas que son maleza en el contorno (0 a 1).
- **Jag**: cuánto entra en el campo el contorno irregular, en cm (hasta Width).
- **Jag Scale**: longitud de las ondas del contorno, en cm (50 a 2000).

En Blueprint, activa el plugin **Farm: Crop Types** y usa el nodo **Set Crop Edge** (Crop es un nombre de Crops.txt) en Begin Play. Completa todos los valores. Desde un plugin en C usa `crop_edge_set` y `crop_edge_get`; `crop_edge_set` también elige las etapas que cuentan como fuera del campo (las etapas en pie nunca cuentan). El ajuste no se guarda: aplícalo en cada ejecución.

## Costo y calidad
El interior de los campos casi no cuesta. En el preset Bajo el contorno es más simple.
