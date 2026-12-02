# Veículos (2026-11-07, pedido do usuário)

Pedido: "sistemas para quem quer fazer jogos de carros: profissional mas intuitivo, com suporte a todo tipo de veículo,
terrestre, aquático, trens e voadores; completo: suspensão com molas e amortecedores, pistões, engrenagens, rodas,
partes móveis como portas".

## Arquivos
- `src/vehicle.h/.c`: o asset `.rvehicle` (JSON: chassi + até 48 peças), os 10 modelos, a montagem do ator (componentes
  de formas básicas com `CAttach`, todos no nível 1), Water Body e Rail.
- `src/vehicle_sim.inc`: a simulação (SI por dentro, 4 subpassos fixos por quadro, nada alocado no quadro).
- `src/vehicle_play.inc`: o quadro, a entrada do jogador, os trens, as peças visuais, a câmera, os trilhos desenhados,
  o autoteste.
- `src/vehicle_editor.c/h`: a janela do asset (chassi, marchas, peças; vistas de cima e de lado).
- Componentes: `CVehicle` (asset, Auto Possess, motor ligado, trilho, engate), `CWater`, `CRail` (64 pontos).
- `bp_components_place_actor`: coloca os componentes de um ator na hora (o veículo move depois do posicionamento do
  quadro). `bp_get_input`: os eixos do jogador. Os veículos saem das caixas estáticas do nível (`build_boxes`), e as
  caixas passam a ser montadas também quando há veículos.

## A simulação
- Chassi rígido (inércia de caixa, giroscópico), gravidade, arrasto `0.5 rho CdA v|v|`, downforce.
- Roda: raio do ponto de montagem para baixo (`bp_trace_boxes`: caixas e landscapes); mola + amortecedor + barra
  estabilizadora (metade da mola entre as rodas do eixo) + batente. Pneu: Pacejka (B 10, C 1.9 longitudinal; B 8, C 1.3
  lateral) com elipse de atrito; esterço reduzido com a velocidade.
- **Roda implícita** (bug achado): a rotação da roda contra a inclinação do pneu é resolvida de forma semi-implícita.
  Explícita, num subpasso ela passava do pico do pneu e disparava (3000 rad/s; o tanque não andava, a moto ia a 21 km/h).
  Mais o controle de tração e o ABS (torque até o pico de aderência; o freio de mão trava).
- Motor: curva de torque (pico em Peak RPM), embreagem que patina abaixo de 1,5x a marcha lenta, freio motor,
  limitador. Câmbio automático pelas RPM **das rodas** (as do motor solto faziam trocas falsas). Ré: acelerador negativo
  parado (o nó de freio só freia). Diferencial: as rodas de tração puxadas para a média (travado 1, autoblocante p).
- Tanque: cada lado pelo acelerador ± direção, atrito lateral das esteiras 0,3, giro amortecido (~40 graus/s).
- Moto: torque de inclinação para a inclinação que a curva pede `atan(v yawrate / g)`.
- Boias: empuxo `rho g V fração` + arrasto da água (correnteza); ondas de dois trens senoidais.
- Asa: alfa pela velocidade no ponto, Cl linear até o estol e caindo depois, arrasto induzido; controles (profundor,
  ailerons com o sinal pelo lado, leme e deriva: +1 vira o nariz à direita).
- Rotor: coletivo em volta do pairar (Estabilidade), cíclico inclina o empuxo, cauda gira, nivelamento e amortecimento.
- Trem: 1D ao longo do trilho (Catmull-Rom com tabela de comprimento), tração limitada pela aderência, rampa, arrasto,
  freio; vagões engatados seguem à folga; carroceria entre os dois truques.
- Colisão do chassi: 13 pontos da caixa contra as caixas do nível e o landscape (impulso com restituição 0,15 e atrito).
- **Convenção**: +Y é a direita (a da Unreal, `level_camera_basis`); os modelos põem L em -Y.

