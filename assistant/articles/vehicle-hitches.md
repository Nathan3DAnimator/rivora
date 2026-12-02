id: vehicle-hitches
kind: howto
title: Engates: reboque, semirreboque e implemento no trator | Hitches: trailer, semi-trailer and a tractor's implement | Enganches: remolque, semirremolque e implemento del tractor
keys: engate, hitch, enganche, reboque, trailer, remolque, semirreboque, semi-trailer, semirremolque, quinta roda, fifth wheel, quinta rueda, bola, ball, três pontos, three-point, tres puntos, implemento, implement, arado, plow, plough, grade, harrow, semeadora, seeder, tdp, pto, tdf, tomada de força, power take-off, tração, draft, tiro, trator, tractor, couple vehicle, uncouple vehicle, set hitch lift, set pto, get hitch state
--- pt
```diagram steps
uma peça Engate no rebocador e no rebocado | Couple Vehicle junta os dois | bola, quinta roda ou três pontos | ferramentas na terra puxam para trás | TDP tira força do motor
```
## As peças
No Editor de Veículo, adicione:
- **Engate** no rebocador (carro, caminhão, trator) e no rebocado (reboque, implemento). O **Tipo** do rebocado decide a junta (o levante e a TDP vêm do rebocador):
  - **Bola**: o reboque gira para todo lado;
  - **Quinta Roda**: o semirreboque vira e arfa até o Limite de Arfagem, sem tombar de lado;
  - **Três Pontos**: o implemento fica rígido no trator e sobe ou desce pelo **Levante** (Curso e Velocidade);
  - **Barra**: uma bola baixa atrás.
- **Ferramenta** no implemento, na ponta que entra na terra. Tipos: aiveca (arado), escarificador, grade de discos, semeadora, pulverizador. Ela tem Largura e Profundidade Máxima e, com **Operação no Solo**, trabalha o **Campo do Solo** por onde passa: Arar, Gradear, Semear...

## No jogo
- **Couple Vehicle** (Target: o reboque; Tower: quem puxa; Snap: já encaixado) junta os dois. **Uncouple Vehicle** solta.
- **Set Hitch Lift** no trator: 0 baixa o implemento na terra, 1 levanta para transportar.
- **Set PTO** liga a tomada de força: as ferramentas com **Potência da TDP** tiram essa força do motor.
- **Get Hitch State** mostra quem reboca, o levante, a força no engate, a **Força de Tração** da terra e a profundidade.

Na terra, a ferramenta é puxada para trás pela tração do solo. A força depende do tipo, da largura, da profundidade, da velocidade e do solo: argila molhada pesa mais. Somada à lama que tira aderência das rodas, o trator patina e afunda.
--- en
```diagram steps
a Hitch part on the tower and on the towed one | Couple Vehicle joins them | ball, fifth wheel or three-point | tools in the ground pull back | the PTO takes power from the engine
```
## The parts
In the Vehicle Editor, add:
- **Hitch** on the tower (car, truck, tractor) and on the towed one (trailer, implement). The towed one's **Type** decides the joint (the lift and the PTO are the tower's):
  - **Ball**: the trailer turns every way;
  - **Fifth Wheel**: the semi-trailer turns and pitches up to its Pitch Limit, never rolling over on its own;
  - **Three-Point**: the implement is held rigid on the tractor and raised or lowered by its **Lift** (Range and Speed);
  - **Drawbar**: a ball low behind.
- **Tool** on the implement, at the tip that goes into the ground. Kinds: moldboard (plow), chisel, disk harrow, seeder, sprayer. It has a Width and a Max Depth and, with **Ground Op**, works the **Ground Field** as it goes: Plow, Harrow, Sow...

## In the game
- **Couple Vehicle** (Target: the trailer; Tower: who pulls; Snap: put in place) joins them. **Uncouple Vehicle** frees it.
- **Set Hitch Lift** on the tractor: 0 lowers the implement into the ground, 1 raises it to carry it.
- **Set PTO** turns on the power take-off: tools with a **PTO Power** take it from the engine.
- **Get Hitch State** shows who tows, the lift, the hitch's force, the soil's **Draft** and the depth.

In the ground, the soil's draft pulls the tool back. It depends on its kind, width, depth, speed and the soil: wet clay is heavier. Together with mud that takes the wheels' grip away, the tractor slips and sinks.
--- es
```diagram steps
una pieza Enganche en el remolcador y en el remolcado | Couple Vehicle los une | bola, quinta rueda o tres puntos | las herramientas en la tierra tiran hacia atrás | la TDF toma fuerza del motor
```
## Las piezas
En el Editor de Vehículo, agregue:
- **Enganche** en el remolcador (auto, camión, tractor) y en el remolcado (remolque, implemento). El **Tipo** del remolcado decide la junta (la elevación y la TDF son del remolcador):
  - **Bola**: el remolque gira hacia todos lados;
  - **Quinta Rueda**: el semirremolque gira y cabecea hasta su Límite de Cabeceo, sin volcar de lado;
  - **Tres Puntos**: el implemento queda rígido en el tractor y sube o baja por su **Elevación** (Recorrido y Velocidad);
  - **Barra**: una bola baja atrás.
- **Herramienta** en el implemento, en la punta que entra en la tierra. Tipos: vertedera (arado), cincel, grada de discos, sembradora, pulverizador. Tiene Ancho y Profundidad Máxima y, con **Operación en el Suelo**, trabaja el **Campo del Suelo** por donde pasa: Arar, Rastrillar, Sembrar...

## En el juego
- **Couple Vehicle** (Target: el remolque; Tower: quien tira; Snap: ya encajado) los une. **Uncouple Vehicle** lo suelta.
- **Set Hitch Lift** en el tractor: 0 baja el implemento a la tierra, 1 lo sube para transportarlo.
- **Set PTO** enciende la toma de fuerza: las herramientas con **Potencia de la TDF** toman esa fuerza del motor.
- **Get Hitch State** muestra quién remolca, la elevación, la fuerza en el enganche, la **Fuerza de Tiro** del suelo y la profundidad.

En la tierra, la fuerza de tiro del suelo tira de la herramienta hacia atrás. Depende de su tipo, ancho, profundidad, velocidad y del suelo: la arcilla mojada pesa más. Junto con el barro que quita agarre a las ruedas, el tractor patina y se hunde.
