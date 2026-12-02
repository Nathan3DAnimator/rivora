id: hot-reload-breakpoints
kind: howto
title: Hot reload no Play e breakpoints condicionais | Hot reload in the Play and conditional breakpoints | Hot reload en el Play y breakpoints condicionales
keys: hot reload, recarregar, recompilar jogando, compile while playing, live coding, trocar codigo jogando, manter variaveis, keep variables, breakpoint condicional, conditional breakpoint, hit count, contagem de acertos, condicao, condition, depurador, debugger, parar quando, break when, script no play
--- pt
```diagram steps
Jogando: mude o Blueprint ou o script | Compile (ou salve o script) | As instâncias trocam de código | As variáveis continuam com os valores
```
## Hot reload no Play
- Compilou um Blueprint, ou salvou um script (Real, C#, Python, C), com o jogo rodando? Os atores vivos da classe passam a rodar o código novo **sem sair do Play**.
- As variáveis mantêm os valores pelo nome (mesmo tipo e tamanho). Uma variável nova começa com o padrão dela, e uma que mudou de tipo também.
- O que estava esperando recomeça do zero: Delays, timers e Timelines (o lugar deles era o código antigo).
- Se o código novo não compila, os atores seguem com o código anterior e o erro aparece como sempre.
- Custa menos de 2 ms para 100 atores.

## Breakpoints condicionais e por contagem
- No **Depurador de Blueprint** (ou pelo clique direito no nó > **Condição do Breakpoint...**), cada breakpoint da lista tem dois campos:
  - **Condição**: uma variável da instância, um operador e um valor, por exemplo `Health < 10`, `State == 2` ou `Alive == false`. O jogo só para quando ela vale.
  - **Contagem**: o breakpoint para a partir dessa passagem, por exemplo na 50ª vez que um laço passa por ali. Ao lado aparecem as passagens até agora.
- A condição só é conferida quando o nó é alcançado: o resto do código não fica mais lento.
--- en
```diagram steps
Playing: change the Blueprint or the script | Compile (or save the script) | The instances switch code | The variables keep their values
```
## Hot reload in the Play
- Compiled a Blueprint, or saved a script (Real, C#, Python, C), while the game runs? The class's live actors start running the new code **without leaving the Play**.
- The variables keep their values by name (same type and size). A new variable starts at its default, and so does one whose type changed.
- Whatever was waiting starts over: Delays, timers and Timelines (their place was in the old code).
- If the new code doesn't compile, the actors keep running the code they had and the error shows as usual.
- It costs under 2 ms for 100 actors.

## Conditional and hit-count breakpoints
- In the **Blueprint Debugger** (or from the node's right click > **Breakpoint Condition...**), each breakpoint in the list has two fields:
  - **Condition**: a variable of the instance, an operator and a value, such as `Health < 10`, `State == 2` or `Alive == false`. The game stops only when it holds.
  - **Hit Count**: the breakpoint stops from that pass on, say the 50th time a loop goes through it. The passes so far show beside it.
- The condition is only checked when the node is reached: the rest of the code doesn't get slower.
--- es
```diagram steps
Jugando: cambia el Blueprint o el script | Compila (o guarda el script) | Las instancias cambian de código | Las variables mantienen sus valores
```
## Hot reload en el Play
- ¿Compilaste un Blueprint, o guardaste un script (Real, C#, Python, C), con el juego en marcha? Los actores vivos de la clase pasan a ejecutar el código nuevo **sin salir del Play**.
- Las variables mantienen sus valores por nombre (mismo tipo y tamaño). Una variable nueva empieza con su valor por defecto, y también una que cambió de tipo.
- Lo que estaba esperando empieza de nuevo: Delays, timers y Timelines (su lugar estaba en el código viejo).
- Si el código nuevo no compila, los actores siguen con el código anterior y el error aparece como siempre.
- Cuesta menos de 2 ms para 100 actores.

## Breakpoints condicionales y por conteo
- En el **Depurador de Blueprint** (o con el clic derecho en el nodo > **Condición del Breakpoint...**), cada breakpoint de la lista tiene dos campos:
  - **Condición**: una variable de la instancia, un operador y un valor, por ejemplo `Health < 10`, `State == 2` o `Alive == false`. El juego solo se detiene cuando se cumple.
  - **Conteo**: el breakpoint se detiene a partir de ese paso, por ejemplo la vez 50 que un bucle pasa por ahí. Al lado aparecen los pasos hasta ahora.
- La condición solo se comprueba cuando se llega al nodo: el resto del código no se vuelve más lento.