## Medidas (RTX 3060, 1440p)
| Cena | Resultado |
|---|---|
| `--scene vehicles` (11 veículos de 9 tipos, 36 rodas, validação) | 313 fps; veículos 0,08 ms de CPU por quadro |
| autoteste | carro 0-144 km/h em 10 s, para em 6 s; tanque gira 123 graus em 3 s e anda a 60 km/h; moto 111 km/h inclinada 23 graus; barco 29 km/h; avião a 103 m em 40 s; helicóptero paira (sobe 80 cm em 3 s solto); trem 64 km/h, vagão a 19 m |

Testes: `vehicle_selftest` (sem nível: chão plano em 0), `vehicles_scene` (a cena, validação, 200 fps).

## Limites / próximos passos
- Rodas como raios (sem largura no contato); chassi sem colisão contra corpos rígidos (contra outros veículos: Q27.4, abaixo).
- Sem som de motor ainda (o RPM está em `vehicle_info` para ligar a um Sound Cue).
- Trem só em trilhos do mesmo ator (sem desvios/agulhas).
- No editor a locomotiva fica onde foi posta até o Play (só então entra no trilho).

## Veículo a partir do modelo importado (2026-11-08, pedido do usuário: "confuso com a mesh que ele importou")
- **Ator > Criar Veículo a partir da Seleção > tipo** (e o botão **Criar Veículo...** nos Detalhes de uma malha):
  `vehicle_from_actors` (`vehicle_build.inc`). A maior peça é a carroceria; rodas pelo nome (wheel, tire, roda, pneu,
  rueda...) ou pelo formato (redondas, na metade de baixo); raio, largura e lugar medidos pelas caixas no mundo; a
  suspensão/pneu/direção/tração da roda dianteira/traseira do modelo do tipo. Portas (door, porta, puerta): dobradiça na
  borda da frente, F abre. O resto: peça fixa (Slider de 0 a 0). Sem rodas soltas num tipo com rodas: rodas invisíveis
  nos cantos (`veh_fit_to_body`). Motor, câmbio, asas, rotores, boias do modelo do tipo, posições escaladas.
- A frente do modelo: automática (lado mais comprido; +X) ou escolhida (+X, -X, +Y, -Y). O ator novo fica com Possuir
  Automaticamente (Play já dirige). Asset em `Content/Vehicles/V_<nome>.rvehicle`.
- Asset: `body_mesh`, `body_material`, `body_loc/rot/scale`; peça: `mesh`, `material`, `mloc/mrot/mscale` (JSON, ids em
  hex). Com `body_mesh`, o ator é a carroceria + só as peças com malha (as formas básicas do tipo saem).
- Editor do veículo: seção **Seu Modelo** (Malha da Carroceria, Deslocamento, Giro, Ajustar à Malha da Carroceria) e
  **Malha / Giro / Escala / Posição da Malha** de cada peça.
- Teste `vehicle_from_mesh` (`--vehicle-mesh-test`): carroceria + 4 rodas "Wheel_*" deitadas → 4 rodas de 33 cm com a
  malha, apoiada nas 4, 96 km/h e virando 45 graus em 7 s.

## Batidas e dano (Q27.4, 2026-11-23)
Do GTA 6 (auditoria-gta6.md): a deformação dos painéis muda a dirigibilidade.
- **Veículo contra veículo**: depois dos passos do quadro, cada par perto (as esferas das caixas se tocam) testa os 13
  pontos da caixa de um (cantos, centro de baixo e das faces) contra a caixa orientada do outro; o mais fundo dá a
  normal (a face de menor penetração), os dois são afastados pelas massas e recebem o impulso (restituição 0,1, atrito
  0,4 de raspar, massa e inércia dos dois). Trens ficam de fora (o trilho manda).
- **Dano**: uma grade 8 × 4 × 4 de amassados (cm, para dentro) sobre a caixa do veículo. Um impulso acima de 2500 N·s
  (um carro de 1300 kg a ~7 km/h) empurra as células perto do ponto local (0,004 cm por N·s, queda de 60 cm, 25 cm no
  máximo). Frente batida tira potência do motor (até 80%); uma quina dianteira entorta o toe daquela roda (até 0,06
  rad: o carro puxa). O dano total: a média dos amassados sobre 10 cm. `vehicle_info`: `damage`, `engine_damage`,
  `toe_deg`, `hits`.
