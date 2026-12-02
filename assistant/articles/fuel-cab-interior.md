id: fuel-cab-interior
kind: howto
title: Combustível, fluidos e cabine que funciona | Fuel, fluids and a working cab | Combustible, fluidos y una cabina que funciona
keys: diesel, combustível, fuel, combustible, arla, def, adblue, óleo, oil, aceite, tanque, tank, depósito, abastecer, refuel, repostar, bomba, pump, surtidor, consumo, consumption, cabine, cab, cabina, painel, dashboard, tablero, botão, button, botón, interior, assento, seat, asiento, olhar livre, free look, mirada libre, get fluids, refuel, set cab view, press dashboard button, fuel pump, cab interior
--- pt
```diagram steps
O motor queima diesel pela potência | o ARLA vai junto | sem diesel ele morre | a bomba enche o tanque | na cabine, o painel mostra e os botões ligam
```
## Combustível e fluidos (plugin Farm: Fuel & Fluids)
Ponha **Fuel & Fluids** no veículo. O motor queima diesel pela potência que entrega agora (a TDP também), pelo BSFC (g/kWh), mais a marcha lenta (Idle Burn). O **ARLA** (DEF) vai na proporção DEF Ratio do diesel, e o **óleo** cai com as horas. Sem diesel, o motor morre e não liga (**On Out of Fuel**). Sem ARLA, a potência cai para DEF Derate (**On DEF Empty**). Com óleo abaixo de 20%, o motor gasta quatro vezes mais rápido (**On Low Oil**).

## Abastecer
Uma **Fuel Pump** num ator enche o veículo parado dentro do seu Range, na vazão Rate (L/min), enquanto está ativa (ou enquanto a alavanca ou o botão dela está ligado). O nó **Refuel** põe litros direto, e **Get Fluids** mostra os níveis.

## Cabine (plugin Farm: Cab Interior)
Ponha **Cab Interior** no veículo. Com **Cab View**, quem dirige vê do assento (Seat X/Y/Z) e olha em volta com o mouse. O **Dashboard** é um Plane com Widget Component no veículo, que anda junto com ele. Os textos Speed, RPM, Gear e Power e as barras Fuel e Health se atualizam sozinhos. Os botões **Engine**, **PTO** e **Hitch** são clicados pelo olhar e pelo botão esquerdo. **Press Dashboard Button** aperta um botão por código.
--- en
```diagram steps
The engine burns diesel by its power | the DEF goes with it | out of diesel it stalls | the pump fills the tank | in the cab, the dashboard shows it and its buttons work
```
## Fuel and fluids (plugin Farm: Fuel & Fluids)
Put **Fuel & Fluids** on the vehicle. The engine burns diesel by the power it gives now (the PTO's too), at its BSFC (g/kWh), plus its idle (Idle Burn). The **DEF** goes at DEF Ratio of the diesel, and the **oil** drops with the hours. Out of diesel, the engine stalls and won't start (**On Out of Fuel**). Out of DEF, its power drops to DEF Derate (**On DEF Empty**). With the oil below 20%, the engine wears four times faster (**On Low Oil**).

## Refueling
A **Fuel Pump** on an actor fills a vehicle stopped within its Range, at its Rate (L/min), while it is active (or while its lever or button is on). The **Refuel** node pours liters straight in, and **Get Fluids** shows the levels.

## The cab (plugin Farm: Cab Interior)
Put **Cab Interior** on the vehicle. With **Cab View**, the driver sees from the seat (Seat X/Y/Z) and looks around with the mouse. The **Dashboard** is a Plane with a Widget Component on the vehicle, so it rides with it. The Speed, RPM, Gear and Power texts and the Fuel and Health bars update by themselves. The **Engine**, **PTO** and **Hitch** buttons are clicked by the look and the left button. **Press Dashboard Button** presses one from code.
--- es
```diagram steps
El motor quema diésel según su potencia | el AdBlue va con él | sin diésel se cala | el surtidor llena el depósito | en la cabina, el tablero lo muestra y sus botones funcionan
```
## Combustible y fluidos (plugin Farm: Fuel & Fluids)
Ponga **Fuel & Fluids** en el vehículo. El motor quema diésel según la potencia que da ahora (la de la toma de fuerza también), a su BSFC (g/kWh), más el ralentí (Idle Burn). El **AdBlue** (DEF) va en la proporción DEF Ratio del diésel, y el **aceite** baja con las horas. Sin diésel, el motor se cala y no arranca (**On Out of Fuel**). Sin AdBlue, la potencia baja a DEF Derate (**On DEF Empty**). Con el aceite por debajo del 20%, el motor se gasta cuatro veces más rápido (**On Low Oil**).

## Repostar
Un **Fuel Pump** en un actor llena el vehículo parado dentro de su Range, al caudal Rate (L/min), mientras está activo (o mientras su palanca o su botón está encendido). El nodo **Refuel** echa litros directamente, y **Get Fluids** muestra los niveles.

## La cabina (plugin Farm: Cab Interior)
Ponga **Cab Interior** en el vehículo. Con **Cab View**, el conductor ve desde el asiento (Seat X/Y/Z) y mira alrededor con el ratón. El **Dashboard** es un Plane con Widget Component en el vehículo, así que va con él. Los textos Speed, RPM, Gear y Power y las barras Fuel y Health se actualizan solos. Los botones **Engine**, **PTO** y **Hitch** se pulsan con la mirada y el botón izquierdo. **Press Dashboard Button** pulsa uno desde código.
