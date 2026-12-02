id: coop-world-state
kind: concept
title: Co-op: o estado do mundo compartilhado (solo, portas, veículos, peças, plugins) | Co-op: the shared world state (soil, doors, vehicles, parts, plugins) | Co-op: el estado del mundo compartido (suelo, puertas, vehículos, piezas, plugins)
keys: coop, co-op, cooperativo, cooperative, co op, estado do mundo, world state, solo compartilhado, shared soil, ground field online, porta online, door online, veiculo online, vehicle online, dirigir online, peca solta, loose part, entrar tarde, late join, reconectar, reconnect, net state, net_state_add, plugin online, orcamento de banda, bandwidth budget, prioridade, priority, net_coop
--- pt
```diagram compare
| só o movimento dos atores | com o estado do mundo (co-op)
solo arado, semeado, com sulcos | só no servidor | igual em todas as máquinas
porta, baú, alavanca | cada um vê a sua | o servidor decide e todos veem
veículo (motor, marcha, peças) | só a posição | o estado inteiro; o cliente dirige pelo servidor
peça tirada de um veículo | some no cliente | solta e no mesmo lugar (até 10 cm)
quem entra tarde | vê o nível como começou | recebe o que já mudou
```
O servidor é a autoridade. Além do **movimento dos atores** (que já ia pela conexão), ele divide com os clientes o **estado do mundo ao redor**: cada tipo é um módulo que você liga ou desliga em **Configurações do Projeto > Online > Estado do mundo no co-op**.

## O que vai pela conexão
- **Solo (Ground Field):** as células mexidas (sulcos, arado, semeadura, umidade, plantas deitadas, palha). Um cliente que entra tarde recebe só as faixas que diferem do nível, comprimidas.
- **Portas e alavancas:** aberto ou ligado, quanto, destrancado, usado.
- **Veículos:** motor, marcha, rpm, controles, o valor de cada peça (porta, capô, amortecedor), vida, quebrado, engate, elevação e tomada de força. A posição vai com o movimento dos atores. No cliente o veículo é um **proxy**: não simula nem deixa marcas no solo; o que vale é o servidor.
- **Peças soltas:** uma peça tirada de um veículo vira um ator solto em todas as máquinas e volta a ser peça quando é recolocada.
- **Estado dos plugins:** um bloco de até 64 bytes por ator, que o plugin registra com `net_state_add` (a sala e o passo de um animatrônico, por exemplo).

## O que o cliente pede
O cliente nunca escreve o estado: ele **pede** e o servidor confere (o personagem dele perto o bastante, o banco livre) e aplica; o efeito volta como estado. Pedidos: usar uma porta ou alavanca, entrar e sair de um veículo, dirigir (os controles seguem a cada tick), abrir uma peça, engatar e desengatar. Quem dirige um veículo de um cliente fica **escondido** no servidor enquanto dirige.

## Entrar tarde e reconectar
Quem entra (ou volta) recebe o mundo como ele está, dentro de uma taxa de recuperação maior, e só depois da taxa normal. O servidor só começa a mandar quando o cliente avisa que montou as suas tabelas; sem isso, um pacote mais rápido que a boas-vindas se perderia. O nível precisa ser o mesmo nos dois lados (o servidor compara um hash do Ground Field e dos nomes de portas e veículos): se for diferente, a entrada é recusada.

## Ajustes (por tipo)
| Ajuste | O que faz |
|---|---|
| Ligado | desligado, o tipo não custa nada (nem as tabelas) |
| Taxa (Hz) | quantas vezes por segundo um objeto mudado vai a cada cliente |
| Prioridade | quem vai primeiro quando os bytes do tick acabam |
| Orçamento por cliente (KB/s) | o máximo do co-op por cliente; o movimento dos atores tem o seu |
| Recuperação por cliente (KB/s) | enquanto o cliente que entrou recebe o mundo atual |

Um ator pode ficar de fora (uma porta que só o servidor vê, um veículo de enfeite) com **net_coop_set_actor**.

## Não vai pela conexão (de propósito)
A chuva no solo (cada máquina a sua; vale a do servidor), o visual das plantações, as bordas, a carga das caçambas e os montes, o inventário de um baú, a predição do veículo do cliente (ele dirige com a ida e volta da conexão).

