id: eqs
kind: howto
title: EQS: a IA escolhe um lugar (cobertura, fuga) | EQS: the AI picks a place (cover, flight) | EQS: la IA elige un lugar (cobertura, huida)
keys: eqs, environment query, consulta de ambiente, rquery, cobertura, cover, esconder, hide, fugir, fuga, flee, flight, lugar, place, melhor ponto, best point, gerador, generator, grade, grid, anel, ring, teste, test, linha de visada, line of sight, run eqs query, get eqs result, eqs_findcover, eqs_flee, consulta del entorno, cobertura
--- pt
```diagram steps
um gerador faz pontos (grade, anel, NavMesh, atores) | testes filtram e dão nota | o melhor ponto | Run EQS Query > Move To
```
## O que é
O **EQS** (Environment Query System da Unreal) responde "para onde eu vou?". Uma **Consulta EQS** (`.rquery`) tem:
- um **Gerador**: uma grade, anéis, pontos ao acaso na NavMesh ou os atores de uma classe ou tag, em volta de quem consulta ou do alvo;
- **Testes**: Distância, Ângulo, Linha de Visada, Comprimento do Caminho, Tem a Tag. Cada um **filtra** (tira itens) e/ou **pontua** (de 0 a 1, vezes o Fator de Pontuação).
O resultado é o melhor item, ou um dos 25% melhores ao acaso.

## Exemplos prontos (Content/AI)
- **EQS_FindCover**: uma grade em volta da IA, **escondida do alvo** (Linha de Visada), a 3 m ou mais dele, a mais perto da IA.
- **EQS_Flee**: anéis em volta da IA, o mais longe dos atores chamados **Enemy**.

## Usar
- Na **Behavior Tree**: tarefa **Run EQS Query** (Modelo de Consulta, Chave de Resultado), depois **Move To** nessa chave.
- Na **Árvore de Estados**: tarefa **Ir ao Resultado da Consulta**.
- No Grafo: **Run EQS Query** devolve um Request; **Get EQS Result** lê o Status, o Location e o Actor um quadro ou dois depois.
A consulta roda nos **workers**, não na thread do jogo. No Play, a tecla **'** mostra os pontos: verde é bom, vermelho é ruim, cinza ficou de fora.
--- en
```diagram steps
a generator makes points (grid, ring, NavMesh, actors) | tests filter and score | the best point | Run EQS Query > Move To
```
## What it is
The **EQS** (Unreal's Environment Query System) answers "where do I go?". An **EQS Query** (`.rquery`) has:
- a **Generator**: a grid, rings, random points on the NavMesh or the actors of a class or tag, round the querier or its target;
- **Tests**: Distance, Angle, Line of Sight, Path Length, Has Tag. Each one **filters** (items out) and/or **scores** (0 to 1, times its Scoring Factor).
The result is the best item, or one of the best quarter at random.

## Ready examples (Content/AI)
- **EQS_FindCover**: a grid round the AI, **hidden from the target** (Line of Sight), 3 m or more from it, the nearest to the AI.
- **EQS_Flee**: rings round the AI, the farthest from the actors named **Enemy**.

## Use it
- In a **Behavior Tree**: the task **Run EQS Query** (Query Template, Result Key), then **Move To** that key.
- In a **State Tree**: the task **Move To Query Result**.
- In a Graph: **Run EQS Query** gives a Request; **Get EQS Result** reads its Status, Location and Actor a frame or two later.
The query runs on the **workers**, not on the game thread. While playing, the **'** key shows the points: green good, red bad, grey filtered out.
--- es
```diagram steps
un generador hace puntos (cuadrícula, anillo, NavMesh, actores) | las pruebas filtran y puntúan | el mejor punto | Run EQS Query > Move To
```
## Qué es
El **EQS** (Environment Query System de Unreal) responde "¿adónde voy?". Una **Consulta EQS** (`.rquery`) tiene:
- un **Generador**: una cuadrícula, anillos, puntos al azar en la NavMesh o los actores de una clase o etiqueta, alrededor de quien consulta o de su objetivo;
- **Pruebas**: Distancia, Ángulo, Línea de Visión, Longitud del Camino, Tiene la Etiqueta. Cada una **filtra** (saca elementos) y/o **puntúa** (de 0 a 1, por su Factor de Puntuación).
El resultado es el mejor elemento, o uno del 25% mejor al azar.

## Ejemplos listos (Content/AI)
- **EQS_FindCover**: una cuadrícula alrededor de la IA, **oculta del objetivo** (Línea de Visión), a 3 m o más de él, la más cercana a la IA.
- **EQS_Flee**: anillos alrededor de la IA, lo más lejos de los actores llamados **Enemy**.

## Usarlo
- En un **Behavior Tree**: la tarea **Run EQS Query** (Plantilla de Consulta, Clave de Resultado), luego **Move To** a esa clave.
- En un **Árbol de Estados**: la tarea **Ir al Resultado de la Consulta**.
- En un Grafo: **Run EQS Query** da un Request; **Get EQS Result** lee su Status, Location y Actor uno o dos fotogramas después.
La consulta corre en los **workers**, no en el hilo del juego. En el juego, la tecla **'** muestra los puntos: verde bueno, rojo malo, gris filtrado.
