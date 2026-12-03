id: link-tlender
kind: howto
title: Link ao vivo com o Tlender | Live link with the Tlender | Enlace en vivo con Tlender
keys: link, conectar ao tlender, connect to the tlender, conectar a tlender, sincronizar, enviar animacao, enviar textura, receber, conflito, pareamento, pairing, live link, tlender link
--- pt
```diagram steps
Rivora: Conectar ao Tlender | Tlender: Conectar à Rivora | Conferir os 6 dígitos (só na 1ª vez) | Escolher o que enviar ou receber
```
## Como conectar
1. Com o projeto aberto, clique em **Conectar ao Tlender** na barra (ou **Janela > Link com o Tlender**). A cor do botão mostra o estado. [Mostrar onde](show:Window>Tlender Link)
2. No Tlender, com o arquivo aberto, use **Arquivo > Conectar à Rivora**.
3. Na primeira vez os dois mostram um número de 6 dígitos: se for o mesmo, clique **São iguais** nos dois. Depois não pede de novo.

Com a janela da Rivora minimizada o link continua: o que chega é gravado na hora e o editor passa a mostrar ao restaurar.

Tudo fica neste computador (127.0.0.1). Fechar o arquivo no Tlender encerra o link; abra outro e conecte de novo.

## A lista
- Cada modelo diz se é o **Primeiro envio** ou se a Rivora **já tem** (e em qual pasta). Pasta com o mesmo nome: a Rivora pergunta se é o mesmo modelo.
- Cada item: **Igual**, **Tlender mais novo**, **Rivora mais nova**, **Conflito**, **Só em um lado** ou **Incompatível** (com o motivo). Os botões do alto filtram.
- Um arquivo alterado na Rivora (salvo no editor ou por fora) é comparado de novo sozinho em cerca de um segundo.
- Use **Receber** / **Enviar** num item, marque vários, ou a caixa do grupo (um conjunto de animações). **Receber tudo o que mudou** pula conflitos e itens novos.
- Pastas em `/Content/Tlender/<Modelo>/`: Mesh, Materials, Textures, Animations e Rig (o link nunca grava em Rig).

## Conflito e segurança
Nada mudado dos dois lados é sobrescrito sem escolha: **Manter o meu**, **Usar o do Tlender**, **Manter os dois** (`_tlender`), **Sempre o meu** ou **Decidir depois**. O arquivo substituído vai para `.tlink/backup`.

## Limites
Para o Tlender não vão esqueletos, notifies nem curvas de morph. Uma animação chega lá como action nova `_rivora`; uma malha só como objeto novo (**Enviar como nova**). Só no PC.

Uma animação já carregada passa a mostrar a versão recebida na hora (quem a está tocando e o editor dela). Se ela tiver mudanças **não salvas**, nada é substituído: vira **Conflito** e você escolhe (**Manter o meu**, **Usar o do Tlender**, que descarta as mudanças não salvas, ou **Manter os dois**).

## Ajustes
**Ajustes do link** (na janela ou em Editar > Preferências do Editor > Link com o Tlender): tipos aceitos e oferecidos, envio automático, conflito padrão, backups, porta, pasta, manter notifies e sockets, mapeamento de nomes (ex.: `mixamorig:`) e **Esquecer pareamentos**.
--- en
```diagram steps
Rivora: Connect to the Tlender | Tlender: Connect to the Rivora | Compare the 6 digits (first time only) | Choose what to send or receive
```
## How to connect
1. With the project open, click **Connect to the Tlender** on the toolbar (or **Window > Tlender Link**). The button's color shows the state. [Show me where](show:Window>Tlender Link)
2. In the Tlender, with the file open, use **File > Connect to the Rivora**.
3. The first time both show a 6-digit number: if it is the same, click **They Match** on both. It is not asked again.

With the Rivora's window minimized the link goes on: what arrives is written at once and the editor shows it when restored.

Everything stays on this computer (127.0.0.1). Closing the file in the Tlender ends the link; open another and connect again.

## The list
- Each model says whether it is a **First send** or the Rivora **already has it** (and in which folder). A folder of the same name: the Rivora asks whether it is the same model.
- Each item: **Same**, **Tlender is newer**, **Rivora is newer**, **Conflict**, **One side only** or **Incompatible** (with the reason). The buttons on top filter.
- A file changed in the Rivora (saved in the editor or outside it) is compared again by itself in about a second.
- Use **Receive** / **Send** on an item, mark several, or the group's box (a set of animations). **Receive Everything That Changed** skips conflicts and new items.
- Folders in `/Content/Tlender/<Model>/`: Mesh, Materials, Textures, Animations and Rig (the link never writes into Rig).