## Teste
`--net-coop-test --net-emu 100,20,5` (no conjunto **net_coop**): o servidor trabalha sozinho, um cliente entra tarde, pede uma porta, uma peça e o carro, sai e volta; 2 s depois do último passo os cinco hashes (solo, portas, veículos, peças soltas, plugins) são iguais, a peça solta está a até 10 cm, nenhum cliente passou de orçamento x 1,1 e o tick do co-op custa até 0,1 ms. Veja também [Multiplayer](article:multiplayer), [Replicação](article:replication-pro), [Solo (Ground Field)](article:ground-field) e [Pneu e solo](article:tire-soil).
--- en
```diagram compare
| only the actors' movement | with the world state (co-op)
plowed, seeded, rutted soil | on the server only | the same on every machine
door, chest, lever | each sees its own | the server decides, all see it
vehicle (engine, gear, parts) | the position only | the whole state; the client drives through the server
part taken off a vehicle | gone on the client | loose, in the same place (within 10 cm)
who joins late | sees the level as it began | gets what has already changed
```
The server is the authority. Besides the **actors' movement** (which already went over the network) it shares the **state of the world around them**: each kind is a module you turn on or off in **Project Settings > Online > Co-op World State**.

## What goes over the network
- **Soil (Ground Field):** the cells that were worked (ruts, plowing, seeding, moisture, lodged plants, straw). A client joining late gets only the bands that differ from the level, compressed.
- **Doors and levers:** open or on, how far, unlocked, used.
- **Vehicles:** engine, gear, rpm, controls, each part's value (door, hood, shock), health, broken, hitch, lift and power take-off. The position rides with the actors' movement. On a client the vehicle is a **proxy**: it does not simulate or leave marks on the soil; the server's state rules.
- **Loose parts:** a part taken off a vehicle becomes a loose actor on every machine and goes back to being a part when it is put on again.
- **Plugin state:** a block of up to 64 bytes per actor, registered by the plugin with `net_state_add` (an animatronic's room and step, for example).

## What a client asks for
A client never writes the state: it **asks**, and the server checks (its character close enough, the seat free) and applies; the effect comes back as state. Requests: use a door or lever, get in and out of a vehicle, drive (the controls follow every tick), open a part, couple and uncouple. Whoever drives a vehicle from a client is **hidden** on the server while driving.

## Joining late and reconnecting
Whoever joins (or comes back) gets the world as it is now, at a higher catch-up rate first and the normal rate after. The server only starts sending when the client says its tables are made; without that, a packet faster than the welcome would be lost. The level must be the same on both sides (the server compares a hash of the Ground Field and of the doors' and vehicles' names): if it differs the join is refused.

## Settings (per kind)
| Setting | What it does |
|---|---|
| On | off, the kind costs nothing (not even its tables) |
| Rate (Hz) | how many times a second a changed object goes to each client |
| Priority | who goes first when a tick's bytes run out |
| Budget per client (KB/s) | the most the co-op may use per client; the actors' movement has its own |
| Catch-up per client (KB/s) | while a client that just joined gets the current world |

An actor can stay out (a door only the server sees, a prop vehicle) with **net_coop_set_actor**.

## What does not go over the network (by design)
The rain on the soil (each machine its own; the server's counts), the crops' looks, the edges, the bins' cargo and the heaps, a chest's inventory, the prediction of a client's vehicle (it drives with the network's round trip).

## Test
`--net-coop-test --net-emu 100,20,5` (the **net_coop** set): the server works alone, a client joins late, asks for a door, a part and the car, leaves and comes back; 2 s after the last step the five hashes (soil, doors, vehicles, loose parts, plugins) are equal, the loose part is within 10 cm, no client went past its budget x 1.1 and the co-op tick costs at most 0.1 ms. See also [Multiplayer](article:multiplayer), [Replication](article:replication-pro), [Ground Field](article:ground-field) and [Tire and soil](article:tire-soil).
--- es
```diagram compare
| solo el movimiento de los actores | con el estado del mundo (co-op)
suelo arado, sembrado, con surcos | solo en el servidor | igual en todas las máquinas
puerta, cofre, palanca | cada uno ve la suya | el servidor decide y todos lo ven
vehículo (motor, marcha, piezas) | solo la posición | el estado completo; el cliente conduce por el servidor
pieza quitada de un vehículo | desaparece en el cliente | suelta y en el mismo lugar (hasta 10 cm)
quien entra tarde | ve el nivel como empezó | recibe lo que ya cambió
```
El servidor es la autoridad. Además del **movimiento de los actores** (que ya iba por la conexión), comparte con los clientes el **estado del mundo a su alrededor**: cada tipo es un módulo que se activa o desactiva en **Project Settings > Online > Co-op World State**.

## Qué va por la conexión
- **Suelo (Ground Field):** las celdas trabajadas (surcos, arado, siembra, humedad, plantas tumbadas, paja). Un cliente que entra tarde recibe solo las franjas que difieren del nivel, comprimidas.
- **Puertas y palancas:** abierto o encendido, cuánto, desbloqueado, usado.
- **Vehículos:** motor, marcha, rpm, controles, el valor de cada pieza (puerta, capó, amortiguador), vida, roto, enganche, elevación y toma de fuerza. La posición va con el movimiento de los actores. En el cliente el vehículo es un **proxy**: no simula ni deja marcas en el suelo; manda el servidor.
- **Piezas sueltas:** una pieza quitada de un vehículo se vuelve un actor suelto en todas las máquinas y vuelve a ser pieza al ponerla de nuevo.
- **Estado de los plugins:** un bloque de hasta 64 bytes por actor, que el plugin registra con `net_state_add` (la sala y el paso de un animatrónico, por ejemplo).

## Qué pide el cliente
El cliente nunca escribe el estado: **pide**, y el servidor comprueba (su personaje lo bastante cerca, el asiento libre) y aplica; el efecto vuelve como estado. Peticiones: usar una puerta o palanca, subir y bajar de un vehículo, conducir (los controles siguen en cada tick), abrir una pieza, enganchar y desenganchar. Quien conduce un vehículo desde un cliente queda **oculto** en el servidor mientras conduce.

## Entrar tarde y reconectar
Quien entra (o vuelve) recibe el mundo tal como está ahora, primero con una tasa de puesta al día mayor y después con la normal. El servidor solo empieza a enviar cuando el cliente avisa que montó sus tablas; sin eso, un paquete más rápido que la bienvenida se perdería. El nivel debe ser el mismo en ambos lados (el servidor compara un hash del Ground Field y de los nombres de puertas y vehículos): si difiere, se rechaza la entrada.

## Ajustes (por tipo)
| Ajuste | Qué hace |
|---|---|
| Activado | apagado, el tipo no cuesta nada (ni sus tablas) |
| Tasa (Hz) | cuántas veces por segundo un objeto cambiado va a cada cliente |
| Prioridad | quién va primero cuando se acaban los bytes del tick |
| Presupuesto por cliente (KB/s) | lo máximo del co-op por cliente; el movimiento de los actores tiene el suyo |
| Puesta al día por cliente (KB/s) | mientras el cliente que entró recibe el mundo actual |

Un actor puede quedar fuera (una puerta que solo ve el servidor, un vehículo de adorno) con **net_coop_set_actor**.

## Qué no va por la conexión (a propósito)
La lluvia sobre el suelo (cada máquina la suya; vale la del servidor), el aspecto de los cultivos, los bordes, la carga de las tolvas y los montones, el inventario de un cofre, la predicción del vehículo del cliente (conduce con la ida y vuelta de la conexión).

## Prueba
`--net-coop-test --net-emu 100,20,5` (el conjunto **net_coop**): el servidor trabaja solo, un cliente entra tarde, pide una puerta, una pieza y el coche, sale y vuelve; 2 s después del último paso los cinco hashes (suelo, puertas, vehículos, piezas sueltas, plugins) son iguales, la pieza suelta está a menos de 10 cm, ningún cliente pasó de su presupuesto x 1,1 y el tick del co-op cuesta como máximo 0,1 ms. Véase también [Multijugador](article:multiplayer), [Replicación](article:replication-pro), [Ground Field](article:ground-field) y [Neumático y suelo](article:tire-soil).
