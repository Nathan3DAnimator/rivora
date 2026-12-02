# IA (`src/ai.c`, `src/ai_editor.c`)

Dois sistemas que dividem tudo por baixo (Blackboard, percepção, navegação, ações) e conversam entre si.

## Componente **AI** (Detalhes > Adicionar > IA)
O AI Controller + AI Perception da Unreal num componente do pawn: modo (Behavior Tree ou Real Brain) e o asset,
**raio de visão**, **ângulo de visão**, **audição**, **memória** (quanto tempo lembra de um alvo que não vê) e **time**
(0 ignora todos; times diferentes e o jogador são alvos). Um Character com IA anda pela própria Character Movement
(a animação vem junto pela velocidade); outros pawns pelo Floating Movement ou movidos direto.

## NavMesh (2026-11-08: `src/navmesh.c`, `src/navmesh_build.c`; teste `navmesh`)
A navegação da Unreal (Recast/Detour), escrita aqui a partir dos mesmos algoritmos. É o que a IA usa; a grade 2.5D
(abaixo) virou a reserva: enquanto o NavMesh é construído, num Mundo Procedural (o rebase da origem e o streaming de
blocos o refariam inteiro) e se uma consulta não acha o NavMesh perto do agente.
- **Entrada**: o que bloqueia o Character, igual às caixas do `bp_vm.c` (a malha de cada ator sem física simulada, sem
  Colisão Desligada, as Collision que bloqueiam; não: Characters, pawns de IA, projéteis, veículos, escondidos no jogo)
  como caixas alinhadas (as do Character), mais o **Landscape** amostrado a cada 2 células e rasterizado em triângulos
  (com o filtro de inclinação). Formas reais (convexo, malha) entram quando o Character as usar.
- **Por tile** (64 × 64 células de 12 cm = 7,7 m desde a Q24.5, antes 96; células maiores se a área passar de ~24 M células; 6 células de borda):
  voxels (spans) → filtros do agente (obstáculo baixo, borda com queda > degrau, pouco espaço acima) → campo compacto
  com vizinhos → Volumes Nula marcados → **erosão pelo raio** → áreas de custo → **regiões monótonas** (sem buracos; ilhas
  < 64 células longe da borda saem) → **contornos** (caminhada, simplificação 1,3 célula, paredes partidas a 12 m) →
  triangulação por orelhas → **polígonos convexos** de até 6 lados → adjacência no tile e portais nos lados → **detalhe
  de altura**: uma grade por polígono (a cada 2 células, o chão da região dele; degraus certos na consulta e no desenho).
  O agente: o maior Character de IA do nível (raio, altura; sem nenhum 34 × 176 cm), degrau 45 cm (o do Character),
  inclinação 45°.
- **Tiles ligados**: cada aresta de portal acha no vizinho as arestas do lado oposto que se sobrepõem (as faixas com a
  altura, como o `connectExtLinks` do Detour), com o pedaço do portal em bytes.
- **Onde**: dentro dos **Nav Mesh Bounds Volume** (Adicionar > Navegação; a caixa do ator, 100 cm × escala); sem volume,
  o nível inteiro até 300 m; maior que isso, 120 m em volta de cada agente de IA (revisto a cada segundo jogando; o que já
  foi feito fica). Ativo só com agentes de IA, volume, P ou Construir Caminhos: sem isso, custo zero.
- **Mudanças**: o anel de mudanças do ECS (`w->changes`; a revisão: tudo de novo, só as diferenças contam). Uma caixa
  que mexeu, nasceu ou sumiu suja os tiles do lugar antigo e do novo. No editor, qualquer ator; **jogando, só Static e
  Stationary** (um Movable conta onde o Play o achou; destruído, sai). No editor espera 0,25 s sem mudança (arrastar um
  ator refaz uma vez, no fim).
- **Em segundo plano**: lotes de até 64 tiles (os mais perto dos agentes primeiro). A thread principal copia a entrada
  (as caixas de cada tile, as alturas do Landscape: o worker não lê o mundo) e põe o resultado no lugar (ligações); o
  worker faz os tiles. Editor: `async_run` (cartão "Construindo a navegação" só se passar de 0,4 s); jogo empacotado e
  `navmesh_wait`: uma thread própria. Um lote de antes de um reset (outro nível) é descartado.
