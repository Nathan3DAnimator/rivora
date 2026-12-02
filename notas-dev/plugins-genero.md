# Dossiê: 59 plugins de gênero (terror + simulação) e o que deve ser nativo — 2026-11-25
Fontes: notas-dev/terror, veiculos, landscape, editor (plugins), ia, interacao, inventario, salvar-progresso, fisica,
soft-body, agua, cidade, hud, auditoria-ia-programacao. Prioridade: A = os dois jogos do usuário precisam; B = ajuda; C = extra do gênero.
Tamanho P/M/G. Nomes genéricos (nada de títulos, personagens ou assets dos jogos citados: "Shapeshifter", não "Mimic").

## Hoje a API de plugin não aguenta esses plugins (ler antes da tabela)
`plugin_api.h` só registra nós (float/int/bool/vector), tick e menu; sem componentes, sem assets em `Plugins/<Nome>/Content`,
sem pinos de string/ator, sem eventos nem chunk de save. Os 32 do kit são embutidos (`plugin_kit_*.c`). Ou a API cresce (N1),
ou os 59 viram código embutido no executável, como o GameplayFramework.

## Terror (28)
| # | Plugin | O que faz | Aproveita | Pri | Tam |
|---|---|---|---|---|---|
| T1 | Animatronic AI | anda de sala em sala por horário e por noite, avança quando ninguém olha, ataca na porta aberta | ai.c (Brain/BT), N8, city.c (relógio), interaction (CDevice) | A | G |
| T2 | Security Cameras | rede de câmeras, monitor, troca, estática na troca, câmera cortada pela IA | N7, terror.c (Estática/VHS), umg | A | M |
| T3 | Power & Generator | energia gasta por portas, luzes e câmeras; apagão; gerador para religar | lights.c, terror.c (Dip), regras-de-jogo (timer) | A | P |
| T4 | Night Shift Clock | noites de 12h a 6h, dificuldade por noite, vitória às 6h | city.c (relógio), regras-de-jogo, salvar-progresso | A | P |
| T5 | Doors, Vents & Hatches | portas de segurança com custo, dutos que se rastejam, barulho no duto | interaction CDevice, navmesh (Nav Links), audio_world | A | M |
| T6 | Hide & Hold Breath | armário, cama, mesa; prender a respiração com fôlego; IA procura pelo ruído | interaction, ai (audição), camera-primeira-pessoa | A | M |
| T7 | Shapeshifter Stalker | finge ser objeto, NPC ou outra criatura, copia voz e silhueta, revela e persegue | N9, ai, anim, retarget.c, audio | A | G |
| T8 | Jumpscare Director | câmera presa à criatura, montage, som, filtros, cooldown, não repete o mesmo | terror.c (rigs, filtros), Sequencer, Montage, Camera Shake | A | M |
| T9 | Flashlight & Battery | lanterna com bateria, pilhas no inventário, pisca ao acabar, luz afasta criaturas | lights.c (Flicker, Poeira no Feixe), inventory | A | P |
| T10 | Sanity / Fear | medo sobe no escuro e vendo a criatura; alucinações e som abafado | terror.c (tensão, Alucinação), Sound Class | B | P |
| T11 | Puzzle Kit | combinações, fusíveis, alavancas em ordem, encaixe de peças, chaves | interaction, inventory, missoes | A | M |
| T12 | Grab Tool | mãos que se estendem e puxam, ligam energia por cabo, balançam o jogador | splines.md (Cable XPBD), Physics Constraint, ikrig | B | G |
| T13 | Chase Sequences | perseguição com portas fechando atrás, velocidade elástica, rota por spline | ai, Sequencer, Spline Component | A | M |
| T14 | Animatronic Rig | movimento travado em passos de servo, rangidos, olhos que acendem, juntas que engasgam | anim, Control Rig, audio, Eye Glow | A | M |
| T15 | Scare Triggers | volumes de susto únicos: objeto cai, luz apaga, som espacial | terror.c, physics, audio_world | A | P |
| T16 | Mask / Disguise | máscara ou fantasia que engana a percepção da IA | ai (modificadores), Gameplay Tags | B | P |
| T17 | Lore Collectibles | fitas, notas, gravador, diário com o que foi achado | inventory, dialogo, umg | B | P |
| T18 | Survival Inventory | grade por tamanho, baú compartilhado, combinar itens, munição escassa | inventory, WBP_Inventory | B | M |
| T19 | Save Rooms | save limitado por item, sala segura | salvar-progresso, interaction | C | P |
| T20 | Creature Locomotion | andar em paredes e teto, entrar em dutos, quadrúpede torto | anim_creatures.inc, navmesh, ikrig | B | G |
| T21 | Noise & Lure | jogar objeto para distrair, passos pela superfície, barulho do jogador | ai (Report Noise), physics, audio | A | P |
| T22 | Peek & Lean | espiar pela porta entreaberta, inclinar na quina | camera-primeira-pessoa, CDevice | B | P |
| T23 | Arcade Machines | minijogo numa tela do mundo | N7 (Widget Component) | C | M |
| T24 | Dread Soundscape | ambiente em camadas pela tensão, stingers, batida do coração | terror.c, metasound, audio_world | A | P |
| T25 | Horror Lighting | apagão por zona, emergência vermelha, luz acesa por movimento | lights.c, Lighting Channels | B | P |
| T26 | Co-op Horror | reviver, voz por proximidade, a IA escolhe o alvo | online.c, saude-dano (Revive), N11 | C | G |
| T27 | Weak Spots | dano por parte do corpo, desmembramento leve | saude-dano, Physics Asset | C | M |
| T28 | Monitor Tablet | tablet erguido à frente: mapa das câmeras e botões | umg, camera, N7 | A | P |

