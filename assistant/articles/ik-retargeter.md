id: ik-retargeter
kind: howto
title: IK Retargeter: animações de um esqueleto em outro | IK Retargeter: one skeleton's animations on another | IK Retargeter: animaciones de un esqueleto en otro
keys: ik retargeter, retarget, retargeting, retargetar, redirecionar animacao, animation retargeting, usar animacao em outro personagem, use animation on another character, mixamo para mannequin, mixamo to mannequin, exportar animacoes, export animations, pose de retarget, retarget pose, pes deslizando, feet sliding, rretarget, redireccionar animacion
--- pt
O **IK Retargeter** faz uma animação feita para um esqueleto tocar em outro (a Mannequin num personagem do Mixamo, do Rigify, da Character Creator...), mesmo com nomes e proporções diferentes.
- **Criar**: no Content Browser, clique com o botão direito na Skeletal Mesh de destino, **Criar > IK Retargeter**. Ele já vem com a Mannequin como origem e os ossos mapeados pelo que cada um é (a detecção de rig: quadril, coluna, braços, pernas), seja qual for o nome deles.
- **Editor** (Janela > IK Retargeter): a origem e o destino, **Mapear Automaticamente**, a tabela do **Mapa de Ossos** (troque um osso à mão) com a **Pose de Retarget** em graus, e a **prévia lado a lado** (a origem em ciano tocando, o destino em laranja).
- **Opções**: **IK nos Pés** (os pés plantam onde a origem planta: sem deslizar), **IK nas Mãos**, **Alinhar Automaticamente** (uma pose T sobre uma pose A) e **Escala da Bacia** (0: pelas alturas do quadril).
- **No jogo**: salvo o retargeter, uma animação da origem tocada no destino (Play Animation, Anim Blueprint, Montage) já sai retargetada.
- **Exportar Animações**: grava toda animação da origem para o destino (RTG_<nome>), prontas para editar.
- **Custo**: 100 personagens retargetados por quadro em menos de 2 ms de CPU.

```diagram steps
Skeletal Mesh de destino | Criar > IK Retargeter | ossos mapeados pelo papel | ajuste o mapa e a pose | animação da origem toca no destino | Exportar Animações
```
--- en
The **IK Retargeter** plays an animation made for one skeleton on another (the Mannequin on a Mixamo, Rigify or Character Creator character...), even with other bone names and proportions.
- **Create**: in the Content Browser, right click the target Skeletal Mesh, **Create > IK Retargeter**. It starts with the Mannequin as the source and the bones mapped by what each one is (the rig detection: hips, spine, arms, legs), whatever they're called.
- **Editor** (Window > IK Retargeter): the source and the target, **Auto Map**, the **Bone Map** table (change a bone by hand) with the **Retarget Pose** in degrees, and the **side by side preview** (the source in cyan playing, the target in orange).
- **Options**: **IK on Feet** (the feet plant where the source's plant: no sliding), **IK on Hands**, **Auto Align** (a T pose onto an A pose) and **Pelvis Scale** (0: by the hips' heights).
- **In the game**: once the retargeter is saved, a source animation played on the target (Play Animation, Anim Blueprint, Montage) is retargeted.
- **Export Animations**: saves every animation of the source for the target (RTG_<name>), ready to edit.
- **Cost**: 100 characters retargeted a frame in under 2 ms of CPU.

```diagram steps
target Skeletal Mesh | Create > IK Retargeter | bones mapped by role | adjust the map and the pose | the source's animation plays on the target | Export Animations
```
--- es
El **IK Retargeter** hace que una animación hecha para un esqueleto se reproduzca en otro (el Mannequin en un personaje de Mixamo, Rigify o Character Creator...), aun con otros nombres y proporciones.
- **Crear**: en el Content Browser, clic derecho en la Skeletal Mesh de destino, **Crear > IK Retargeter**. Viene con el Mannequin como origen y los huesos mapeados por lo que es cada uno (la detección de rig: cadera, columna, brazos, piernas), se llamen como se llamen.
- **Editor** (Ventana > IK Retargeter): el origen y el destino, **Mapear Automáticamente**, la tabla del **Mapa de Huesos** (cambia un hueso a mano) con la **Pose de Retarget** en grados, y la **vista previa lado a lado** (el origen en cian, el destino en naranja).
- **Opciones**: **IK en los Pies** (los pies se plantan donde los del origen: sin deslizar), **IK en las Manos**, **Alinear Automáticamente** (una pose T sobre una pose A) y **Escala de la Pelvis** (0: por las alturas de la cadera).
- **En el juego**: guardado el retargeter, una animación del origen reproducida en el destino (Play Animation, Anim Blueprint, Montage) sale retargeteada.
- **Exportar Animaciones**: guarda cada animación del origen para el destino (RTG_<nombre>), listas para editar.
- **Costo**: 100 personajes retargeteados por fotograma en menos de 2 ms de CPU.

```diagram steps
Skeletal Mesh de destino | Crear > IK Retargeter | huesos mapeados por rol | ajusta el mapa y la pose | la animación del origen se reproduce en el destino | Exportar Animaciones
```