- **Medidas** (`--scene vehicle_crash`: 50 carros em duas filas a 30 m, de frente, 60 cm fora do centro, acelerando;
  RTX 3060, 1440p): 337 fps, veículos 0,41 ms de CPU; os 50 amassados (média 0,27), 50 com potência perdida, 25
  puxando, os centros a no mínimo 331 cm (ninguém dentro do outro).
- **Teste `vehicle_crash`**: ≥ 40 amassados, ≥ 30 sem potência, ≥ 10 puxando, centros ≥ 150 cm, ≤ 1 ms, ≥ 200 fps.
- **Próximo**: os amassados nos vértices da carroceria (pelo caminho do `skin.comp`, com refit da BLAS), peças que se
  soltam, colisão contra corpos rígidos e Characters, rastro das rodas na lama.

## Pneu e solo (N3, 2026-11-26)
Toda roda que toca um Landscape lê o Ground Field embaixo dela (`soil_contact` / `soil_stamp` em `vehicle_sim.inc`;
o campo: [landscape.md](landscape.md) "Ground Field"). Fora do Landscape (caixas, estradas de malha, o chão do
autoteste), o pneu fica como antes.
- **Solo** (Bekker-Wong, tabelas do Wong): n, kc, kphi, coesão e ângulo de atrito por tipo (franco, argila, areia,
  turfa, cascalho), do seco ao encharcado pela umidade. A compactação firma: `firm = 0,35 + 9 c²` (arado ~0,45, chão
  intocado ~1,7, trilha compactada ~6). Os números do Wong são de solo trabalhado.
- **Afundamento**: roda rígida com o diâmetro equivalente do pneu achatado (2,5 vezes); esteira como placa;
  +60% com a patinação; suavizado; até 60% do raio. A roda desce o afundamento abaixo da superfície da célula (trilha
  já feita: mais fundo; terra arada: mais alta que a malha).
- **Resistência ao rolamento**: a de compactação `b k z^(n+1)/(n+1)`, contra a velocidade (tanh, sem empurrar parado).
- **Aderência**: (A c + W tan φ) / W (área = largura × comprimento do contato), vezes 1,3 pelas garras, nunca acima
  do Grip do pneu. A curva do pneu fica mais macia (B de 10 até 4,5: o pico com mais patinação) e segura depois do pico
  (C 1,4: o cisalhamento do solo, onde a borracha no asfalto solta). A roda resolve contra a secante da curva na última
  patinação: acha o equilíbrio, ou dispara quando o torque passa do máximo. O controle de tração segura no pico no
  chão seco e deixa ir a 4 vezes a aderência pela umidade (lama patina mesmo na própria trilha compactada).
- **Câmbio**: o automático não sobe marcha com as rodas de tração patinando (média acima de 0,3): na lama elas giram,
  o veículo não (antes ele trocava 1ª-2ª sem parar e o torque sumia na troca).
- **Trilha**: a cada 12 cm rodados, um RUT na célula (fica 60% do afundamento; o RUT não fica mais raso nem mais
  frouxo do que está, então carimbar duas vezes na mesma passada não aprofunda), compactado até 0,3 + pressão/250 kPa
  (no máximo 0,85).
- **Cavar**: com patinação acima de 0,5, a roda tira solo (`GF_OP_DIG`, novo: desce Value cm a partir de onde está e
  afofa) pela taxa maciez × carga × patinação × velocidade da banda, até a barriga encostar (60% do raio).
- **Leitura**: `VehInfo` ganhou `wheels_on_soil`, `sink_cm` (abaixo da superfície intocada), `drive_slip`,
  `soil_resistance_n`; o nó **Get Vehicle Soil State**. Os carimbos vão pela fila `ground_field_stamp`.

### Medidas (teste `vehicle_soil`, 3 carros do modelo Car por 6 s)
| Carro | Solo | Andou | Afundamento | Patinação | Trilha |
|---|---|---|---|---|---|
| A, meio acelerador | franco intocado | 55 m | 1,1 cm | 0,04 | 0,4 cm (compactação 0,81) |
| B, meio acelerador | argila arada encharcada | 14 m | 10,4 cm | 1,00 | 17,5 cm (0,83): atolou e cavou |
| C, acelerador todo contra um muro | a mesma lama | 0,2 m | — | 1,00 | cavou 28 cm |
Custo: a simulação dos 3 carros com o solo lido e carimbado fica em 0,09 ms por quadro (antes, 11 veículos: 0,08 ms).
`vehicles_scene` segue acima de 200 fps.

