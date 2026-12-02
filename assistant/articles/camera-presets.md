id: camera-presets
kind: howto
title: Predefinições de câmera: Jogo, Cinemático e Drone | Camera presets: Game, Cinematic and Drone | Ajustes de cámara: Juego, Cinemático y Dron
keys: camera preset, predefinição de câmera, preset de camera, ajuste de cámara, jogo, game, juego, cinemático, cinematic, cinematico, drone, dron, aéreo, aerial, profundidade de campo, depth of field, profundidad de campo, bokeh, motion blur, borrão de movimento, desenfoque de movimiento, obturador, shutter, 180 graus, 180 degree, filme, film, película
--- pt
```diagram steps
Selecione o Camera Actor (ou o componente Camera do personagem) | Details > Camera > Camera Preset | Jogo, Cinemático ou Drone | Ajuste o foco e a lente se quiser
```
Três pontos de partida prontos sobre a **câmera de cinema** (a lente física, o bokeh pelas lâminas do diafragma e o borrão pelo obturador):
- **Jogo (Game):** sem profundidade de campo e obturador curto (1/120 s): um borrão leve que não atrapalha a ação; lente de 24 mm num Full Frame (74°).
- **Cinemático (Cinematic):** 35 mm f/2 num Super 35 (39°), obturador de 180° a 24 fps (1/48 s), 7 lâminas (bokeh em heptágono arredondado), foco a 5 m: o que está perto e longe do foco desfoca como num filme.
- **Drone:** sensor pequeno (Micro 4/3) com 12 mm (71°), f/2,8 focado longe (tudo nítido), 1/50 s como com um filtro ND: o borrão suave das imagens aéreas.
A exposição manual (ISO) fica como estava. Depois do preset, todos os campos continuam editáveis. Em jogo, pelos plugins: a API `camera_preset(ator, "Cinematic", foco_cm)`.
Custo medido no teste `camera_dof` (o composite e o passe de pós, contra uma câmera simples): o preset Cinemático, o pior caso (o chão inteiro desfocado, com o borrão do obturador), cerca de 0,13 ms no Alto, 0,15 ms no Épico e 0,12 ms no Cinemático, em 1440p (as metas são 0,1, 0,15 e 0,4 ms: o Alto ainda passa um pouco); Jogo quase nada, Drone cerca de 0,06 ms. A forma do diafragma continua em todos os níveis.
--- en
```diagram steps
Select the Camera Actor (or the character's Camera component) | Details > Camera > Camera Preset | Game, Cinematic or Drone | Adjust the focus and the lens if you want
```
Three ready starting points over the **cinema camera** (the physical lens, the bokeh by the iris's blades and the blur by the shutter):
- **Game:** no depth of field and a short shutter (1/120 s): a light blur that keeps the action readable; a 24 mm lens on Full Frame (74°).
- **Cinematic:** 35 mm f/2 on Super 35 (39°), a 180° shutter at 24 fps (1/48 s), 7 blades (a rounded heptagon bokeh), focus at 5 m: what's nearer and farther than the focus blurs as in a film.
- **Drone:** a small sensor (Micro 4/3) with 12 mm (71°), f/2.8 focused far (all sharp), 1/50 s as with an ND filter: the smooth blur of aerial footage.
The manual exposure (ISO) stays as it was. After a preset every field can still be edited. In the game, from plugins: the API `camera_preset(actor, "Cinematic", focus_cm)`.
Cost measured by the `camera_dof` test (the composite and the post pass, against a plain camera): the Cinematic preset, the worst case (the whole ground out of focus, with the shutter blur), about 0.13 ms on High, 0.15 ms on Epic and 0.12 ms on Cinematic, at 1440p (the targets are 0.1, 0.15 and 0.4 ms: High is still a little over); Game next to nothing, Drone about 0.06 ms. The iris shape stays at every level.
--- es
```diagram steps
Selecciona el Camera Actor (o el componente Camera del personaje) | Detalles > Camera > Camera Preset | Juego, Cinemático o Dron | Ajusta el foco y la lente si quieres
```
Tres puntos de partida listos sobre la **cámara de cine** (la lente física, el bokeh por las láminas del diafragma y el desenfoque por el obturador):
- **Juego (Game):** sin profundidad de campo y obturador corto (1/120 s): un desenfoque leve que no estorba la acción; lente de 24 mm en Full Frame (74°).
- **Cinemático (Cinematic):** 35 mm f/2 en Super 35 (39°), obturador de 180° a 24 fps (1/48 s), 7 láminas (bokeh en heptágono redondeado), foco a 5 m: lo que está más cerca y más lejos del foco se desenfoca como en una película.
- **Dron (Drone):** sensor pequeño (Micro 4/3) con 12 mm (71°), f/2,8 enfocado lejos (todo nítido), 1/50 s como con un filtro ND: el desenfoque suave de las imágenes aéreas.
La exposición manual (ISO) queda como estaba. Tras el ajuste, todos los campos siguen editables. En el juego, desde los plugins: la API `camera_preset(actor, "Cinematic", foco_cm)`.
Coste medido en la prueba `camera_dof` (el composite y el pase de post, frente a una cámara simple): el ajuste Cinemático, el peor caso (todo el suelo desenfocado, con el desenfoque del obturador), unos 0,13 ms en Alto, 0,15 ms en Épico y 0,12 ms en Cinemático, a 1440p (las metas son 0,1, 0,15 y 0,4 ms: Alto aún se pasa un poco); Juego casi nada, Dron unos 0,06 ms. La forma del diafragma sigue en todos los niveles.
