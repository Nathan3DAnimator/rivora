id: asset-references
kind: howto
title: Referências, Duplicar, Migrar e Reimportar assets | References, Duplicate, Migrate and Reimport assets | Referencias, Duplicar, Migrar y Reimportar assets
keys: referencias, references, reference viewer, visualizador de referencias, find references, quem usa, who uses, onde e usado, where used, dependencias, dependencies, duplicar, duplicate, copiar asset, copy asset, migrar, migrate, outro projeto, another project, levar para outro projeto, reimportar, reimport, reimport automatico, auto reimport, textura mudou, texture changed, modelo exportado de novo, varios atores, several actors, multiple actors, editar varios, edit many, multiple values, valores diferentes
--- pt
```diagram steps
Clique direito no asset | Visualizador de Referências: quem usa / o que usa | Duplicar, Migrar... ou Reimportar
```
## Referências
**Clique direito > Visualizador de Referências...**: à esquerda quem usa o asset, à direita o que ele usa (o material que lê a textura, o nível que põe a malha, a classe filha que herda a classe). Clique num nome para centralizar nele; duplo clique abre. O índice é lido dos próprios assets em segundo plano e acompanha renomear e mover.

## Duplicar
**Clique direito > Duplicar** (Ctrl+W): uma cópia ao lado, `Nome_Copy` (depois `_Copy2`...), com os arquivos ocultos dela (os materiais de uma malha, as configurações de uma textura). Uma classe de Grafo copiada ganha o nome novo por dentro.

## Migrar para outro projeto
**Clique direito > Migrar...** e escolha a pasta **Content** de outro projeto (ou a pasta do projeto): o asset e **tudo o que ele usa** vão juntos, nos mesmos caminhos. O que já existe lá não é sobrescrito.

## Reimportar
Toda textura, malha, material e som importado guarda de onde veio. **Clique direito > Reimportar** lê o arquivo de novo (a textura é copiada e os materiais que a usam são refeitos; um modelo ou som roda o importador na mesma pasta). Sem a origem guardada aparece **Reimportar de...** para escolher o arquivo. Ligue **Reimportar Automaticamente** e o asset se atualiza sozinho quando o arquivo de origem muda.

## Vários atores no Details
Selecione vários atores: o Details mostra o último selecionado, um **—** ao lado de cada campo cujo valor difere entre eles, e uma mudança vale para todos (só aquele campo; o resto de cada um fica). Ctrl+Z desfaz em todos.
--- en
```diagram steps
Right-click the asset | Reference Viewer: who uses it / what it uses | Duplicate, Migrate... or Reimport
```
## References
**Right-click > Reference Viewer...**: on the left who uses the asset, on the right what it uses (the material reading the texture, the level placing the mesh, the child class inheriting the class). Click a name to center on it; double-click opens it. The index is read from the assets themselves in the background and follows renames and moves.

## Duplicate
**Right-click > Duplicate** (Ctrl+W): a copy beside it, `Name_Copy` (then `_Copy2`...), with its hidden files (a mesh's materials, a texture's settings). A copied Graph Class gets the new name inside.

## Migrate to another project
**Right-click > Migrate...** and pick another project's **Content** folder (or the project's folder): the asset and **everything it uses** go along, at the same paths. What is already there isn't overwritten.

## Reimport
Every imported texture, mesh, material and sound keeps where it came from. **Right-click > Reimport** reads the file again (a texture is copied and the materials using it bake again; a model or a sound runs its importer into the same folder). Without a kept source it shows **Reimport from...** to pick the file. Turn on **Auto Reimport** and the asset updates by itself when its source file changes.

## Several actors in the Details
Select several actors: the Details shows the last one selected, a **—** beside each field whose value differs among them, and a change sets it on all of them (only that field; the rest of each one stays). Ctrl+Z undoes it on all.
--- es
```diagram steps
Clic derecho en el asset | Visor de referencias: quién lo usa / qué usa | Duplicar, Migrar... o Reimportar
```
## Referencias
**Clic derecho > Visor de referencias...**: a la izquierda quién usa el asset, a la derecha qué usa (el material que lee la textura, el nivel que coloca la malla, la clase hija que hereda la clase). Clic en un nombre para centrarlo; doble clic lo abre. El índice se lee de los propios assets en segundo plano y sigue los cambios de nombre y los movimientos.

## Duplicar
**Clic derecho > Duplicar** (Ctrl+W): una copia al lado, `Nombre_Copy` (después `_Copy2`...), con sus archivos ocultos (los materiales de una malla, los ajustes de una textura). Una clase de Grafo copiada recibe el nombre nuevo por dentro.

## Migrar a otro proyecto
**Clic derecho > Migrar...** y elige la carpeta **Content** de otro proyecto (o la carpeta del proyecto): el asset y **todo lo que usa** van juntos, en las mismas rutas. Lo que ya existe allí no se sobrescribe.

## Reimportar
Toda textura, malla, material y sonido importado guarda de dónde vino. **Clic derecho > Reimportar** lee el archivo de nuevo (la textura se copia y los materiales que la usan se hornean de nuevo; un modelo o un sonido ejecuta su importador en la misma carpeta). Sin el origen guardado aparece **Reimportar desde...** para elegir el archivo. Activa **Reimportar automáticamente** y el asset se actualiza solo cuando cambia su archivo de origen.

## Varios actores en el Details
Selecciona varios actores: el Details muestra el último seleccionado, una **—** junto a cada campo cuyo valor difiere entre ellos, y un cambio se aplica a todos (solo ese campo; el resto de cada uno se mantiene). Ctrl+Z lo deshace en todos.
