id: farm-trailers
kind: howto
title: Fazenda: reboques e ajuda para engatar | Farm: trailers and coupling help | Granja: remolques y ayuda para enganchar
keys: fazenda, farm, granja, reboque, trailer, remolque, semirreboque, semi-trailer, semirremolque, engatar, couple, enganchar, desengatar, uncouple, ré, reverse, marcha atrás, canivete, jackknife, quinta roda, fifth wheel, couple nearest trailer, uncouple trailers, get coupling guide, coupling assist, farmtrailers
--- pt
```diagram steps
Editar > Plugins: Farm: Trailers & Coupling | Coupling Assist no trator | dar ré devagar até o reboque | engata sozinho | On Jackknife avisa na ré
```
## O que traz
O plugin **Farm: Trailers & Coupling** ajuda a engatar e a rebocar.
- No seu Content:
  - **VH_FarmTrailer**: reboque de bola para a barra do trator;
  - **VH_TruckTractor** e **VH_SemiTrailer**: cavalo mecânico e semirreboque na quinta roda.
- **Nós**:
  - **Couple Nearest Trailer**: engata o reboque livre mais perto do engate;
  - **Uncouple Trailers**: solta o que está rebocado;
  - **Get Coupling Guide**: o reboque livre mais perto, a distância e o deslocamento (para um guia de ré), e o ângulo do reboque.
- **Eventos**: On Trailer Coupled, On Trailer Uncoupled, On Jackknife.
- **Componente Coupling Assist** no rebocador:
  - de ré, abaixo de 4 km/h, engata sozinho o reboque dentro do Alcance;
  - avisa quando o reboque passa do Ângulo de Canivete.
--- en
```diagram steps
Edit > Plugins: Farm: Trailers & Coupling | Coupling Assist on the tractor | back slowly to the trailer | it hitches by itself | On Jackknife warns backing up
```
## What it brings
The **Farm: Trailers & Coupling** plugin helps to hitch and to tow.
- In its Content:
  - **VH_FarmTrailer**: a ball trailer for the tractor's drawbar;
  - **VH_TruckTractor** and **VH_SemiTrailer**: a truck tractor and a semi-trailer on a fifth wheel.
- **Nodes**:
  - **Couple Nearest Trailer**: hitches the free trailer nearest the hitch;
  - **Uncouple Trailers**: frees what it tows;
  - **Get Coupling Guide**: the nearest free trailer, its distance and offset (for a backing-up guide), and the trailer's angle.
- **Events**: On Trailer Coupled, On Trailer Uncoupled, On Jackknife.
- **Coupling Assist** component on the tower:
  - backing up under 4 km/h, it hitches the trailer within Reach by itself;
  - it warns when the trailer passes its Jackknife Angle.
--- es
```diagram steps
Editar > Plugins: Farm: Trailers & Coupling | Coupling Assist en el tractor | marcha atrás despacio hasta el remolque | engancha solo | On Jackknife avisa en marcha atrás
```
## Qué trae
El plugin **Farm: Trailers & Coupling** ayuda a enganchar y a remolcar.
- En su Content:
  - **VH_FarmTrailer**: remolque de bola para la barra del tractor;
  - **VH_TruckTractor** y **VH_SemiTrailer**: cabeza tractora y semirremolque en quinta rueda.
- **Nodos**:
  - **Couple Nearest Trailer**: engancha el remolque libre más cercano al enganche;
  - **Uncouple Trailers**: suelta lo remolcado;
  - **Get Coupling Guide**: el remolque libre más cercano, su distancia y desplazamiento (para una guía de marcha atrás), y el ángulo del remolque.
- **Eventos**: On Trailer Coupled, On Trailer Uncoupled, On Jackknife.
- **Componente Coupling Assist** en el remolcador:
  - en marcha atrás, por debajo de 4 km/h, engancha solo el remolque dentro del Alcance;
  - avisa cuando el remolque pasa el Ángulo de Tijera.
