id: tire-soil
kind: howto
title: Pneu e solo: atolar na lama, patinar e deixar trilha | Tire and soil: getting stuck in mud, slipping and leaving ruts | Neumático y suelo: atascarse en el barro, patinar y dejar rodadas
keys: pneu, tire, tyre, neumático, solo, soil, suelo, lama, mud, barro, atolar, stuck, atascar, afundar, sink, hundir, patinar, slip, wheelspin, patinar, trilha, rut, rodada, rastro, compactação, compaction, compactación, terramecânica, terramechanics, bekker, resistência ao rolamento, rolling resistance, tração, traction, tracción, trator, tractor, off-road, fora de estrada, get vehicle soil state, sink, drive slip
--- pt
```diagram steps
a roda sobre o Landscape | lê o Campo do Solo (tipo, umidade, compactação) | afunda, resiste, perde aderência | deixa trilha e compacta | patinando, cava
```
## O que acontece
Todo veículo com rodas que anda sobre um **Landscape** lê o **Campo do Solo** embaixo de cada roda. Não precisa ligar nada.
- **Afunda** pelo peso, pela largura do pneu e pela maciez do solo. A lama (argila molhada e arada) afunda muito; o chão batido, quase nada.
- **Resiste**: o solo empurrado para o lado freia o veículo. Na lama ele anda menos com o mesmo motor.
- **Aderência** pela coesão e pelo atrito do solo. O pneu patina mais na lama e precisa de mais giro para tracionar.
- **Deixa trilha**: cada roda abaixa e compacta o solo por onde passa. Na passada seguinte, o solo compactado afunda menos.
- **Patinando, cava**: uma roda que gira parada abre um buraco cada vez mais fundo e atola.

Fora do Landscape (caixas, estradas de malha), o pneu se comporta como antes.

## Preparar o terreno
Use **Apply Ground Brush** no Grafo para fazer um atoleiro: **Definir Tipo de Solo** (Argila), **Molhar** com Força 1 e **Arar**. Um solo de **Cascalho** ou **Compactar** faz uma estrada firme.

## Ler no Grafo
**Get Vehicle Soil State** devolve as **Rodas no Solo**, o **Afundamento** (cm), a **Patinação** das rodas de tração (0 a 1) e a **Resistência do Solo** (N). Use para trocar o som, soltar barro ou mostrar "atolado" na tela.
--- en
```diagram steps
the wheel on the Landscape | reads the Ground Field (type, moisture, compaction) | sinks, resists, loses grip | leaves a rut and compacts | spinning, it digs
```
## What happens
Every wheeled vehicle on a **Landscape** reads the **Ground Field** under each wheel. Nothing to turn on.
- It **sinks** by its load, its tire's width and how soft the soil is. Mud (wet, plowed clay) sinks a lot; packed ground, hardly at all.
- It **resists**: the soil pushed aside brakes the vehicle. In mud it goes less far with the same engine.
- **Grip** comes from the soil's cohesion and friction. The tire slips more in mud and needs more spin to pull.
- It **leaves a rut**: each wheel lowers and compacts the soil it rolls over. On the next pass, the packed soil sinks less.
- **Spinning, it digs**: a wheel turning in place opens a deeper and deeper hole and gets stuck.

Off the Landscape (boxes, mesh roads), the tire behaves as before.

## Making the ground
Use **Apply Ground Brush** in a Graph to make a bog: **Set Soil Type** (Clay), **Wet** with Strength 1 and **Plow**. **Gravel** soil or **Compact** makes a firm track.

## Reading it in a Graph
**Get Vehicle Soil State** gives the **Wheels on Soil**, the **Sinkage** (cm), the drive wheels' **Slip** (0 to 1) and the **Soil Resistance** (N). Use them to change the sound, throw mud or show "stuck" on screen.
--- es
```diagram steps
la rueda sobre el Landscape | lee el Campo del Suelo (tipo, humedad, compactación) | se hunde, resiste, pierde agarre | deja rodada y compacta | patinando, cava
```
## Qué pasa
Todo vehículo con ruedas que anda sobre un **Landscape** lee el **Campo del Suelo** bajo cada rueda. No hay que activar nada.
- **Se hunde** por su peso, el ancho del neumático y lo blando del suelo. El barro (arcilla mojada y arada) hunde mucho; el suelo apisonado, casi nada.
- **Resiste**: el suelo empujado a los lados frena el vehículo. En el barro avanza menos con el mismo motor.
- **Agarre** por la cohesión y la fricción del suelo. El neumático patina más en el barro y necesita más giro para traccionar.
- **Deja rodada**: cada rueda baja y compacta el suelo por donde pasa. En la siguiente pasada, el suelo compactado se hunde menos.
- **Patinando, cava**: una rueda que gira sin avanzar abre un hoyo cada vez más hondo y se atasca.

Fuera del Landscape (cajas, caminos de malla), el neumático se comporta como antes.

## Preparar el terreno
Use **Apply Ground Brush** en el Grafo para hacer un lodazal: **Definir Tipo de Suelo** (Arcilla), **Mojar** con Intensidad 1 y **Arar**. Un suelo de **Grava** o **Compactar** hace un camino firme.

## Leerlo en el Grafo
**Get Vehicle Soil State** da las **Ruedas en el Suelo**, el **Hundimiento** (cm), el **Patinaje** de las ruedas motrices (0 a 1) y la **Resistencia del Suelo** (N). Úselos para cambiar el sonido, soltar barro o mostrar "atascado" en pantalla.
