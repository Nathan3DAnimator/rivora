id: shapeshift
kind: howto
title: Trocar de forma em jogo (Shapeshift, Copy Form, voz) | Shapeshifting in the game (Shapeshift, Copy Form, voice) | Cambiar de forma en el juego (Shapeshift, Copy Form, voz)
keys: trocar de forma, shapeshift, cambiar de forma, metamorfo, shapeshifter, cambiaformas, transformar, transform, transformación, transformação, virar outro, become another, copiar forma, copy form, disfarce, disguise, disfraz, retarget ao vivo, live retarget, retarget en vivo, voz, voice, set voice, play voice, copy voice, morph size, lobisomem, werewolf, hombre lobo
--- pt
```diagram steps
Shapeshift: o novo Skeletal Mesh | a pose antiga capturada | retarget ao vivo para o novo esqueleto | mistura até a animação nova (Blend Time) | Morph Size: da altura antiga à sua
```
## O que faz
O nó **Shapeshift** troca o **Skeletal Mesh** de um ator **durante o jogo**, na mesma instância de animação: o Animation Blueprint, a montage e o tempo continuam. A pose do corpo antigo é capturada e levada ao novo esqueleto por um **IK Retargeter** (o do projeto, ou um feito na hora pelos papéis dos ossos: Mixamo, Rigify, Unreal, criaturas...), e o corpo novo sai dessa pose e se mistura na própria animação em **Blend Time**. As animações do esqueleto antigo que o grafo ainda toca passam pelo mesmo retarget.
- **Material**: um nome ou caminho `/Content/...` aplicado sobre as partes do corpo novo (vazio: o do próprio mesh).
- **Morph Size**: o corpo novo começa na altura do antigo e cresce (ou encolhe) até a sua.
- **Copy Form**: pega a forma de outro ator (mesh, materiais das partes, IK Rig, Physics Asset) e a **voz** dele: um metamorfo se passando por alguém.
- **Get Shapeshift Progress**: se está trocando e quanto (0 a 1).

## A voz
**Set Voice** dá a um ator um som (Sound Wave ou Sound Cue pelo nome) e um **Pitch**; **Play Voice** fala com ela, seguindo o ator; **Copy Voice** passa a voz de um para outro.

## Custo
A troca refaz as partes do corpo novo uma vez (poucas dezenas de microssegundos a um milissegundo, conforme o mesh); a mistura custa quase nada por quadro. O retarget ao vivo é feito uma vez por par de formas.

--- en
```diagram steps
Shapeshift: the new Skeletal Mesh | the old pose captured | live retarget onto the new skeleton | blended into the new animation (Blend Time) | Morph Size: from the old height to its own
```
## What it does
The **Shapeshift** node swaps an actor's **Skeletal Mesh** **while the game plays**, on the same animation instance: its Animation Blueprint, montage and time go on. The old body's pose is captured and carried onto the new skeleton by an **IK Retargeter** (the project's, or one made on the spot from the bones' roles: Mixamo, Rigify, Unreal, creatures...), and the new body starts in that pose and blends into its own animation over **Blend Time**. The old skeleton's animations the graph still plays go through the same retarget.
- **Material**: a name or `/Content/...` path set over the new body's parts (empty: the mesh's own).
- **Morph Size**: the new body starts at the old one's height and grows (or shrinks) to its own.
- **Copy Form**: takes another actor's form (mesh, its parts' materials, IK Rig, Physics Asset) and its **voice**: a shapeshifter passing for someone.
- **Get Shapeshift Progress**: whether it is changing and how far (0 to 1).

## The voice
**Set Voice** gives an actor a sound (a Sound Wave or Sound Cue by name) and a **Pitch**; **Play Voice** speaks with it, following the actor; **Copy Voice** passes one's voice to another.

## Cost
The swap builds the new body's parts once (tens of microseconds to a millisecond, by the mesh); the blend costs next to nothing a frame. The live retarget is made once per pair of forms.

--- es
```diagram steps
Shapeshift: el nuevo Skeletal Mesh | la pose anterior capturada | retarget en vivo al nuevo esqueleto | mezcla hasta la animación nueva (Blend Time) | Morph Size: de la altura anterior a la suya
```
## Qué hace
El nodo **Shapeshift** cambia el **Skeletal Mesh** de un actor **mientras el juego corre**, en la misma instancia de animación: su Animation Blueprint, su montage y su tiempo siguen. La pose del cuerpo anterior se captura y se lleva al nuevo esqueleto con un **IK Retargeter** (el del proyecto, o uno hecho al momento por los roles de los huesos: Mixamo, Rigify, Unreal, criaturas...), y el cuerpo nuevo sale de esa pose y se mezcla con su propia animación en **Blend Time**. Las animaciones del esqueleto anterior que el grafo aún toca pasan por el mismo retarget.
- **Material**: un nombre o ruta `/Content/...` aplicado sobre las partes del cuerpo nuevo (vacío: el del propio mesh).
- **Morph Size**: el cuerpo nuevo empieza a la altura del anterior y crece (o encoge) hasta la suya.
- **Copy Form**: toma la forma de otro actor (mesh, materiales de sus partes, IK Rig, Physics Asset) y su **voz**: un cambiaformas haciéndose pasar por alguien.
- **Get Shapeshift Progress**: si está cambiando y cuánto (0 a 1).

## La voz
**Set Voice** da a un actor un sonido (Sound Wave o Sound Cue por nombre) y un **Pitch**; **Play Voice** habla con ella, siguiendo al actor; **Copy Voice** pasa la voz de uno a otro.

## Costo
El cambio arma las partes del cuerpo nuevo una vez (de decenas de microsegundos a un milisegundo, según el mesh); la mezcla casi no cuesta por cuadro. El retarget en vivo se hace una vez por par de formas.