## Engates (N4, 2026-11-26)
Duas peças novas (no fim do `VehPartKind`: os assets antigos não mudam) e uma junta entre dois corpos no mesmo passo.
- **Hitch** (`VP_HITCH`): o Tipo do rebocado decide a junta (o que ele tem: armação de três pontos, lança de bola, pino-rei): Bola (o ponto: gira para todo lado), Quinta Roda (o
  ponto + sem rolagem relativa + arfagem até o Limite), Três Pontos (o ponto + a atitude: o implemento rígido; o
  ponto sobe pelo Levante, 0..1 no Curso e na Velocidade), Barra (bola). TDP: rotação e potência máxima.
- **Tool** (`VP_TOOL`, na ponta que entra na terra): o draft da ASABE D497 `Fi (A + B S + C S²) W T` por Tipo
  (aiveca 652/0/5,1 por m e cm; escarificador 300/18; grade de discos 309/16 por m; semeadora 900 por m; pulverizador
  0), Fi pela textura do Ground Field (argila 1, franco 0,7, areia 0,45, turfa 0,5, cascalho 1,2), mais pesado molhado
  (argila, franco: até +40%), mais leve no solo já trabalhado (0,6). A aiveca puxa para baixo (0,15 D). Abaixo da
  Profundidade Máxima o solo a sustenta (mola dura amortecida: anda na profundidade). Com Operação no Solo, carimba o
  Ground Field a cada 15 cm (Arar com a profundidade). A Potência da TDP sai do motor do rebocador com a TDP ligada
  (`te -= P/ω`, nunca abaixo de zero: na rotação baixa a TDP leva tudo).
- **Junta** (`hitch_solve`, vehicle_play.inc): impulsos depois de cada subpasso, 6 rodadas sobre todos os pares: o
  ponto (3×3 com as alavancas e as inércias no mundo), a atitude (3×3) ou a rolagem e a arfagem (1D), Baumgarte 0,25/h
  com a correção limitada a 1 m/s e 2 rad/s (o primeiro quadro do Play, dt ~0, dava NaN), sem passo abaixo de 0,1 ms.
  Três pontos abaixado flutua na vertical (o implemento acha a profundidade; a tração carrega o eixo traseiro). Para isso os veículos livres andam subpasso a subpasso juntos (antes cada um
  fazia os 4 seguidos), cada um com suas caixas do nível. Par engatado não colide entre si.
- **Engatar**: `CVehicle.couple_to` (o nome do rebocador, o mesmo campo dos vagões) ou `vehicle_couple(rebocado,
  rebocador, snap)`; snap leva o rebocado ao engate (três pontos: também alinhado). `vehicle_uncouple`,
  `vehicle_set_hitch_lift`, `vehicle_set_pto`; `VehInfo` com rebocador, levante, força, draft, profundidade, TDP e a
  folga do engate. `veh_add_part` público (os plugins e os testes montam veículos). 5 nós (Couple/Uncouple Vehicle, Set
  Hitch Lift, Set PTO, Get Hitch State) e as mesmas na API v2 de plugin (S5, S6).

### Medidas (teste `vehicle_hitch`, 10 veículos, 5 engates)
| Caso | Resultado |
|---|---|
| carro com reboque na bola, curva | 32 m, virou 154 graus, folga do engate até 0,2 cm (2 cm num pico), força 1,9-3,7 kN |
| trator 4,5 t + arado de 3 aivecas (120 cm) no franco | 16 m em 7,5 s, 25 cm, draft 12,8-13,9 kN, patina 0,56, 80% da faixa arada |
| o mesmo na argila encharcada | parado: draft 27 kN, patina 1,00, afunda 10,6 cm e cava |
| levantado | as aivecas saem da terra (0 cm) |
| TDP 60 kW, meio acelerador | 0,3 m contra 55 m sem TDP (na rotação baixa a TDP leva o torque) |
Custo: 0,19 ms por quadro a simulação dos 10 veículos com o solo e as juntas (`vehicles_scene` segue acima de 200 fps).

