id: structure-tone
kind: howto
title: Estrutura e Tom: sombras abertas e contraste local | Structure and Tone: open shadows and local contrast | Estructura y tono: sombras abiertas y contraste local
keys: estrutura e tom, structure and tone, tom local, local tone, local exposure, exposicao local, abrir sombra, sombra escura, ceu estourado, microcontraste, contraste local, clarity, look, fim de tarde, manha, nublado, realismo, r.LocalTone
--- pt
- No **Post Process Volume**, seção **Estrutura e Tom** (Detalhes). Marque a caixa de cada controle para ligá-lo. [Adicionar](add:PostProcess)
- **Tom Local** (0 a 1): abre as sombras sem lavar o céu. Só sobem as áreas mais escuras que o cinza médio, no máximo 2 stops.
- **Estrutura** (0 a 1): contraste local (a textura do chão, da lavoura, das paredes). Nunca no céu, no máximo 1 stop: sem halo.
- Botões de **look**: **Fim de Tarde**, **Manhã** e **Nublado**. Escrevem balanço de branco, saturação, contraste, ganho, Color Tint, Tom Local e Estrutura no volume (Ctrl+Z desfaz).
- Vale em **Alto, Épico e Cinemático** (console: `r.LocalTone 0/1`). No estilo Stylized e nos modos sem luz não se aplica. Custo previsto: cerca de 0,2 a 0,3 ms em 1440p.
- Sem IA e sem histórico: nada deixa rastro. A pele ainda não é poupada pela Estrutura: com rostos de perto, use valores baixos.
- Por Grafo: **Set Post Process Setting** (Local Tone, Structure) e **Apply Post Process Look**.
--- en
- On a **Post Process Volume**, the **Structure and Tone** section (Details). Tick each control's box to turn it on. [Add one](add:PostProcess)
- **Local Tone** (0 to 1): opens the shadows without washing out the sky. Only the areas darker than middle gray go up, 2 stops at most.
- **Structure** (0 to 1): local contrast (the ground's, the crop's, the walls' texture). Never on the sky, 1 stop at most: no halos.
- **Look** buttons: **Late Afternoon**, **Morning** and **Overcast**. They write the white balance, saturation, contrast, gain, Color Tint, Local Tone and Structure into the volume (Ctrl+Z undoes it).
- It applies on **High, Epic and Cinematic** (console: `r.LocalTone 0/1`). Not in the Stylized style nor the unlit view modes. Planned cost: about 0.2 to 0.3 ms at 1440p.
- No AI and no history: nothing ghosts. Structure doesn't spare skin yet: with faces up close, keep it low.
- From a Graph: **Set Post Process Setting** (Local Tone, Structure) and **Apply Post Process Look**.
--- es
- En un **Post Process Volume**, la sección **Estructura y tono** (Detalles). Marca la casilla de cada control para activarlo. [Añadir uno](add:PostProcess)
- **Tono local** (0 a 1): abre las sombras sin lavar el cielo. Solo suben las zonas más oscuras que el gris medio, 2 pasos como máximo.
- **Estructura** (0 a 1): contraste local (la textura del suelo, del cultivo, de las paredes). Nunca en el cielo, 1 paso como máximo, para evitar halos.
- Botones de **look**: **Final de la tarde**, **Mañana** y **Nublado**. Escriben balance de blancos, saturación, contraste, ganancia, Color Tint, Tono local y Estructura en el volumen (Ctrl+Z lo deshace).
- Se aplica en **Alto, Épico y Cinemático** (consola: `r.LocalTone 0/1`). No en el estilo Stylized ni en los modos sin luz. Coste previsto: unos 0,2 a 0,3 ms en 1440p.
- Sin IA y sin historial: nada deja estela. La Estructura todavía no respeta la piel: con rostros de cerca, usa valores bajos.
- Desde un Grafo: **Set Post Process Setting** (Local Tone, Structure) y **Apply Post Process Look**.