## Simulação (31)
| # | Plugin | O que faz | Aproveita | Pri | Tam |
|---|---|---|---|---|---|
| S1 | Field States | arado, gradeado, semeado, N estágios, maduro, colhido, restolho, roçado, adubado, ervas | N2, landscape (.rlw) | A | G |
| S2 | Crop Types | Data Asset por cultura: estágios, dias, malha por estágio, rendimento, janela de plantio | Data Assets, N6, N13 | A | M |
| S3 | Tillage & Seeding Tools | arado, grade, semeadeira, pulverizador: largura, profundidade, insumo, escrevem no campo | N2, N4, N5 | A | M |
| S4 | Harvester | plataforma, tanque de grão, tubo de descarga, perdas, palha no chão | vehicle, particulas, N2, N10 | A | G |
| S5 | 3-Point Hitch & PTO | engate de 3 pontos, sobe e desce, TDP com rpm e carga no motor | N4, vehicle_sim.inc | A | M |
| S6 | Trailers & Coupling | reboque de bola, quinta roda, ré com reboque, ajuda para engatar | N4 | A | M |
| S7 | Bulk Cargo | grão, silagem, esterco com altura visível, despejo, monte no chão | N10, N2, particulas | A | G |
| S8 | Bales | enfardar, fardo redondo ou quadrado com física, embrulhar, empilhar | physics, interaction | A | M |
| S9 | Wear & Parts | cada peça com vida e desgaste por uso e carga, quebra, troca peça por peça visível | N5, inventory, interaction | A | G |
| S10 | Fuel & Fluids | diesel, ARLA, óleo; consumo pela carga do motor; abastecer | vehicle_info (rpm, torque), interaction | A | P |
| S11 | Workshop | elevador, diagnóstico, ferramentas, comprar e montar peças | N5, interaction, umg | A | M |
| S12 | Economy & Market | preços por estação e oferta, venda no silo, empréstimo, finanças | regras-de-jogo, salvar-progresso, umg | A | M |
| S13 | Contracts | trabalhos com prazo e pagamento para vizinhos e empresas | missoes.md | A | M |
| S14 | Land Ownership | lotes à venda, limites no mapa | salvar-progresso, landscape | A | M |
| S15 | Placeables | galpão, silo, estábulo colocados em jogo na grade, com custo | interaction, prototipagem, navmesh dinâmica | A | M |
| S16 | Livestock | vacas, porcos, galinhas: comida, água, limpeza, leite e ovos, cria, cercado | crowd.c, anim_creatures, Smart Objects (city.c) | B | G |
| S17 | Seasons & Field Weather | estações, geada, chuva atrasa colheita, umidade do solo | N13, weather_field.c, agua (molhado) | A | M |
| S18 | Cab Interior | painel que funciona, botões que se clicam, olhar livre, espelhos | N7, camera-primeira-pessoa, interaction | A | M |
| S19 | Manual Gearbox | câmbio em H, embreagem, reduzida, splitter | vehicle_sim (câmbio), N14 | B | M |
| S20 | Vehicle Lights | faróis, giroflex, setas, luzes de trabalho | lights.c (Pulsação), CAttach | B | P |
| S21 | Truck Logistics | cargas entre empresas, mapa, rotas, GPS | mundos-grandes, transito (Road) | C | G |
| S22 | Tachograph & Fatigue | horas ao volante, descanso, sono, multas | N13, regras-de-jogo, terror.c (vinheta) | C | P |
| S23 | Traffic Rules | limite, semáforo, multa | transito.md | C | M |
| S24 | Forestry | derrubar, guincho e garra, cortar em toras | physics, foliage, Cable | C | G |
| S25 | Spraying & Weeds | ervas que crescem, pulverizar, calcário | N2, particulas | B | P |
| S26 | GPS Steering | linhas guia no campo, direção automática | Spline Component, entrada do veículo | B | M |
| S27 | Farm Workers AI | contratar ajudante que faz o campo com a máquina | ai, navmesh, entrada do veículo por IA | B | M |
| S28 | Precision Soil | pH, nitrogênio por célula, mapa de rendimento | N2 (canais) | C | M |
| S29 | Mud & Dirt | sujeira e lama acumulam no veículo e na roupa; lavadora | N15, agua (molhado por ator) | B | P |
| S30 | Tow & Winch | rebocar trator atolado, guincho com cabo | Cable, N4 | B | P |
| S31 | Machine Shop | comprar máquinas, configurar cor, pneus e opcionais | vehicle_editor, Content | A | M |

