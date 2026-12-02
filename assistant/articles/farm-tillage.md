id: farm-tillage
kind: howto
title: Fazenda: arado, grade, semeadora e pulverizador | Farm: plow, harrow, seeder and sprayer | Granja: arado, grada, sembradora y pulverizador
keys: fazenda, farm, granja, arado, plow, plough, grade, harrow, grada, semeadora, seeder, sembradora, plantadeira, pulverizador, sprayer, adubo, fertilizer, abono, fertilizante, semente, seed, semilla, insumo, supply, tanque, tank, refill implement, get implement supply, set implement ground op, implement supply, farmtillage
--- pt
```diagram steps
Editar > Plugins: Farm: Tillage & Seeding Tools | VH_Plow, VH_DiskHarrow, VH_Seeder, VH_Sprayer no trator | baixar: trabalha a terra | Implement Supply gasta semente e adubo | vazio: para até Refill Implement
```
## O que traz
O plugin **Farm: Tillage & Seeding Tools** traz os implementos do engate de três pontos.
- **Implementos**, que trabalham a terra enquanto andam:
  - **VH_Plow**: três aivecas, 120 cm, ara;
  - **VH_DiskHarrow**: 3 m, gradeia;
  - **VH_Seeder**: 3 m, semeia em fileiras;
  - **VH_Sprayer**: barra de 12 m, aduba sem entrar na terra.
- **Componente Implement Supply**:
  - semente (kg) e adubo (l) nos tanques, gastos pela área trabalhada às taxas em kg/ha e l/ha;
  - vazio, o implemento só puxa e não semeia nem aduba até **Refill Implement**;
  - soma a área trabalhada, em hectares.
- **Nós**: Refill Implement, Get Implement Supply e Set Implement Ground Op (o que as ferramentas fazem agora).
- **Eventos**: On Supply Empty, On Implement Working.
- Os tanques vão no **Save Progress**.

Precisa do trator do plugin Three-Point Hitch & PTO, ou de qualquer veículo com um Engate de três pontos.
--- en
```diagram steps
Edit > Plugins: Farm: Tillage & Seeding Tools | VH_Plow, VH_DiskHarrow, VH_Seeder, VH_Sprayer on the tractor | lowered: it works the ground | Implement Supply spends seed and fertilizer | empty: it stops until Refill Implement
```
## What it brings
The **Farm: Tillage & Seeding Tools** plugin brings the three-point implements.
- **Implements**, which work the ground as they go:
  - **VH_Plow**: three moldboards, 120 cm, plows;
  - **VH_DiskHarrow**: 3 m, harrows;
  - **VH_Seeder**: 3 m, sows in rows;
  - **VH_Sprayer**: a 12 m boom, fertilizes over the ground.
- **Implement Supply** component:
  - seed (kg) and fertilizer (l) in its tanks, spent by the area worked at its rates in kg/ha and l/ha;
  - empty, it only pulls and does not sow or fertilize until **Refill Implement**;
  - it adds up the area worked, in hectares.
- **Nodes**: Refill Implement, Get Implement Supply and Set Implement Ground Op (what its tools do now).
- **Events**: On Supply Empty, On Implement Working.
- The tanks go into **Save Progress**.

It needs the Three-Point Hitch & PTO plugin's tractor, or any vehicle with a three-point Hitch.
--- es
```diagram steps
Editar > Plugins: Farm: Tillage & Seeding Tools | VH_Plow, VH_DiskHarrow, VH_Seeder, VH_Sprayer en el tractor | bajado: trabaja la tierra | Implement Supply gasta semilla y abono | vacío: para hasta Refill Implement
```
## Qué trae
El plugin **Farm: Tillage & Seeding Tools** trae los implementos del enganche de tres puntos.
- **Implementos**, que trabajan la tierra mientras avanzan:
  - **VH_Plow**: tres vertederas, 120 cm, ara;
  - **VH_DiskHarrow**: 3 m, rastrilla;
  - **VH_Seeder**: 3 m, siembra en hileras;
  - **VH_Sprayer**: barra de 12 m, abona sin entrar en la tierra.
- **Componente Implement Supply**:
  - semilla (kg) y abono (l) en los tanques, gastados por el área trabajada a sus tasas en kg/ha y l/ha;
  - vacío, solo tira y no siembra ni abona hasta **Refill Implement**;
  - suma el área trabajada, en hectáreas.
- **Nodos**: Refill Implement, Get Implement Supply y Set Implement Ground Op (lo que hacen sus herramientas ahora).
- **Eventos**: On Supply Empty, On Implement Working.
- Los tanques van en el **Save Progress**.

Necesita el tractor del plugin Three-Point Hitch & PTO, o cualquier vehículo con un Enganche de tres puntos.
