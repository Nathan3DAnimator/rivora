id: machine-wear
kind: howto
title: Desgaste de máquina: pintura gasta, ferrugem, pneu e lama em camadas | Machine wear: chipped paint, rust, tires and layered mud | Desgaste de máquina: pintura gastada, óxido, neumático y barro en capas
keys: desgaste, desgaste de maquina, machine wear, pintura de maquina, machine paint, pintura gasta, pintura velha, chipped paint, arestas gastas, edge wear, ferrugem, rust, metal nu, bare metal, borracha envelhecida, aged rubber, pneu, tire, pneu entupido, tread clogging, vidro sujo, dusty glass, assar desgaste, bake wear, curvatura, curvature, ambient occlusion, poeira, dust, respingo de lama, mud splash, lama seca, caked mud, trator fotorrealista, photorealistic tractor, oxido, barro seco
--- pt
```diagram steps
Malha | Assar Desgaste (ou importar) | Material: tipo de desgaste | Ajustar | Sujeira do ator
```
## O que é
O motor encontra as **arestas**, as **frestas** e a **oclusão** da sua malha e o material usa isso para gastar a máquina: tinta lascada até o metal nas quinas, ferrugem onde o metal aparece e nas frestas, borracha envelhecida, sulcos do pneu cheios de lama, poeira no vidro. Cada superfície usa o seu material e cada valor é seu: os predefinidos são só um ponto de partida.

## Assar o desgaste na malha
- Malhas **importadas** (estáticas) já chegam com o desgaste assado.
- Em qualquer outra, abra a Static Mesh, **Build Settings**, e clique em **Assar Desgaste**. Ajuste **Raio da Aresta**, **Ângulo da Quina**, **Raios de Oclusão** e **Distância da Oclusão** e asse de novo quando quiser. Só precisa da geometria.
- Ao recalcular LODs no visualizador, o desgaste é assado de novo. Malhas refeitas pela Modelagem ou pelo Merge precisam de **Assar Desgaste** outra vez.
- Em malhas até 65 mil triângulos a faixa gasta segue a quina com exatidão (qualidade Alta para cima); em malhas densas vale a curvatura por vértice.

## No material
Material Editor, **Desgaste de Máquina** (material opaco, modelo Default Lit): escolha uma **Predefinição de Desgaste** ou um **Tipo de Desgaste** (Pintura de Máquina, Metal Nu, Borracha Envelhecida, Pneu, Vidro Empoeirado) e ajuste desgaste e largura da aresta, tamanho e contraste das lascas, cor e rugosidade do metal, ferrugem, sujeira das frestas e idade. A tinta gasta perde o verniz e os flocos. Uma **Material Instance** pode marcar **Sobrescrever Desgaste**.

## Sujeira e lama no ator
O desgaste é do material; a sujeira é do **ator** (e do que está preso a ele). Poeira pega mais em cima e nas frestas; o respingo molhado fica baixo, na altura das rodas; a lama seca é clara, fosca e rachada (Épico); o **Pneu** enche os sulcos conforme o entupimento. O plugin **Fazenda: Barro e Sujeira** e a API de plugins controlam hoje a poeira e o respingo; lama seca, entupimento e altura do respingo estão no motor (`dirt_set_levels`, em C). O visual do pneu entupido não muda a tração.

## Qualidade
Baixo: sem desgaste, sujeira simples. Médio: desgaste pela curvatura, 3 camadas. Alto: quina exata e lascas. Épico: rachaduras na lama e poeira no vidro. Cinemático: relevo próprio no pneu entupido. Vidro translúcido não recebe desgaste: use um material opaco para a vidraça empoeirada.

## Prontos no plugin da fazenda
Com **Fazenda: Barro e Sujeira** ligado, em `Plugins/FarmMudDirt/Materials` há exemplos (pintura nova, de trabalho e velha, metal nu e enferrujado, borracha, pneu e vidro). Copie e mude.
--- en
```diagram steps
Mesh | Bake Wear (or import) | Material: wear kind | Tune | The actor's dirt
```
## What it is
The engine finds your mesh's **edges**, **creases** and **occlusion**, and the material wears the machine with them: paint chipped to the metal on the corners, rust where the metal shows and in the creases, aged rubber, tire grooves packed with mud, dust on the glass. Each surface takes its own material and every value is yours: the presets are only a start.

## Bake the wear on a mesh
- **Imported** static meshes come in with the wear baked.
- On any other, open the Static Mesh, **Build Settings**, and press **Bake Wear**. Set **Edge Radius**, **Crease Angle**, **Occlusion Rays** and **Occlusion Distance** and bake again whenever you like. It needs only the geometry.
- Remaking the LODs in the viewer bakes it again. Meshes remade by Modeling or Merge need **Bake Wear** once more.
- Meshes up to 65 thousand triangles wear in an exact band along each crease (High and up); dense ones use the per-vertex curvature.