## Nativas (não plugin)
| # | Melhoria | Por que é nativa | Onde entra |
|---|---|---|---|
| N1 | API de plugin v2: componentes, assets no Content do plugin, pinos string/ator/objeto, eventos, chunk de save, Details | é a plataforma dos 59; sem ela tudo vira embutido | plugin_api.h, plugins.c, bp_vm.c, components.h |
| N2 | Ground Field: solo com estado por célula (desnível, compactação, umidade, tipo, estado de cultivo, fertilidade, montes), persistente por Landscape, escrito por "pincéis de ferramenta" na GPU com espelho grosso na CPU | toca render, física, save e rede; o rastro da neve (`pass_trail`, que hoje só segue a câmera) e o molhado persistente (pass 15) já são o embrião: unificar e tornar persistente | src/ground_field.c novo, shaders/ground.comp, landscape.c, mesh.frag (camadas), tess.comp (relevo Q17), water.c |
| N3 | Contato pneu-solo (terramecânica): roda com largura, afundamento (Bekker), resistência ao rolamento, patinação que cava, tração pela umidade e pelo tipo de solo; esteira igual | roda no subpasso fixo da simulação; hoje a roda é um raio contra caixas e Landscape | vehicle_sim.inc (+ leitura do N2) |
| N4 | Engates no solver: bola, quinta roda, 3 pontos hidráulico, barra; força de tração do implemento enterrado (draft); torque da TDP no motor | precisa do mesmo passo fixo dos dois corpos; hoje só trem tem engate (1D) | vehicle_sim.inc, vehicle.h, physics.c (6DOF) |
| N5 | Peças de veículo como componentes com vida que se desmontam em jogo (viram ator com física ao soltar) e voltam | o asset tem 48 peças fixas; o dano Q27.4 é uma grade, sem peça | vehicle.c, vehicle_play.inc, components.h, physics.c |
| N6 | Lavoura instanciada na GPU sem entidade (milhões de plantas por estágio lidas do N2, LOD e impostor, colheita apaga por célula) | Foliage = uma entidade por planta, 60 mil no máximo | foliage.c, render (cena persistente, escala.md), impostores (visao-distante) |
| N7 | Scene Capture/render target com orçamento e Widget Component (UI no mundo) | câmeras, monitores, espelhos, painel da cabine, minimapa; hoje não existem (hud.md) | render.c, vkctx.c, umg |
| N8 | State Tree (Q24.1) + sentido "observado" (alguma câmera ou o jogador me vê, frustum + oclusão) + Smart Links com evento (portas, dutos) | é a base de animatrônicos, gado e ajudantes; nada disso existe ainda | ai.c, navmesh.c |
| N9 | Trocar de forma em jogo: Skeletal Mesh, material e voz trocados no mesmo rig com retarget ao vivo, mistura entre formas | é o pipeline do skin (skin.comp) e do retarget | anim.c, retarget.c, render (skin) |
| N10 | Granular em contêiner: altura do material dentro da caçamba (heightfield), despejo que vira monte no N2 | é o mesmo campo do solo; massa entra na física do veículo | ground_field.c, vehicle_sim.inc |
| N11 | Co-op: replicar inventário, peças, deltas do N2 comprimidos, engates e IA | inventário ainda não replica; o resto é novo | net_repl.c, online.c |
| N12 | Save em escala: chunks registráveis por plugin, N2 em deltas, arrays e referências a ator | hoje arrays e refs não salvam | salvar-progresso (save_progress), online.c (portable_var) |
| N13 | Calendário e estações no relógio, dormir e pular tempo com o crescimento simulado | céu, clima e crescimento dependem dele | city.c, weather_field.c, weather.c |
| N14 | Volante, pedais e câmbio H com force feedback (conferir a camada de entrada) | camada de plataforma | entrada (input_action), platform |
| N15 | Sujeira e lama acumuladas por ator (máscara como o molhado por ator) | é shading | mesh.frag, agua (molhado por ator) |

## Ordem em lotes (duas pistas que não dividem arquivos, só render.c em N6 e N7: em série)
- Lote 0: N1, N12 (todo o resto se apoia neles).
- Lote 1, fazenda: N2, N3, N4 → S5, S6, S1, S3 (cena `farm`: trator ara, atola no molhado, patina).
  Lote 1, terror: N8, N7 → T1, T2, T3, T4, T5 (cena `night_shift`: escritório com 4 câmeras e 2 portas).
- Lote 2, fazenda: N6, N13 → S2, S17, S4, S7, N10. Terror: T6, T8, T9, T15, T21, T24, T28.
- Lote 3, fazenda: N5 → S9, S10, S11, S18. Terror: N9 → T7, T14, T11, T13.
- Lote 4: S12, S13, S14, S15, S31, S8 | T10, T12, T16, T17, T20, T22, T25.
- Lote 5: S16, S19 (+N14), S20, S25, S26, S27, S29 (+N15), S30 | T18, T19.
- Lote 6 (C): N11, T23, T26, T27, S21-S24, S28.
Cada lote: medida em ms (meta 200 fps), teste por plugin, artigo do Assistente, nada de nomes dos jogos.

## Lote 1, fazenda: feito (2026-11-26, builder-advanced)
Base no motor: N2 Ground Field ([landscape.md](landscape.md)), N3 pneu-solo e N4 engates ([veiculos.md](veiculos.md)).
Os plugins são DLLs na API v2 (`plugins/Farm*`, `re_v2_plugin` no CMake), desligados por padrão, categoria Gameplay,
com veículos de exemplo no Content (`.rvehicle`; o gerador `farm_assets.py` calcula a altura do engate como o
`veh_rest_height`).

| Plugin | O que faz | Teste |
|---|---|---|
| S5 FarmThreePoint | Lower/Raise/Toggle Implement, Toggle PTO, Get Implement Work, Get PTO State, Get Hitched Implement; eventos de baixar, levantar e TDP; Implement Controls (levanta na ré e acima de uma velocidade, TDP com o implemento abaixado); VH_Tractor | `farm_threepoint` |
| S6 FarmTrailers | Couple Nearest Trailer, Uncouple Trailers, Get Coupling Guide (distância, deslocamento, ângulo); eventos de engatar, soltar e canivete; Coupling Assist (engata sozinho de ré abaixo de 4 km/h); VH_FarmTrailer, VH_TruckTractor, VH_SemiTrailer (pés de apoio) | `farm_trailers` |
| S1 FarmFieldStates | Crop Field (cresce uma etapa a cada Stage Seconds, mato depois de Weeds After), Get Field Progress / Main Stage, Grow Field, Harvest Area (grão pela produtividade), Mulch Area; evento de etapa; chunk S1FD | `farm_fields` |
| S3 FarmTillage | VH_Plow, VH_DiskHarrow, VH_Seeder, VH_Sprayer; Implement Supply (semente e adubo gastos pela área; vazio, as ferramentas só puxam até Refill Implement); Set Implement Ground Op; eventos de vazio e de trabalho; chunk S3SP | `farm_tillage` |

