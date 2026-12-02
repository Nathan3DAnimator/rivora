id: animation
kind: howto
title: Animações e personagens animados | Animation and animated characters | Animaciones y personajes animados
keys: animacao, animar, skeletal mesh, esqueleto, anim blueprint, montage, motion matching, andar animado, blend space, ik, grafo, grafos, graph, graphs
--- pt
- Uma **Skeletal Mesh** vem de uma importação com armature (veja [Importar](article:import-tlender)) ou do Mannequin da engine.
- Animações prontas: **Ferramentas > Animation Packs**. [Mostrar onde](show:Tools>Animation Packs)
- O **Anim Graph** decide qual animação toca: máquina de estados, blend 1D/2D, Montages, Aim Offset, Foot IK e **Motion Matching**.
- Para tocar uma animação por código: `PlayAnimation(...)` ou uma Montage com `PlayMontage(...)`.
- **Sem limite de ossos:** o esqueleto tem o tamanho que o rig tiver (centenas de ossos de controle, milhares num personagem hipercomplexo); cada osso está na pele, no clipe, no blend e no ragdoll. O teto técnico é 65 535 ossos por esqueleto, com mensagem clara acima dele. Um personagem de 600 ossos custa bem menos de 0,05 ms de CPU; 100 deles cabem em 1 ms. Os arquivos antigos (.rmesh v1 a v6) abrem como antes.
--- en
- A **Skeletal Mesh** comes from an import with an armature (see [Import](article:import-tlender)) or from the engine's Mannequin.
- Ready-made animations: **Tools > Animation Packs**. [Show me where](show:Tools>Animation Packs)
- The **Anim Graph** picks what plays: a state machine, 1D/2D blends, Montages, Aim Offset, Foot IK and **Motion Matching**.
- To play one from code: `PlayAnimation(...)` or a Montage with `PlayMontage(...)`.
- **No bone limit:** a skeleton is as big as the rig is (hundreds of control bones, thousands on a hypercomplex character); every bone is in the skin, the clip, the blend and the ragdoll. The technical ceiling is 65,535 bones per skeleton, with a clear message above it. A 600-bone character costs well under 0.05 ms of CPU; 100 of them fit in 1 ms. Old files (.rmesh v1 to v6) open as before.
--- es
- Un **Skeletal Mesh** viene de una importación con un armature (mira [Importar](article:import-tlender)) o del Mannequin del motor.
- Animaciones listas: **Herramientas > Animation Packs**. [Muéstrame dónde](show:Tools>Animation Packs)
- El **Anim Graph** elige qué se reproduce: una máquina de estados, mezclas 1D/2D, Montages, Aim Offset, Foot IK y **Motion Matching**.
- Para reproducir una desde código: `PlayAnimation(...)` o un Montage con `PlayMontage(...)`.
- **Sin límite de huesos:** el esqueleto tiene el tamaño del rig (cientos de huesos de control, miles en un personaje hipercomplejo); cada hueso está en la piel, el clip, la mezcla y el ragdoll. El techo técnico es 65 535 huesos por esqueleto, con un mensaje claro por encima. Un personaje de 600 huesos cuesta bastante menos de 0,05 ms de CPU; 100 caben en 1 ms. Los archivos antiguos (.rmesh v1 a v6) se abren como antes.
