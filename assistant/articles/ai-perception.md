id: ai-perception
kind: howto
title: Percepção da IA: quem ela vê, ouve e lembra | AI Perception: what the AI sees, hears and remembers | Percepción de la IA: qué ve, oye y recuerda
keys: percepcao, perception, ai perception, stimuli source, fonte de estimulos, estimulo, stimulus, ver ator, see actor, qualquer ator, any actor, afiliacao, affiliation, amigo, friend, inimigo, enemy, neutro, neutral, time, team, esquecer, forget, max age, idade maxima, on target perception updated, on target perception forgotten, get perceived actors, sentido, sense, visao, sight, audicao, hearing, dano, damage
--- pt
```diagram steps
Ator: Detalhes > Adicionar > AI Perception Stimuli Source | IA: Detecção por Afiliação e Idade Máxima | Grafo do pawn: On Target Perception Updated
```
## Qualquer ator pode ser visto
No ator (uma caixa, um item, um alarme), **Detalhes > Adicionar > AI Perception Stimuli Source**: marque **Registrar para Visão** (e **Audição**) e o **Time do Estímulo**. O jogador e as outras IAs já são fontes.

## Amigo, inimigo, neutro
O mesmo time é **amigo**, outro time é **inimigo**, sem time é **neutro** (o jogador sem time é inimigo de todos). No componente **IA**, **Detecção por Afiliação** diz quem ela percebe; **só um inimigo vira o alvo** (TargetActor).

## Idade e esquecimento
Cada sentido guarda há quanto tempo percebeu cada ator: a visão enquanto vê, a audição e o dano no momento. Passada a **Idade Máxima** de todos os sentidos (a da visão é a Max Age de cima; **Idade Máxima da Audição** e **do Dano** embaixo), o ator é esquecido.

## No Grafo
- **Event On Target Perception Updated**: o Ator, o Sentido (Sight, Hearing, Damage), se foi **Percebido com Sucesso** agora, o local e a idade.
- **Event On Target Perception Forgotten**: o ator esquecido.
- **Get Perceived Actors** (Sentido vazio: todos os que ainda lembra).
--- en
```diagram steps
Actor: Details > Add > AI Perception Stimuli Source | AI: Detection by Affiliation and Max Age | The pawn's Graph: On Target Perception Updated
```
## Any actor can be seen
On the actor (a crate, an item, an alarm), **Details > Add > AI Perception Stimuli Source**: tick **Register for Sight** (and **Hearing**) and set its **Stimuli Team**. The player and the other AIs are sources already.

## Friend, enemy, neutral
The same team is a **friend**, another team an **enemy**, no team **neutral** (the player without a team is everyone's enemy). In the **AI** component, **Detection by Affiliation** says whom it perceives; **only an enemy becomes its target** (TargetActor).

## Age and forgetting
Each sense keeps how long ago it perceived each actor: sight while it sees, hearing and damage at the moment. Past the **Max Age** of every sense (sight's is the Max Age above; **Hearing Max Age** and **Damage Max Age** below), the actor is forgotten.

## In the Graph
- **Event On Target Perception Updated**: the Actor, the Sense (Sight, Hearing, Damage), whether it is **Successfully Sensed** now, the location and the age.
- **Event On Target Perception Forgotten**: the actor forgotten.
- **Get Perceived Actors** (Sense empty: every one it still remembers).
--- es
```diagram steps
Actor: Detalles > Añadir > AI Perception Stimuli Source | IA: Detección por afiliación y Edad máxima | Grafo del pawn: On Target Perception Updated
```
## Cualquier actor puede ser visto
En el actor (una caja, un objeto, una alarma), **Detalles > Añadir > AI Perception Stimuli Source**: marca **Registrar para la vista** (y **el oído**) y su **Equipo del estímulo**. El jugador y las otras IA ya son fuentes.

## Aliado, enemigo, neutral
El mismo equipo es **aliado**, otro equipo **enemigo**, sin equipo **neutral** (el jugador sin equipo es enemigo de todos). En el componente **IA**, **Detección por afiliación** dice a quién percibe; **solo un enemigo se vuelve su objetivo** (TargetActor).

## Edad y olvido
Cada sentido guarda hace cuánto percibió a cada actor: la vista mientras ve, el oído y el daño en el momento. Pasada la **Edad máxima** de todos los sentidos (la de la vista es la Max Age de arriba; **Edad máxima de la audición** y **del daño** abajo), el actor se olvida.

## En el Grafo
- **Event On Target Perception Updated**: el Actor, el Sentido (Sight, Hearing, Damage), si está **Percibido con éxito** ahora, la ubicación y la edad.
- **Event On Target Perception Forgotten**: el actor olvidado.
- **Get Perceived Actors** (Sentido vacío: todos los que aún recuerda).
