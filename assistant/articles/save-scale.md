id: save-scale
kind: howto
title: Salvar listas, atores, plugins e mundos grandes | Saving arrays, actors, plugins and big worlds | Guardar listas, actores, plugins y mundos grandes
keys: salvar array, save array, salvar lista, save list, salvar ator, save actor reference, referencia a ator, actor reference, savegame array, @savegame, map, set, salvar mapa, chunk de save, save chunk, plugin save, delta, deltas, save grande, big save, mundo grande, save em escala, guardar lista, guardar actor
--- pt
```diagram steps
variável @savegame: array, mapa ou ator | Save Progress / Save Game to Slot | carregar: a lista e o ator de volta
```
## O que entra no save
Uma variável marcada **SaveGame** (`@savegame` nos scripts) agora pode ser:
- um **Array**, um **Set** ou um **Map** de números, vetores, textos ou atores;
- uma **referência a ator**: o save guarda a chave do **Salvável** do ator (ou o nome dele) e, ao carregar, aponta de novo para o mesmo ator.

```real
class Mochila extends Actor
    @savegame
    var itens: string[]
    @savegame
    var companheiro: Actor
```

## Plugins e mundos grandes
- Um plugin pode gravar um bloco próprio no save (`add_save_chunk` na API de plugin): ele vai junto com o **Save Progress** e o **Save Game to Slot**.
- Dados grandes (um campo do chão, uma grade) são salvos como **delta**: só os pedaços que mudaram em relação ao nível (`delta_write` / `delta_apply`).
- Saves de versões antigas continuam abrindo.
--- en
```diagram steps
a @savegame variable: array, map or actor | Save Progress / Save Game to Slot | load: the list and the actor back
```
## What goes into the save
A variable marked **SaveGame** (`@savegame` in scripts) can now be:
- an **Array**, a **Set** or a **Map** of numbers, vectors, text or actors;
- an **actor reference**: the save keeps the actor's **Saveable** key (or its name) and, on load, points at the same actor again.

```real
class Backpack extends Actor
    @savegame
    var items: string[]
    @savegame
    var companion: Actor
```

## Plugins and big worlds
- A plugin can write a block of its own into the save (`add_save_chunk` in the plugin API): it goes with **Save Progress** and **Save Game to Slot**.
- Big data (a ground field, a grid) is saved as a **delta**: only the parts that changed from the level (`delta_write` / `delta_apply`).
- Saves from older versions still open.
--- es
```diagram steps
variable @savegame: array, mapa o actor | Save Progress / Save Game to Slot | cargar: la lista y el actor de vuelta
```
## Qué entra en el guardado
Una variable marcada **SaveGame** (`@savegame` en los scripts) ahora puede ser:
- un **Array**, un **Set** o un **Map** de números, vectores, textos o actores;
- una **referencia a actor**: el guardado conserva la clave del **Guardable** del actor (o su nombre) y, al cargar, vuelve a apuntar al mismo actor.

```real
class Mochila extends Actor
    @savegame
    var objetos: string[]
    @savegame
    var companero: Actor
```

## Plugins y mundos grandes
- Un plugin puede escribir un bloque propio en el guardado (`add_save_chunk` en la API de plugins): va con **Save Progress** y **Save Game to Slot**.
- Los datos grandes (un campo del suelo, una cuadrícula) se guardan como **delta**: solo las partes que cambiaron respecto al nivel (`delta_write` / `delta_apply`).
- Los guardados de versiones antiguas siguen abriéndose.
