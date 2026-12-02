id: bulk-cargo-harvest
kind: howto
title: Colheita e carga a granel: colheitadeira, reboque graneleiro, montes | Harvest and bulk cargo: harvester, grain trailer, heaps | Cosecha y carga a granel: cosechadora, remolque granelero, montones
keys: colheitadeira, harvester, cosechadora, colheita, harvest, cosecha, grão, grain, grano, silagem, silage, ensilado, esterco, manure, estiércol, terra, soil, cascalho, gravel, grava, caçamba, bin, tolva, tanque, tank, reboque, trailer, remolque, basculante, tipper, descarregar, unload, descargar, tubo, pipe, monte, heap, montón, silo, granel, bulk, cargo, carga, lower header, unload grain, load cargo, unload cargo, get cargo, bulk loader
--- pt
```diagram steps
plataforma abaixada corta o maduro | grão no tanque pelo rendimento | tubo despeja no reboque ao lado | reboque descarrega: monte no chão
```
## A caçamba (peça Bin)
Qualquer veículo com uma peça **Bin** (no Editor de Veículo) leva carga a granel: grão, silagem, esterco, terra ou cascalho. O material cai num ponto, forma um monte e escorre até o seu ângulo de repouso (com o veículo inclinado, vai para o lado de baixo); o que passa das paredes cai no chão. A massa da carga pesa no veículo: a suspensão afunda e o centro de massa muda. Pela **saída** (Outlet), a carga vai para a caçamba de outro veículo embaixo ou para o chão, onde vira um **monte** do tamanho do volume.

## Carga a granel (plugin Farm: Bulk Cargo)
**Load Cargo** enche uma caçamba pelo nome do material; **Unload Cargo** abre a saída; **Get Cargo** lê material, massa e nível; **Get Heap**, a massa dos montes num lugar. Um **Bulk Loader** na bica de um silo enche o reboque parado embaixo. Vem com o **VH_GrainTrailer**.

## Colheitadeira (plugin Farm: Harvester)
Ponha um **Harvester** no **VH_Harvester**. **Lower Header** abaixa a plataforma: ela corta o trigo maduro por onde passa, enche o tanque pelo rendimento do talhão (menos as perdas) e deixa a palha atrás. Campo molhado não é cortado. **Unload Grain** liga o tubo sobre o reboque.
--- en
```diagram steps
the header down cuts the ripe crop | grain into the tank by the yield | the pipe pours into the trailer beside | the trailer unloads: a heap on the ground
```
## The bin (Bin part)
Any vehicle with a **Bin** part (in the Vehicle Editor) carries bulk cargo: grain, silage, manure, soil or gravel. The material lands at a point, heaps and slides to its angle of repose (the vehicle tilted: to the low side); what goes over the walls falls to the ground. The cargo's mass weighs on the vehicle: the suspension sinks and the center of mass moves. Through the **Outlet**, the cargo goes into another vehicle's bin underneath or onto the ground, where it becomes a **heap** of its volume.

## Bulk cargo (plugin Farm: Bulk Cargo)
**Load Cargo** fills a bin by the material's name; **Unload Cargo** opens its outlet; **Get Cargo** reads the material, mass and level; **Get Heap**, the mass of the heaps at a place. A **Bulk Loader** on a silo's chute fills the trailer parked under it. It ships **VH_GrainTrailer**.

## Harvester (plugin Farm: Harvester)
Put a **Harvester** on **VH_Harvester**. **Lower Header** lowers the header: it cuts the ripe crop it sweeps, fills the tank by the plot's yield (less its losses) and leaves the straw behind. A wet field is not cut. **Unload Grain** turns the pipe on over the trailer.
--- es
```diagram steps
el cabezal bajado corta lo maduro | grano en la tolva por el rendimiento | el tubo vierte en el remolque al lado | el remolque descarga: montón en el suelo
```
## La tolva (pieza Bin)
Cualquier vehículo con una pieza **Bin** (en el Editor de Vehículo) lleva carga a granel: grano, ensilado, estiércol, tierra o grava. El material cae en un punto, forma un montón y se desliza hasta su ángulo de reposo (con el vehículo inclinado, hacia el lado bajo); lo que pasa las paredes cae al suelo. La masa de la carga pesa en el vehículo: la suspensión se hunde y el centro de masa cambia. Por la **salida** (Outlet), la carga va a la tolva de otro vehículo debajo o al suelo, donde se vuelve un **montón** de su volumen.

## Carga a granel (plugin Farm: Bulk Cargo)
**Load Cargo** llena una tolva por el nombre del material; **Unload Cargo** abre la salida; **Get Cargo** lee material, masa y nivel; **Get Heap**, la masa de los montones en un lugar. Un **Bulk Loader** en la boca de un silo llena el remolque parado debajo. Trae el **VH_GrainTrailer**.

## Cosechadora (plugin Farm: Harvester)
Ponga un **Harvester** en el **VH_Harvester**. **Lower Header** baja el cabezal: corta el cultivo maduro por donde pasa, llena la tolva por el rendimiento de la parcela (menos las pérdidas) y deja la paja detrás. Un campo mojado no se corta. **Unload Grain** enciende el tubo sobre el remolque.
