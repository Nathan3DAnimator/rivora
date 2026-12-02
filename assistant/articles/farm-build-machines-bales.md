id: farm-build-machines-bales
kind: howto
title: Construções, loja de máquinas e fardos | Buildings, the machine shop and bales | Construcciones, tienda de maquinaria y pacas
keys: galpão, shed, cobertizo, silo, estábulo, stable, establo, construir, build, construir, grade, grid, cuadrícula, colocar, place, colocar, máquina, machine, máquina, concessionária, dealer, concesionario, cor, color, pneu, tire, neumático, largo, wide, ancho, lastro, ballast, contrapeso, fardo, bale, paca, enfardadeira, baler, empacadora, embaladora, wrapper, encintadora, feno, hay, heno, palha, straw, paja, empilhar, stack, apilar, can place, place building, remove building, buy machine, sell machine, configure machine, get baler, stack bale, count bales
--- pt
```diagram steps
Comprar a máquina e escolher cor e pneus | construir o galpão na grade | enfardar a palha | embalar e empilhar | vender os fardos
```
## Construções (plugin Farm: Placeables)
Ponha **Build Area** num ator. **Place Building** constrói um item de `Placeables.txt` (galpão, silo, estábulo): ele encaixa na Grid, gira de 90 em 90 graus e é pago com o dinheiro da fazenda. Só fica nas terras da fazenda e nunca em cima de outro. **Can Place** diz por que não cabe. As peças são atores parados que bloqueiam. **Remove Building** devolve o Refund. O que está construído volta ao carregar o progresso.

## Loja de máquinas (plugin Farm: Machine Shop)
Um **Machine Shop** vende as máquinas de `Machines.txt`. **Buy Machine** entrega a máquina na frente da loja, com a cor, os pneus (largos afundam menos no solo e aparecem mais largos) e o lastro. **Configure Machine** repinta ou troca os pneus. **Sell Machine** devolve o Sell Back, menos o desgaste das peças.

## Fardos (plugin Farm: Bales)
Ponha **Baler** numa enfardadeira (VH_Baler) puxada pelo trator. Passando sobre a leira de palha que a colheitadeira deixou, ela enche a câmara e solta um fardo redondo ou quadrado com física, que rola e se empilha. Um **Bale Wrapper** envolve em filme os fardos redondos por perto (o feno vira silagem, que vale mais). **Stack Bale** põe um fardo em cima de outro. Um Sell Point compra os fardos.
--- en
```diagram steps
Buy the machine and pick its color and tires | build the shed on the grid | bale the straw | wrap and stack | sell the bales
```
## Buildings (plugin Farm: Placeables)
Put **Build Area** on an actor. **Place Building** builds an item of `Placeables.txt` (a shed, a silo, a stable): it snaps to the Grid, turns by 90 degrees and is paid from the farm's money. It stands only on the farm's land and never over another. **Can Place** says why it won't fit. Its pieces are still actors that block. **Remove Building** gives the Refund back. What stands comes back with the progress load.

## Machine shop (plugin Farm: Machine Shop)
A **Machine Shop** sells the machines of `Machines.txt`. **Buy Machine** delivers it in front of the shop, with its color, tires (wide ones sink less in the soil and show wider) and ballast. **Configure Machine** repaints it or changes its tires. **Sell Machine** gives the Sell Back, less the parts' wear.

## Bales (plugin Farm: Bales)
Put **Baler** on a baler (VH_Baler) towed by the tractor. Passing over the straw swath a harvester left, it fills its chamber and drops a round or square bale with physics, which rolls and stacks. A **Bale Wrapper** wraps the round bales near it in film (hay turns to silage, worth more). **Stack Bale** puts a bale on top of another. A Sell Point buys the bales.
--- es
```diagram steps
Comprar la máquina y elegir color y neumáticos | construir el cobertizo en la cuadrícula | empacar la paja | encintar y apilar | vender las pacas
```
## Construcciones (plugin Farm: Placeables)
Ponga **Build Area** en un actor. **Place Building** construye un elemento de `Placeables.txt` (cobertizo, silo, establo): se ajusta a la Grid, gira de 90 en 90 grados y se paga con el dinero de la granja. Solo se levanta en las tierras de la granja y nunca encima de otro. **Can Place** dice por qué no cabe. Sus piezas son actores quietos que bloquean. **Remove Building** devuelve el Refund. Lo construido vuelve al cargar el progreso.

## Tienda de maquinaria (plugin Farm: Machine Shop)
Un **Machine Shop** vende las máquinas de `Machines.txt`. **Buy Machine** la entrega delante de la tienda, con su color, sus neumáticos (los anchos se hunden menos en el suelo y se ven más anchos) y su contrapeso. **Configure Machine** la repinta o le cambia los neumáticos. **Sell Machine** devuelve el Sell Back, menos el desgaste de las piezas.

## Pacas (plugin Farm: Bales)
Ponga **Baler** en una empacadora (VH_Baler) arrastrada por el tractor. Al pasar sobre la hilera de paja que dejó la cosechadora, llena su cámara y suelta una paca redonda o cuadrada con física, que rueda y se apila. Un **Bale Wrapper** envuelve en film las pacas redondas cercanas (el heno se vuelve ensilado, que vale más). **Stack Bale** pone una paca encima de otra. Un Sell Point compra las pacas.
