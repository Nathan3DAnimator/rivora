id: crops-seasons
kind: howto
title: Lavouras e estações: plantar, crescer pelos dias, chuva e geada | Crops and seasons: sowing, growing by the days, rain and frost | Cultivos y estaciones: sembrar, crecer por los días, lluvia y helada
keys: lavoura, crop, cultivo, plantação, trigo, wheat, trigo, milho, corn, maíz, cevada, barley, cebada, canola, capim, grass, pasto, estação, season, estación, primavera, verão, outono, inverno, spring, summer, autumn, winter, calendário, calendar, calendario, dia, day, ano, year, dormir, sleep, skip time, pular tempo, temperatura, temperature, geada, frost, helada, chuva, rain, lluvia, umidade, moisture, colheita, harvest, crop plot, sow crop, get calendar, set calendar, field weather, can harvest
--- pt
```diagram steps
Arar o talhão | Sow Crop na estação certa | cresce pelos dias do calendário | chuva molha e atrasa a colheita | maduro: colher
```
## As plantas na GPU
Tudo o que está plantado no **Campo do Solo** aparece como plantas de verdade, sem um ator por planta: brotos, talos verdes, espigas maduras, restolho depois da colheita e mato. Perto da câmera são 10 talos por célula de 25 cm; mais longe, menos e mais largos; ao longe, o próprio chão mostra as fileiras. O vento balança tudo. Colher (mudar o estágio das células) apaga as plantas no quadro seguinte.

## O calendário (estações)
**Get Calendar** dá o Dia, a Estação (0 primavera, 1 verão, 2 outono, 3 inverno), o Ano, a Temperatura e as horas de sol. **Set Calendar** define o dia, os Dias por Estação e a hora; com **Drive Sun**, o sol do nível sobe mais no verão e os dias ficam mais longos. **Skip Time** (dormir) avança horas de uma vez.

## Tipos de cultura (plugin Farm: Crop Types)
Ponha um **Crop Plot** no meio de um talhão arado (Largura x Comprimento). **Sow Crop** planta uma cultura da tabela `Crops.txt` do plugin (Wheat, Barley, Corn, Canola, Grass) só na estação dela. A cultura brota, cresce e amadurece pelos **dias do calendário**; pulando tempo, chega ao estágio de uma vez. Cada cultura tem a sua aparência, os seus dias, o seu rendimento (t/ha) e se resiste à geada.

## Clima do campo (plugin Farm: Seasons & Field Weather)
Um **Field Weather** num ator da fazenda traz chuva conforme a estação (ou as tempestades do clima regional, se estiver ligado). A chuva molha o solo dos talhões e o sol seca. **Can Harvest** só libera um talhão seco; a geada (temperatura abaixo de 0) mata cultura nova que não resiste a ela.
--- en
```diagram steps
Plow the plot | Sow Crop in its season | it grows by the calendar's days | rain wets it and delays the harvest | ripe: harvest
```
## The plants on the GPU
Whatever is sown on the **Ground Field** shows as real plants, with no actor per plant: shoots, green stalks, ripe ears, stubble after the harvest and weeds. Near the camera, 10 stalks per 25 cm cell; farther, fewer and wider; far away, the ground itself shows the rows. The wind sways them. Harvesting (the cells' stage) takes the plants away the next frame.

## The calendar (seasons)
**Get Calendar** gives the Day, the Season (0 spring, 1 summer, 2 autumn, 3 winter), the Year, the Temperature and the daylight hours. **Set Calendar** sets the day, the Days per Season and the hour; with **Drive Sun**, the level's sun climbs higher in summer and the days get longer. **Skip Time** (sleep) moves hours forward at once.

## Crop types (plugin Farm: Crop Types)
Put a **Crop Plot** in the middle of a plowed plot (Width x Length). **Sow Crop** sows a crop of the plugin's `Crops.txt` table (Wheat, Barley, Corn, Canola, Grass), only in its season. It sprouts, grows and ripens by the **calendar's days**; skipping time, it reaches its stage at once. Each crop has its look, its days, its yield (t/ha) and whether frost spares it.

## Field weather (plugin Farm: Seasons & Field Weather)
A **Field Weather** on a farm actor brings rain by the season (or the regional weather's storms, when on). Rain wets the plots' soil and the sun dries it. **Can Harvest** lets only a dry plot be cut; frost (below 0) kills a young crop that is not frost hardy.
--- es
```diagram steps
Arar la parcela | Sow Crop en su estación | crece por los días del calendario | la lluvia la moja y retrasa la cosecha | madura: cosechar
```
## Las plantas en la GPU
Todo lo sembrado en el **Campo del Suelo** aparece como plantas de verdad, sin un actor por planta: brotes, tallos verdes, espigas maduras, rastrojo tras la cosecha y maleza. Cerca de la cámara, 10 tallos por celda de 25 cm; más lejos, menos y más anchos; a lo lejos, el propio suelo muestra las hileras. El viento las mece. Cosechar (cambiar la etapa de las celdas) borra las plantas en el cuadro siguiente.

## El calendario (estaciones)
**Get Calendar** da el Día, la Estación (0 primavera, 1 verano, 2 otoño, 3 invierno), el Año, la Temperatura y las horas de sol. **Set Calendar** define el día, los Días por Estación y la hora; con **Drive Sun**, el sol del nivel sube más en verano y los días son más largos. **Skip Time** (dormir) avanza horas de una vez.

## Tipos de cultivo (plugin Farm: Crop Types)
Ponga un **Crop Plot** en el medio de una parcela arada (Ancho x Largo). **Sow Crop** siembra un cultivo de la tabla `Crops.txt` del plugin (Wheat, Barley, Corn, Canola, Grass), solo en su estación. Brota, crece y madura por los **días del calendario**; saltando tiempo, llega a su etapa de una vez. Cada cultivo tiene su aspecto, sus días, su rendimiento (t/ha) y si resiste la helada.

## Clima del campo (plugin Farm: Seasons & Field Weather)
Un **Field Weather** en un actor de la granja trae lluvia según la estación (o las tormentas del clima regional, si está activo). La lluvia moja el suelo de las parcelas y el sol lo seca. **Can Harvest** solo deja cosechar una parcela seca; la helada (bajo 0) mata un cultivo joven que no la resiste.