- **Consultas**: A* nos polígonos (nó no meio do portal, custo × a área, heurística 0,999) com até 8192 nós; sem chegar,
  o caminho parcial até o mais perto. Depois o **funil** (string pulling) trecho a trecho, cortado nos Nav Links.
  **Projetar** (o polígono mais perto na caixa; dentro dele, a altura do detalhe), **ponto aleatório alcançável**
  (Dijkstra até o raio, polígono sorteado pela área) e **comprimento do caminho**.
- **Nav Link Proxy** (dois pontos no espaço do ator, nos dois sentidos ou um, raio de encaixe 60 cm): as pontas
  encaixam no NavMesh e viram ligações dos polígonos; no caminho, o ponto de saída leva `NAV_PT_LINK` (+ `JUMP` quando
  não é só descer). O Character **pula**: sobe o bastante para passar a borda (+60 cm), atravessa no máximo na sua
  velocidade de andar (o controle no ar mantém), aterrissa na outra ponta; caiu longe: caminho de novo. Descer de uma
  borda é só andar.
- **Nav Modifier Volume**: Padrão, **Obstáculo** (custo 8), **Água Rasa** (3), **Nula** (marcada antes da erosão: o agente
  fica a um raio dela).
- **Usuários**: AI Move To, Move To e Find Random Location da BT, Wander/Patrol/Flee/Investigate do Brain, a previsão e as
  vagas do cerco (projetadas no NavMesh). Nós novos: **Project Point to Navigation**, **Get Random Reachable Point in
  Radius**, **Get Path Length** (com a grade de reserva). Assistente: artigo `navmesh`.
- **Editor**: **P** mostra o NavMesh (verde por cima, os tiles em dois tons, as paredes claras, só perto da câmera e
  nunca visto por baixo); os Nav Links sempre como arcos (verde ligado, vermelho com uma ponta fora). Path Tracing foi
  para Shift+P. Mostrar > Navegação (P), Compilar > Construir Caminhos, Details > Navegação. Debug Viewer: lista
  "Navigation (NavMesh)".
- Atenção nos testes: esperar só o NavMesh (`navmesh_wait`, a thread própria). `async_wait_all` antes do primeiro quadro
  rodava passos de GPU de outros sistemas e dava 6 erros de validação da swapchain (imagem não adquirida).

### Medidas do NavMesh (i7-11700F, RTX 3060, 1440p)
| O quê | Resultado |
|---|---|
| Teste `navmesh` (chão de 60 m, escada, rampa, vão com Nav Link, corredor e fresta) | 36 tiles, 104 polígonos, 1 lote: 23 ms no worker (o tile mais lento ~1 ms); pôr no lugar 0,03 ms e copiar a entrada 0,01 ms na thread principal; 572-579 fps |
| Tile denso (11,5 m, 400 caixas sobre Landscape ondulado), só o construtor | 2,95 ms por tile, uma thread |
| Um ator Static movido 3 m (no editor ou jogando) | 2 tiles refeitos num lote, 0,82 ms no worker; um Movable jogando: nenhum |
| Caminho (A* + funil), os 4 do teste | 0,003 ms em média; consultas no geral 1,5 µs |
| `--scene ai` (casa) | 4 tiles, 27 polígonos, 1,1 ms no worker (o tile mais lento 0,31 ms); 22 938 consultas em 6 s (a previsão projeta a cada quadro), média 1,9 µs, máx. 0,041 ms |
| Nível sem IA nem volume | nada construído, nenhum custo por quadro (só a checagem dos arquétipos) |

## Navegação (grade 2.5D: a reserva)
`ai_nav_build` no começo do Play: as caixas sólidas do nível viram "spans" por célula (25 cm; maior em níveis grandes,
até ~2M células); o chão de cada célula é o topo mais baixo com 170 cm livres acima; células junto a paredes (vizinho
alto demais ou faltando) saem — a largura de quem anda. A* com 8 vizinhos (sem cortar quinas, degraus ≤ 45 cm) e
**string pulling** (só os cantos que uma linha reta não pula). Teste da casa: 1145 células andáveis em < 0,1 ms.

## Percepção
6 vezes por segundo (escalonado): visão (raio, cone, linha de visada pelas caixas do jogo) e audição (**Report Noise
Event** no Blueprint; os **passos** das animações — notify `Footstep` — são ruídos automaticamente). Escreve no
Blackboard: `TargetActor`, `CanSeeTarget`, `LastKnownLocation`, `DistanceToTarget`, `HeardNoise`, `NoiseLocation`,
`SelfLocation`.

