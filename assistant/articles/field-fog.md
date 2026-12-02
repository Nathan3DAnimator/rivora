id: field-fog
kind: howto
title: Neblina do campo (neblina baixa de manhã) | Field fog (low morning fog) | Niebla del campo (niebla baja por la mañana)
keys: neblina, fog, niebla, neblina do campo, field fog, niebla del campo, neblina baixa, ground fog, niebla baja, manhã, morning, mañana, amanhecer, dawn, amanecer, orvalho, dew, rocío, umidade, moisture, humedad, local fog volume, ruído, noise, ruido, fazenda, farm, granja, névoa, mist, bruma
--- pt
```diagram steps
Editar > Plugins: ligue Farm: Field Fog | Um ator sobre o campo, escalado para cobri-lo (1 de escala = 100 cm) | Adicione o componente Field Fog | A hora do calendário, a umidade do solo, o frio e o vento dão a neblina
```
- O plugin dá ao ator um **Local Fog Volume** (caixa, mais fina para cima, com **Drifting Noise**: manchas e fiapos que andam com uma brisa) e regula a densidade a cada quadro.
- **A hora** (o calendário, N13): forma-se depois de **Form Hour** (21 h), é mais densa na **Peak Hour** (6 h, o amanhecer) e o sol a dissipa até a **Clear Hour** (10 h).
- **O solo:** a umidade do Ground Field embaixo (cinco amostras) conta pelo **Moisture Weight**: o campo molhado ou regado tem neblina mais densa que o seco. Noites frias (a temperatura do calendário) têm mais; o vento do clima regional a leva (**Wind Clears** m/s: nenhuma).
- **Max Density** é a densidade no pico (1/m); **Density** e **Moisture** mostram o que está valendo. A troca de hora (dormir, pular o tempo) engrossa ou dissipa a neblina suavemente.
- Precisa da neblina volumétrica (Médio para cima): os feixes do sol baixo e o halo das lâmpadas atravessam a neblina.
- Nós: **Get Field Fog**; eventos **On Fog Formed** e **On Fog Cleared**. O ruído que anda também está em qualquer Local Fog Volume (Details > Drifting Noise, Noise Size).
- Custo medido no teste `field_fog`: dentro de 0,1 ms no Alto, 0,2 ms no Épico e 0,3 ms no Cinemático, em 1440p.
--- en
```diagram steps
Edit > Plugins: turn on Farm: Field Fog | An actor over the field, scaled to cover it (1 of scale = 100 cm) | Add the Field Fog component | The calendar's hour, the soil's moisture, the cold and the wind give the fog
```
- The plugin gives the actor a **Local Fog Volume** (a box, thinner upward, with **Drifting Noise**: patches and wisps moving with a breeze) and sets its density every frame.
- **The hour** (the calendar, N13): it forms after **Form Hour** (21 h), is thickest at **Peak Hour** (6 h, dawn) and the sun burns it off by **Clear Hour** (10 h).
- **The soil:** the Ground Field's moisture under it (five samples) counts by **Moisture Weight**: a wet or watered field has denser fog than a dry one. Cold nights (the calendar's temperature) have more; the regional weather's wind clears it (**Wind Clears** m/s: none).
- **Max Density** is the density at the peak (1/m); **Density** and **Moisture** show what holds now. A change of hour (sleeping, skipping time) thickens or clears it smoothly.
- It needs the volumetric fog (Medium and up): the low sun's shafts and the lamps' halos go through it.
- Nodes: **Get Field Fog**; events **On Fog Formed** and **On Fog Cleared**. The drifting noise is on any Local Fog Volume too (Details > Drifting Noise, Noise Size).
- Cost measured by the `field_fog` test: within 0.1 ms on High, 0.2 ms on Epic and 0.3 ms on Cinematic, at 1440p.
--- es
```diagram steps
Editar > Plugins: activa Farm: Field Fog | Un actor sobre el campo, escalado para cubrirlo (1 de escala = 100 cm) | Añade el componente Field Fog | La hora del calendario, la humedad del suelo, el frío y el viento dan la niebla
```
- El plugin le da al actor un **Local Fog Volume** (una caja, más fina hacia arriba, con **Drifting Noise**: manchas y jirones que avanzan con una brisa) y ajusta su densidad cada fotograma.
- **La hora** (el calendario, N13): se forma después de **Form Hour** (21 h), es más densa en la **Peak Hour** (6 h, el amanecer) y el sol la disipa hasta la **Clear Hour** (10 h).
- **El suelo:** la humedad del Ground Field debajo (cinco muestras) cuenta según **Moisture Weight**: un campo mojado o regado tiene niebla más densa que uno seco. Las noches frías (la temperatura del calendario) tienen más; el viento del clima regional se la lleva (**Wind Clears** m/s: ninguna).
- **Max Density** es la densidad en el pico (1/m); **Density** y **Moisture** muestran lo que vale ahora. Un cambio de hora (dormir, saltar el tiempo) la espesa o la disipa suavemente.
- Necesita la niebla volumétrica (Medio en adelante): los haces del sol bajo y el halo de las lámparas la atraviesan.
- Nodos: **Get Field Fog**; eventos **On Fog Formed** y **On Fog Cleared**. El ruido que avanza también está en cualquier Local Fog Volume (Detalles > Drifting Noise, Noise Size).
- Coste medido en la prueba `field_fog`: dentro de 0,1 ms en Alto, 0,2 ms en Épico y 0,3 ms en Cinemático, a 1440p.
