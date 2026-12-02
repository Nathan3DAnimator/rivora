id: work-dust
kind: howto
title: Poeira de trabalho: poeira e torrões das máquinas | Work dust: the machines' dust and clods | Polvo de trabajo: polvo y terrones de las máquinas
keys: poeira, dust, polvo, poeira de trabalho, work dust, polvo de trabajo, torrão, clod, terrón, lama, mud, barro, trator, tractor, colheitadeira, harvester, cosechadora, nuvem de poeira, dust cloud, nube de polvo, partículas com sombra, shadowed particles, partículas con sombra, partículas suaves, soft particles, espalhamento, forward scattering, contraluz, against the sun, umidade, moisture, humedad
--- pt
```diagram steps
Editar > Plugins: ligue Farm: Work Dust | Adicione o componente Work Dust ao trator ou à ferramenta | Ande sobre o Ground Field | Solo seco: poeira; solo úmido: torrões e lama
```
- A umidade do Ground Field atrás da máquina decide: abaixo de **Dry Below** (0,4) uma nuvem de poeira que sobe, cresce e é levada pelo vento; acima de **Mud Above** (0,6) torrões e lama que sobem e caem de volta; entre os dois, menos de cada. A quantidade segue a velocidade (inteira a **Full Speed** km/h) e o **Amount**.
- A poeira usa partículas **com sombra**: o Sprite Renderer com **Lit = 2** recebe a sombra virtual do sol e a das nuvens e espalha a luz para a frente (brilha contra o sol, como a poeira de verdade). Qualquer sistema de partículas pode usar: Sprite Renderer > Lit = 2.
- **Partículas suaves** (automático, do Médio para cima): onde a nuvem encosta no chão ou numa máquina ela some aos poucos, sem a linha reta do corte. Vale para todo sprite de disco macio ou de textura (a distância do esmaecimento é metade do tamanho da partícula, até 1,5 m); o disco duro e o quadrado continuam com a borda. Não há nada para ligar; no Baixo fica desligado. Custo: cerca de 0,01 ms. Visto de muito longe e rente ao chão, o esmaecimento ocupa poucos pixels.
- **Cloud**: com uma Exponential Height Fog volumétrica no nível, a nuvem grande também engrossa a neblina volumétrica atrás da máquina (os feixes do sol a atravessam). Sem neblina volumétrica, ficam só as partículas.
- **Dust**, **Clods** e **Moisture** mostram o que está valendo; nó **Get Work Dust**.
- Custo medido no teste `farm_dust` (partículas e nuvem): dentro de 0,3 ms no Alto, 0,6 ms no Épico e 0,9 ms no Cinemático, em 1440p.
--- en
```diagram steps
Edit > Plugins: turn on Farm: Work Dust | Add the Work Dust component to the tractor or the tool | Drive over the Ground Field | Dry soil: dust; wet soil: clods and mud
```
- The Ground Field's moisture behind the machine decides: under **Dry Below** (0.4) a cloud of dust that rises, grows and drifts with the wind; over **Mud Above** (0.6) clods and mud thrown up and falling back; between, less of each. The amount follows the speed (all of it at **Full Speed** km/h) and **Amount**.
- The dust uses **shadowed** particles: the Sprite Renderer with **Lit = 2** gets the sun's virtual shadow and the clouds' shadow and scatters light forward (bright against the sun, as real dust). Any particle system can use it: Sprite Renderer > Lit = 2.
- **Soft particles** (automatic, Medium and up): where the cloud touches the ground or a machine it fades out, with no straight cut line. It applies to every soft disc or textured sprite (the fade distance is half the particle size, up to 1.5 m); the hard disc and the square keep their edge. Nothing to turn on; off on Low. Cost: about 0.01 ms. Seen from very far and grazing the ground, the fade covers only a few pixels.
- **Cloud**: with a volumetric Exponential Height Fog in the level, the big cloud also thickens the volumetric fog behind the machine (the sun's shafts go through it). With no volumetric fog, the particles alone.
- **Dust**, **Clods** and **Moisture** show what holds now; node **Get Work Dust**.
- Cost measured by the `farm_dust` test (particles and cloud): within 0.3 ms on High, 0.6 ms on Epic and 0.9 ms on Cinematic, at 1440p.
--- es
```diagram steps
Editar > Plugins: activa Farm: Work Dust | Añade el componente Work Dust al tractor o a la herramienta | Avanza sobre el Ground Field | Suelo seco: polvo; suelo húmedo: terrones y barro
```
- La humedad del Ground Field detrás de la máquina decide: por debajo de **Dry Below** (0,4) una nube de polvo que sube, crece y se lleva el viento; por encima de **Mud Above** (0,6) terrones y barro que suben y vuelven a caer; entre ambos, menos de cada uno. La cantidad sigue la velocidad (toda a **Full Speed** km/h) y el **Amount**.
- El polvo usa partículas **con sombra**: el Sprite Renderer con **Lit = 2** recibe la sombra virtual del sol y la de las nubes y dispersa la luz hacia delante (brilla a contraluz, como el polvo real). Cualquier sistema de partículas puede usarlo: Sprite Renderer > Lit = 2.
- **Partículas suaves** (automático, de Medio hacia arriba): donde la nube toca el suelo o una máquina se desvanece, sin la línea recta del corte. Vale para todo sprite de disco blando o de textura (la distancia del desvanecimiento es la mitad del tamaño de la partícula, hasta 1,5 m); el disco duro y el cuadrado conservan el borde. No hay nada que activar; en Bajo está apagado. Coste: unos 0,01 ms. Visto desde muy lejos y a ras del suelo, el desvanecimiento ocupa pocos píxeles.
- **Cloud**: con una Exponential Height Fog volumétrica en el nivel, la nube grande también espesa la niebla volumétrica detrás de la máquina (los haces del sol la atraviesan). Sin niebla volumétrica, solo las partículas.
- **Dust**, **Clods** y **Moisture** muestran lo que vale ahora; nodo **Get Work Dust**.
- Coste medido en la prueba `farm_dust` (partículas y nube): dentro de 0,3 ms en Alto, 0,6 ms en Épico y 0,9 ms en Cinemático, a 1440p.