## 1. Behavior Tree (a da Unreal) — `.rbt`
- Editor: Blackboard à esquerda (chaves bool/float/vector/actor), árvore de cima para baixo no centro (filhos da
  esquerda para a direita; clique direito adiciona), Detalhes à direita.
- Compostos: **Selector**, **Sequence**. Tarefas: **Move To** (chave vetor ou ator, raio aceitável; segue um ator
  que se move), **Wait** (± desvio), **Rotate to face BB entry**, **Find Random Location** (no grid), **Set/Clear
  Blackboard Value**, **Run Event** (evento do Blueprint do pawn), **Play Montage**.
- Decoradores: **Blackboard** (Is Set / Is Not Set / > / < / ==, com *observer aborts*: muda → volta ao ramo mais
  importante), **Cooldown**, **Loop**, **Time Limit**. Serviços: **Default Focus**, **Set Movement Speed**.
- Exemplo: `Content/AI/BT_Chase` (vê alguém → corre atrás; senão anda por aí).

## 2. Real Brain (sistema próprio, IA por utilidade) — `.rbrain`
Baseado no que os jogos atuais usam (necessidades de The Sims, Infinite Axis Utility System): cada **comportamento**
tem um peso e até 4 **considerações** (entrada → faixa → curva: Linear, Inversa, Degrau, Suave, Sino, inverter).
Entradas: distância ao alvo, vê o alvo, tempo desde que viu, ouviu barulho, float do Blackboard, **variável do
Blueprint do pawn** (ex.: Health), aleatório, tempo no comportamento, tem alvo. Nota = peso × produto das curvas com
**compensação** (muitas considerações não afogam um bom comportamento); o que está rodando ganha **inércia** (sem
ficar trocando). Ações: Idle, Wander, Chase, Flee, Keep Distance, Investigate (ruído ou último local), Patrol,
Attack (chama o evento, com alcance e recarga), **Run Behavior Tree** (a ponte com o sistema 1), Blueprint Event.
O editor desenha cada curva e, jogando, mostra a **nota ao vivo** de cada comportamento (barra verde = o que roda).
Exemplo: `Content/AI/Brain_Guard` (patrulha, persegue, investiga o último local, confere barulhos, descansa).

## IA avançada: prever, cortar caminho, cercar em esquadrão
Variáveis de dificuldade no componente (seção "Dificuldade e Trabalho em Equipe", botões Fácil/Normal/Difícil):
**Previsão** (s à frente), **Tempo de Reação** (s vendo antes de reagir), **Coordenação** (0-1, parte do esquadrão
que dá a volta), **Raio de Comunicação** (o que um vê, o time dentro do raio sabe), **Raio do Cerco**.
- Velocidade do alvo estimada pelo que o agente vê (média entre olhadas); **interceptação**: a menor raiz de
  |r + v t| = s t (s: a velocidade do próprio agente), limitada à Previsão, projetada na grade. O A* até esse ponto é
  o "atalho" que corta o alvo. Chaves novas de percepção: `PredictedLocation`, `FlankLocation` (entram também nos
  assets antigos ao abrir).
- **Esquadrão** = agentes do mesmo time atrás do mesmo alvo. A cada quadro (`teamwork`): ordenados por ângulo em volta
  do alvo, as vagas do anel nessa ordem (vizinhos continuam vizinhos, ninguém cruza), giradas pela média circular para
  caber onde já estão; os mais próximos (1 − Coordenação) atacam direto, os outros vão primeiro ao flanco.
- Nós novos: BT **Predict Target Location** e **Find Surround Spot**; Brain: ações **Intercept** e **Surround**,
  entradas **Squad Size** e **Target Speed**; Chase usa a previsão e o flanco; Attack em esquadrão ataca pelo seu lado
  do anel. Exemplo pronto: **Brain_Squad** (Search → Intercept > 9 m → Surround < 9 m → Attack < 4,2 m).
