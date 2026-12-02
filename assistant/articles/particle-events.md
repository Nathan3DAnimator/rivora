id: particle-events
kind: howto
title: Partículas: eventos, sub-emissores, parâmetros de usuário e escalabilidade | Particles: events, sub-emitters, user parameters and scalability | Partículas: eventos, subemisores, parámetros de usuario y escalabilidad
keys: evento de particula, particle event, event handler, receive event, receber evento, morte, death, colisao, collision, spawn, sub emissor, sub emitter, subemisor, rastro, trail, faisca, sparks, respingo, splash, user parameter, parametro de usuario, set niagara float parameter, set niagara vector parameter, set niagara color parameter, escalabilidade, scalability, cull distance, distancia de corte, orcamento de particulas, particle budget, niagara
--- pt
```diagram steps
Emissor A (a origem) | Emissor B: Receber Evento (Morte, Colisão ou Nascimento) ou Sub-emissor | Parâmetros de Usuário: Set Niagara ... Parameter | Escalabilidade: nível, distância, orçamento
```
## Eventos e sub-emissores
- No emissor que vai **receber**, ponha o módulo **Receber Evento** (no estágio do Emissor). Escolha o **Emissor de Origem** (1 é o primeiro), o **Evento** e a **Quantidade por Evento**:
  - **Nascimento**: uma partícula de B quando cada uma de A nasce.
  - **Morte**: onde cada uma de A morre (fumaça onde a faísca apaga).
  - **Colisão**: onde cada uma de A bate no chão (respingo da chuva).
- **Sub-emissor** (módulo **Sub Emitter**): cada partícula do emissor pai deixa a Quantidade por Partícula ao longo da vida, no lugar onde está (um rastro atrás de cada faísca).
- **Herdar Velocidade** passa parte da velocidade da origem; **Espalhamento** dá a velocidade em direções ao acaso. Vida, tamanho, cor, forças e o renderer são os do emissor que recebe.
- Tudo acontece na GPU, sem filas: cada partícula de origem tem as suas vagas no emissor que recebe, então o resultado é o mesmo em toda execução.

## Parâmetros de Usuário (Blueprint)
- No editor do sistema (selecione o sistema), **+ Parâmetro de Usuário** cria um valor com nome: Float, Vector ou Color, com o valor padrão.
- **+ Ligar a um Parâmetro de Módulo** escolhe o que ele controla, por exemplo a taxa do Spawn Rate ou a cor do Initial Color. Um vetor ou uma cor preenche o parâmetro e os seguintes.
- No Blueprint, **Set Niagara Float / Vector / Color Parameter** muda o valor **só naquele ator**: as partículas continuam, sem recomeçar.

## Escalabilidade
- O módulo **Escalabilidade** diz quanto do emissor toca em cada nível (Baixo, Médio, Alto, Épico) e a **Distância de Corte**: longe da câmera, o emissor não é simulado nem desenhado.
- Há um **orçamento** de partículas por quadro em cada nível (2 M no Baixo, 8 M no Médio, 16 M no Alto e 32 M no Épico e no Cinemático). Passou dele? Todos os emissores nascem menos, pelo mesmo fator, e o efeito continua com a mesma cara.
--- en
```diagram steps
Emitter A (the source) | Emitter B: Receive Event (Death, Collision or Spawn) or Sub Emitter | User Parameters: Set Niagara ... Parameter | Scalability: level, distance, budget
```
## Events and sub-emitters
- On the emitter that **receives**, add the **Receive Event** module (in the Emitter stage). Pick the **Source Emitter** (1 is the first one), the **Event** and the **Count per Event**:
  - **Spawn**: a particle of B when each one of A is born.
  - **Death**: where each one of A dies (smoke where the spark goes out).
  - **Collision**: where each one of A hits the ground (the rain's splash).
- **Sub-emitter** (the **Sub Emitter** module): each particle of the parent emitter leaves the Count per Particle along its life, where it is at that moment (a trail behind each spark).
- **Inherit Velocity** passes on part of the source's velocity; **Spread Speed** sends them in random directions. The life, size, color, forces and renderer are the receiving emitter's own.
- It all happens on the GPU, with no queues: each source particle owns its slots in the receiving emitter, so the result is the same on every run.

## User Parameters (Blueprint)
- In the system's editor (select the system), **+ User Parameter** makes a named value: Float, Vector or Color, with its default.
- **+ Bind to a Module Parameter** picks what it drives, for example Spawn Rate's rate or Initial Color's color. A vector or a color fills that parameter and the next ones.
- In a Blueprint, **Set Niagara Float / Vector / Color Parameter** changes it **on that actor only**: the particles go on, without starting over.

## Scalability
- The **Scalability** module says how much of the emitter plays at each level (Low, Medium, High, Epic) and its **Cull Distance**: far from the camera, the emitter is neither simulated nor drawn.
- Each level has a **budget** of particles a frame (2 M at Low, 8 M at Medium, 16 M at High, 32 M at Epic and Cinematic). Over it, every emitter spawns less by the same factor, and the effect keeps its look.
--- es
```diagram steps
Emisor A (el origen) | Emisor B: Recibir Evento (Muerte, Colisión o Nacimiento) o Subemisor | Parámetros de Usuario: Set Niagara ... Parameter | Escalabilidad: nivel, distancia, presupuesto
```
## Eventos y subemisores
- En el emisor que **recibe**, añade el módulo **Recibir Evento** (en la etapa del Emisor). Elige el **Emisor de Origen** (1 es el primero), el **Evento** y la **Cantidad por Evento**:
  - **Nacimiento**: una partícula de B cuando nace cada una de A.
  - **Muerte**: donde muere cada una de A (humo donde se apaga la chispa).
  - **Colisión**: donde cada una de A choca con el suelo (la salpicadura de la lluvia).
- **Subemisor** (el módulo **Sub Emitter**): cada partícula del emisor padre deja la Cantidad por Partícula a lo largo de su vida, donde está en ese momento (un rastro tras cada chispa).
- **Heredar Velocidad** pasa parte de la velocidad del origen; **Dispersión** las lanza en direcciones al azar. La vida, el tamaño, el color, las fuerzas y el renderer son los del emisor que recibe.
- Todo ocurre en la GPU, sin colas: cada partícula de origen tiene sus plazas en el emisor que recibe, así que el resultado es el mismo en cada ejecución.

## Parámetros de Usuario (Blueprint)
- En el editor del sistema (selecciona el sistema), **+ Parámetro de Usuario** crea un valor con nombre: Float, Vector o Color, con su valor por defecto.
- **+ Vincular a un Parámetro de Módulo** elige lo que controla, por ejemplo la tasa de Spawn Rate o el color de Initial Color. Un vector o un color llena ese parámetro y los siguientes.
- En un Blueprint, **Set Niagara Float / Vector / Color Parameter** lo cambia **solo en ese actor**: las partículas siguen, sin empezar de nuevo.

## Escalabilidad
- El módulo **Escalabilidad** dice cuánto del emisor se reproduce en cada nivel (Bajo, Medio, Alto, Épico) y su **Distancia de Corte**: lejos de la cámara, el emisor no se simula ni se dibuja.
- Cada nivel tiene un **presupuesto** de partículas por cuadro (2 M en Bajo, 8 M en Medio, 16 M en Alto y 32 M en Épico y Cinemático). Si se supera, todos los emisores nacen menos por el mismo factor, y el efecto mantiene su aspecto.
