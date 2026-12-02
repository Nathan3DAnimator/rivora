id: specular-occlusion
kind: howto
title: Oclusão especular e penumbra do sol | Specular occlusion and the sun's penumbra | Oclusión especular y penumbra del sol
keys: oclusao especular, specular occlusion, brilho no metal, metal brilhando na sombra, reflexo falso, metal glow, penumbra, tamanho do sol, sun angle, sombra macia, pcss, r.SpecularOcclusion, r.Shadow.Virtual.SunAngle
--- pt
- **Oclusão especular** (menu de configurações da viewport > Iluminação global > **Oclusão especular**; console: `r.SpecularOcclusion 0/1`): tira o brilho falso do céu em metal e superfícies lustrosas nos cantos, frestas e contatos.
- Vale para os reflexos que nenhum raio traça (sondas, céu e onde o reflexo de tela não acha nada). Reflexos traçados já enxergam a geometria e não mudam. O lado aberto quase não muda.
- Ligada em **Alto, Épico e Cinemático**; desligada em Baixo e Médio. No Cinemático (MSAA, sem GTAO) o efeito é bem menor.
- **Penumbra do sol:** a borda da sombra abre com a distância até quem faz a sombra e com o tamanho do sol. A 2 m, a largura é cerca de 2 m x tan(ângulo). Console: `r.Shadow.Virtual.SunAngle` em graus (0,5357 é o sol real: cerca de 1,9 cm a 2 m).
- Vale para os mapas de sombra do sol e para o sol traçado por raios (menu **Sombras virtuais (sol)** desligado). Com o sol real e quem faz a sombra perto, a borda fica dura.
--- en
- **Specular Occlusion** (the viewport's settings menu > Global Illumination > **Specular Occlusion**; console: `r.SpecularOcclusion 0/1`): hides the sky's false glow on metal and glossy surfaces in corners, gaps and contacts.
- It acts on the reflections no ray traces (probes, the sky and where the screen space reflection finds nothing). Traced reflections already see the geometry and don't change. The open side barely changes.
- On for **High, Epic and Cinematic**; off on Low and Medium. On Cinematic (MSAA, no GTAO) the effect is much smaller.
- **The sun's penumbra:** a shadow's edge widens with the distance to its caster and with the sun's size. At 2 m its width is about 2 m x tan(angle). Console: `r.Shadow.Virtual.SunAngle` in degrees (0.5357 is the real sun: about 1.9 cm at 2 m).
- It applies to the sun's shadow maps and to the ray traced sun (menu **Virtual Shadow Maps (Sun)** off). With the real sun and a near caster the edge is hard.
--- es
- **Oclusión especular** (menú de ajustes del viewport > Iluminación global > **Oclusión especular**; consola: `r.SpecularOcclusion 0/1`): quita el brillo falso del cielo en metal y superficies pulidas en esquinas, rendijas y contactos.
- Actúa sobre los reflejos que ningún rayo traza (sondas, cielo y donde el reflejo de pantalla no encuentra nada). Los reflejos trazados ya ven la geometría y no cambian. El lado abierto casi no cambia.
- Activada en **Alto, Épico y Cinemático**; desactivada en Bajo y Medio. En Cinemático (MSAA, sin GTAO) el efecto es mucho menor.
- **Penumbra del sol:** el borde de la sombra se abre con la distancia a lo que la proyecta y con el tamaño del sol. A 2 m su ancho es de unos 2 m x tan(ángulo). Consola: `r.Shadow.Virtual.SunAngle` en grados (0,5357 es el sol real: unos 1,9 cm a 2 m).
- Vale para los mapas de sombra del sol y para el sol trazado por rayos (menú **Virtual Shadow Maps (sol)** desactivado). Con el sol real y un objeto cercano, el borde queda duro.
