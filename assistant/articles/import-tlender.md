id: import-tlender
kind: howto
title: Importar do Tlender, OBJ, glTF e FBX | Import from the Tlender, OBJ, glTF and FBX | Importar modelos del Tlender, OBJ, glTF o FBX
keys: importar, import, tlender, tlend, obj, fbx, gltf, glb, modelo 3d, blender, personagem importado, arrastar arquivo
--- pt
```diagram steps
Arquivo > Importar (ou arrastar o arquivo) | Opções: Colocar no Nível | Roda em segundo plano (cartão) | Malhas, materiais e animações prontos
```
## Como importar
1. **Arquivo > Importar para o Nível...** ou arraste os arquivos do Explorer para o editor. [Mostrar onde](show:File>Import Into Level...)
2. Na janela de opções, marque **Colocar no Nível** para os objetos aparecerem onde estavam no arquivo.
3. A importação roda em segundo plano: o editor não trava, e um cartão no canto inferior direito mostra o progresso.

## O que vira o quê
- Malhas viram **Static Meshes**; materiais são refeitos pelos nós (os mesmos do Blender).
- Uma armature com a malha que ela deforma vira **Skeletal Mesh**; cada action vira uma **animação**.
- **Sem limite de ossos:** um rig com centenas de ossos (controles e IK do Auto-Rig Pro: o Tiger tem 554) importa inteiro, com todos os ossos, a pele e as animações; nada é podado. O único limite técnico é 65 535 ossos por esqueleto: acima dele a importação recusa só aquele esqueleto e diz o motivo no Relatório de importação e no log.
- Luzes e câmeras do .tlend, do glTF e do FBX viram atores; modificadores, nós sem equivalente e drivers do Tlender: veja o Relatório de Importação.
- Cada Static Mesh guarda o **material da importação**: o visualizador da malha mostra com as texturas, a malha arrastada do Content Browser para o nível já vem com ele, e a miniatura ganha a cor dele.
--- en
```diagram steps
File > Import (or drag the file) | Options: Place in Level | Runs in the background (a card) | Meshes, materials and animations ready
```
## How to import
1. **File > Import Into Level...** or drag the files from Explorer into the editor. [Show me where](show:File>Import Into Level...)
2. In the options window, check **Place in Level** to have the objects where they were in the file.
3. The import runs in the background: the editor doesn't freeze, and a card at the bottom right shows its progress.

## What becomes what
- Meshes become **Static Meshes**; materials are rebuilt from their nodes (Blender's).
- An armature with the mesh it deforms becomes a **Skeletal Mesh**; each action an **animation**.
- **No bone limit:** a rig with hundreds of bones (Auto-Rig Pro controls and IK: the Tiger has 554) imports whole, with every bone, the skin and the animations; nothing is pruned. The only technical limit is 65,535 bones per skeleton: above it the import refuses just that skeleton and says why in the Import Report and the log.
- The .tlend's, glTF's and FBX's lights and cameras become actors; the Tlender's modifiers, nodes without an equivalent and drivers: see the Import Report.
- Each Static Mesh keeps its **import's material**: the mesh viewer shows it with its textures, the mesh dragged from the Content Browser into the level comes with it, and its thumbnail takes its color.
--- es
```diagram steps
Archivo > Importar (o arrastra el archivo) | Opciones: Place in Level | Se ejecuta en segundo plano (una tarjeta) | Mallas, materiales y animaciones listos
```
## Cómo importar
1. **Archivo > Import Into Level...** o arrastra los archivos del Explorador al editor. [Muéstrame dónde](show:File>Import Into Level...)
2. En la ventana de opciones, marca **Place in Level** para que los objetos queden donde estaban en el archivo.
3. La importación se ejecuta en segundo plano: el editor no se congela, y una tarjeta abajo a la derecha muestra su progreso.

## Qué se convierte en qué
- Las mallas pasan a ser **Static Meshes**; los materiales se reconstruyen a partir de sus nodos (los de Blender).
- Un armature con la malla que deforma pasa a ser un **Skeletal Mesh**; cada action, una **animación**.
- **Sin límite de huesos:** un rig con cientos de huesos (controles e IK del Auto-Rig Pro: el Tiger tiene 554) se importa entero, con todos los huesos, la piel y las animaciones; no se poda nada. El único límite técnico es 65 535 huesos por esqueleto: por encima, la importación rechaza solo ese esqueleto y explica el motivo en el Informe de importación y en el log.
- Las luces y cámaras de .tlend, glTF y FBX pasan a ser actores; los modificadores del Tlender, los nodos sin equivalente y los drivers: consulta el Informe de importación.
- Cada Static Mesh conserva el **material de su importación**: el visor de mallas lo muestra con sus texturas, la malla arrastrada del Explorador de contenidos al nivel llega con él, y su miniatura toma su color.
