id: mesh-paint
kind: howto
title: Mesh Paint: pintar cor por vértice e mistura de texturas | Mesh Paint: painting vertex colors and texture blends | Mesh Paint: pintar color por vértice y mezcla de texturas
keys: mesh paint, pintar malha, pintar vertice, cor por vertice, vertex color, vertex paint, pintura de vertice, texture blend, mistura de texturas, misturar texturas, blend textures, pincel, brush, queda, falloff, preencher, fill, apagar, erase, shift+4, color attribute, musgo, sujeira, dirt, moss, canal, channel
--- pt
```diagram steps
Shift+4 (Mesh Paint) | Selecione um ator Static Mesh | Escolha a cor ou o canal | Pinte com o botão esquerdo (Shift apaga)
```
## Pintar
- **Shift+4** (ou o menu de modos, ou o painel **Modos**) liga o Mesh Paint, como o da Unreal. O pincel aparece onde o mouse toca a malha selecionada: o círculo de fora é o raio, e o de dentro é onde começa a queda.
- **Cor por Vértice**: o pincel aplica a **Cor da Pintura** nos canais marcados (R, G, B, A). **Raio**, **Força** e **Queda** ajustam o pincel; **Apagar** (ou o Shift segurado) volta para o branco.
- **Mistura de Texturas**: o pincel pinta só um canal (o **Canal da Mistura**) de 0 a 1. É o peso pelo qual o material mistura duas texturas: no material, ligue o **Color Attribute** a um **Mix** entre as duas (por exemplo pedra limpa e pedra com musgo).
- **Preencher** aplica o pincel na malha inteira de uma vez.
- Cada traço é um passo: **Ctrl+Z / Ctrl+Y** desfazem e refazem (32 passos). Cada traço é salvo no asset da malha (`.rmesh`) quando termina.

## Bom saber
- A pintura fica no **asset** da malha: todo ator que usa a mesma malha mostra as mesmas cores.
- Uma forma básica (cubo, esfera...) ainda não é um asset: use **Criar Asset de Malha** no painel antes de pintar.
- A cor só aparece num material que lê o **Color Attribute**; nos outros a malha fica igual.
- O custo: uma pincelada numa malha de 100 mil vértices leva menos de 0,5 ms, e só os vértices que mudaram vão para a GPU.
--- en
```diagram steps
Shift+4 (Mesh Paint) | Select a Static Mesh actor | Pick the color or the channel | Paint with the left button (Shift erases)
```
## Painting
- **Shift+4** (or the modes menu, or the **Modes** panel) turns on Mesh Paint, like Unreal's. The brush shows where the mouse touches the selected mesh: the outer circle is the radius, and the inner one is where the falloff starts.
- **Vertex Color**: the brush lays the **Paint Color** on the checked channels (R, G, B, A). **Radius**, **Strength** and **Falloff** shape the brush; **Erase** (or holding Shift) goes back to white.
- **Texture Blend**: the brush paints one channel only (the **Blend Channel**) from 0 to 1. It is the weight the material mixes two textures by: in the material, plug the **Color Attribute** into a **Mix** between them (clean stone and mossy stone, say).
- **Fill** applies the brush to the whole mesh at once.
- Each stroke is a step: **Ctrl+Z / Ctrl+Y** undo and redo (32 steps). Each stroke is saved into the mesh's asset (`.rmesh`) when it ends.

## Good to know
- The paint lives in the mesh **asset**: every actor that uses the same mesh shows the same colors.
- A basic shape (cube, sphere...) is not an asset yet: use **Make Mesh Asset** in the panel before painting.
- The color only shows in a material that reads the **Color Attribute**; in others the mesh looks the same.
- The cost: a dab on a 100 thousand vertex mesh takes under 0.5 ms, and only the vertices it changed go to the GPU.
--- es
```diagram steps
Shift+4 (Mesh Paint) | Selecciona un actor Static Mesh | Elige el color o el canal | Pinta con el botón izquierdo (Shift borra)
```
## Pintar
- **Shift+4** (o el menú de modos, o el panel **Modos**) activa Mesh Paint, como el de Unreal. El pincel aparece donde el ratón toca la malla seleccionada: el círculo exterior es el radio, y el interior es donde empieza la caída.
- **Color por Vértice**: el pincel aplica el **Color de Pintura** en los canales marcados (R, G, B, A). **Radio**, **Fuerza** y **Caída** ajustan el pincel; **Borrar** (o mantener Shift) vuelve al blanco.
- **Mezcla de Texturas**: el pincel pinta solo un canal (el **Canal de Mezcla**) de 0 a 1. Es el peso con el que el material mezcla dos texturas: en el material, conecta el **Color Attribute** a un **Mix** entre ellas (por ejemplo piedra limpia y piedra con musgo).
- **Rellenar** aplica el pincel a toda la malla de una vez.
- Cada trazo es un paso: **Ctrl+Z / Ctrl+Y** deshacen y rehacen (32 pasos). Cada trazo se guarda en el asset de la malla (`.rmesh`) al terminar.

## Bueno saber
- La pintura queda en el **asset** de la malla: todo actor que usa la misma malla muestra los mismos colores.
- Una forma básica (cubo, esfera...) todavía no es un asset: usa **Crear Asset de Malla** en el panel antes de pintar.
- El color solo aparece en un material que lee el **Color Attribute**; en los demás la malla queda igual.
- El coste: una pincelada en una malla de 100 mil vértices lleva menos de 0,5 ms, y solo los vértices que cambiaron van a la GPU.