- API v2 a mais: `vehicle_state`, `vehicles_list`, `vehicle_hitch_point` (o ponto da barra, sem o levante),
  `vehicle_set_tool_op`, `ground_count_stages`; no campo, as etapas Roçado e Com Ervas e `GF_OP_STAGE_IF` (etapa A
  vira B: crescer, colher, roçar); o pulverizador trabalha com a barra a até 60 cm do chão.
- Nós de plugin: no máximo 4 saídas (o Get Implement Work virou dois).
- Cena `farm` (`--scene farm`: campo maduro, crescendo, faixa de argila encharcada, trator com arado engatado pelo
  nível, reboque): 428 fps em 1440p. Teste `farm`: no franco seco 8,1 km/h, patina 0,56, afunda 1,5 cm, tração 14,7 kN;
  na argila encharcada 1,0 km/h, patina 1,00, afunda 16 cm; Save Progress, o sulco apagado, Load Progress (o nível
  aberto de novo) traz as 288 células de volta.
- Achados no caminho, no motor: (1) a junta no primeiro quadro do Play (dt ~0) explodia em NaN: guarda de 0,1 ms e
  correção de no máximo 1 m/s e 2 rad/s; (2) três pontos abaixado flutua na vertical (o implemento acha a
  profundidade, a tração carrega o eixo traseiro); (3) caixas de veículo maiores que a altura de repouso arrastam no
  chão (semirreboque, pulverizador).

## Lote 1, terror: feito (2026-11-26, builder-advanced)
- **N7** Scene Capture e Widget Component: notas em render.md e umg.md.
- **API v2** (fim da RePluginApi, depois de capture_*): `actor_observed` (o Observado do N8 para qualquer ator:
  `state_tree_observed`), `device_set/device_active` (portas da Interação), `light_get/light_set`, `actors_with_tag`,
  `actor_yaw/actor_set_yaw`.
- **Plugins** (`plugins/Horror*`, desligados por padrão; os plugins conversam só pelos campos dos componentes):
  T4 HorrorNightClock (Night Clock: 12h-6h, On Hour, On Night Won, Get Night Time/Start Night/Stop Night);
  T1 HorrorAnimatronic (Animatronic + Animatronic Room: rota por Step, chance de Aggression/20 + Per Night, nunca anda
  quando observado, Vent selado bloqueia, na sala com Door espera Attack Seconds: fechada volta, aberta On Jumpscare e
  para os relógios; dados com semente); T2 HorrorSecurityCameras (Security Monitor numa tela M_Screen, câmeras pela tag
  Security.Camera em ordem de nome, todas capturando para só a mostrada observar, flash de chuvisco na troca, Cut Camera,
  tela apagada com Static -1); T3 HorrorPower (Power Grid, Power Load, Generator; apagão apaga as luzes das cargas e
  guarda a intensidade); T5 HorrorDoors (Security Door numa Porta da Interação, Vent, On Vent Noise; o apagão abre tudo).
- **Cena `night_shift`** (`night_test.c`, `--scene night_shift`): escritório 6x5 m, 2 portas de segurança, 4 câmeras,
  dois animatrônicos (rotas A oeste e B leste), monitor na mesa. **260 fps** em 1440p (RTX 3060) com o monitor ligado;
  Scene Capture 0,036 ms nos quadros com captura (~0,002 ms na média: 15 imagens/s).
- Testes: `night_shift` (noite 1 bem jogada vencida às 6h: vigiados no palco não andam, portas fechadas só com eles lá:
  12 fechamentos, 6+6 bloqueios, 35% de energia; noite 2 com as portas fechadas: energia acaba em 22 s, portas abrem,
  ataque às 4h, noite perdida) e `night_shift_scene` (200 fps), área render. Artigo `night-shift`.

## Lote 2, terror: feito (2026-11-26, builder-basic)
- **API v2** (fim da RePluginApi, depois de `actor_set_yaw`; o builder-advanced acrescenta depois de `anim_montage`):
  `player_pawn`, `player_view`, `view_lock` (a vista presa na frente de um ator: `bp_view_lock` no `bp_player_camera_ex`,
  vale também para o `state_tree_observed`), `sound_play/stop/volume`, `ai_noise` (a audição da IA), `horror_filter`,
  `horror_rig`, `horror_dip`, `horror_tension/_get` (o kit de terror), `inventory_count/remove`, `physics_impulse` (liga a
  física), `actor_tag_set`, `actor_set_hidden`, `anim_montage`. Para os testes: `plugin_comp_get` e `plugins_tick_stats`
  (o CPU dos ticks dos plugins somado por quadro). Um componente de plugin tem no máximo 11 campos.
