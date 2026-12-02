id: scene-capture
kind: howto
title: Câmera de segurança: a imagem de uma câmera numa tela (Scene Capture) | Security camera: a camera's picture on a screen (Scene Capture) | Cámara de seguridad: la imagen de una cámara en una pantalla (Scene Capture)
keys: tela emissiva, emissive screen, pantalla emisiva, brilho da tela, screen brightness, brillo de pantalla, tela ilumina, screen light, scene capture, captura de cena, captura de escena, render target, câmera de segurança, security camera, cámara de seguridad, cctv, monitor, tela, screen, pantalla, m_screen, capture, static, chuvisco, estática, snow, set screen camera, set screen static, set camera capture, espelho, mirror, minimapa, minimap, orçamento, budget
--- pt
```diagram steps
um Ator de Câmera com Captura de Cena | uma malha com o material Examples/M_Screen | Set Screen Camera liga a tela à câmera | só as câmeras numa tela visível renderizam | dentro do orçamento do quadro
```
## Como montar
1. Ponha um **Ator de Câmera** onde a câmera de segurança fica. Em **Detalhes**, marque **Captura de Cena**. **Largura da Captura** (320 px) e **Taxa da Captura** (15 por segundo) dizem o tamanho e quantas vezes por segundo a imagem é atualizada.
2. Ponha uma malha para a tela (um Cubo fino, um Plano) com o material **Materials/Examples/M_Screen**. Ele tem os parâmetros **Capture** e **Static**.
3. No **Grafo**: **Set Screen Camera** (Screen: a tela, Camera: a câmera). A tela mostra o que a câmera vê, ao vivo. **Set Screen Static** mistura chuvisco (0 a 1; -1 apaga a tela). Camera vazia: sem sinal (chuvisco).

## Por que é leve
- Só renderiza a câmera que aparece numa tela visível no quadro. A própria GPU marca as telas que desenhou.
- No máximo 2 câmeras por quadro, a mais atrasada primeiro, cada uma na sua taxa.
- Cada imagem de 320 x 180 custa cerca de 0,04 ms de GPU (RTX 3060). **Capturar Sempre** renderiza mesmo sem tela à vista.

## A IA vê pela câmera
A condição **Observado** do State Tree conta uma câmera que captura só enquanto alguma tela a mostra: o animatrônico fica parado quando o jogador o olha pelo monitor.

## A tela brilha e ilumina como um monitor de verdade
- A imagem é **luz** (Emission), não cor pintada: cerca de **250 nits**, como um monitor comum; o vidro desligado é escuro e brilhante, e o reflexo da sala aparece por cima dele (o Fresnel do vidro).
- **Screen Brightness** (no M_Screen; 1 = 250 nits) deixa a tela mais forte ou mais fraca.
- A tela **ilumina a sala** com a cor média do que mostra: o rosto e a mesa na frente pegam a cor da câmera. A cor sai de 64 pontos da própria imagem, lidos só quando ela é atualizada (custo perto de zero). **Emissive Light** do material regula essa luz (0: não ilumina). Desligada (Static -1), não ilumina.
- O **Widget Component** faz o mesmo: a interface desenhada brilha e ilumina com a cor dela.

--- en
```diagram steps
a Camera Actor with Scene Capture | a mesh with the Examples/M_Screen material | Set Screen Camera links the screen to the camera | only the cameras on a visible screen render | within the frame's budget
```
## Setting it up
1. Place a **Camera Actor** where the security camera hangs. In **Details**, check **Scene Capture**. **Capture Width** (320 px) and **Capture Rate** (15 a second) set its size and how often it updates.
2. Place a mesh for the screen (a thin Cube, a Plane) with the **Materials/Examples/M_Screen** material. It has the **Capture** and **Static** parameters.
3. In a **Graph**: **Set Screen Camera** (Screen: the screen, Camera: the camera). The screen shows what the camera sees, live. **Set Screen Static** mixes in snow (0 to 1; -1 turns the screen off). No Camera: no signal (snow).

## Why it is cheap
- Only a camera shown on a screen visible this frame renders. The GPU itself marks the screens it drew.
- At most 2 cameras a frame, the stalest first, each at its own rate.
- A 320 x 180 picture costs about 0.04 ms of GPU (RTX 3060). **Capture Always** renders it even with no screen in view.

## The AI sees through the camera
The State Tree's **Observed** condition counts a capturing camera only while a screen shows it: the animatronic holds still while the player watches it on the monitor.

## The screen glows and lights like a real monitor
- The picture is **light** (Emission), not a painted color: about **250 nits**, as a common monitor; the glass off is dark and glossy, and the room's reflection shows over it (the glass's Fresnel).
- **Screen Brightness** (on M_Screen; 1 = 250 nits) makes the screen stronger or dimmer.
- The screen **lights the room** with the mean color of what it shows: the face and the desk in front take the camera's color. The color comes from 64 points of the picture itself, read only when it updates (cost near zero). The material's **Emissive Light** scales that light (0: none). Off (Static -1), it lights nothing.
- The **Widget Component** does the same: the drawn interface glows and lights with its color.

--- es
```diagram steps
un Actor de Cámara con Captura de Escena | una malla con el material Examples/M_Screen | Set Screen Camera une la pantalla a la cámara | solo renderizan las cámaras en una pantalla visible | dentro del presupuesto del cuadro
```
## Cómo armarlo
1. Ponga un **Actor de Cámara** donde va la cámara de seguridad. En **Detalles**, marque **Captura de Escena**. **Ancho de la Captura** (320 px) y **Frecuencia de la Captura** (15 por segundo) dan el tamaño y cuántas veces por segundo se actualiza.
2. Ponga una malla para la pantalla (un Cubo fino, un Plano) con el material **Materials/Examples/M_Screen**. Tiene los parámetros **Capture** y **Static**.
3. En el **Grafo**: **Set Screen Camera** (Screen: la pantalla, Camera: la cámara). La pantalla muestra lo que ve la cámara, en vivo. **Set Screen Static** mezcla estática (0 a 1; -1 apaga la pantalla). Sin Camera: sin señal (estática).

## Por qué es liviano
- Solo renderiza la cámara que aparece en una pantalla visible en el cuadro. La propia GPU marca las pantallas que dibujó.
- Como máximo 2 cámaras por cuadro, la más atrasada primero, cada una a su frecuencia.
- Una imagen de 320 x 180 cuesta cerca de 0,04 ms de GPU (RTX 3060). **Capturar Siempre** la renderiza aunque no haya pantalla a la vista.

## La IA ve por la cámara
La condición **Observado** del State Tree cuenta una cámara que captura solo mientras una pantalla la muestra: el animatrónico se queda quieto mientras el jugador lo mira en el monitor.

## La pantalla brilla e ilumina como un monitor de verdad
- La imagen es **luz** (Emission), no un color pintado: unos **250 nits**, como un monitor común; el vidrio apagado es oscuro y brillante, y el reflejo de la sala aparece encima (el Fresnel del vidrio).
- **Screen Brightness** (en M_Screen; 1 = 250 nits) hace la pantalla más fuerte o más tenue.
- La pantalla **ilumina la sala** con el color medio de lo que muestra: la cara y la mesa delante toman el color de la cámara. El color sale de 64 puntos de la propia imagen, leídos solo cuando se actualiza (coste casi cero). El **Emissive Light** del material regula esa luz (0: no ilumina). Apagada (Static -1), no ilumina.
- El **Widget Component** hace lo mismo: la interfaz dibujada brilla e ilumina con su color.
