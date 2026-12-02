id: farm-three-point
kind: howto
title: Fazenda: engate de três pontos e TDP no trator | Farm: a tractor's three-point hitch and PTO | Granja: enganche de tres puntos y TDF del tractor
keys: fazenda, farm, granja, trator, tractor, três pontos, three-point, tres puntos, levante, lift, elevación, tdp, pto, tdf, tomada de força, power take-off, implemento, implement, arado, plow, lower implement, raise implement, toggle implement, toggle pto, get implement work, get pto state, implement controls, farmthreepoint
--- pt
```diagram steps
Editar > Plugins: Farm: Three-Point Hitch & PTO | VH_Tractor e um implemento | Couple Vehicle | Lower Implement / Raise Implement | Implement Controls levanta sozinho
```
## O que traz
O plugin **Farm: Three-Point Hitch & PTO** liga ao jogador e aos Grafos o engate de três pontos e a TDP do trator. A física é do motor; o plugin cuida do trabalho em volta.
- **VH_Tractor** no seu Content: um trator com três pontos e TDP de 540 rpm e 60 kW.
- **Nós**:
  - **Lower Implement**, **Raise Implement** e **Toggle Implement**: baixam o implemento na terra ou levantam para transportar;
  - **Toggle PTO**: liga ou desliga a TDP;
  - **Get Implement Work**: abaixado, levante, força de tração e profundidade;
  - **Get PTO State**: TDP ligada e a potência que ela tira;
  - **Get Hitched Implement**: o implemento engatado.
- **Eventos**: On Implement Lowered, On Implement Raised, On PTO Switched.
- **Componente Implement Controls** no trator:
  - levanta o implemento sozinho ao dar ré e baixa de novo indo para a frente;
  - levanta acima de uma velocidade;
  - liga a TDP com o implemento abaixado.

## Usar
Ligue o plugin em **Editar > Plugins** (categoria Gameplay). Engate um implemento (**Couple Vehicle** ou o Couple To do implemento) e ligue **Lower Implement** a uma tecla.
--- en
```diagram steps
Edit > Plugins: Farm: Three-Point Hitch & PTO | VH_Tractor and an implement | Couple Vehicle | Lower Implement / Raise Implement | Implement Controls raise it by themselves
```
## What it brings
The **Farm: Three-Point Hitch & PTO** plugin brings a tractor's three-point hitch and PTO to the player and the Graphs. The engine does the physics; the plugin does the work around it.
- **VH_Tractor** in its Content: a tractor with a three-point and a 540 rpm, 60 kW PTO.
- **Nodes**:
  - **Lower Implement**, **Raise Implement** and **Toggle Implement**: lower the implement into the ground or raise it to carry it;
  - **Toggle PTO**: turns the PTO on or off;
  - **Get Implement Work**: lowered, the lift, the draft and the depth;
  - **Get PTO State**: the PTO on and the power it takes;
  - **Get Hitched Implement**: the implement hitched.
- **Events**: On Implement Lowered, On Implement Raised, On PTO Switched.
- **Implement Controls** component on the tractor:
  - raises the implement by itself backing up and lowers it again going forward;
  - raises it above a speed;
  - turns the PTO on with the implement down.

## Using it
Turn it on in **Edit > Plugins** (Gameplay). Hitch an implement (**Couple Vehicle**, or the implement's Couple To) and bind **Lower Implement** to a key.
--- es
```diagram steps
Editar > Plugins: Farm: Three-Point Hitch & PTO | VH_Tractor y un implemento | Couple Vehicle | Lower Implement / Raise Implement | Implement Controls lo sube solo
```
## Qué trae
El plugin **Farm: Three-Point Hitch & PTO** lleva al jugador y a los Grafos el enganche de tres puntos y la TDF del tractor. La física es del motor; el plugin se encarga del trabajo alrededor.
- **VH_Tractor** en su Content: un tractor con tres puntos y TDF de 540 rpm y 60 kW.
- **Nodos**:
  - **Lower Implement**, **Raise Implement** y **Toggle Implement**: bajan el implemento a la tierra o lo suben para transportarlo;
  - **Toggle PTO**: enciende o apaga la TDF;
  - **Get Implement Work**: bajado, elevación, fuerza de tiro y profundidad;
  - **Get PTO State**: TDF encendida y la potencia que toma;
  - **Get Hitched Implement**: el implemento enganchado.
- **Eventos**: On Implement Lowered, On Implement Raised, On PTO Switched.
- **Componente Implement Controls** en el tractor:
  - sube el implemento solo al dar marcha atrás y lo baja de nuevo hacia adelante;
  - lo sube por encima de una velocidad;
  - enciende la TDF con el implemento bajado.

## Usarlo
Actívelo en **Editar > Plugins** (Gameplay). Enganche un implemento (**Couple Vehicle** o su Couple To) y asigne **Lower Implement** a una tecla.