- **Plugins** (`plugins/Horror*`, desligados por padrão): T6 HorrorHide (Hiding Spot + Breath: tag Player.Hidden,
  fôlego a 50/s arfa em 2 s, respiração baixa a cada Breath Interval); T8 HorrorJumpscare (Jumpscare + Jumpscare Director:
  vista presa no rosto, som, montage, filtro, rig, tensão 1; intervalo; o aleatório nunca repete); T9 HorrorFlashlight
  (Flashlight numa Spot: segue a vista, bateria, pisca abaixo de Flicker Below, Reload pelo inventário, Creature.Lit no
  cone); T15 HorrorScareTriggers (Scare Trigger: derrubar, apagar a luz com piscada, som, tensão; uma vez ou rearma);
  T21 HorrorNoise (Noise Maker, Surface Zone, Lure: passos pela distância, isca que aterrissa parada 0,2 s); T24
  HorrorDread (Dread Soundscape: 4 camadas em laço misturadas pela tensão, batimento 1-3/s acima de 0,5, stinger com 10 s
  de intervalo); T28 HorrorTablet (Monitor Tablet: erguido a 45 cm dos olhos, câmeras pela tag em ordem de nome, chuvisco na
  troca, abaixado oculto e sem captura; Get Tablet Camera para o mapa no HUD).
- Testes (`horror2_test.c`, `--horror-test <modo>`, `regressao`, 200 fps): CPU dos ticks por quadro e fps em 1440p (RTX
  3060, 2º monitor): `horror_hide` 0,0023 ms, 494 fps; `horror_jumpscare` 0,0007 ms, 475 fps (vista a 184 cm, 0° do
  rosto); `horror_flashlight` 0,0095 ms, 445 fps (morre em 5,00 s a 20%/s, pisca 301..1874 cd); `horror_scare` 0,0062 ms,
  426 fps (disparos em x 251 e 651 com raio 150, vaso 260 -> 15 cm); `horror_noise` 0,0030 ms, 487 fps (12 passos em
  12 m, 0,2 / 0,3 no metal); `horror_dread` 0,0023 ms, 503 fps (11 batidas em 4 s, 1 stinger); `horror_tablet` 0,0052 ms,
  478 fps (Cam 1 31 imagens em 2 s, 0 abaixado). Artigo `horror-survival`.

## Lote 2, fazenda: feito (2026-11-26, builder-advanced)
- **N6** cultivos na GPU (landscape.md "Cultivos na GPU"), **N13** calendário e estações (cidade.md), **N10** carga a
  granel (veiculos.md "Carga a granel"). Tipo de cultura por célula no nibble alto do byte de solo (`GF_OP_SET_KIND`).
- **API v2** (depois do anim_montage do builder-basic): `calendar_get/set/skip`, `weather_at`, `bin_add/info/unload`,
  `cargo_name`, `heap_mass`, `content_dir` (a pasta do Content em disco: o `content_path` é o virtual).
- **Plugins**: S2 FarmCropTypes (`Content/Crops.txt`: trigo, cevada, milho, canola, capim; Crop Plot, Sow Crop na
  janela da estação, cresce pelos dias do calendário, pular tempo cresce de uma vez; Frost Hardy); S17 FarmFieldWeather
  (Field Weather: chuva por estação ou pelo clima regional, molha e seca o solo, geada mata cultura nova não resistente,
  Can Harvest; Set Rain guarda o dia em que acaba); S4 FarmHarvester (VH_Harvester: plataforma de 6 m corta o maduro, grão
  pelo rendimento menos perdas no tanque, palha atrás, campo molhado não corta, tubo para o reboque); S7 FarmBulkCargo
  (VH_GrainTrailer, Load/Unload/Get Cargo, Get Heap, Bulk Loader na bica do silo).
- Testes: `farm_crops`, `farm_seasons`, `farm_cropfields`, `farm_bulk`, `farm_harvest` e `farm_scene` (266 fps com o
  trigal), área fisica. Artigos `crops-seasons` e `bulk-cargo-harvest`.

## Lote 3, fazenda: feito (2026-11-26, builder-advanced)
- **N5** peças com vida (veiculos.md "Peças com vida"): vida e uso por peça no Play, tirar vira ator com física,
  reserva e pôr de volta; roda furada, motor morto, câmbio sem tração, ferramenta parada; elevador, vista da cabine e o
  raio do olhar nos Widget Components. O `.rvehicle` não mudou.
- **API v2** (depois do content_dir; o builder-basic põe as do lote 3 terror depois das minhas): `part_*`,
  `vehicle_power_scale/engine_kw/engine/hold/held/cab_view/driven`, `widget_text/percent/clicked`.
- **Plugins**: S9 FarmWearParts (Wear & Parts: pneus pelos km e pela carga, motor pelas horas e carga, câmbio pelo
  trabalho, ferramentas pelos km no solo; On Part Worn/Broken; Get Part, Set Part Health, Get Worst Part; salva S9WP);
  S10 FarmFuelFluids (Fuel & Fluids: diesel pela potência e BSFC, ARLA, óleo; sem diesel morre, sem ARLA derate, óleo
  baixo gasta o motor; Fuel Pump; Get Fluids, Refuel; salva S10F); S11 FarmWorkshop (Workshop: baia, elevador,
  Diagnose, Remove Part, Buy Part, Install Part, Set Lift, Terminal com botões); S18 FarmCabInterior (Cab Interior:
  assento e olhar livre, Dashboard com Speed/RPM/Gear/Power, Fuel/Health, botões Engine/PTO/Hitch pelo olhar).
- Testes `farm_parts`, `farm_wear`, `farm_fuel`, `farm_workshop`, `farm_cab`; a cena `farm` ganha a oficina (trailer
  no elevador, bomba, painel no trator). Artigos `vehicle-parts-workshop` e `fuel-cab-interior`.

## Lote 4, fazenda: feito (2026-11-26, builder-advanced)
- **API v2** (depois do actor_emissive do builder-basic): `actor_spawn` (malha por caminho ou forma, rotação, escala,
  cor, massa: 0 parado e bloqueia, < 0 só visível), `actor_destroy`, `actor_rotation/set_rotation/set_color` (num
  veículo pinta tudo menos as rodas: `vehicle_paint`), `vehicle_spawn`, `bin_take`, `heap_take`, `vehicle_tires`
  (aderência e largura: o solo afunda menos, a roda aparece mais larga), `vehicle_ballast` (massa no `step`).
  `PluginInfo.description` 512.
