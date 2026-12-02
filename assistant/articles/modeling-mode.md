id: modeling-mode
kind: howto
title: Modo Modelagem: extrudar, inset, chanfrar, laço de arestas, espelhar e booleanos | Modeling Mode: extrude, inset, bevel, edge loop, mirror and booleans | Modo Modelado: extruir, inset, biselar, bucle de aristas, espejar y booleanos
keys: modeling mode, modo modelagem, modelar, modeling, polyedit, polygroup, polygroups, extrudar, extrude, extrusao, inset, chanfrar, chanfro, bevel, laco de arestas, edge loop, loop cut, inserir aresta, espelhar, mirror, booleano, boolean, uniao, union, subtrair, subtract, intersecao, intersect, csg, apagar faces, delete faces, mesclar faces, merge faces, shift+5, blockout, editar malha, edit mesh
--- pt
```diagram steps
Shift+5 (Modo Modelagem) | Selecione um ator Static Mesh | Clique nas faces na viewport (Shift soma, Ctrl tira) | Extrudar, Inset, Chanfrar... no painel Modos
```
## Como funciona
- **Shift+5** (ou o menu de modos da barra de ferramentas, ou o painel **Modos**) liga o Modo Modelagem, como o Modeling Mode da Unreal. Ele edita a malha do ator selecionado.
- As faces são escolhidas por **PolyGroup**: um grupo de triângulos que você clica e edita junto (numa caixa, cada lado é um). O grupo sob o mouse fica com o contorno verde e os selecionados com o laranja. **Gerar PolyGroups** divide a malha de novo pelo ângulo (1 grau junta só as faces planas).
- A primeira mudança grava a malha num asset próprio, `Content/Meshes/Modeling/SM_<ator>.rmesh` (o asset original nunca é sobrescrito), e o ator passa a usá-lo. As mudanças seguintes regravam esse asset.

## As ferramentas
- **Extrudar**: empurra as faces selecionadas para fora pela distância (negativa: para dentro), com faces laterais novas. Uma malha fechada continua fechada.
- **Inset**: encolhe as faces para dentro das bordas e deixa um anel de faces novas (bom para depois extrudar um painel).
- **Chanfrar**: chanfra as bordas das faces a 45 graus pela largura.
- **Apagar Faces** abre um buraco; **Mesclar Faces** junta os PolyGroups selecionados num só.
- **Inserir Laço de Arestas**: um plano no eixo e na posição escolhidos corta todas as faces que atravessa. A forma continua igual, só com mais arestas.
- **Espelhar**: copia a malha pelo plano do eixo que passa no pivô dela; as faces que estavam no plano somem, e as duas metades ficam ligadas.
- **Booleano**: selecione um segundo ator (Shift+clique) e escolha **União**, **Subtrair** ou **Interseção**. O resultado vira a malha do ator editado, e o segundo ator sai do nível (a não ser com **Manter o Segundo Ator**).
- **Ctrl+Z / Ctrl+Y** desfazem e refazem as operações do modo (32 passos). Fora do modo, o Ctrl+Z do nível desfaz a troca da malha do ator.

