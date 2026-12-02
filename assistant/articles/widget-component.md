id: widget-component
kind: howto
title: Widget Component: uma UI no mundo, clicável pelo raio | Widget Component: a UI in the world, clicked by the ray | Widget Component: una UI en el mundo, pulsada por el rayo
keys: widget component, widget no mundo, world widget, widget en el mundo, ui no mundo, 3d ui, painel, panel, teclado numérico, keypad, monitor, quiosque, kiosk, botão no mundo, button in world, interactor, raio, ray, rayo, widget interaction, draw size, get widget
--- pt
```diagram steps
um Widget Blueprint | uma malha (Plano) com Widget no Details | o widget desenhado ao vivo na malha | o raio do Interactor é o cursor | a tecla de interagir clica
```
## Como montar
1. Faça um **Widget Blueprint** como para a tela (botões, textos, barras).
2. Ponha um **Plano** no nível e, em **Detalhes > Static Mesh**, escolha o widget em **Widget**. **Largura** e **Altura do Widget** são o tamanho da imagem (1024 x 576): o layout fica como numa tela desse tamanho.
3. Dê Play. O widget aparece na malha, com animações e ligações funcionando.

## Clicar
O jogador precisa de um **Interactor** (o pawn já ganha um). O raio da câmera do jogador é o cursor: passa por cima dos botões (On Hovered) e a tecla de interagir (E) aperta o botão. O clique (On Clicked) vale quando a tecla é solta em cima do mesmo botão. Funciona também com Check Box e Slider.

## No Grafo
**Get Widget (Widget Component)** devolve o widget que o ator mostra: use **Set Text**, **Set Percent** e os outros nele. Os eventos dos botões rodam no Grafo do widget, como na tela.

## Custo
A imagem é redesenhada até 30 vezes por segundo, só enquanto uma tela mostra a malha ou o raio está nela. Uma imagem de 512 x 288 custa cerca de 0,01 ms de GPU.
--- en
```diagram steps
a Widget Blueprint | a mesh (Plane) with Widget in Details | the widget drawn live on the mesh | the Interactor's ray is the cursor | the interact key clicks
```
## Setting it up
1. Make a **Widget Blueprint** as for the screen (buttons, texts, bars).
2. Place a **Plane** in the level and, in **Details > Static Mesh**, pick the widget in **Widget**. **Widget Draw Width** and **Height** are the picture's size (1024 x 576): the layout is as on a screen of that size.
3. Press Play. The widget shows on the mesh, its animations and bindings working.

## Clicking
The player needs an **Interactor** (the pawn gets one). The player camera's ray is the cursor: it hovers the buttons (On Hovered) and the interact key (E) presses a button. The click (On Clicked) counts when the key is released over the same button. Check Boxes and Sliders work too.

## In a Graph
**Get Widget (Widget Component)** gives the widget the actor shows: use **Set Text**, **Set Percent** and the rest on it. The buttons' events run in the widget's Graph, as on the screen.

## Cost
The picture is drawn again up to 30 times a second, only while the mesh is on screen or the ray is on it. A 512 x 288 picture costs about 0.01 ms of GPU.
--- es
```diagram steps
un Widget Blueprint | una malla (Plano) con Widget en Detalles | el widget dibujado en vivo en la malla | el rayo del Interactor es el cursor | la tecla de interactuar pulsa
```
## Cómo armarlo
1. Haga un **Widget Blueprint** como para la pantalla (botones, textos, barras).
2. Ponga un **Plano** en el nivel y, en **Detalles > Static Mesh**, elija el widget en **Widget**. **Ancho** y **Alto del Widget** son el tamaño de la imagen (1024 x 576): el diseño queda como en una pantalla de ese tamaño.
3. Dé Play. El widget aparece en la malla, con animaciones y enlaces funcionando.

## Pulsar
El jugador necesita un **Interactor** (el pawn ya recibe uno). El rayo de la cámara del jugador es el cursor: pasa sobre los botones (On Hovered) y la tecla de interactuar (E) aprieta el botón. El clic (On Clicked) vale cuando la tecla se suelta sobre el mismo botón. Funciona también con Check Box y Slider.

## En el Grafo
**Get Widget (Widget Component)** da el widget que muestra el actor: use **Set Text**, **Set Percent** y los demás en él. Los eventos de los botones corren en el Grafo del widget, como en la pantalla.

## Costo
La imagen se vuelve a dibujar hasta 30 veces por segundo, solo mientras la malla está a la vista o el rayo está en ella. Una imagen de 512 x 288 cuesta cerca de 0,01 ms de GPU.