- **Dinheiro comum**: o Money do componente Farm Economy; os outros plugins pagam por ele (sem ele, de graça), e a
  Oficina (S11) também.
- **Plugins**: S12 FarmEconomy (Prices.txt por estação, oferta que baixa o preço e volta em dias, Sell Point compra
  caçamba, montes e fardos, empréstimo com juros pelo calendário, receita/despesas da estação; salva S12E); S13
  FarmContracts (Contracts.txt; Contract Board, Contract Field, Delivery Point; prazo em dias, pagamento, multa; S13C);
  S14 FarmLand (Land Plot: preço, divisas verdes/laranja só visuais, ferramenta em terra à venda só puxa; S14L); S15
  FarmPlaceables (Placeables.txt: galpão, silo, estábulo em peças; Build Area com grade, 90 graus, terra própria, sem
  sobrepor, reembolso; S15P refaz ao carregar); S31 FarmMachineShop (Machines.txt: máquinas, cores, pneus, lastro;
  vender pelo desgaste; S31M); S8 FarmBales (VH_Baler; Baler junta a leira em fardos redondos/quadrados com física,
  Bale Wrapper, Stack Bale, Count Bales; S8BL).
- Testes `farm_economy`, `farm_contracts`, `farm_land`, `farm_placeables`, `farm_machines`, `farm_bales`. Artigos
  `farm-economy-land` e `farm-build-machines-bales`. Falta: obstáculo da navmesh nas construções (Q24.5) e a prévia
  fantasma ao colocar.

## Lote 3, terror: feito (2026-11-26, builder-basic)
- **N9 trocar de forma em jogo** (nativo: `anim_shift.inc` no anim.c, `retarget_live` no retarget.c, 6 nós; detalhe em
  animacao.md "Trocar de forma em jogo"). Medido (`horror_shapeshift`, Mannequin -> cachorro -> Copy Form -> Mannequin):
  troca em 2 quadros, retarget vivo feito, escala 1,79 -> 1 em 0,9 s, troca 0,05-0,08 ms, 0,0015-0,0065 ms por quadro
  trocando; 317 fps em 1440p sem disputa.
- **API v2** (depois do `widget_clicked` do builder-advanced): `shapeshift`, `shapeshift_copy`, `shapeshift_state`,
  `voice_set/play/copy`, `ai_move_to`, `ai_stop`, `spline_sample`, `spline_closest`, `anim_step` (passos de servo:
  `anim_servo`), `actor_emissive` (com filtro de parte).
- **Conserto**: o `destroy_parts` do anim.c apagava os componentes de plugin (`ATTACH_PLUGIN_COMP`) de todo ator com
  Skeletal Mesh no começo do Play; agora ficam (os testes `horror_shifter` e `horror_servo` cobrem).
- **Plugins** (`plugins/Horror*`): T7 HorrorShapeshifter (Shapeshifter: disfarce pela Copy Form, voz copiada a cada Mimic
  Interval, revela olhado de perto, persegue pela IA ou reto, perde longe, Disguise As); T14 HorrorAnimatronicRig (Servo
  Rig: passos de servo com engasgos, rangido a cada N passos, olhos pelas partes com Eye Part, Power Rig); T11 HorrorPuzzle
  (Combination Lock, Fuse Box, Lever Sequence + Puzzle Lever, Piece Socket por grupo, Locked Door; cada um abre o seu
  Target); T13 HorrorChase (Chase por uma Spline com velocidade elástica, Chase Door que bate atrás e segura o perseguidor).
- Testes (`horror3_test.c`, `--horror3-test <modo>`, `regressao`): CPU dos ticks por quadro: `horror_shifter` 0,005 ms
  (revela 1,0 s, 280 -> 128 cm perseguindo, perdido em 0,01 s), `horror_servo` 0,007 ms (pose mudou 12 de 430 quadros em
  3 s, 18 passos, 7 engasgos, olhos 40), `horror_puzzle` 0,02 ms (todos resolvidos, alavanca errada reinicia), `horror_chase`
  0,015-0,019 ms (distância 554..564 cm para ideal 500, porta bate a 1550 cm, escapa a 2252 cm, parado é pego em 1,8 s;
  376 fps sem disputa). Os fps de shifter/servo/puzzle foram medidos com 3 Tlender abertos na mesma GPU (117-135 fps):
  remedir sem eles. Artigos `shapeshift` e `horror-stalkers`.

## Lote 4, terror: feito (2026-11-26, builder-basic)
- **Nativo**: regras de visão da IA por tag (`ai_set_sight_rule`, ai.c: `Player.Hidden` nunca é visto, o que o esconderijo do
  lote 2 prometia e não fazia; `Player.Disguised` só de perto), a vista do jogador inclinada (`bp_view_lean`, bp_vm.c) e a
  porta entreaberta (`interaction_device_peek/amount`, interaction.c).
- **API v2** (depois do `vehicle_ballast` do builder-advanced): `light_level` (lux das luzes locais num ponto), `lights_in`,
  `light_color`, `ai_sight_rule`, `character_launch`, `view_lean`, `device_peek`, `device_amount` (usa o `actor_rotation`
  dele).