## Carga a granel (N10, 26/11/2026)
Peça **Bin** (`VP_BIN`, id "bin"): comprimento, largura, parede, material (-1 qualquer), saída (x, y, z do meio do
piso) e vazão. `vehicle_bin.inc`: a altura do material numa grade 12x6 do piso; o despejo num ponto amontoa e escorre ao
ângulo de repouso do material (inclinado pelo veículo: para o lado de baixo), passando da parede cai no chão; a massa e o
centro da carga entram no `step` (gravidade, torque, inércia) e nos engates e choques. A saída tira do canto dela (o
resto escorre) para a caçamba de outro veículo embaixo ou para o chão: um monte (cone no ângulo de repouso do volume,
somado ao monte do mesmo material ali). Visível como caixa no nível médio e cone no pico. Materiais: grão (780 kg/m3,
26 graus), silagem (650, 40), esterco (900, 35), terra (1500, 34), cascalho (1700, 38). API v2 `bin_add/info/unload`,
`cargo_name`, `heap_mass`. Teste `farm_bulk`: 4 t de grão despejadas na frente da caçamba (pico 124 cm, nível 58 cm,
centro 53 cm à frente), o caminhão afunda 2,7 cm, 1.201 kg pelo tubo para o caminhão ao lado, o segundo despeja um
monte no chão do volume certo; caçambas 0,05 ms.

## Peças com vida (N5, lote 3 fazenda, 26/11/2026)
`vehicle_parts.inc` (incluído depois do `vehicle_bin.inc`). No `VState`: vida por peça (1 nova .. 0 quebrada), tirada
(o ator solto), uso (m rodados ou arrastados no solo, kJ, horas ligado) e carga agora, contados no `step` sem custo
novo de memória. Quebrada: roda furada (raio -20%, aderência x0,4, resistência ao rolamento 0,12 Fz, o cubo desce na
`place`), motor morto (força x0,55..1 pela vida), câmbio sem tração, ferramenta sem trabalho. Tirada: o componente
escondido, um ator novo com a malha, o material e a escala do componente e um corpo rígido da massa da peça (cai e
fica); aquela roda sem força (o chassi apoia na caixa). Posta de volta (a solta ou uma reserva de `vehicle_part_spare`):
o ator destruído, a vida que traz, o uso zerado. Nada de formato novo: o `.rvehicle` não mudou (a vida é só do Play;
o plugin S9 a salva no progresso). Também: `vehicle_set_power_scale` (S10), `vehicle_hold`/`vehicle_held` (S11:
elevador, parado com as rodas soltas, sobe a 0,3 m/s), `vehicle_set_cab_view`/`vehicle_cab_ray` (S18: o olho no assento,
olhar livre; o raio do olhar clica nos Widget Components ao dirigir), `vehicle_add_component`. API v2 no fim da
RePluginApi: `part_*`, `vehicle_power_scale/engine_kw/engine/hold/held/cab_view/driven`, `widget_text/percent/clicked`
(`ui_take_click`; o `widget_world.c` passa a busca do widget por gancho, `plugins_widget_hook`). Plugins: FarmWearParts
(S9), FarmFuelFluids (S10), FarmWorkshop (S11), FarmCabInterior (S18) (notas-dev/plugins-genero.md). Testes
`farm_parts`, `farm_wear`, `farm_fuel`, `farm_workshop`, `farm_cab`; a cena `farm` ganha a oficina.
Medidas (RTX 3060, 1440p, 26/11): tirar uma roda 0,054 ms, pôr a reserva 0,021 ms; veículos 0,057-0,073 ms com o reboque;
os ticks dos plugins 0,011 ms por quadro; diesel 1,7 L/h em marcha lenta e 52,5 L/h a 206 kW, sem ARLA 100 kW; o
elevador sobe 120 cm e a roda tirada cai de 134 a 16 cm; o painel no pior quadro 0,68 ms de CPU; `farm_cab` 312 fps,
cena `farm` com a oficina 290 fps (3,45 ms; GPU 3,31 ms).

