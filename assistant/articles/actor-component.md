id: actor-component
kind: concept
title: O que é um ator e um componente | What an actor and a component are | Actor y Componente
keys: ator, atores, actor, actors, componente, component, o que e ator, objeto do jogo, entidade, game object, adicionar componente, add component, buscar componente, search component, menu adicionar
--- pt
- Um **ator** é qualquer coisa que está no nível: um cubo, uma luz, o personagem, uma câmera, um som.
- Um ator é feito de **componentes**: a malha (o que se vê), a colisão, a luz, o som, o movimento...
- Em Grafos você monta os componentes na aba Viewport da classe; no editor, o painel **Details** mostra os de cada ator.
- **+ Adicionar** (no topo do Details) acrescenta um componente ao ator: digite para buscar (ex.: "boia"), role a lista; os componentes vêm por categoria (Renderização, Efeitos, Física, Mundo, IA, Áudio, Gameplay) e os dos plugins por último.
- Por baixo, a Rivora Engine guarda os atores como dados contínuos (ECS): é por isso que aguenta milhões deles. [Para quem programa a engine](article:ecs-architecture)
--- en
- An **actor** is anything in the level: a cube, a light, the character, a camera, a sound.
- An actor is made of **components**: the mesh (what you see), the collision, the light, the sound, the movement...
- In Graphs you set the components up in the class's Viewport tab; in the editor, the **Details** panel shows each actor's.
- **+ Add** (at the top of Details) adds a component to the actor: type to search (e.g. "buoy"), scroll the list; the components come by category (Rendering, Effects, Physics, World, AI, Audio, Gameplay), the plugins' last.
- Underneath, the Rivora Engine keeps actors as contiguous data (ECS): that's why it handles millions of them. [For engine programmers](article:ecs-architecture)
--- es
- Un **actor** es cualquier cosa del nivel: un cubo, una luz, el personaje, una cámara, un sonido.
- Un actor se compone de **componentes**: la malla (lo que ves), la colisión, la luz, el sonido, el movimiento...
- En los Grafos, los componentes se configuran en la pestaña Ventana gráfica de la clase; en el editor, el panel **Detalles** muestra los de cada actor.
- **+ Añadir** (arriba en Details) agrega un componente al actor: escribe para buscar (p. ej. "boya"), desplaza la lista; los componentes vienen por categoría (Renderizado, Efectos, Física, Mundo, IA, Audio, Gameplay) y los de los complementos al final.
- Por debajo, Rivora Engine guarda los actores como datos contiguos (ECS): por eso maneja millones de ellos. [Para programadores del motor](article:ecs-architecture)
