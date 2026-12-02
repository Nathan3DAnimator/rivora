id: merge-actors
kind: howto
title: Juntar Atores (Merge Actors): várias malhas numa só | Merge Actors: many meshes into one | Fusionar Actores (Merge Actors): varias mallas en una
keys: merge actors, juntar atores, mesclar atores, juntar malhas, merge meshes, combinar malhas, combine meshes, uma malha so, single mesh, menos draws, fewer draws, draw calls, otimizar cena, optimize scene, blockout, static mesh, fusionar actores
--- pt
```diagram steps
Selecione dois ou mais atores Static Mesh | Ator > Juntar Atores | Um ator novo com uma malha só | Ctrl+Z desfaz
```
## O que faz
- **Ator > Juntar Atores** junta as malhas dos atores Static Mesh selecionados num asset só, `Content/Meshes/Merged/SM_Merged_<ator>.rmesh`, como o Merge Actors da Unreal.
- Cada material vira um **slot de material** da malha nova (até 8). Os atores com o mesmo material ficam no mesmo slot, e a malha nova já vem com os LODs feitos.
- O ator novo fica no centro da base da seleção, e os originais saem do nível. **Ctrl+Z** traz os originais de volta.
- Menos draws: no lugar de um ator por peça, fica um ator mais uma peça por material a mais. Numa sala de blockout com dezenas de caixas, isso pesa.

## Bom saber
- Os atores sem material usam as cores do primeiro deles.
- A escala de UV (tiling) de cada ator entra nas UVs da malha nova, então a textura continua igual.
- O custo aparece na barra de status: juntar 3 atores com 2 232 triângulos leva uns 3 ms.
--- en
```diagram steps
Select two or more Static Mesh actors | Actor > Merge Actors | One new actor with a single mesh | Ctrl+Z undoes it
```
## What it does
- **Actor > Merge Actors** joins the selected Static Mesh actors' meshes into one asset, `Content/Meshes/Merged/SM_Merged_<actor>.rmesh`, like Unreal's Merge Actors.
- Each material becomes a **material slot** of the new mesh (up to 8). Actors with the same material share a slot, and the new mesh comes with its LODs made.
- The new actor goes at the bottom middle of the selection, and the originals leave the level. **Ctrl+Z** brings them back.
- Fewer draws: instead of one actor per piece, you get one actor plus one piece per extra material. In a blockout room with dozens of boxes, that adds up.

## Good to know
- Actors without a material use the first one's colors.
- Each actor's UV scale (tiling) goes into the new mesh's UVs, so the texture looks the same.
- The cost shows in the status bar: merging 3 actors with 2,232 triangles takes about 3 ms.
--- es
```diagram steps
Selecciona dos o más actores Static Mesh | Actor > Fusionar Actores | Un actor nuevo con una sola malla | Ctrl+Z lo deshace
```
## Qué hace
- **Actor > Fusionar Actores** une las mallas de los actores Static Mesh seleccionados en un solo asset, `Content/Meshes/Merged/SM_Merged_<actor>.rmesh`, como el Merge Actors de Unreal.
- Cada material pasa a ser un **slot de material** de la malla nueva (hasta 8). Los actores con el mismo material comparten slot, y la malla nueva ya trae sus LODs.
- El actor nuevo queda en el centro de la base de la selección, y los originales salen del nivel. **Ctrl+Z** los recupera.
- Menos draws: en lugar de un actor por pieza, queda un actor más una pieza por cada material extra. En una sala de blockout con decenas de cajas, se nota.

## Bueno saber
- Los actores sin material usan los colores del primero.
- La escala de UV (tiling) de cada actor entra en las UVs de la malla nueva, así que la textura se ve igual.
- El coste aparece en la barra de estado: fusionar 3 actores con 2232 triángulos lleva unos 3 ms.