## In the material
Material Editor, **Machine Wear** (an opaque Default Lit material): pick a **Wear Preset** or a **Wear Kind** (Machine Paint, Bare Metal, Aged Rubber, Tire, Dusty Glass), then tune the edge wear and width, the chips' size and contrast, the metal's color and roughness, rust, crease grime and age. Worn paint loses its coat and flakes. A **Material Instance** may check **Override Wear**.

## The actor's dirt and mud
The wear is the material's; the dirt is the **actor's** (and what is attached to it). Dust gathers on top and in the creases; the wet splash stays low, as high as the wheels throw it; caked mud is lighter, matte and cracked (Epic); a **Tire** fills its grooves by the clog. The **Farm: Mud & Dirt** plugin and the plugin API drive the dust and the splash today; the caked mud, the clog and the splash height are in the engine (`dirt_set_levels`, in C). The clogged tire is a look: the traction stays the same.

## Quality
Low: no wear, the simple dirt. Medium: wear by the curvature, 3 layers. High: the exact edge and the chips. Epic: cracks in the caked mud and dust on the glass. Cinematic: the clogged tire's own relief. Translucent glass takes no wear: use an opaque material for a dusty pane.

## Ready in the farm plugin
With **Farm: Mud & Dirt** on, `Plugins/FarmMudDirt/Materials` holds examples (new, worked and old paint, bare and rusty metal, rubber, tire and glass). Copy them and change them.
--- es
```diagram steps
Malla | Bake Wear (o importar) | Material: tipo de desgaste | Ajustar | La suciedad del actor
```
## Qué es
El motor encuentra las **aristas**, las **grietas** y la **oclusión** de tu malla y el material desgasta la máquina con ellas: pintura saltada hasta el metal en las esquinas, óxido donde asoma el metal y en las grietas, caucho envejecido, surcos del neumático llenos de barro, polvo en el cristal. Cada superficie usa su material y todos los valores son tuyos: los preajustes son solo un comienzo.

## Hornear el desgaste en la malla
- Las mallas estáticas **importadas** llegan con el desgaste ya horneado.
- En cualquier otra, abre la Static Mesh, **Build Settings**, y pulsa **Bake Wear**. Ajusta **Edge Radius**, **Crease Angle**, **Occlusion Rays** y **Occlusion Distance** y vuelve a hornear cuando quieras. Solo necesita la geometría.
- Rehacer los LOD en el visor lo hornea de nuevo. Las mallas rehechas por Modelado o Merge necesitan **Bake Wear** otra vez.
- Las mallas de hasta 65 mil triángulos se desgastan en una franja exacta junto a cada arista (Alto o más); las densas usan la curvatura por vértice.

## En el material
Editor de materiales, **Machine Wear** (material opaco Default Lit): elige un **Wear Preset** o un **Wear Kind** (Machine Paint, Bare Metal, Aged Rubber, Tire, Dusty Glass) y ajusta el desgaste y ancho de la arista, el tamaño y contraste de las desconchaduras, el color y la rugosidad del metal, el óxido, la mugre de las grietas y la edad. La pintura gastada pierde el barniz y las escamas. Una **Material Instance** puede marcar **Override Wear**.

## La suciedad y el barro del actor
El desgaste es del material; la suciedad es del **actor** (y de lo que lleva unido). El polvo se junta arriba y en las grietas; la salpicadura húmeda queda baja, hasta donde la lanzan las ruedas; el barro seco es más claro, mate y agrietado (Épico); un **Neumático** llena sus surcos según el atasco. El plugin **Granja: Barro y Suciedad** y la API de plugins controlan hoy el polvo y la salpicadura; el barro seco, el atasco y la altura de la salpicadura están en el motor (`dirt_set_levels`, en C). El neumático atascado es solo visual: la tracción no cambia.

## Calidad
Bajo: sin desgaste, suciedad simple. Medio: desgaste por la curvatura, 3 capas. Alto: arista exacta y desconchaduras. Épico: grietas en el barro seco y polvo en el cristal. Cinemático: relieve propio del neumático atascado. El cristal translúcido no recibe desgaste: usa un material opaco para un vidrio con polvo.

## Listos en el plugin de la granja
Con **Granja: Barro y Suciedad** activado, `Plugins/FarmMudDirt/Materials` tiene ejemplos (pintura nueva, usada y vieja, metal desnudo y oxidado, caucho, neumático y vidrio). Cópialos y cámbialos.