- **Plugins**: T10 HorrorSanity (Sanity: escuro e criatura à vista drenam, a tensão segue, alucinações), T12 HorrorGrab
  (Grab Tool, Cable Plug, Power Socket; tags `Grabbable` e `SwingPoint`), T16 HorrorMask (Mask: `Player.Disguised`, correr
  denuncia), T17 HorrorLore (Lore Item: nota, fita, diário; o diário na ordem, Show Lore On Widget), T20 HorrorCrawler (Wall
  Crawler por uma Spline: parede, teto de cabeça para baixo, duto escondido, andar quebrado), T22 HorrorPeek (Lean, Peek
  Door), T25 HorrorLighting (Light Zone: apagão e emergência vermelha; Motion Light).
- Testes (`horror4_test.c`, `--horror4-test <modo>`, `regressao`), CPU dos ticks por quadro e fps em 1440p (RTX 3060):
  `horror_sanity` 0,0036 ms, 601 fps (60 após 2,5 s no escuro vendo a criatura, 1 alucinação, 492 lux: 42 -> 57 em 1,5 s);
  `horror_grab` 0,0038 ms, 696 fps (caixa a 122 cm do olho, plugue ligou a porta em 0,18 s, balanço 125 cm acima e 287 cm à
  frente); `horror_mask` 0,0016 ms, 727 fps (visto a 900 cm sem máscara, não com ela, visto a 300 cm, Player.Hidden nunca);
  `horror_lore` 0,0041 ms, 715 fps; `horror_crawler` 0,013 ms, 644 fps (90° na parede, teto, duto, laço); `horror_peek`
  0,0018 ms, 705 fps (34,9 cm, 12°, porta a 0,200); `horror_lighting` 0,0049 ms, 582 fps (apagão, emergência 25 cd
  vermelha, volta a 300 cd, luz de movimento). Artigo `horror-atmosphere`.

## Lote 5, fazenda, parte do builder-advanced (2026-11-26)
- **N14** volante, pedais, câmbio em H, force feedback e embreagem; **N15** sujeira e lama por ator (veiculos.md).
- **API v2** (depois do vehicle_force): `input_value` (teclas, Input Actions, "Wheel ..."), `vehicle_manual/clutch/shift/
  drivetrain`, `actor_dirt/actor_dirt_get`. `vehicle_steer`/`vehicle_force` para o S26/S30 do builder-basic.
- **Plugins**: S19 FarmManualGearbox (embreagem pelo pedal ou C, marchas pelo H ou 1-7/R/N, morre, arranha, ignição I);
  S29 FarmMudDirt (lama pelo solo molhado, patinagem e afundamento, poeira no seco, a chuva lava, Washer; S29D); S16
  FarmLivestock (Animal Pen: vacas, ovelhas, galinhas, porcos andando; comida, água e palha por dia; leite, lã, ovos,
  peso pela produtividade e saúde; fardos e caçambas no cocho; Collect Product, Buy Animals; S16L); S27 FarmWorkers
  (Farm Worker: Hire Worker num campo, faixas com o implemento baixado e erguido na cabeceira, salário por hora).
- Testes `farm_gearbox`, `farm_dirt`, `farm_livestock`, `farm_workers`. Artigos `wheel-gearbox-mud` e `livestock-workers`.

## Lotes 5-6, terror: feito (2026-11-26, builder-basic)
- **Nativo**: volume por falante no chat de voz (`voice_set_talker_volume`, voice.c: a voz por proximidade do co-op).
- **API v2** (depois do `device_amount`): `inventory_slot`, `inventory_add`, `progress_save`, `apply_damage`, `health`,
  `revive`, `bone_location`, `hide_bone`, `character_speed`, `voice_talker`. Limite: um campo de texto de componente guarda
  55 caracteres (por isso tamanhos e receitas são um componente por regra, e o baú vai num chunk do save, SBOX).
- **Plugins**: T18 HorrorSurvivalInventory (Survival Bag em grade, Item Size, Item Recipe, Survival Rules com o Ammo Item,
  Item Box com um só estoque), T19 HorrorSaveRoom (Save Room: Player.Safe nunca visto, tensão a Calm; Save Point gasta o
  Save Item), T23 HorrorArcade (Arcade Machine: jogo de reflexo na tela do Widget Component do N7), T26 HorrorCoop (Co-op
  Player: caído e revivido, voz por proximidade; Hunter: a presa mais perto, sozinha e ferida), T27 HorrorWeakSpots (Weak
  Spots: cabeça, membros por ponto e vírgula que caem, perna perdida rasteja).
- Testes (`horror5_test.c`, `--horror5-test <modo>`), CPU dos ticks e fps em 1440p (RTX 3060): `horror_survival` 0,0005 ms,
  579 fps; `horror_saveroom` 0,0024 ms, 567 fps; `horror_arcade` 0,0007 ms, 569 fps (o tempo esgota em 1,16 s); `horror_coop`
  0,0030 ms, 585 fps (caído em 0,84 s, revivido em 3,00 s, voz 0,28 longe e 0,96 perto); `horror_weakspots` 0,0006 ms, 514
  fps. Artigo `horror-survival-coop`.

## Lote 5, fazenda (parte do builder-basic: S20, S25, S26, S30): feito (2026-11-26)
- Pela API v2, com `vehicle_steer` e `vehicle_force` do builder-advanced (o núcleo dos veículos é dele).
- **Plugins**: FarmVehicleLights (Vehicle Lights + Vehicle Light por luz: farol, trabalho, giroflex, setas, freio,
  lanterna, presas ao veículo), FarmSpraying (Weed Field: o mato se espalha pela lavoura no Ground Field; Sprayer:
  herbicida ou calcário pela barra, tanque por hectare), FarmGPS (GPS Steering: linha AB e paralelas, piloto por
  perseguição a 700 cm com um integral pequeno só perto da linha, a linha alvo travada ao ligar, Shift Line), FarmWinch
  (Winch: puxa a carga, ou o próprio veículo até uma âncora; Tow Rope: frouxo até Length, depois puxa como mola).