## Conflicts and safety
Nothing changed on both sides is overwritten without a choice: **Keep Mine**, **Use the Tlender's**, **Keep Both** (`_tlender`), **Always Keep Mine** or **Decide Later**. The replaced file goes to `.tlink/backup`.

## Limits
Skeletons, notifies and morph curves do not go to the Tlender. An animation arrives there as a new action `_rivora`; a mesh only as a new object (**Send as New**). PC only.

An animation already loaded shows the received version at once (whatever is playing it and its editor). If it has **unsaved** changes, nothing is replaced: it becomes a **Conflict** and you choose (**Keep Mine**, **Use the Tlender's**, which drops the unsaved changes, or **Keep Both**).

## Settings
**Link Settings** (in the window or Edit > Editor Preferences > Tlender Link): kinds accepted and offered, automatic sends, default conflict choice, backups, port, folder, keeping notifies and sockets, name mapping (e.g. `mixamorig:`) and **Forget Pairings**.
--- es
```diagram steps
Rivora: Conectar a Tlender | Tlender: Conectar a Rivora | Comparar los 6 dígitos (solo la 1ª vez) | Elegir qué enviar o recibir
```
## Cómo conectar
1. Con el proyecto abierto, pulsa **Conectar a Tlender** en la barra (o **Ventana > Enlace con Tlender**). El color del botón muestra el estado. [Muéstrame dónde](show:Window>Tlender Link)
2. En Tlender, con el archivo abierto, usa **Archivo > Conectar a Rivora**.
3. La primera vez ambos muestran un número de 6 dígitos: si es el mismo, pulsa **Coinciden** en los dos. No se vuelve a pedir.

Con la ventana de Rivora minimizada el enlace sigue: lo que llega se guarda al momento y el editor lo muestra al restaurar.

Todo queda en este equipo (127.0.0.1). Cerrar el archivo en Tlender termina el enlace; abre otro y conecta de nuevo.

## La lista
- Cada modelo indica si es el **Primer envío** o si Rivora **ya lo tiene** (y en qué carpeta). Una carpeta con el mismo nombre: Rivora pregunta si es el mismo modelo.
- Cada elemento: **Igual**, **Tlender más nuevo**, **Rivora más nueva**, **Conflicto**, **Solo en un lado** o **Incompatible** (con el motivo). Los botones de arriba filtran.
- Un archivo modificado en Rivora (guardado en el editor o por fuera) se compara de nuevo solo en cerca de un segundo.
- Usa **Recibir** / **Enviar** en un elemento, marca varios o la casilla del grupo (un conjunto de animaciones). **Recibir todo lo que cambió** omite conflictos y elementos nuevos.
- Carpetas en `/Content/Tlender/<Modelo>/`: Mesh, Materials, Textures, Animations y Rig (el enlace nunca escribe en Rig).

## Conflictos y seguridad
Nada cambiado en ambos lados se sobrescribe sin elegir: **Mantener el mío**, **Usar el de Tlender**, **Mantener ambos** (`_tlender`), **Siempre el mío** o **Decidir después**. El archivo reemplazado va a `.tlink/backup`.

## Límites
A Tlender no van esqueletos, notifies ni curvas de morph. Una animación llega allí como una action nueva `_rivora`; una malla solo como objeto nuevo (**Enviar como nueva**). Solo en PC.

Una animación ya cargada muestra al instante la versión recibida (quien la está reproduciendo y su editor). Si tiene cambios **sin guardar**, no se reemplaza nada: queda en **Conflicto** y tú eliges (**Mantener el mío**, **Usar el de Tlender**, que descarta los cambios sin guardar, o **Mantener ambos**).

## Ajustes
**Ajustes del enlace** (en la ventana o en Editar > Preferencias del Editor > Enlace con Tlender): tipos aceptados y ofrecidos, envíos automáticos, conflicto por defecto, copias, puerto, carpeta, conservar notifies y sockets, asignación de nombres (p. ej. `mixamorig:`) y **Olvidar emparejamientos**.
