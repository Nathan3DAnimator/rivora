id: livestock-workers
kind: howto
title: Animais e trabalhadores da fazenda | Livestock and farm workers | Ganadería y trabajadores de la granja
keys: animal, animais, animales, vaca, cow, vaca, ovelha, sheep, oveja, galinha, chicken, gallina, porco, pig, cerdo, curral, pen, corral, leite, milk, leche, lã, wool, lana, ovos, eggs, huevos, ração, feed, pienso, água, water, agua, palha, straw, paja, trabalhador, worker, trabajador, contratar, hire, contratar, faixa, lane, pasada, cabeceira, headland, cabecera, salário, wage, salario, get pen, add food, add water, add straw, collect product, buy animals, hire worker, dismiss worker, get worker
--- pt
```diagram steps
Montar o curral (Animal Pen) | alimentar: fardos, caçambas ou Add Food | os animais dão o produto por dia | Collect Product vende | contratar um trabalhador para o campo
```
## Animais (plugin Farm: Livestock)
Ponha **Animal Pen** num ator no meio do curral (Width x Length), com a Species (0 vacas, 1 ovelhas, 2 galinhas, 3 porcos) e o número de Animals. Eles andam pelo curral. A cada dia do calendário comem a Food, bebem a Water e sujam a Straw. Bem cuidados, dão o Product: leite, lã, ovos ou peso. Com fome ou sede, dão menos e a saúde cai (**On Hungry**). Um fardo de feno ou de silagem deixado no cocho é comido; um de palha vira cama. Uma caçamba de silagem ou de grão parada ali enche o cocho. **Collect Product** vende o que eles deram, e **Buy Animals** compra mais, os dois com o dinheiro da fazenda.

## Trabalhadores (plugin Farm: Farm Workers)
Ponha **Farm Worker** num trator com o implemento e use **Hire Worker** com o campo: um ator com Contract Field, Land Plot ou Crop Plot. O trabalhador dirige o campo em faixas Lane Width à parte, com o implemento baixado em cada uma e levantado na cabeceira (Headland), na velocidade Speed. Ele recebe Wage por hora do relógio do jogo e para quando o dinheiro acaba (**On Worker Unpaid**). No fim dispara **On Work Done**; **Get Worker** mostra a faixa e o progresso.
--- en
```diagram steps
Set up the pen (Animal Pen) | feed them: bales, bins or Add Food | the animals give their product each day | Collect Product sells it | hire a worker for the field
```
## Livestock (plugin Farm: Livestock)
Put **Animal Pen** on an actor in the pen's middle (Width x Length), with its Species (0 cows, 1 sheep, 2 chickens, 3 pigs) and its number of Animals. They walk about the pen. Every day of the calendar they eat the Food, drink the Water and soil the Straw. Well kept, they give their Product: milk, wool, eggs or weight. Hungry or thirsty, they give less and their health falls (**On Hungry**). A hay or silage bale left at the trough is eaten; a straw one becomes bedding. A bin of silage or grain stopped there fills the trough. **Collect Product** sells what they gave and **Buy Animals** buys more, both with the farm's money.

## Farm workers (plugin Farm: Farm Workers)
Put **Farm Worker** on a tractor with its implement and use **Hire Worker** with the field: an actor with a Contract Field, Land Plot or Crop Plot. The worker drives the field in lanes Lane Width apart, with the implement lowered on each and raised at the Headland, at its Speed. It is paid Wage an hour of the game's clock and stops when the money runs out (**On Worker Unpaid**). At the end **On Work Done** fires; **Get Worker** shows the lane and the progress.
--- es
```diagram steps
Montar el corral (Animal Pen) | alimentarlos: pacas, tolvas o Add Food | los animales dan su producto cada día | Collect Product lo vende | contratar un trabajador para el campo
```
## Ganadería (plugin Farm: Livestock)
Ponga **Animal Pen** en un actor en el medio del corral (Width x Length), con la Species (0 vacas, 1 ovejas, 2 gallinas, 3 cerdos) y el número de Animals. Caminan por el corral. Cada día del calendario comen la Food, beben la Water y ensucian la Straw. Bien cuidados, dan su Product: leche, lana, huevos o peso. Con hambre o sed, dan menos y su salud baja (**On Hungry**). Una paca de heno o de ensilado dejada en el comedero se come; una de paja se vuelve cama. Una tolva de ensilado o de grano parada allí llena el comedero. **Collect Product** vende lo que dieron y **Buy Animals** compra más, ambos con el dinero de la granja.

## Trabajadores (plugin Farm: Farm Workers)
Ponga **Farm Worker** en un tractor con su apero y use **Hire Worker** con el campo: un actor con Contract Field, Land Plot o Crop Plot. El trabajador conduce el campo en pasadas separadas Lane Width, con el apero bajado en cada una y levantado en la cabecera (Headland), a su Speed. Cobra Wage por hora del reloj del juego y se detiene cuando se acaba el dinero (**On Worker Unpaid**). Al terminar se dispara **On Work Done**; **Get Worker** muestra la pasada y el progreso.