- Testes (`farm5_test.c`, `--farm5-test <modo>`, com o trator do FarmThreePoint): `farm_lights` 0,021 ms, 251-277 fps
  (giroflex 160..800 cd girando 360°, 8 trocas da seta em 2,5 s); `farm_spraying` 0,011 ms, 302 fps (1810 células de mato
  na faixa -> 0, 717 m², 143 l); `farm_gps` 0,006 ms, 341-355 fps (empurrado 240 cm, volta a 2,9 cm; Shift Line anda 603
  cm); `farm_winch` 0,007-0,010 ms, 285-330 fps (1420 cm em 4,5 s, até 13,9 kN; corda arrasta 40 m). Artigo
  `farm-field-tools`.

## Lote 6, simulação (2026-11-26, builder-basic): S21, S22, S23, S24, S28
- FarmTruckLogistics (fretes entre Company pelas estradas do trânsito, GPS por `road_route`), FarmTachograph (horas pelo
  calendário, multas, cansaço e cochilo), FarmTrafficRules (limite da faixa por `road_info`, vermelho, contramão, radar),
  FarmForestry (Tree, Cut Into Logs, Grapple, Log Pile), FarmPrecisionSoil (grade própria de pH/N/rendimento, chunk PSOL).
- API: `road_info`, `road_route` (traffic.c: `traffic_lane_info`, `traffic_route` por Dijkstra nas faixas).
- Testes `sim_logistics/tacho/traffic/forestry/soil` (`sim6_test.c`): tudo certo; ticks dos plugins 0,007 / 0,010 /
  0,014 / 0,009 / 0,017 ms por quadro; `traffic_queue` sem regressão (0,43 ms).
- Lote 6 de realismo (N22 poeira FarmDust, N28 neblina FarmFieldFog): notas em particulas.md e luz.md.

## C4 Conveyors (2026-12-02): esteiras, filtros e máquinas
- **Plugin** `plugins/Conveyors` (`Conveyors.c`, contrato em `conveyors.h`; ícone próprio `CONVEYOR`, categoria Gameplay,
  desligado de fábrica). Quatro componentes nos atores do dev (Conveyor Belt, Conveyor Spline, Conveyor Filter, Conveyor
  Machine) e o opcional Conveyor Item; 5 eventos, 11 nós, chunk `CONV` v1, providers do co-op (`Conveyors.Conveyor
  Belt` / `.Conveyor Spline` / `.Conveyor Machine`, 8 bytes, 10 Hz). Tudo modular: o exemplo (`--conveyor-test demo`) é
  montado com as mesmas peças. Quem carrega é a física (`notas-dev/fisica.md`, "Superfícies móveis"): nada é setado nem
  teletransportado.
- **Custo**: o tick lê On/Speed de cada peça a cada 3 quadros (escalonado) e o resto dos campos a cada 30; os riders
  uma vez por peça por quadro; um item solto (andando, fora, caído) é olhado a cada 2 quadros (timers com 2 dt). Medido
  (`conveyor_cost`, 400 caixas, 40 peças, 4 filtros, 4 máquinas): tick 0,044-0,053 ms (orçamento 0,05: no limite),
  `surface_ms` 0,009, física 0,4-1,2 ms, 195-222 fps com a GPU livre (abaixo disso: GPU dividida).
- **Decisões**: Rail Height conta do pivô do ator (a engine não dá a escala/topo da malha): num cubo com pivô no meio,
  use a metade da espessura a mais. Histerese de 10 cm na saída da Zone do filtro (um item no limite dispara um evento
  só). Um item que nunca tocou numa esteira só entra num funil se tiver o componente Conveyor Item (ou Feed). Esteira
  Off: a engine libera a superfície parada, então os riders somem (Get Conveyor mostra 0 itens, filtro não age).
- **Limite conhecido (Spline)**: uma spline com **quebras de inclinação** (a subida começando e acabando de uma vez,
  Catmull-Rom com z que muda) deixa uma caixa lenta (50-100 cm/s) parada num joelho côncavo (v = 0 exato, contato
  estático); a 200 cm/s passa, e inclinação constante ou curva plana passam. O teste usa uma curva em S plana e depois
  uma subida constante de 50 cm. A causa provável está no atrito estático/âncoras da engine em superfícies que mudam de
  inclinação por joelhos de 4 graus; ficou como pendência da engine (physics.c).
- **Ganchos de teste** (engine): `net_coop_provider_find` (net_coop.h) e `plugin_test_net_role` (plugins.h).
- Testes (`conveyor_test.c`, `--conveyor-test <modo>`; cada um com `<modo>-zero` que tem de FALHAR): carry (chega ao
  fim em 1,08x o comprimento / velocidade, lateral < 4 cm, Off: 0,00 cm em 2 s, -100 volta, rampa de 40 graus devolve),
  fall (1 evento, z -185; empurrão cai sem trilho, fica com trilho), filter (Kind/tag/nome aceitos, barril recusado;
  Stop segura 3 s com 3 caixas atrás; Release solta; Divert chega na esteira lateral em 1,95 s; 1 evento por entrada),
  machine (3 entra/3 saem em ordem, Output Mesh cube, ralo, gerador 5 em 5,5 s, Release), spline (14 peças = ceil(len/50)),
  save (progresso 0,50 volta, chunk v2 ignorado), cost, net (blobs de 8 bytes iguais, cliente não decide nem dispara).
