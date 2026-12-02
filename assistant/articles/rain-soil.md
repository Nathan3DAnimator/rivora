id: rain-soil
kind: howto
title: A chuva molha o solo que as rodas sentem | Rain soaks the soil the wheels feel | La lluvia empapa el suelo que sienten las ruedas
keys: chuva no solo, chuva molha o solo, solo molhado, lama da chuva, atolar na chuva, rain soil, wet soil, soil wetting, soil wet time, soil puddle time, soil dry time, secar o solo, soil drying, ground soil dry, ground_soil_dry, ground_field_set_soil_dry, areia seca mais rapido, argila seca devagar, teto, roof, sob o telhado, poca, puddle, lluvia, suelo mojado, barro, atascarse bajo la lluvia, mojar el suelo, tiempo de secado del suelo, set rain property
--- pt
```diagram steps
Chove (ator Rain, Molhar o Solo ligado) | a céu aberto o solo encharca; sob um teto não; nas poças mais rápido | o pneu afunda e patina mais | a chuva para: o solo seca pelo sol, o calor e o tipo
```
## O que acontece
Com um ator **Rain** e um **Landscape**, a chuva molha o solo que as rodas sentem. Já vem ligado.
- **A céu aberto** o solo vai ficando mais úmido: o pneu **afunda** mais, **patina** e o veículo perde força, como em qualquer lama.
- **Sob um teto** (um galpão, uma ponte, uma copa de árvore) o chão continua seco.
- **Onde a água empoça** (uma poça, um rastro cheio) ele encharca mais depressa.
- **Depois da chuva** ele seca. Com sol e calor seca mais rápido; a areia e o cascalho secam antes da argila e da turfa.
- **Dormir** (Skip Time) seca o tempo pulado de uma vez.
- A pausa não muda nada, e o jogo salvo guarda o quanto o solo está molhado.

Só vale no **Play** e no jogo; no editor parado o solo fica como no nível. Funciona na área de 128 x 128 m em volta da câmera; mais longe vale o valor de céu aberto. Sem ray tracing não há mapa de tetos: o solo todo conta como a céu aberto.

## Ajustar (Details do Rain > Solo)
| Opção | O que faz | Padrão |
|---|---|---|
| **Molhar o Solo** | desligado, o pneu sente o solo como antes | ligado |
| **Tempo para Molhar o Solo** | segundos a 20 mm/h para o solo seco ficar 63% encharcado | 600 s |
| **Tempo de Encharcar em Poças** | o mesmo onde há 0,5 cm de água ou mais | 90 s |
| **Tempo para Secar o Solo** | segundos para a terra encharcada secar até 37%, ao sol a 15 C | 2400 s |

No Grafo e nos scripts: **Set Rain Property** com `Soil Wetting`, `Soil Wet Time`, `Soil Puddle Time` ou `Soil Dry Time`. Um plugin muda a rapidez com que cada tipo de solo seca com `ground_soil_dry` (de 0,05 a 10; terra 1, argila 0,5, areia 2,5, turfa 0,4, cascalho 3).
```blueprint
Event BeginPlay -> Set Rain Property ( Name = "Soil Wet Time", Value = 120 )
```
--- en
```diagram steps
It rains (a Rain actor, Soil Wetting on) | in the open the soil soaks; under a roof it doesn't; puddles soak faster | the tyre sinks and slips more | the rain stops: the soil dries by the sun, the heat and its type
```
## What happens
With a **Rain** actor and a **Landscape**, the rain wets the soil the wheels feel. It is on by default.
- **In the open** the soil gets wetter: the tyre **sinks** more, **slips** and the vehicle loses pull, as in any mud.
- **Under a roof** (a shed, a bridge, a tree's crown) the ground stays dry.
- **Where water stands** (a puddle, a full rut) it soaks faster.
- **After the rain** it dries. Faster with sun and heat; sand and gravel dry before clay and peat.
- **Sleeping** (Skip Time) dries the skipped time at once.
- A pause changes nothing, and a saved game keeps how wet the soil is.

Only in **Play** and in the game; in the stopped editor the soil is the level's. It covers 128 x 128 m around the camera; farther away the open sky's value applies. Without ray tracing there is no map of the roofs: all the soil counts as under the open sky.

## Tuning (the Rain's Details > Soil)
| Option | What it does | Default |
|---|---|---|
| **Soil Wetting** | off: the tyre feels the soil as before | on |
| **Soil Wet Time** | seconds at 20 mm/h for dry soil to get 63% soaked | 600 s |
| **Soil Puddle Time** | the same where there is 0.5 cm of water or more | 90 s |
| **Soil Dry Time** | seconds for soaked loam to dry to 37%, in the sun at 15 C | 2400 s |

In Graphs and scripts: **Set Rain Property** with `Soil Wetting`, `Soil Wet Time`, `Soil Puddle Time` or `Soil Dry Time`. A plugin changes how fast each soil type dries with `ground_soil_dry` (0.05 to 10; loam 1, clay 0.5, sand 2.5, peat 0.4, gravel 3).
```blueprint
Event BeginPlay -> Set Rain Property ( Name = "Soil Wet Time", Value = 120 )
```
--- es
```diagram steps
Llueve (actor Rain, Mojar el suelo activado) | a cielo abierto el suelo se empapa; bajo techo no; en los charcos antes | el neumático se hunde y patina más | para la lluvia: el suelo se seca según el sol, el calor y su tipo
```
## Qué pasa
Con un actor **Rain** y un **Landscape**, la lluvia moja el suelo que sienten las ruedas. Viene activado.
- **A cielo abierto** el suelo se humedece: el neumático **se hunde** más, **patina** y el vehículo pierde fuerza, como en cualquier barro.
- **Bajo techo** (un galpón, un puente, la copa de un árbol) el suelo sigue seco.
- **Donde se encharca** (un charco, una rodada llena) se empapa antes.
- **Después de la lluvia** se seca. Más rápido con sol y calor; la arena y la grava antes que la arcilla y la turba.
- **Dormir** (Skip Time) seca de una vez el tiempo saltado.
- La pausa no cambia nada, y la partida guardada conserva lo mojado que está el suelo.

Solo en **Play** y en el juego; en el editor detenido el suelo es el del nivel. Cubre 128 x 128 m alrededor de la cámara; más lejos vale el valor de cielo abierto. Sin ray tracing no hay mapa de techos: todo el suelo cuenta como a cielo abierto.

## Ajustar (Detalles del Rain > Suelo)
| Opción | Qué hace | Predeterminado |
|---|---|---|
| **Mojar el suelo** | desactivado, el neumático siente el suelo como antes | activado |
| **Tiempo para mojar el suelo** | segundos a 20 mm/h para que el suelo seco quede empapado al 63% | 600 s |
| **Tiempo de encharcado en charcos** | lo mismo donde hay 0,5 cm de agua o más | 90 s |
| **Tiempo de secado del suelo** | segundos para que la marga empapada se seque hasta el 37%, al sol a 15 C | 2400 s |

En el Grafo y en los scripts: **Set Rain Property** con `Soil Wetting`, `Soil Wet Time`, `Soil Puddle Time` o `Soil Dry Time`. Un plugin cambia lo rápido que se seca cada tipo de suelo con `ground_soil_dry` (de 0,05 a 10; marga 1, arcilla 0,5, arena 2,5, turba 0,4, grava 3).
```blueprint
Event BeginPlay -> Set Rain Property ( Name = "Soil Wet Time", Value = 120 )
```
