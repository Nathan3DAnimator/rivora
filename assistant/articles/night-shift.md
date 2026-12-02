id: night-shift
kind: howto
title: Turno da noite: animatrônicos, câmeras de segurança, energia, relógio e portas (plugins de terror) | Night shift: animatronics, security cameras, power, clock and doors (horror plugins) | Turno de noche: animatrónicos, cámaras de seguridad, energía, reloj y puertas (plugins de terror)
keys: turno da noite, night shift, turno de noche, animatrônico, animatronic, animatrónico, câmera de segurança, security camera, cámara de seguridad, monitor, energia, power, energía, gerador, generator, generador, apagão, blackout, apagón, relógio, clock, reloj, 6 am, 6h, noite, night, noche, porta de segurança, security door, puerta de seguridad, duto, vent, conducto, escotilha, hatch, jumpscare, susto, horror, terror, night_shift
--- pt
```diagram steps
Night Clock: 12h às 6h | Animatronic anda pelas salas sem ser visto | Security Monitor: vigiar pela câmera o segura | Security Door: fechar quando ele chega | Power Grid: portas e monitor gastam energia
```
## Os cinco plugins (Editar > Plugins, categoria Gameplay)
- **Horror: Night Shift Clock**: o componente **Night Clock** conta a noite de 12h às 6h (uma hora a cada **Hour Seconds**). Eventos **On Hour** e **On Night Won**; nós **Get Night Time**, **Start Night**, **Stop Night**. O número da noite deixa os animatrônicos mais rápidos.
- **Horror: Animatronic AI**: o componente **Animatronic** anda pelas **Animatronic Rooms** da sua rota (Step 0, 1, 2...). A cada **Move Seconds** tenta avançar, mas **nunca enquanto é visto** (pela vista do jogador ou por uma câmera de segurança num monitor ligado). Na última sala (a que tem **Door**) espera **Attack Seconds**: porta fechada, volta ao começo; aberta, **On Jumpscare** e a noite está perdida.
- **Horror: Security Cameras**: dê a tag **Security.Camera** às câmeras (os nomes dão a ordem) e o componente **Security Monitor** a uma tela com o material **Examples/M_Screen**. **Raise Monitor**, **Switch Camera**, **Next Camera**; a troca pisca chuvisco; **Cut Camera** deixa uma câmera só no chuvisco. Só a câmera mostrada renderiza.
- **Horror: Power & Generator**: um **Power Grid** e um **Power Load** em tudo que gasta (porta fechada, monitor erguido, lâmpadas). Em 0%: o apagão (lâmpadas apagam, portas abrem, monitor desce, **On Power Out**). **Run Generator** num **Generator** devolve energia.
- **Horror: Doors, Vents & Hatches**: **Security Door** numa Porta da Interação: **Set Security Door**, **Toggle Security Door**, **Is Door Closed**. **Vent** num duto: **Seal Vent** impede o animatrônico de passar; **On Vent Noise** quando algo rasteja nele.

## A cena de exemplo
`--scene night_shift`: um escritório com 4 câmeras, 2 portas e dois animatrônicos, a 260 fps em 1440p com o monitor ligado.
--- en
```diagram steps
Night Clock: 12 AM to 6 AM | an Animatronic walks the rooms unseen | Security Monitor: watching it on a camera holds it | Security Door: shut when it arrives | Power Grid: doors and monitor drain power
```
## The five plugins (Edit > Plugins, Gameplay)
- **Horror: Night Shift Clock**: the **Night Clock** component counts the night from 12 AM to 6 AM (an hour every **Hour Seconds**). Events **On Hour** and **On Night Won**; nodes **Get Night Time**, **Start Night**, **Stop Night**. The night's number makes the animatronics faster.
- **Horror: Animatronic AI**: the **Animatronic** component walks the **Animatronic Rooms** of its route (Step 0, 1, 2...). Every **Move Seconds** it tries to step on, but **never while seen** (the player's view, or a security camera on a monitor that is up). At the last room (the one with a **Door**) it waits **Attack Seconds**: door shut, back to the start; open, **On Jumpscare** and the night is lost.
- **Horror: Security Cameras**: tag the cameras **Security.Camera** (their names give the order) and give a screen with the **Examples/M_Screen** material a **Security Monitor**. **Raise Monitor**, **Switch Camera**, **Next Camera**; a switch flashes static; **Cut Camera** leaves a camera on static only. Only the camera shown renders.
- **Horror: Power & Generator**: a **Power Grid**, and a **Power Load** on everything that draws (a door shut, the monitor up, the lamps). At 0%: the blackout (lamps off, doors open, monitor down, **On Power Out**). **Run Generator** on a **Generator** brings power back.
- **Horror: Doors, Vents & Hatches**: a **Security Door** on an Interaction Door: **Set Security Door**, **Toggle Security Door**, **Is Door Closed**. A **Vent** on a duct: **Seal Vent** keeps the animatronic out; **On Vent Noise** when something crawls in it.

## The example scene
`--scene night_shift`: an office with 4 cameras, 2 doors and two animatronics, at 260 fps in 1440p with the monitor on.
--- es
```diagram steps
Night Clock: de 12 a 6 AM | un Animatronic recorre las salas sin ser visto | Security Monitor: vigilarlo por la cámara lo detiene | Security Door: cerrar cuando llega | Power Grid: puertas y monitor gastan energía
```
## Los cinco plugins (Editar > Plugins, Gameplay)
- **Horror: Night Shift Clock**: el componente **Night Clock** cuenta la noche de 12 a 6 AM (una hora cada **Hour Seconds**). Eventos **On Hour** y **On Night Won**; nodos **Get Night Time**, **Start Night**, **Stop Night**. El número de la noche hace más rápidos a los animatrónicos.
- **Horror: Animatronic AI**: el componente **Animatronic** recorre las **Animatronic Rooms** de su ruta (Step 0, 1, 2...). Cada **Move Seconds** intenta avanzar, pero **nunca mientras lo ven** (la vista del jugador o una cámara de seguridad en un monitor encendido). En la última sala (la que tiene **Door**) espera **Attack Seconds**: puerta cerrada, vuelve al inicio; abierta, **On Jumpscare** y la noche está perdida.
- **Horror: Security Cameras**: ponga la etiqueta **Security.Camera** a las cámaras (los nombres dan el orden) y el componente **Security Monitor** a una pantalla con el material **Examples/M_Screen**. **Raise Monitor**, **Switch Camera**, **Next Camera**; el cambio parpadea con estática; **Cut Camera** deja una cámara solo en estática. Solo renderiza la cámara mostrada.
- **Horror: Power & Generator**: un **Power Grid** y un **Power Load** en todo lo que gasta (puerta cerrada, monitor arriba, lámparas). En 0%: el apagón (lámparas apagadas, puertas abiertas, monitor abajo, **On Power Out**). **Run Generator** en un **Generator** devuelve energía.
- **Horror: Doors, Vents & Hatches**: una **Security Door** en una Puerta de la Interacción: **Set Security Door**, **Toggle Security Door**, **Is Door Closed**. Un **Vent** en un conducto: **Seal Vent** impide el paso del animatrónico; **On Vent Noise** cuando algo se arrastra en él.

## La escena de ejemplo
`--scene night_shift`: una oficina con 4 cámaras, 2 puertas y dos animatrónicos, a 260 fps en 1440p con el monitor encendido.
