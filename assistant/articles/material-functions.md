id: material-functions
kind: howto
title: Material Editor: desfazer, copiar e colar, comentários, busca e Material Functions | Material Editor: undo, copy and paste, comments, search and Material Functions | Material Editor: deshacer, copiar y pegar, comentarios, búsqueda y Material Functions
keys: material function, funcao de material, função de material, rmatfunc, function input, function output, entrada da funcao, saida da funcao, reutilizar nos, reuse nodes, desfazer, undo, refazer, redo, ctrl+z, ctrl+y, copiar, copy, colar, paste, duplicar, duplicate, ctrl+c, ctrl+v, ctrl+d, comentario, comment, caixa de comentario, comment box, reroute, buscar nos, find nodes, ctrl+f, material editor
--- pt
```diagram steps
Content Browser > Adicionar > Material > Material Function | Entradas e saída no grafo dela | No material: nó Material Function | Escolha a função nos Detalhes
```
## Editar o grafo
- **Ctrl+Z** desfaz e **Ctrl+Y** (ou Ctrl+Shift+Z) refaz qualquer edição: nó criado ou apagado, link, valor, arrasto, comentário. São 64 passos por material, e um arrasto inteiro conta como um passo.
- **Ctrl+C** copia os nós selecionados com os links entre eles. **Ctrl+V** cola onde está o mouse, inclusive em outro material. **Ctrl+D** duplica ao lado. A Material Output nunca fica em dobro.
- **C** cria uma **caixa de comentário** em volta da seleção. Arrastar pelo título leva junto os nós de dentro, o canto muda o tamanho, um duplo clique no título troca o texto e a cor, e **Delete** apaga a caixa.
- **Ctrl+F** busca nós pelo nome, rótulo, parâmetro ou imagem. **Enter** vai para o próximo e centraliza a vista nele.
- O **Reroute** (digite "reroute" no menu Adicionar) só organiza os fios.

## Material Functions (como na Unreal)
- Uma função é um asset `.rmatfunc` com nós **Function Input** (o Rótulo é o nome, mais Tipo e Ordem) e **Function Output**. Ela é editada no mesmo Material Editor (duplo clique no Content Browser).
- No material, o nó **Material Function** chama a função. Nos Detalhes você escolhe qual; os pinos ganham os nomes das entradas e saídas dela, e uma entrada sem ligação usa o valor do nó.
- No bake, a função é posta no lugar dos nós dela: o resultado é o mesmo de montar os nós à mão, sem custo a mais no jogo. Salvou a função? Os materiais que a usam são assados de novo.
--- en
```diagram steps
Content Browser > Add > Material > Material Function | Its inputs and output in its graph | In the material: a Material Function node | Pick the function in the Details
```
## Editing the graph
- **Ctrl+Z** undoes and **Ctrl+Y** (or Ctrl+Shift+Z) redoes any edit: a node added or deleted, a link, a value, a drag, a comment. You get 64 steps per material, and a whole drag counts as one step.
- **Ctrl+C** copies the selected nodes with the links between them. **Ctrl+V** pastes them at the mouse, into another material too. **Ctrl+D** duplicates them beside. The Material Output is never doubled.
- **C** puts a **comment box** around the selection. Drag its title to move it with the nodes inside, drag its corner to resize it, double-click its title to change its text and color, and press **Delete** to remove it.
- **Ctrl+F** finds nodes by their name, label, parameter or image. **Enter** goes to the next one and centers the view on it.
- The **Reroute** node (type "reroute" in the Add menu) only tidies the wires.

## Material Functions (as in Unreal)
- A function is a `.rmatfunc` asset with **Function Input** nodes (the Label is the name, plus a Type and an Order) and **Function Output** nodes. It is edited in the same Material Editor (double-click it in the Content Browser).
- In a material, the **Material Function** node calls it. Pick which one in the Details; its pins take the function's input and output names, and an unlinked input uses the node's value.
- At bake time the function's nodes go in its place: the result is the same as putting the nodes there by hand, with no extra cost in the game. When you save the function, the materials that use it bake again.
--- es
```diagram steps
Explorador de contenidos > Añadir > Material > Material Function | Sus entradas y salida en su grafo | En el material: nodo Material Function | Elige la función en Detalles
```
## Editar el grafo
- **Ctrl+Z** deshace y **Ctrl+Y** (o Ctrl+Shift+Z) rehace cualquier edición: un nodo creado o borrado, un enlace, un valor, un arrastre, un comentario. Son 64 pasos por material, y un arrastre entero cuenta como un paso.
- **Ctrl+C** copia los nodos seleccionados con los enlaces entre ellos. **Ctrl+V** los pega donde está el ratón, también en otro material. **Ctrl+D** los duplica al lado. La Material Output nunca queda duplicada.
- **C** crea una **caja de comentario** alrededor de la selección. Arrastra su título para moverla con los nodos de dentro, su esquina para cambiar el tamaño, haz doble clic en el título para cambiar el texto y el color, y pulsa **Supr** para borrarla.
- **Ctrl+F** busca nodos por su nombre, etiqueta, parámetro o imagen. **Enter** va al siguiente y centra la vista en él.
- El nodo **Reroute** (escribe "reroute" en el menú Añadir) solo ordena los cables.

## Material Functions (como en Unreal)
- Una función es un asset `.rmatfunc` con nodos **Function Input** (la Etiqueta es el nombre, más un Tipo y un Orden) y **Function Output**. Se edita en el mismo Material Editor (doble clic en el Explorador de contenidos).
- En un material, el nodo **Material Function** la llama. Elige cuál en Detalles; sus pines toman los nombres de las entradas y salidas de la función, y una entrada sin enlace usa el valor del nodo.
- Al hornear, los nodos de la función se ponen en su lugar: el resultado es el mismo que montar los nodos a mano, sin coste extra en el juego. Al guardar la función, los materiales que la usan se hornean de nuevo.
