id: blueprint-function-library
kind: howto
title: Blueprint Function Library: funções que qualquer Blueprint chama | Blueprint Function Library: functions any Blueprint calls | Blueprint Function Library: funciones que cualquier Blueprint llama
keys: function library, biblioteca de funcoes, blueprint function library, rbfl, funcao estatica, static function, funcao global, global function, reutilizar funcao, reuse function, utilidades, utilities, helper, chamar funcao de outro blueprint, call function library, bpfl
--- pt
```diagram steps
Content Browser > Adicionar > Blueprint > Blueprint Function Library | Crie as funções (entradas e saídas) | Em qualquer grafo: clique direito > Bibliotecas de Funções | Compile e jogue
```
## Como funciona
- Uma **Blueprint Function Library** (`.rbfl`, como a da Unreal) guarda funções que não pertencem a nenhum ator: cálculos, conversões, regras do jogo usadas em vários lugares.
- Abra o asset (duplo clique), adicione funções com o **+** e monte cada uma com o **Function Entry** (as entradas) e o **Return Node** (as saídas). Uma função da biblioteca pode chamar outra da mesma biblioteca.
- Em qualquer Blueprint, o menu do botão direito tem **Bibliotecas de Funções > <a sua biblioteca>**: o nó **Call Function** já vem com os pinos da função.
- Na compilação, as funções usadas entram no código de cada classe que as chama. O custo da chamada é o mesmo de uma função da própria classe.

## Bom saber
- Uma biblioteca não tem variáveis: o que a função precisa entra pelos parâmetros, e o que ela produz sai pelos resultados. Ler uma variável dentro dela dá erro de compilação.
- Chamou uma função que não existe na biblioteca? O erro diz o nome da função e da biblioteca.
- Num **script em Real**, chame pelo nome da biblioteca: `BPFL_Math.Triple(4)` (ou só `Triple(4)`, se nenhum método ou função da engine tiver esse nome). Os argumentos seguem os parâmetros da função.
- Salvou a biblioteca? Os nós que a chamam atualizam os pinos; compile as classes para usar a versão nova.
--- en
```diagram steps
Content Browser > Add > Blueprint > Blueprint Function Library | Make its functions (inputs and outputs) | In any graph: right click > Function Libraries | Compile and play
```
## How it works
- A **Blueprint Function Library** (`.rbfl`, like Unreal's) holds functions that belong to no actor: math, conversions, game rules used in many places.
- Open the asset (double-click), add functions with **+** and build each one between its **Function Entry** (the inputs) and its **Return Node** (the outputs). A library function can call another function of the same library.
- In any Blueprint, the right-click menu has **Function Libraries > <your library>**: the **Call Function** node comes with the function's pins.
- At compile time the functions in use go into the code of each class that calls them. A call costs the same as calling one of the class's own functions.

## Good to know
- A library has no variables: what a function needs comes in through its parameters, and what it makes goes out through its results. Reading a variable inside one is a compile error.
- Called a function that isn't in the library? The error names the function and the library.
- In a **Real script**, call it by the library's name: `BPFL_Math.Triple(4)` (or just `Triple(4)` when no method or engine function has that name). The arguments follow the function's parameters.
- When you save the library, the nodes that call it refresh their pins; compile the classes to use the new version.
--- es
```diagram steps
Explorador de contenidos > Añadir > Blueprint > Blueprint Function Library | Crea sus funciones (entradas y salidas) | En cualquier grafo: clic derecho > Bibliotecas de Funciones | Compila y juega
```
## Cómo funciona
- Una **Blueprint Function Library** (`.rbfl`, como la de Unreal) guarda funciones que no pertenecen a ningún actor: cálculos, conversiones, reglas del juego usadas en muchos sitios.
- Abre el asset (doble clic), añade funciones con **+** y arma cada una entre su **Function Entry** (las entradas) y su **Return Node** (las salidas). Una función de la biblioteca puede llamar a otra de la misma biblioteca.
- En cualquier Blueprint, el menú del clic derecho tiene **Bibliotecas de Funciones > <tu biblioteca>**: el nodo **Call Function** ya trae los pines de la función.
- Al compilar, las funciones usadas entran en el código de cada clase que las llama. Una llamada cuesta lo mismo que una función de la propia clase.

## Bueno saber
- Una biblioteca no tiene variables: lo que la función necesita entra por sus parámetros, y lo que produce sale por sus resultados. Leer una variable dentro de ella es un error de compilación.
- ¿Llamaste a una función que no está en la biblioteca? El error dice el nombre de la función y de la biblioteca.
- En un **script en Real**, llama con el nombre de la biblioteca: `BPFL_Math.Triple(4)` (o solo `Triple(4)`, si ningún método ni función del motor tiene ese nombre). Los argumentos siguen los parámetros de la función.
- Al guardar la biblioteca, los nodos que la llaman actualizan sus pines; compila las clases para usar la versión nueva.
