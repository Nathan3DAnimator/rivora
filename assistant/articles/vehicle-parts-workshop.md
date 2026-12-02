id: vehicle-parts-workshop
kind: howto
title: Peças com vida, desgaste e oficina | Parts with a life, wear and the workshop | Piezas con vida, desgaste y taller
keys: peça, part, pieza, roda, wheel, rueda, pneu, tire, neumático, furado, flat, pinchado, motor, engine, câmbio, gearbox, caja de cambios, desgaste, wear, quebra, break, rotura, oficina, workshop, taller, elevador, lift, diagnóstico, diagnose, diagnóstico, trocar, swap, cambiar, comprar, buy, montar, install, instalar, remove part, buy part, install part, get part, get worst part, set part health, wear & parts
--- pt
```diagram steps
A peça desgasta pelo uso | quebra (pneu furado, motor morto) | elevador na oficina | Remove Part: cai com física | Buy Part na prateleira | Install Part no lugar
```
## Cada peça tem vida
Durante o jogo, cada peça de um veículo tem a sua **vida** (1 nova, 0 quebrada) e conta o seu uso: metros rodados ou arrastados no solo, horas ligado, trabalho feito e a carga agora. Quebrada, a **roda** fura (perde um quinto do raio, quase sem aderência, arrasta), o **motor** morre (um gasto tem menos força), o **câmbio** fica sem tração e a **ferramenta** para de trabalhar.

## Tirar e pôr de volta
Uma peça tirada vira um **ator com física**, com a mesma malha e a massa da peça: cai e fica no chão, e o veículo apoia daquele lado no chassi. Posta de volta (a própria peça ou uma nova), ela volta ao lugar com a vida que traz e o uso zerado.

## Desgaste (plugin Farm: Wear & Parts)
Ponha **Wear & Parts** no veículo. Os pneus gastam pelos km e pelo peso sobre eles (Wheel Life), o motor pelas horas e pela carga (Engine Life), o câmbio pelo trabalho (Gearbox Life) e as ferramentas pelos km no solo (Tool Life). **Wear Rate** acelera tudo. Abaixo de Worn Below dispara **On Part Worn**; ao quebrar, **On Part Broken**. Os nós são **Get Part**, **Set Part Health** e **Get Worst Part**.

## Oficina (plugin Farm: Workshop)
Ponha **Workshop** num ator no meio da baia. **Set Lift** sobe o veículo estacionado nela, parado e com as rodas soltas. **Diagnose** lista a vida de cada peça e a pior. **Remove Part** tira a peça, que cai. **Buy Part** põe uma nova na prateleira, pelo preço do tipo, tirado do Money. **Install Part** monta a peça a até 3 m do lugar dela. O **Terminal** (um Plane com Widget Component) mostra o relatório e tem os botões Lift, Remove, Buy e Install.
--- en
```diagram steps
The part wears by its use | it breaks (a flat tire, a dead engine) | the workshop's lift | Remove Part: it falls with physics | Buy Part on the shelf | Install Part in its place
```
## Each part has a life
While playing, each part of a vehicle has its **health** (1 new, 0 broken) and counts its use: meters rolled or dragged through the soil, hours running, work done and its load now. Broken, a **wheel** goes flat (a fifth of its radius, little grip, it drags), an **engine** stalls (a worn one has less power), a **gearbox** gives no drive and a **tool** works no more.

## Taking off and putting back
A part taken off becomes an **actor with physics**, with the part's mesh and mass: it falls and lies on the ground, and the vehicle rests on its chassis on that side. Put back (the same piece or a new one), it rides in its place again at the health it brings, its use from zero.

## Wear (plugin Farm: Wear & Parts)
Put **Wear & Parts** on the vehicle. The tires wear by the km and the weight on them (Wheel Life), the engine by its hours and load (Engine Life), the gearbox by its work (Gearbox Life) and the tools by the km in the soil (Tool Life). **Wear Rate** speeds it all. Below Worn Below, **On Part Worn** fires; broken, **On Part Broken**. The nodes are **Get Part**, **Set Part Health** and **Get Worst Part**.

## Workshop (plugin Farm: Workshop)
Put **Workshop** on an actor in the bay's middle. **Set Lift** raises the vehicle parked in it, still, with its wheels free. **Diagnose** lists each part's health and the worst one. **Remove Part** takes it off and it falls. **Buy Part** puts a new one on the shelf at its kind's price, taken from Money. **Install Part** puts on a piece within 3 m of its place. The **Terminal** (a Plane with a Widget Component) shows the report and has the Lift, Remove, Buy and Install buttons.
--- es
```diagram steps
La pieza se desgasta con el uso | se rompe (neumático pinchado, motor muerto) | elevador del taller | Remove Part: cae con física | Buy Part en el estante | Install Part en su lugar
```
## Cada pieza tiene vida
Durante el juego, cada pieza de un vehículo tiene su **vida** (1 nueva, 0 rota) y cuenta su uso: metros rodados o arrastrados por el suelo, horas encendida, trabajo hecho y su carga ahora. Rota, la **rueda** se pincha (pierde un quinto del radio, casi sin agarre, arrastra), el **motor** se cala (uno gastado tiene menos fuerza), la **caja de cambios** no da tracción y la **herramienta** deja de trabajar.

## Quitar y volver a poner
Una pieza quitada se vuelve un **actor con física**, con la malla y la masa de la pieza: cae y queda en el suelo, y el vehículo se apoya en el chasis de ese lado. Puesta de nuevo (la misma pieza u otra nueva), vuelve a su lugar con la vida que trae y el uso a cero.

## Desgaste (plugin Farm: Wear & Parts)
Ponga **Wear & Parts** en el vehículo. Los neumáticos se gastan por los km y el peso sobre ellos (Wheel Life), el motor por sus horas y su carga (Engine Life), la caja por su trabajo (Gearbox Life) y las herramientas por los km en el suelo (Tool Life). **Wear Rate** lo acelera todo. Por debajo de Worn Below se dispara **On Part Worn**; al romperse, **On Part Broken**. Los nodos son **Get Part**, **Set Part Health** y **Get Worst Part**.

## Taller (plugin Farm: Workshop)
Ponga **Workshop** en un actor en el medio del box. **Set Lift** sube el vehículo estacionado en él, quieto y con las ruedas libres. **Diagnose** lista la vida de cada pieza y la peor. **Remove Part** la quita y cae. **Buy Part** pone una nueva en el estante, al precio de su tipo, descontado de Money. **Install Part** monta una pieza a menos de 3 m de su lugar. El **Terminal** (un Plane con Widget Component) muestra el informe y tiene los botones Lift, Remove, Buy e Install.