- Depuração (tecla '): cruz = onde acha que o alvo vai estar; círculo = sua vaga no anel (cheio: está flanqueando).
- Correção junto: a malha de um ator com Projectile Movement não entra mais nas caixas de colisão (ele parava onde
  nascia).

## Blueprints
Get/Set Blackboard Value as Float/Bool/Vector/Actor (a chave nos Detalhes do nó), **AI Move To**, **Run Behavior
Tree**, **Report Noise Event**; as ações chamam eventos do Blueprint (Run Event, Attack, Blueprint Event).

## Depuração
- Viewport jogando: tecla **'** (ou Mostrar > Depuração de IA) — caminho de cada agente, cone de visão (verde quando
  vê), o que está fazendo acima da cabeça (o gameplay debugger da Unreal).
- Debug Viewer: lista **AI** (tempo do quadro, caminhos buscados, o que cada agente faz).

## Medidas (RTX 3060, 1440p)
| Cena | Resultado |
|---|---|
| `--scene ai` (Hunter com BT_Chase + 2 Guards com Brain_Guard na casa) | 518 fps; IA 0,001 ms/quadro; grade em < 0,1 ms |
| `--scene ai_squad` (4 caçadores Brain_Squad, um alvo correndo a 260 cm/s) | 412-460 fps; IA 0,003-0,009 ms/quadro; em 4-9 s os 4 sabem (1 só por comunicação), 2 flanqueiam, distância média ~3,6 m, maior vão entre eles 112-118° |
Teste `ai` (os três agentes e a navegação existem, ≥ 300 fps). Teste `ai_squad` (os 4 sabem, ≥ 2 miram à frente,
distância média < 7 m, vão < 180°, ≥ 300 fps).

## Sentido de dano e desvio entre agentes (Q24, 2026-11-18)
- **Sentido de dano** (o AISense_Damage da Unreal): `ai_report_damage`, chamado pelo `health_apply_damage`. O agente
  atingido sabe na hora quem bateu (o Instigator), de qualquer lado, sem cone e sem tempo de reação: alvo, último lugar
  (seguido 1,5 s), barulho no lugar (4 s); parado, vira para o atirador por 2 s enquanto não o vê. Fogo amigo e time 0
  não contam. Antes um inimigo atingido pelas costas não reagia.
- **Desvio local** (tipo o RVO da Unreal), ligado em todo agente que anda por Character ou Floating Movement: um hash de
  1024 células de 3 m por quadro (agentes + o pawn do jogador, arrays estáticos); quem vai encontrar outro em até 1,2 s
  se desvia (para longe do ponto do encontro; de frente, cada um para a sua direita); encostados, se afastam. O alvo e o
  ator do Move To não contam. `REALENGINE_AI_AVOID=0` desliga; `ai_stats()->avoiding` conta os que desviaram no quadro.
- Teste `ai_senses` (`ai_senses_test.c`): Victim atingida pelas costas sabe e vê o Shooter em < 2 s, Control não sabe;
  dois Characters de frente passam sem se atravessar (menor distância ≥ 80% dos dois raios) e chegam.
- Medidas e o resto da auditoria (State Tree, EQS, Smart Objects, Visual Logger...): [auditoria-ia-programacao.md](auditoria-ia-programacao.md).

## Limites / próximos passos
- NavMesh: regiões monótonas (polígonos às vezes compridos; sem o watershed da Unreal), um tipo de agente só, Nav Links
  só de andar/pular (sem os Smart Links com evento), desvio local simples (sem ORCA nem filas: Q24.6), sem EQS; mundos
  procedurais na grade. O plano está em [auditoria-ia-programacao.md](auditoria-ia-programacao.md).
- Times/afiliação simples; dano e "Health" vêm de variáveis de Blueprint.

## Perder o alvo menos (2026-11-02)
Posição do alvo copiada todo frame enquanto visível e por 1,5 s depois (os passos dizem para onde foi); visto há < 3 s, é
sentido até 4,5 m fora do cone; no último trecho o caminho vai direto à posição atual; repath do alvo móvel 0,25 s.

## Percepção completa (Q24.4, 2026-11-26)
- **Stimuli Source** sem componente novo (o ECS está nos 64): a seção **AI Perception Stimuli Source** do Details põe as
  Gameplay Tags `AI.Stimuli.Sight`/`AI.Stimuli.Hearing` e `AI.Team.<n>` em qualquer ator (Adicionar > AI Perception
  Stimuli Source). O jogador e as IAs já são fontes. `ai_perception.inc` (incluído no `ai.c`).