## Bom saber
- Só o primeiro slot de material de uma malha com vários é editado.
- O custo aparece no painel e na barra de status: extrudar uma grade de 51 200 triângulos leva uns 6 ms, e um booleano de duas caixas leva 0,1 ms.
- Para modelar de verdade (personagens, peças orgânicas), o caminho continua sendo o Tlender: exporte e importe aqui.
--- en
```diagram steps
Shift+5 (Modeling Mode) | Select a Static Mesh actor | Click its faces in the viewport (Shift adds, Ctrl removes) | Extrude, Inset, Bevel... in the Modes panel
```
## How it works
- **Shift+5** (or the toolbar's modes menu, or the **Modes** panel) turns on the Modeling Mode, like Unreal's Modeling Mode. It edits the selected actor's mesh.
- You pick faces by **PolyGroup**: a group of triangles you click and edit together (each side of a box is one). The group under the mouse gets a green outline and the selected ones an orange outline. **Generate PolyGroups** splits the mesh again by the angle (1 degree joins only flat faces).
- The first change saves the mesh as an asset of its own, `Content/Meshes/Modeling/SM_<actor>.rmesh` (the original asset is never overwritten), and the actor starts using it. Later changes save over that asset.

## The tools
- **Extrude**: pushes the selected faces out by the distance (negative: in), with new side faces. A closed mesh stays closed.
- **Inset**: shrinks the faces inside their edges and leaves a ring of new faces (good before extruding a panel).
- **Bevel**: chamfers the faces' edges at 45 degrees by the width.
- **Delete Faces** opens a hole; **Merge Faces** joins the selected PolyGroups into one.
- **Insert Edge Loop**: a plane on the chosen axis and position cuts every face it crosses. The shape stays the same, with more edges.
- **Mirror**: copies the mesh across the plane of the axis through its pivot; the faces that lay on the plane go away and the two halves are joined.
- **Boolean**: select a second actor (Shift+click) and pick **Union**, **Subtract** or **Intersect**. The result becomes the edited actor's mesh, and the second actor leaves the level (unless **Keep the Second Actor** is on).
- **Ctrl+Z / Ctrl+Y** undo and redo the mode's operations (32 steps). Outside the mode, the level's Ctrl+Z undoes the actor's mesh change.

## Good to know
- Only the first material slot of a mesh with several is edited.
- The cost shows in the panel and the status bar: extruding a 51,200 triangle grid takes about 6 ms, and a boolean of two boxes takes 0.1 ms.
- For real modeling (characters, organic pieces), the way is still Tlender: export it and import it here.
--- es
```diagram steps
Shift+5 (Modo Modelado) | Selecciona un actor Static Mesh | Haz clic en sus caras en el viewport (Shift añade, Ctrl quita) | Extruir, Inset, Biselar... en el panel Modos
```
## Cómo funciona
- **Shift+5** (o el menú de modos de la barra de herramientas, o el panel **Modos**) activa el Modo Modelado, como el Modeling Mode de Unreal. Edita la malla del actor seleccionado.
- Las caras se eligen por **PolyGroup**: un grupo de triángulos que haces clic y editas junto (cada lado de una caja es uno). El grupo bajo el ratón tiene el contorno verde y los seleccionados el naranja. **Generar PolyGroups** divide la malla de nuevo por el ángulo (1 grado une solo las caras planas).
- El primer cambio guarda la malla en un asset propio, `Content/Meshes/Modeling/SM_<actor>.rmesh` (el asset original nunca se sobrescribe), y el actor pasa a usarlo. Los cambios siguientes guardan sobre ese asset.

## Las herramientas
- **Extruir**: empuja las caras seleccionadas hacia fuera por la distancia (negativa: hacia dentro), con caras laterales nuevas. Una malla cerrada sigue cerrada.
- **Inset**: encoge las caras dentro de sus bordes y deja un anillo de caras nuevas (bueno antes de extruir un panel).
- **Biselar**: bisela los bordes de las caras a 45 grados por el ancho.
- **Borrar Caras** abre un agujero; **Fusionar Caras** une los PolyGroups seleccionados en uno.
- **Insertar Bucle de Aristas**: un plano en el eje y la posición elegidos corta todas las caras que atraviesa. La forma sigue igual, con más aristas.
- **Espejar**: copia la malla por el plano del eje que pasa por su pivote; las caras que estaban en el plano desaparecen y las dos mitades quedan unidas.
- **Booleano**: selecciona un segundo actor (Shift+clic) y elige **Unión**, **Restar** o **Intersección**. El resultado es la malla del actor editado, y el segundo actor sale del nivel (salvo con **Mantener el Segundo Actor**).
- **Ctrl+Z / Ctrl+Y** deshacen y rehacen las operaciones del modo (32 pasos). Fuera del modo, el Ctrl+Z del nivel deshace el cambio de malla del actor.

## Bueno saber
- Solo se edita el primer slot de material de una malla con varios.
- El coste aparece en el panel y en la barra de estado: extruir una cuadrícula de 51 200 triángulos lleva unos 6 ms, y un booleano de dos cajas 0,1 ms.
- Para modelar de verdad (personajes, piezas orgánicas), el camino sigue siendo Tlender: exporta e importa aquí.
