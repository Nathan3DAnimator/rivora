id: game-tests
kind: howto
title: Testes do Jogo: testes automatizados com Assert | Game Tests: automated tests with Assert | Pruebas del Juego: pruebas automatizadas con Assert
keys: game tests, testes do jogo, testes automatizados, automated tests, functional test, automation, assert, assert true, assert equal, finish test, event run test, teste unitario, unit test, regressao, regression, junit, ci, integracao continua, continuous integration, --game-tests, pruebas del juego
--- pt
```diagram steps
Uma classe de Blueprint com Event Run Test | Assert True / Assert Equal conferem | Finish Test encerra | Ferramentas > Testes do Jogo > Rodar Testes
```
## Escrever um teste
- Qualquer classe de Blueprint (ou script) com um **Event Run Test** é um teste do jogo, como o Functional Test da Unreal.
- No evento, faça o que o teste precisa (crie atores, chame funções, espere com **Delay**) e confira com **Assert True** (Condition e Message) e **Assert Equal (Float)** (Actual, Expected, Tolerance, Message).
- **Finish Test** encerra o teste com Passed e uma mensagem. Sem Finish Test, o teste acaba quando não tem mais nada esperando (Delay, timer, Timeline).
- Um teste **falha** num assert que não vale ou quando passa o **Time Limit**. O Time Limit é uma variável float com esse nome; sem ela, são 10 segundos.

## Rodar
- **Ferramentas > Testes do Jogo > Rodar Testes** joga o nível e roda cada teste, um depois do outro: cria o ator, roda o Event Run Test, espera e apaga o ator. A lista mostra Passou ou Falhou com a mensagem, e o filtro escolhe os testes pelo nome.
- Na linha de comando: `rivora.exe --project <projeto> --game-tests [filtro] --game-tests-junit relatorio.xml`. O código de saída é 1 quando algum teste falha, e o relatório JUnit vai para o seu CI.
- Fora de um teste, um assert que não vale vira um aviso no Registro de Saída: dá para deixá-los no jogo como verificações.
--- en
```diagram steps
A Blueprint class with an Event Run Test | Assert True / Assert Equal check | Finish Test ends it | Tools > Game Tests > Run Tests
```
## Writing a test
- Any Blueprint (or script) class with an **Event Run Test** is a game test, like Unreal's Functional Test.
- In the event, do what the test needs (spawn actors, call functions, wait with **Delay**) and check with **Assert True** (Condition and Message) and **Assert Equal (Float)** (Actual, Expected, Tolerance, Message).
- **Finish Test** ends the test with Passed and a message. Without Finish Test, the test ends when nothing of its own is waiting anymore (a Delay, a timer, a Timeline).
- A test **fails** at an assert that doesn't hold or when its **Time Limit** passes. The Time Limit is a float variable with that name; without one, it is 10 seconds.

## Running them
- **Tools > Game Tests > Run Tests** plays the level and runs each test, one after another: it spawns the actor, runs its Event Run Test, waits and removes the actor. The list shows Passed or Failed with the message, and the filter picks the tests by name.
- From the command line: `rivora.exe --project <project> --game-tests [filter] --game-tests-junit report.xml`. The exit code is 1 when any test fails, and the JUnit report goes to your CI.
- Outside a test, an assert that doesn't hold is a warning in the Output Log: you can keep them in the game as checks.
--- es
```diagram steps
Una clase de Blueprint con Event Run Test | Assert True / Assert Equal comprueban | Finish Test la termina | Herramientas > Pruebas del Juego > Ejecutar Pruebas
```
## Escribir una prueba
- Cualquier clase de Blueprint (o script) con un **Event Run Test** es una prueba del juego, como el Functional Test de Unreal.
- En el evento, haz lo que la prueba necesita (crea actores, llama funciones, espera con **Delay**) y comprueba con **Assert True** (Condition y Message) y **Assert Equal (Float)** (Actual, Expected, Tolerance, Message).
- **Finish Test** termina la prueba con Passed y un mensaje. Sin Finish Test, la prueba acaba cuando ya no tiene nada pendiente (un Delay, un timer, una Timeline).
- Una prueba **falla** en un assert que no se cumple o cuando pasa su **Time Limit**. El Time Limit es una variable float con ese nombre; sin ella, son 10 segundos.

## Ejecutarlas
- **Herramientas > Pruebas del Juego > Ejecutar Pruebas** juega el nivel y ejecuta cada prueba, una tras otra: crea el actor, ejecuta su Event Run Test, espera y quita el actor. La lista muestra Pasó o Falló con el mensaje, y el filtro elige las pruebas por nombre.
- Desde la línea de comandos: `rivora.exe --project <proyecto> --game-tests [filtro] --game-tests-junit informe.xml`. El código de salida es 1 cuando alguna prueba falla, y el informe JUnit va a tu CI.
- Fuera de una prueba, un assert que no se cumple es un aviso en el Registro de Salida: puedes dejarlos en el juego como comprobaciones.
