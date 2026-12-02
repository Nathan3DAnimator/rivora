id: state-tree
kind: howto
title: Árvore de Estados (State Tree): estados, tarefas e transições | State Tree: states, tasks and transitions | Árbol de Estados (State Tree): estados, tareas y transiciones
keys: state tree, arvore de estados, statetree, estados, states, maquina de estados, state machine, hfsm, tarefa, task, transicao, transition, condicao, condition, avaliador, evaluator, parametro, parameter, utilidade, utility, guarda, guard, patrulha, patrol, alerta, alert, combate, combat, busca, search, st_guard, send state tree event, get state tree state, arbol de estados, rstatetree
--- pt
```diagram steps
Content Browser > Adicionar > Inteligência Artificial > Árvore de Estados | estados com tarefas e transições | IA do pawn: modo State Tree | Play: os estados ativos acesos
```
## O que é
A **Árvore de Estados** (o StateTree da Unreal) junta a máquina de estados com a escolha da Behavior Tree. Cada **estado** tem:
- **Condições de Entrada**: só entra se passarem.
- **Tarefas**: o que ele faz enquanto está ativo (Patrulhar, Ir até o Alvo, Ir Aonde Foi Visto, Esperar, Olhar em Volta, Encarar o Alvo, Definir Velocidade, um evento de Blueprint...).
- **Transições**: para onde vai e quando (Ao Terminar o Estado, Ao Concluir, Ao Falhar, A Cada Quadro com condições, Ao Receber Evento, Depois de um Tempo).
Um estado com filhos escolhe um deles: o **primeiro** cujas condições passam ou o de **maior utilidade** (um parâmetro passado por uma curva).

## Usar num personagem
No componente **IA** do pawn, **AI = State Tree** e escolha o asset. O exemplo **ST_Guard** (Content/AI) patrulha, fica em **alerta** ao ver o jogador, **combate** (corre até ele) e, quando o perde por 1 s, **busca** (vai aonde o viu e olha em volta) antes de voltar a patrulhar.
- **Avaliadores** enchem parâmetros a cada quadro: **TargetDistance**, **LostTime**, **Health**.
- No jogo, o editor acende os estados ativos da IA depurada.

```blueprint
Event On Alarm
  -> Send State Tree Event ( Pawn = Guard, Tag = Alarm )
```
**Get State Tree State** dá o nome do estado ativo (para a animação ou o HUD).
--- en
```diagram steps
Content Browser > Add > Artificial Intelligence > State Tree | states with tasks and transitions | the pawn's AI: State Tree mode | Play: the active states lit
```
## What it is
The **State Tree** (Unreal's StateTree) puts a state machine together with a Behavior Tree's choice. Each **state** has:
- **Enter Conditions**: it is entered only when they pass.
- **Tasks**: what it does while active (Patrol, Move To Target, Move To Last Seen, Wait, Look Around, Face Target, Set Speed, a Blueprint event...).
- **Transitions**: where it goes and when (On State Completed, Succeeded, Failed, On Tick with conditions, On Event, After Time).
A state with children picks one: the **first** whose conditions pass, or the best **utility** (a parameter through a curve).

## Use it on a character
In the pawn's **AI** component, set **AI = State Tree** and pick the asset. The example **ST_Guard** (Content/AI) patrols, goes on **alert** when it sees the player, **fights** (runs at them) and, once it lost them for a second, **searches** (goes where it saw them and looks around) before patrolling again.
- **Evaluators** fill parameters each frame: **TargetDistance**, **LostTime**, **Health**.
- While playing, the editor lights the debugged AI's active states.

```blueprint
Event On Alarm
  -> Send State Tree Event ( Pawn = Guard, Tag = Alarm )
```
**Get State Tree State** gives the active state's name (for the animation or the HUD).
--- es
```diagram steps
Content Browser > Añadir > Inteligencia Artificial > Árbol de Estados | estados con tareas y transiciones | IA del pawn: modo State Tree | Play: los estados activos iluminados
```
## Qué es
El **Árbol de Estados** (el StateTree de Unreal) une la máquina de estados con la elección del Behavior Tree. Cada **estado** tiene:
- **Condiciones de Entrada**: solo entra si se cumplen.
- **Tareas**: lo que hace mientras está activo (Patrullar, Ir hacia el Objetivo, Ir Adonde Fue Visto, Esperar, Mirar Alrededor, Encarar al Objetivo, Establecer Velocidad, un evento de Blueprint...).
- **Transiciones**: adónde va y cuándo (Al Terminar el Estado, Al Completar, Al Fallar, En Cada Fotograma con condiciones, Al Recibir Evento, Después de un Tiempo).
Un estado con hijos elige uno: el **primero** cuyas condiciones se cumplen o el de mayor **utilidad** (un parámetro por una curva).

## Usarlo en un personaje
En el componente **IA** del pawn, **AI = State Tree** y elige el asset. El ejemplo **ST_Guard** (Content/AI) patrulla, se pone en **alerta** al ver al jugador, **combate** (corre hacia él) y, cuando lo pierde 1 s, **busca** (va adonde lo vio y mira alrededor) antes de volver a patrullar.
- Los **Evaluadores** llenan parámetros en cada fotograma: **TargetDistance**, **LostTime**, **Health**.
- En el juego, el editor ilumina los estados activos de la IA depurada.

```blueprint
Event On Alarm
  -> Send State Tree Event ( Pawn = Guard, Tag = Alarm )
```
**Get State Tree State** da el nombre del estado activo (para la animación o el HUD).
