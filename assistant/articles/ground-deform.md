id: ground-deform
kind: howto
title: Solo que deforma, subsolador e terreno irregular | Deformable soil, subsoiler and rough ground | Suelo deformable, subsolador y terreno irregular
keys: malha fina, fine mesh, malla fina, refinamento, refinement, refinamiento, deformável, deformable, deformable, deformar, deform, deformar, sulco, furrow, surco, trilha de roda, rut, rodera, buraco, hole, hoyo, monte, mound, montículo, relevo, relief, relieve, subsolador, subsoiler, subsolador, escarificador, ripper, compactação, compaction, compactación, haste, shank, brazo, irregular, rough, irregular, solavanco, bump, bache, suspensão, suspension, suspensión, trepidação, shake, vibración, landscape deformable, vtool subsoiler, ground surface
--- pt
```diagram steps
Trabalhar o solo (arar, cavar, passar a roda) | a malha fina aparece sozinha perto da câmera e o chão muda de verdade | as rodas leem a mesma superfície | VH_Subsoiler quebra a compactação funda | a cabine sacode mais no arado que na grade e na estrada
```
## Chão que deforma (N16)
Não há nada a marcar. Onde o Ground Field é trabalhado, perto da câmera, o Landscape ganha sozinho blocos de malha fina (uns 13 cm perto, 26 cm mais longe), feitos em segundo plano e trocados aos poucos, sem travar nem saltar. Cada vértice sobe ou desce pelo solo: o sulco do arado, a trilha da roda, o buraco cavado e o monte aparecem na forma do chão, não só na cor. Longe, o relevo continua desenhado pela luz, como antes. As rodas, os implementos e a física leem a mesma superfície, então o pneu pisa no fundo do sulco que você vê. **Deformable** no Landscape gera o landscape inteiro fino de uma vez. Sem Ground Field trabalhado, nada muda e não há custo. As sombras por raio usam um viés que cobre o relevo. Um chão feito de Static Mesh não deforma: o Ground Field vive na grade de um Landscape.

## Subsolador (plugin Farm: Tillage & Seeding Tools)
**VH_Subsoiler** traz quatro hastes que trabalham de 35 a 60 cm. É o implemento mais pesado de puxar: a força cresce com a profundidade, a velocidade e o quanto o solo está compactado, e num chão duro o trator patina. Ele quebra a compactação funda, levanta a terra em cristas e torrões e deixa a marca de cada haste.

## Terreno irregular
Cada célula tem um relevo miúdo pelo estágio, pelo tipo de solo e pela compactação: arado é o mais irregular, gradeado menos, a estrada e o solo compactado são lisos. Os pneus largos tocam o chão em vários pontos e a suspensão segue o relevo, então a cabine e o implemento sacodem mais no arado que na grade, e mais na grade que na estrada. É o mesmo relevo que o chão Deformable desenha.
--- en
```diagram steps
Work the soil (plow, dig, drive over it) | the fine mesh comes by itself near the camera and the ground really changes | the wheels read the same surface | VH_Subsoiler breaks the deep compaction | the cab shakes more on plowed soil than on harrowed soil or a road
```
## Ground that deforms (N16)
There is nothing to tick. Where the Ground Field is worked, near the camera, the Landscape gets fine mesh blocks by itself (about 13 cm near, 26 cm farther), made in the background and swapped in gradually, with no hitch and no pop. Each vertex rises or sinks by the soil: the plow's furrow, the wheel's rut, the dug hole and the mound show in the ground's shape, not only its color. Far away, the relief is still drawn by the lighting, as before. The wheels, the implements and the physics read the same surface, so the tire steps in the bottom of the furrow you see. **Deformable** on the Landscape makes the whole landscape fine at once. With no worked Ground Field nothing changes and nothing costs. The ray traced shadows use a bias that covers the relief. A floor made of a Static Mesh does not deform: the Ground Field lives on a Landscape's grid.

## Subsoiler (plugin Farm: Tillage & Seeding Tools)
**VH_Subsoiler** has four shanks that work from 35 to 60 cm deep. It is the heaviest implement to pull: the draft grows with the depth, the speed and how compacted the soil is, and on hard ground the tractor slips. It breaks the deep compaction, lifts the soil in ridges and clods and leaves each shank's mark.

## Rough ground
Each cell has a small relief by its stage, its soil type and its compaction: plowed soil is the roughest, harrowed less, the road and packed soil are smooth. Wide tires touch the ground at several points and the suspension follows the relief, so the cab and the implement shake more on plowed soil than on harrowed soil, and more on harrowed soil than on the road. It is the same relief the Deformable ground draws.
--- es
```diagram steps
Trabajar el suelo (arar, cavar, pasar la rueda) | la malla fina aparece sola cerca de la cámara y el suelo cambia de verdad | las ruedas leen la misma superficie | VH_Subsoiler rompe la compactación profunda | la cabina se sacude más en lo arado que en lo gradeado y en la carretera
```
## Suelo que se deforma (N16)
No hay nada que marcar. Donde se trabaja el Ground Field, cerca de la cámara, el Landscape recibe solo bloques de malla fina (unos 13 cm cerca, 26 cm más lejos), hechos en segundo plano y cambiados poco a poco, sin tirones ni saltos. Cada vértice sube o baja según el suelo: el surco del arado, la rodera, el hoyo cavado y el montículo se ven en la forma del suelo, no solo en el color. Lejos, el relieve sigue dibujado por la luz, como antes. Las ruedas, los aperos y la física leen la misma superficie, así que el neumático pisa el fondo del surco que usted ve. **Deformable** en el Landscape hace fino todo el landscape de una vez. Sin Ground Field trabajado, nada cambia y no cuesta nada. Las sombras por rayo usan un sesgo que cubre el relieve. Un suelo hecho de Static Mesh no se deforma: el Ground Field vive en la cuadrícula de un Landscape.

## Subsolador (plugin Farm: Tillage & Seeding Tools)
**VH_Subsoiler** trae cuatro brazos que trabajan de 35 a 60 cm. Es el apero más pesado de tirar: la fuerza crece con la profundidad, la velocidad y lo compactado que esté el suelo, y en suelo duro el tractor patina. Rompe la compactación profunda, levanta la tierra en crestas y terrones y deja la marca de cada brazo.

## Terreno irregular
Cada celda tiene un relieve fino según su estado, su tipo de suelo y su compactación: lo arado es lo más irregular, lo gradeado menos, la carretera y el suelo compactado son lisos. Los neumáticos anchos tocan el suelo en varios puntos y la suspensión sigue el relieve, así que la cabina y el apero se sacuden más en lo arado que en lo gradeado, y más en lo gradeado que en la carretera. Es el mismo relieve que dibuja el suelo Deformable.