## Volante, pedais, câmbio em H, embreagem (N14) e sujeira por ator (N15) (lote 5 fazenda, 26/11/2026)
- `input_wheel.c`: o volante é um joystick do GLFW que não é gamepad (pelo nome, ou `REALENGINE_WHEEL=n`). Os eixos vêm
  da tabela (G29/G920/G923, T150/T300/TMX, Fanatec/Moza) ou de `REALENGINE_WHEEL_AXES`, e o câmbio em H de
  `REALENGINE_WHEEL_GEARS`. Os pedais são calibrados pelo repouso. O force feedback usa DirectInput 8 carregado em tempo
  de execução, com o formato de dados próprio de um eixo: mola, amortecedor, força constante e senoide, a no máximo 60 Hz
  e só quando mudam. Sem volante ou desligado, nada quebra; ele é procurado de novo a cada 2 s, e o FF a cada 3 s.
  `input_update` chama `wheel_update`; `player_controls` usa o volante quando as teclas estão soltas; o FF vem do torque
  de alinhamento das rodas da frente (`WheelState.fy`), da mola pela velocidade e do solo e das batidas como tremor.
  Teste de unidade: `wheel_selftest` no `vehicle_selftest`.
- Embreagem no `step`: com `clutch_ctl` (pedal ou plugin), a rotação fica entre a das rodas e a livre pela embreagem, e o
  torque é vezes (1 - embreagem). Solta (< 0,3) engatado com as rodas abaixo de 0,4 x a marcha lenta, o motor morre
  (`stalled`). Sem controle, vale a patinação automática de antes. API `vehicle_set_clutch`, `vehicle_set_manual` e
  `vehicle_drivetrain`; plugin S19 FarmManualGearbox.
- `dirt.c` (N15): sujeira e lama por ator em 2 bytes por entidade (`GpuFrame.dirt_buf`, +16 B), herdadas pelos
  componentes. O `dirt_shade` do `mesh.frag` é só RE_EXT, atrás de RE_SOIL (a constante 21: a mesma do Ground Field). As
  malhas dos atores sujos vão para os runs RE_EXT como as de um material RE_EXT. Sem ator sujo, nada muda. Plugin S29
  FarmMudDirt.

## A chuva no solo (27/11)
O `soil_contact` não mudou: ele lê `GroundSample.moisture`, que agora já vem combinada com a camada da chuva
(`1 - (1 - m)(1 - chuva)`; `rain_moisture` à parte). Contrato, fórmulas e orçamento: `src/ground_field.h` "Rain on the
soil". Janela estática de 128 x 128 células de 1 m em volta da câmera (a primeira vista do quadro, pelo
`ground_field_fill_frame`), 1024 células por quadro; o dt é o dos veículos (`g_pie_sim_dt` no editor; no jogo, 0 pausado ou
com o replay pausado). Desligada (sem Rain com Soil Wetting, editor fora do Play, `REALENGINE_NO_RAIN_SOIL=1`), a amostra é
a de antes bit a bit. Save: GRND v3 com o bloco `RSOL` depois dos tiles (v1/v2 abrem secos; o `.rgf` continua v2).
`calendar_skip` (Blueprint Skip Time, plugin) chama `ground_field_rain_skip`. Teste: `ground_field_rain`.

### Três camadas e pneu entupido (N23, 27/11/2026)
- `DirtLevels` (dirt.h): poeira, respingo molhado, lama seca, entupimento do pneu e altura do respingo; um `uint32` por
  entidade na GPU (`dirt_pack`). `dirt_set`/`dirt_get` (N15) continuam: poeira e respingo, o resto preservado.
- Visual (`mesh.frag dirt_shade`): poeira usa cavidade e AO do desgaste (sem desgaste: como no N15); Baixo junta a lama
  seca no respingo; rachaduras do Épico para cima; o material Pneu enche os sulcos (cavidade) pelo entupimento (relevo no
  Cinemático). `dirt_clog_next` e `dirt_dry_step` são puras (visual só; a tração não muda).
- O plugin Mud & Dirt e a API de plugins ainda só mandam poeira e respingo; lama seca, entupimento e altura só em C
  (`dirt_set_levels`).