- **Afiliação**: mesmo time amigo, outro inimigo, sem time neutro; o jogador sem time é inimigo de todos (como antes); a
  IA de time 0 vê todos como neutros. **Detecção por Afiliação** (`CAIAgent.detect`, 0 = inimigos e neutros) decide quem
  ela percebe; **só inimigo vira TargetActor**.
- **Memória**: até 16 atores por agente, por sentido a idade (a visão enquanto vê; audição e dano no momento); esquecido
  quando todos os sentidos passam da Idade Máxima (visão = Lose Sight Time; `max_age[]` de audição 4 s e dano 5 s por
  padrão). Campos no fim do `CAIAgent` (um nível antigo lê 0: os padrões).
- Grafos: **Event On Target Perception Updated** (Actor, Sense, Successfully Sensed, Stimulus Location, Age), **Event On
  Target Perception Forgotten**, **Get Perceived Actors** (`bp_ai.inc`); scripts: `OnTargetPerceptionUpdated/Forgotten`.
- Testes `perception` (caixa neutra, amigo e inimigo vistos, alvo só o inimigo, esquecido 0,86 s depois de sair com Max
  Age 1, barulho e golpe esquecidos 0,91 s depois, 6 + 2 eventos no Grafo) e `perception_scale`.
- **Medido** (RTX 3060): 100 agentes × 50 Stimuli Sources: olhar **0,044 ms por quadro** (escalonado 6×/s), a IA toda
  0,27 ms; 1143 percebidos.

## Behavior Tree: Simple Parallel, Run Behavior, Grafos e AI MoveTo (Q24.8, 2026-11-26)
- **Sem limite de 64 nós**: `BehaviorTree.nodes` cresce (`ai_tree_add_node`); o agente aloca os vetores por nó ao
  receber a árvore (`prepare_tree`, filhos em CSR, sem o teto de 8 filhos), nunca no quadro.
- **Run Behavior**: na preparação vira uma Sequence sobre o topo da outra árvore, copiada no agente (até 8 níveis),
  com as chaves somadas. **Simple Parallel**: filho 1 a tarefa principal, filho 2 um ramo de fundo repetido (`lane_tick`,
  com o relógio de tarefa trocado); termina com a principal.
- **Tarefa e decorador em Grafo**: classe com Event Receive Execute AI / Receive Abort AI + **Finish Execute**; decorador
  com Event Perform Condition Check AI + **Finish Condition Check** (um ator da classe por agente e nó, `bp_spawn`).
- **AI MoveTo** latente (On Success / On Fail, Movement Result: Success, Blocked, Aborted) como o Preload Level
  (`LAT_AI_MOVE`, `BP_REQ_AI_MOVE`); `ai_move_request/status`; **Stop Movement**. Um pino de ator sem ligação vale o
  próprio ator: o Target Actor igual ao pawn é ignorado. Só o AI MoveTo considera "preso" (5 s andando menos de 20 cm:
  Blocked); o AI Move To antigo e a BT seguem como antes (o `navmesh` pega isso no corredor estreito).
- Teste `bt_ext`: 85 nós lidos iguais do arquivo, subárvore, fundo 5× no Wait de 1 s, Done a 1,36 s, decorador
  falso/verdadeiro, MoveTo Success/Blocked/Aborted.

## Visual Logger e Gameplay Debugger (Q24.7, 2026-11-26)
- `ai_vlog.c/.h` (no `re_render`, gravação também no jogo) e `ai_vlog_ui.c` (janela). Anel de 65 536 entradas (texto,
  seta, esfera, trecho de caminho) com quadro, tempo, dono e categoria (BT, Brain, Percepção, Movimento). Desligado:
  `vlog_recording()` falso, nada guardado. `.rvlog` (RVLG v1) salvo e aberto.
- Registram: cada tarefa que a árvore começa e como termina, abortos, o comportamento do Brain, os eventos de percepção
  (seta até o estímulo), o caminho e o resultado do AI MoveTo.
- **Mostrar > Visual Logger**: Gravar Decisões, Limpar, Salvar, Abrir, linha do tempo, agentes, entradas do quadro e as
  30 antes; o quadro desenhado na viewport (`editor_viewport.c draw_vlog`).
- **Gameplay Debugger**: a tecla ' segue; painel com a IA do centro da tela e as categorias no teclado numérico (0 BT,
  1 Brain, 2 Percepção, 3 Movimento: `ai_debug_text`).
