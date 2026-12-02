id: behavior-tree-pro
kind: howto
title: Behavior Tree: Simple Parallel, Run Behavior, tarefas em Grafo e AI MoveTo | Behavior Tree: Simple Parallel, Run Behavior, Graph tasks and AI MoveTo | Behavior Tree: Simple Parallel, Run Behavior, tareas en Grafo y AI MoveTo
keys: behavior tree, arvore de comportamento, simple parallel, paralelo, run behavior, subarvore, subtree, tarefa em blueprint, blueprint task, tarefa em grafo, decorador em blueprint, blueprint decorator, receive execute ai, finish execute, perform condition check, finish condition check, ai moveto, ai move to, on success, on fail, movement result, blocked, aborted, stop movement, limite de nos, node limit, 64 nos
--- pt
```diagram steps
Simple Parallel: tarefa principal + ramo de fundo | Run Behavior: outra árvore como ramo | Tarefa de Grafo: Receive Execute AI ... Finish Execute | AI MoveTo: On Success / On Fail
```
## Simple Parallel
Um composto com dois filhos: o **primeiro** é a tarefa principal (Wait, Move To...); o **segundo** é um ramo que roda **de novo e de novo** enquanto a principal roda (olhar em volta, avisar o time). Termina quando a principal termina, com o resultado dela.

## Run Behavior
Escolha outra Behavior Tree em **Asset de Comportamento**: ela roda como este ramo, no mesmo Blackboard (as chaves dela entram). Dá para montar árvores grandes em pedaços; uma árvore tem quantos nós precisar.

## Tarefas e decoradores em Grafo
- **Tarefa de Grafo**: uma Classe de Grafo com **Event Receive Execute AI** que faz o trabalho e chama **Finish Execute** (Success). Pode esperar (Delay, AI MoveTo) antes de terminar. **Event Receive Abort AI** roda se a árvore a interromper.
- **Decorador de Grafo**: uma Classe de Grafo com **Event Perform Condition Check AI** que responde com **Finish Condition Check** (Result).

## AI MoveTo com resultado
**AI MoveTo** anda até o Destino (ou segue o Ator Alvo) e continua por **On Success** ou **On Fail**; **Movement Result** diz Success, **Blocked** (sem caminho ou preso) ou **Aborted** (outro movimento, **Stop Movement** ou a árvore tomou o lugar).
--- en
```diagram steps
Simple Parallel: main task + background branch | Run Behavior: another tree as a branch | Graph Task: Receive Execute AI ... Finish Execute | AI MoveTo: On Success / On Fail
```
## Simple Parallel
A composite with two children: the **first** is the main task (Wait, Move To...); the **second** is a branch run **over and over** while the main one runs (looking around, telling the team). It ends when the main task ends, with its result.

## Run Behavior
Pick another Behavior Tree in **Behavior Asset**: it runs as this branch, on the same Blackboard (its keys join). Build big trees in pieces; a tree has as many nodes as it needs.

## Tasks and decorators in Graphs
- **Graph Task**: a Graph Class with **Event Receive Execute AI** that does the work and calls **Finish Execute** (Success). It may wait (Delay, AI MoveTo) before it finishes. **Event Receive Abort AI** runs if the tree stops it.
- **Graph Decorator**: a Graph Class with **Event Perform Condition Check AI** that answers with **Finish Condition Check** (Result).

## AI MoveTo with its result
**AI MoveTo** walks to the Destination (or follows the Target Actor) and goes on through **On Success** or **On Fail**; **Movement Result** says Success, **Blocked** (no path, or stuck) or **Aborted** (another move, **Stop Movement** or the tree took its place).
--- es
```diagram steps
Simple Parallel: tarea principal + rama de fondo | Run Behavior: otro árbol como rama | Tarea de Grafo: Receive Execute AI ... Finish Execute | AI MoveTo: On Success / On Fail
```
## Simple Parallel
Un compuesto con dos hijos: el **primero** es la tarea principal (Wait, Move To...); el **segundo** es una rama que se ejecuta **una y otra vez** mientras la principal se ejecuta (mirar alrededor, avisar al equipo). Termina cuando termina la principal, con su resultado.

## Run Behavior
Elige otro Behavior Tree en **Asset de comportamiento**: se ejecuta como esta rama, en el mismo Blackboard (sus claves se añaden). Arma árboles grandes por partes; un árbol tiene tantos nodos como necesite.

## Tareas y decoradores en Grafo
- **Tarea de Grafo**: una Clase de Grafo con **Event Receive Execute AI** que hace el trabajo y llama a **Finish Execute** (Success). Puede esperar (Delay, AI MoveTo) antes de terminar. **Event Receive Abort AI** se ejecuta si el árbol la detiene.
- **Decorador de Grafo**: una Clase de Grafo con **Event Perform Condition Check AI** que responde con **Finish Condition Check** (Result).

## AI MoveTo con su resultado
**AI MoveTo** camina hasta el Destino (o sigue al Actor objetivo) y sigue por **On Success** u **On Fail**; **Movement Result** dice Success, **Blocked** (sin camino o atascado) o **Aborted** (otro movimiento, **Stop Movement** o el árbol tomó su lugar).
