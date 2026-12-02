id: open-sky
kind: howto
title: Céu de campo aberto (vales e poeira) | Open-field sky (valleys and dust) | Cielo de campo abierto (valles y polvo)
keys: oclusão do céu, sky occlusion, oclusión del cielo, vale, valley, valle, encosta, hillside, ladera, terreno, terrain, terreno, horizonte, horizon, poeira, dust, polvo, field haze, poeira do campo, calima, perspectiva aérea, aerial perspective, perspectiva aérea, r.SkyOcclusion.Terrain, neblina, fog, niebla, fazenda, farm, granja
--- pt
```diagram steps
Landscape com relevo | Preset Alto ou acima (Far Shadow ligado) | Vales e encostas recebem menos luz do céu | Exponential Height Fog > Field Haze para a poeira do campo
```
- **Oclusão do céu pelo terreno:** quem está num vale ou ao pé de um morro vê menos céu e recebe menos luz dele; a crista e o campo aberto não mudam. Conta só o terreno a mais de **100 m** (o que está perto é das sondas, do GTAO e dos raios) e some aos poucos até 100 m acima do chão. Galpões e outros objetos **não** entram.
- Vale nas sondas que olham para o céu e no pixel iluminado direto pela luz do céu (sem sonda, cache ou lightmap): a luz difusa e o reflexo áspero.
- Liga no **Alto, Épico e Cinemático**; **Baixo e Médio** desligados. Força: comando **r.SkyOcclusion.Terrain** (0 a 1; 0 desliga). Precisa de **r.FarShadow** (o mapa de alturas do terreno).
- **Field Haze** (ator **Exponential Height Fog** > Details): a poeira do campo seco, em 1/m, somada à **Fog Density**. A distância fica mais densa sobre o solo seco; a chuva que molha o solo sob a câmera (Ground Field) limpa o ar em uns 5 s. 0 desliga; experimente 0,001 a 0,005. Sem Ground Field, o solo conta como seco. [Adicionar neblina](add:Fog)
- Em Blueprint: **Set Property by Name** / **Get Property by Name** com "Field Haze".
- Custo previsto no teste `sky_occlusion`: até 0,05 ms no Alto e 0,1 ms no Épico e no Cinemático, em 1440p. O mapa do céu só é refeito quando o terreno muda.
--- en
```diagram steps
A Landscape with relief | High preset or above (Far Shadow on) | Valleys and hillsides get less sky light | Exponential Height Fog > Field Haze for the field's dust
```
- **The terrain's sky occlusion:** in a valley or at the foot of a hill you see less sky and get less of its light; crests and open fields don't change. Only terrain farther than **100 m** counts (what is near belongs to the probes, GTAO and the rays), and it fades out up to 100 m above the ground. Sheds and other objects **don't** count.
- It applies to the probes' sky misses and to pixels lit by the sky light directly (no probe, cache or lightmap): the diffuse light and the rough reflection.
- On at **High, Epic and Cinematic**; off at **Low and Medium**. Strength: the command **r.SkyOcclusion.Terrain** (0 to 1; 0 off). It needs **r.FarShadow** (the terrain's heightfield).
- **Field Haze** (**Exponential Height Fog** actor > Details): the dry field's dust, in 1/m, added to **Fog Density**. The distance looks thicker over dry soil; rain wetting the soil under the camera (Ground Field) clears the air in about 5 s. 0 off; try 0.001 to 0.005. Without a Ground Field the soil counts as dry. [Add fog](add:Fog)
- In Blueprints: **Set Property by Name** / **Get Property by Name** with "Field Haze".
- Cost budget checked by the `sky_occlusion` test: up to 0.05 ms on High and 0.1 ms on Epic and Cinematic, at 1440p. The sky map is made again only when the terrain changes.
--- es
```diagram steps
Un Landscape con relieve | Preset Alto o superior (Far Shadow activado) | Valles y laderas reciben menos luz del cielo | Exponential Height Fog > Field Haze para el polvo del campo
```
- **Oclusión del cielo por el terreno:** en un valle o al pie de una colina se ve menos cielo y llega menos de su luz; las crestas y el campo abierto no cambian. Solo cuenta el terreno a más de **100 m** (lo cercano es de las sondas, del GTAO y de los rayos) y se desvanece hasta 100 m sobre el suelo. Los galpones y otros objetos **no** cuentan.
- Se aplica a las sondas que miran al cielo y a los píxeles iluminados directamente por la luz del cielo (sin sonda, caché ni lightmap): la luz difusa y el reflejo rugoso.
- Activado en **Alto, Épico y Cinemático**; desactivado en **Bajo y Medio**. Fuerza: el comando **r.SkyOcclusion.Terrain** (0 a 1; 0 apaga). Necesita **r.FarShadow** (el mapa de alturas del terreno).
- **Field Haze** (actor **Exponential Height Fog** > Detalles): el polvo del campo seco, en 1/m, sumado a **Fog Density**. La distancia se ve más densa sobre el suelo seco; la lluvia que moja el suelo bajo la cámara (Ground Field) despeja el aire en unos 5 s. 0 apaga; prueba de 0,001 a 0,005. Sin Ground Field, el suelo cuenta como seco. [Añadir niebla](add:Fog)
- En Blueprints: **Set Property by Name** / **Get Property by Name** con "Field Haze".
- Coste previsto en la prueba `sky_occlusion`: hasta 0,05 ms en Alto y 0,1 ms en Épico y Cinemático, a 1440p. El mapa del cielo solo se rehace cuando cambia el terreno.