- Teste `vlog`: o anel dá a volta, salvo e aberto igual; 20 agentes: desligado 0 entradas e 0 ms; gravando 2 s, **87
  tarefas = 87 decisões**, **0,0003 ms por quadro**; o log salvo e aberto igual.
- Ligado no meio do Play (pedido do Lead, 26/11): no primeiro quadro, cada agente ganha uma entrada "= now" com a tarefa
  ou o comportamento atual e o destino (antes só aparecia na decisão seguinte, e parecia gravar só no Play seguinte;
  `g_vlog_was_on` no `ai_update`). O teste `vlog` cobra as 20 entradas no primeiro quadro gravado.

## NavMesh dinâmica, Smart Links e tipos de agente (Q24.5, 2026-11-26)
`src/navmesh.c` (estado por tipo), `src/bp_nav.inc` (nós), teste `nav_dynamic` (`src/nav_dynamic_test.c`).
- **Obstáculo Dinâmico** (Details > Static Mesh; `TRANSFORM_NAV_DYNAMIC`, bit 9 do `CTransform.flags`, níveis antigos
  abrem com 0): a NavMesh segue o ator também no Play e com física simulada. Cada tipo guarda até 256 numa lista vista a
  cada quadro (`dyn_poll`: não depende do anel de mudanças, que a física não toca); passou de uma célula, os tiles onde
  estava e onde está vão para o próximo lote. No Play os lotes são `ASYNC_HIDDEN` (a vaga volta na hora: com as vagas
  dos cartões cheias o `async_run` rodava o lote na thread do jogo, 13-18 ms de travada).
- **Smart Links**: `CNav.link_flags` (campo novo no fim, níveis antigos com 0) `NAV_LINK_SMART` e `NAV_LINK_DISABLED`;
  desligado, o A* não atravessa (sem refazer tiles: `links_sync` a cada quadro e `navmesh_generation` sobe). A IA que
  chega ao início (raio da cápsula + 40 cm) dispara **Event On Smart Link Reached** (Agent, Destination) no ator do link;
  nós **Set / Is Smart Link Enabled**. Details do Nav Link Proxy: Link Inteligente, Link Ativo.
- **Tipos de agente** (Supported Agents): `NavState g_nav[3]` (Humano r ≤ 60, Pequeno r ≤ 25, Grande r > 60), Pequeno e
  Grande só com IA desse tamanho no nível; `navmesh_set_agent` por thread (o `start_move` do `ai.c` escolhe pelo raio
  do Character); a tecla P e o Debug Viewer mostram o Humano (o Debug Viewer lista os outros).
- **A IA refaz o caminho** quando a NavMesh muda (`navmesh_generation` ≠ a do caminho, no máximo a cada 0,3 s).
- **Folga de uma célula na erosão** (`navmesh_build.c`): a simplificação do contorno cortava quinas em até uma célula e
  a cápsula prendia na ponta das paredes.
- Ponto aleatório: 32 tentativas dentro do círculo (polígono grande que só encosta nele).
- Fora: NavMesh em Mundo Procedural e por célula do World Partition (o rebase ainda desliga a NavMesh).

### Medidas (i7-11700F, RTX 3060, 1440p, teste `nav_dynamic`)
| O quê | Antes | Depois |
|---|---|---|
| Tile refeito no worker (média no Play, 132 tiles) | 1,09 ms (tile de 96) | **0,56 ms** (o mais lento 0,86) |
| `navmesh_update` na thread do jogo (máximo) | 18,5 ms (lote na thread do jogo) | **0,11 ms** (média 0,005 ms) |
| Ver os obstáculos (`dyn_poll`) | — | 0,001 ms |
| Caminho por tipo (fresta de 72 cm / 160 cm) | — | Pequeno 1000 cm, Humano 1859, Grande 3430 (dá a volta) |

## State Tree (Q24.1, 2026-11-26)
`src/state_tree.c/.h` (asset e execução), `src/state_tree_editor.c` (editor), teste `statetree`.
- Asset `.rstatetree` (JSON, `version` 1): estados em hierarquia (pai, seleção Primeiro ou Utilidade com peso, parâmetro,
  mínimo, máximo e a curva do Brain), condições de entrada, até 3 tarefas e 5 transições (Ao Terminar / Concluir /
  Falhar, A Cada Quadro, Evento por tag, Depois de um Tempo; para um estado, Próximo, Pai ou Início), parâmetros e os
  avaliadores Alvo (TargetDistance, LostTime) e Vida (Health). Índices dos parâmetros resolvidos na carga.
