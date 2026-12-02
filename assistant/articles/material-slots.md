id: material-slots
kind: concept
title: Slots de material: vários materiais numa malha | Material slots: several materials on one mesh | Ranuras de material: varios materiales en una malla
keys: slot de material, material slot, element, elemento, varios materiais, several materials, multi material, multimaterial, secao, section, submesh, submalha, material por parte, material per part, varios materiales, ranura de material
--- pt
Uma Static Mesh pode ter **vários materiais**: cada parte dela (uma **seção**) tem o seu **slot de material**. Um carro com lataria, vidro e pneus continua sendo **um asset e um ator**.
- **Importar**: um objeto com vários materiais (OBJ com `usemtl`, glTF com primitivas, FBX, .tlend) vira uma malha com uma seção por material. Os materiais do arquivo já vão para os slots.
- **Details > Materials**: **Material** é o slot 0; cada outra seção aparece como **Slot de Material 1, 2...**. Vazio: o material da própria malha.
- Cada seção é desenhada e iluminada como uma malha: sombras, raios, colisão e o contorno da seleção valem para o ator inteiro.
- Até 8 seções por malha. Arquivos de versões antigas continuam abrindo.

```diagram steps
um objeto com vários materiais | importar: uma malha com seções | um ator | Details: um slot por seção | cada seção com o seu material
```
--- en
A Static Mesh can have **several materials**: each part of it (a **section**) has its **material slot**. A car with its body, glass and tires stays **one asset and one actor**.
- **Import**: an object with several materials (OBJ with `usemtl`, glTF primitives, FBX, .tlend) becomes one mesh with a section per material. The file's materials go into the slots.
- **Details > Materials**: **Material** is slot 0; each other section shows as **Material Slot 1, 2...**. Empty: the mesh's own material.
- Each section is drawn and lit like a mesh: shadows, rays, collision and the selection's outline cover the whole actor.
- Up to 8 sections per mesh. Files from older versions still open.

```diagram steps
an object with several materials | import: one mesh with sections | one actor | Details: a slot per section | each section its own material
```
--- es
Una Static Mesh puede tener **varios materiales**: cada parte suya (una **sección**) tiene su **ranura de material**. Un coche con carrocería, vidrio y neumáticos sigue siendo **un asset y un actor**.
- **Importar**: un objeto con varios materiales (OBJ con `usemtl`, primitivas de glTF, FBX, .tlend) se convierte en una malla con una sección por material. Los materiales del archivo van a las ranuras.
- **Details > Materials**: **Material** es la ranura 0; cada otra sección aparece como **Ranura de Material 1, 2...**. Vacío: el material de la propia malla.
- Cada sección se dibuja e ilumina como una malla: sombras, rayos, colisión y el contorno de la selección valen para el actor entero.
- Hasta 8 secciones por malla. Los archivos de versiones antiguas siguen abriéndose.

```diagram steps
un objeto con varios materiales | importar: una malla con secciones | un actor | Details: una ranura por sección | cada sección con su material
```
