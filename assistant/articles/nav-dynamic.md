id: nav-dynamic
kind: howto
title: NavMesh dinâmica: obstáculos que se movem, Smart Links e tamanhos de agente | Dynamic NavMesh: moving obstacles, Smart Links and agent sizes | NavMesh dinámica: obstáculos que se mueven, Smart Links y tamaños de agente
keys: navmesh dinamica, dynamic navmesh, obstaculo dinamico, dynamic obstacle, is dynamic obstacle, caixa empurrada, pushed crate, porta, door, elevador, elevator, escada, ladder, smart link, link inteligente, nav link, nav link proxy, on smart link reached, set smart link enabled, is smart link enabled, tipo de agente, agent type, supported agents, agente pequeno, small agent, agente grande, large agent, refazer caminho, repath, enlace inteligente, obstaculo dinamico
--- pt
```diagram steps
Ator: Static Mesh > Obstáculo Dinâmico | empurrado no jogo: os tiles dele refeitos nos workers | a IA refaz o caminho
```
## Obstáculo Dinâmico
Na seção **Static Mesh** do ator, marque **Obstáculo Dinâmico** (o *Is Dynamic Obstacle* da Unreal). Durante o jogo, quando ele anda mais que uma célula (uma caixa empurrada, uma porta com física), só os tiles onde estava e onde está são refeitos **nos workers**; a thread do jogo não trava. A IA que estava andando acha outro caminho sozinha.
- Funciona até com **Simular Física** ligado.
- Sem a marca, um ator Movable conta onde o jogo começou (o padrão: mais barato).

## Smart Links
Num **Nav Link Proxy**, ligue **Link Inteligente**: a IA que chega ao começo do link roda o **Evento Ao Chegar no Link Inteligente** do ator (o Agente e o Destino) e então atravessa. Use para abrir uma porta, chamar um elevador, tocar a animação da escada.
- **Link Ativo** desligado: os caminhos não usam o link. No jogo, **Ativar Link Inteligente** (Alvo, Ativo) liga e desliga sem refazer nada; **Link Inteligente Está Ativo** lê.

```blueprint
Event On Smart Link Reached (Agent, Destination)
  -> Set Actor Location ( Target = Door, New Location = Door Open Location )
```

## Tamanhos de agente
Cada tamanho tem a sua NavMesh (os *Supported Agents* da Unreal), escolhida pelo raio da cápsula do Character da IA:
- **Pequeno** (até 25 cm): passa por frestas estreitas.
- **Humano** (até 60 cm): o de sempre.
- **Grande** (mais de 60 cm): dá a volta onde não cabe.
As NavMeshes **Pequeno** e **Grande** só são feitas quando há uma IA desse tamanho no nível. A tecla **P** mostra a do **Humano**.
--- en
```diagram steps
Actor: Static Mesh > Dynamic Obstacle | pushed while playing: its tiles built again on the workers | the AI finds a new path
```
## Dynamic Obstacle
In the actor's **Static Mesh** section, tick **Dynamic Obstacle** (Unreal's *Is Dynamic Obstacle*). While playing, when it moves more than a cell (a pushed crate, a door on physics), only the tiles where it was and where it is are built again **on the workers**; the game thread doesn't hitch. An AI on its way finds another path by itself.
- It works with **Simulate Physics** on too.
- Without it, a Movable actor counts where play started (the default: cheaper).

## Smart Links
On a **Nav Link Proxy**, turn on **Smart Link**: an AI that comes to the link's start runs the actor's **Event On Smart Link Reached** (the Agent and the Destination), then goes across. Use it to open a door, call an elevator, play the ladder's animation.
- **Link Enabled** off: the paths don't use the link. While playing, **Set Smart Link Enabled** (Target, Enabled) turns it on and off with nothing rebuilt; **Is Smart Link Enabled** reads it.

```blueprint
Event On Smart Link Reached (Agent, Destination)
  -> Set Actor Location ( Target = Door, New Location = Door Open Location )
```

## Agent sizes
Each size has its own NavMesh (Unreal's *Supported Agents*), picked by the AI Character's capsule radius:
- **Small** (up to 25 cm): goes through narrow slots.
- **Human** (up to 60 cm): the usual one.
- **Large** (over 60 cm): goes round where it doesn't fit.
The **Small** and **Large** NavMeshes are built only while an AI of that size is in the level. The **P** key shows the **Human** one.
--- es
```diagram steps
Actor: Static Mesh > Obstáculo Dinámico | empujado en el juego: sus tiles rehechos en los workers | la IA busca otro camino
```
## Obstáculo Dinámico
En la sección **Static Mesh** del actor, marca **Obstáculo Dinámico** (el *Is Dynamic Obstacle* de Unreal). Durante el juego, cuando se mueve más de una celda (una caja empujada, una puerta con física), solo los tiles donde estaba y donde está se rehacen **en los workers**; el hilo del juego no se traba. La IA que iba caminando busca otro camino sola.
- Funciona también con **Simular Física** encendido.
- Sin la marca, un actor Movable cuenta donde empezó el juego (lo normal: más barato).

## Smart Links
En un **Nav Link Proxy**, enciende **Enlace Inteligente**: la IA que llega al inicio del enlace ejecuta el **Evento Al Llegar al Enlace Inteligente** del actor (el Agente y el Destino) y luego cruza. Úsalo para abrir una puerta, llamar a un ascensor, tocar la animación de la escalera.
- **Enlace Activo** apagado: los caminos no usan el enlace. En el juego, **Activar Enlace Inteligente** (Objetivo, Activo) lo enciende y apaga sin rehacer nada; **El Enlace Inteligente Está Activo** lo lee.

```blueprint
Event On Smart Link Reached (Agent, Destination)
  -> Set Actor Location ( Target = Door, New Location = Door Open Location )
```

## Tamaños de agente
Cada tamaño tiene su NavMesh (los *Supported Agents* de Unreal), elegida por el radio de la cápsula del Character de la IA:
- **Pequeño** (hasta 25 cm): pasa por rendijas estrechas.
- **Humano** (hasta 60 cm): el de siempre.
- **Grande** (más de 60 cm): rodea donde no cabe.
Las NavMesh **Pequeño** y **Grande** solo se hacen cuando hay una IA de ese tamaño en el nivel. La tecla **P** muestra la del **Humano**.