- Roda no componente **IA em modo State Tree** (`AI_MODE_STATE_TREE`): o `ai.c` monta a visão do agente (alvo, vê,
  ouviu, último local, casa) e aplica o pedido (andar, parar, encarar, velocidade). Instância plana por agente.
- Exemplo **ST_Guard** (Content/AI, feito pelo `ai_init`): Patrulha (Andar, Pausa) → Alerta → Combate → Busca (Ir Aonde
  Foi Visto, Olhar em Volta) → Patrulha.
- Editor (Content Browser > Adicionar > Inteligência Artificial > Árvore de Estados): estados à esquerda (os ativos
  acesos no Play), parâmetros e avaliadores; detalhes do estado à direita. Nós **Send State Tree Event**, **Get State
  Tree State**; tarefa Evento de Blueprint (Custom Event do pawn).
- Medida (teste `statetree`, 101 agentes): **0,00006-0,00008 ms por agente por quadro** (meta 0,002).

## EQS: consultas de ambiente (Q24.2, 2026-11-26)
`src/eqs.c/.h`, `src/eqs_editor.c`, nós em `src/bp_nav.inc`, teste `eqs` (`src/eqs_test.c`).
- Asset `.rquery` (JSON, `version` 1): um gerador (Grade, Anel, Pontos na NavMesh, Atores de Classe ou Tag; em volta de
  quem consulta ou do alvo; projetar na NavMesh) e até 8 testes (Distância, Ângulo, Linha de Visada, Comprimento do
  Caminho, Tem a Tag; cada um filtro e/ou nota normalizada 0-1 vezes o fator; contexto Quem Consulta, Alvo ou o ator mais
  perto com a tag); resultado o melhor ou um dos 25% melhores ao acaso.
- **Como roda**: `eqs_run` copia os contextos na thread do jogo (ninguém lê o mundo no worker); um worker do `async`
  (`ASYNC_HIDDEN`) gera e testa (NavMesh lida dentro de `navmesh_read_begin/end`: pool de A* por thread, e a thread do
  jogo não aplica lotes nem roda o `navmesh_update` enquanto houver leitor); as linhas de visada vão num lote do
  `sq_async` no quadro seguinte; a nota final na thread do jogo. No máximo 2 consultas nos workers ao mesmo tempo, o
  resto espera (fatiado). `navmesh_random_points`: N pontos com uma busca só (o gerador de pontos da NavMesh).
- **Exemplos** (Content/AI, feitos pelo `ai_init`): EQS_FindCover (grade de 15 × 15 a 1,4 m, escondido do alvo, a 3 m
  ou mais dele, o mais perto de quem consulta) e EQS_Flee (4 anéis de 24, o mais longe dos atores "Enemy").
- **Usar**: tarefa **Run EQS Query** da Behavior Tree (Modelo de Consulta, Chave de Resultado), tarefa **Ir ao
  Resultado da Consulta** do State Tree, nós **Run EQS Query** / **Get EQS Result**; a tecla **'** desenha os pontos das
  últimas 4 consultas (verde bom, vermelho ruim, cinza fora, o escolhido com anel).
- Medida (teste `eqs`): consulta de cobertura de **223 pontos em 0,050 ms num worker** (0,068 no máximo, meta 0,1); a
  thread do jogo 0,07 ms num quadro no máximo (contextos e notas). O covarde termina atrás da parede, escondido do
  jogador; a fuga escolhe (1586, -3709), a 16 m do inimigo mais perto.

### Sentido Observado (N8, 2026-11-26)
Condição **Observado** do State Tree (`STC_OBSERVED`, Valor: distância, 0 = 60 m): a câmera do jogador
(`bp_player_camera_ex`) ou um ator de câmera não preso a um pawn vê o pawn: dentro do FOV horizontal (16:9 na
vertical) e nada no caminho até o peito ou a cabeça (`sq_trace`, pawns não bloqueiam). Só as árvores que usam a
condição pagam; 10 vezes por segundo por agente, com defasagem. Teste `statetree`: o animatrônico parado (0 cm)
enquanto a câmera de segurança o vê, anda 837 cm quando ela vira; as checagens 0,016 ms num quadro no máximo.
