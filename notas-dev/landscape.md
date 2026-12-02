# Landscape (terreno) e Foliage (vegetação)

Código: `src/landscape.h/.c` e `src/foliage.h/.c` (no `re_render`), componentes `CLandscape` e `CFoliage`
(`components.h`), painéis de modo e Detalhes (`editor.c`), pincéis no viewport (`editor_viewport.c`), vento em
`shaders/mesh.vert` (`INST_WIND`). Adicionar > Paisagem > Landscape / Foliage. Cenas de teste: `--scene landscape`,
`--scene landscape_hm`.

## Modos (como a Unreal, relatório #68)
- **Shift+1** Seleção, **Shift+2** Paisagem, **Shift+3** Folhagem (botão de modo na toolbar). Os modos Paisagem e
  Folhagem trocam o painel Place Actors (à esquerda) pelo painel do modo, com largura mínima de 22 em.
- **Paisagem**: *Gerenciar* (Criar Novo por ruído, ou **Importar de Arquivo**: um heightmap, com "Resolução da imagem"),
  *Esculpir* (Elevar, Rebaixar, Suavizar, Aplanar; raio, força) e as linhas de heightmap da paisagem selecionada.
- **Folhagem**: os tipos (até 4) e o pincel (Pintar / Apagar, raio, densidade da pintura), Preencher, Remover Todos.

## Landscape
- **Alturas**: grade (64 a 1024 quads por lado) gerada por ruído fBm (oitavas altas em cristas: morros a montanhas,
  Aspereza 0-1, Semente) com o meio mais plano, **ou de um heightmap** (Import from File da Unreal): PNG/TIFF de 16 bits
  em cinza lidos exatos pelo WIC (`mat_load_image_gray16`), 8 bits ou cor pela luminância, `.r16`/`.raw` da Unreal
  (quadrado, 16 bits little-endian). Preto = a altura do ator, branco = Altura (cm); colunas ao longo de +X, linhas ao
  longo de +Y; amostragem bilinear (a imagem não precisa ter o tamanho da grade). **Somar Deslocamento** soma a imagem às
  alturas que já existem (cinza médio = nada). A importação é aplicada quando a grade fica pronta (`landscape_import_heightmap`
  depois de mudar a resolução). Fica em `Content/Landscapes/<nome>.rland`.
- **Desenho**: blocos (1-16 por lado, padrão 4×4) gravados como `.rmesh` de verdade (`<nome>_<i>.rmesh`): passam
  pelo culling, sombras por raio, GI e lightmaps como qualquer malha. Entidades filhas (`ATTACH_LANDSCAPE`). O renderer
  tem 255 malhas no total: cada bloco ocupa uma.
- **Esculpir**: botão esquerdo no viewport (Shift inverte), anel do pincel no chão. Só os blocos tocados são regravados
  (a cada 0,35 s durante o traço e ao soltar); a grade é salva ao soltar.
- **Chão**: `landscape_height` (o mesmo triângulo que a malha desenha) entra na colisão dos Characters/projéteis, em
  `bp_trace_boxes` (Foot IK, visão da IA) e na grade de navegação.
- O jogo empacotado agora leva `.rland` (antes as esculturas se perdiam: o jogo gerava o ruído de novo) e `.rfol`.

## Foliage (separada da malha do chão)
- Um ator **Foliage** (`CFoliage`, o Instanced Foliage Actor da Unreal) guarda as instâncias pintadas em
  `Content/Foliage/<nome>.rfol` (posição, giro, tamanho, tipo; 28 bytes cada, até 60 000). Cada instância é uma entidade
  filha estática (`ATTACH_FOLIAGE`) com o mesh/material/cor do seu tipo; **vento** no vertex shader.
- **Tipos** (até 4): malha, material, cor, densidade (por 100 m²), escala mín/máx, alongamento (altura/largura),
  inclinação máxima, vento, e se o pincel pinta/apaga esse tipo. Mudar a aparência de um tipo atualiza as entidades dele.
- **Pincel**: completa os tipos marcados até a densidade dentro do círculo (em ~0,2 s segurado, sem passar dela, com
  distância mínima entre instâncias do mesmo tipo), respeitando a inclinação; Shift (ou a ferramenta Apagar) remove. O chão
  é a paisagem; sem paisagem, o plano onde o mouse bate. **Preencher** cobre as paisagens na densidade do tipo (no lugar do
  que ele tinha). Adicionar/remover cria/destrói só a entidade daquela instância; o arquivo é gravado ao soltar o botão.
- **Níveis antigos** (até 0.14 a paisagem espalhava as próprias plantas): ao abrir, a configuração vira o primeiro tipo
  de um ator Foliage (criado se não houver), que é preenchido uma vez (`foliage_moved` marca a paisagem).
- Desfazer (Ctrl+Z) depois de pintar recria as plantas a partir do arquivo (a pintura em si não é desfeita, como a escultura).

## Medidas (RTX 3060, 2560x1417)
| Situação | Resultado |
|---|---|
| Heightmap 257x257 (.r16) numa grade 129x129 | 0,2-0,4 ms; erro máximo da altura 0,013 cm |
| Pincel de Foliage, 3 pinceladas de 5 m (10 instâncias) | 0,01-0,02 ms |
| Preencher 200 m (3118 plantas) / montar as entidades | 3,3-3,6 ms |
| Editor no modo Folhagem (cena `landscape_hm`) | 362 fps, CPU 1,2 ms, GPU 2,7 ms |
| Jogando a cena `landscape` (personagem no chão, 3118 plantas do ator Foliage) | 189-207 fps, CPU 1,6-1,7 ms, GPU 4,7-5,1 ms |
| O mesmo no commit anterior (4800 plantas da própria paisagem), mesma máquina e hora | 140-171 fps, CPU 1,8-2,0 ms, GPU 5,6-6,8 ms |

Medidas antigas (0.13): jogando 221 fps, CPU 1,4 ms, GPU 4,35 ms; editor de cima 192 fps; montagem inicial ~50-96 ms.

## Teste
- `landscape`: 1 terreno, 16 blocos, > 1000 plantas (de um ator Foliage preenchido), o Character largado de 30 m fica de
  pé, a navegação cobre os morros, ≥ 180 fps.
- `landscape_heightmap`: um `.r16` de rampa importado (alturas dentro de 1 cm), o pincel pinta 5-12 instâncias dentro do
  círculo e no chão, apagar deixa 0, ≥ 300 fps.

## Limites / próximos passos
- LOD por bloco, buracos. (Pintura de camadas, desfazer da escultura e exportar heightmap: feitos no B11, abaixo; Q23.)
- Rotação/escala do ator não se aplicam às alturas (só a posição). Foliage só sobre paisagens (ou o plano do mouse).

## GI nos blocos (2026-11-03)
Relatório #42 (andando, o terreno "sumia", ficava preto e a luz pixelada): os blocos (malhas de milhares de triângulos)
caíam na regra das malhas densas do cache de superfície e iam para as sondas de 2 m, enterradas nos morros (preto), e a
distância de cada bloco era medida pelo raio de um cubo unitário. Agora os blocos ficam no cache com quadro pelo tamanho
x/y (o UV2 é o bloco visto de cima) e a distância pela caixa da malha ([gi.md](gi.md), 2026-11-03). `--scene landscape`:
806/806 malhas ao alcance com quadro (antes os blocos todos nas sondas); teste `landscape` com `--cache-all`.

## Camadas pintadas, desfazer e exportar (B11, 09/11)
- **Material**: `Material.layer_path[3]`/`layer_tile[3]` (JSON `layers`), Details > Landscape Layers no editor de material.
  Compilado como o detail normal: `MATX_LAYERS`, os slots das camadas em e3.xyz e os tiles em e5.xyz (lidos só sem
  `MATX_LOBES`: um material com camadas desliga os próprios lóbulos extras), seguidos por `detail_follow` (o
  `any_detail` passou a ligar também com camadas: sem isso os slots ficavam 0 e as camadas saíam pretas).
- **mesh.frag** (RE_EXT): os pesos são a cor de vértice rgb com alfa 0 (alfa 1: malha sem camadas, peso 0; sem essa marca
  os blocos sem cores liam peso 1 em tudo); cada camada com peso lê base e normal no xy do mundo / tile; base, normal,
  rugosidade e metal misturados (o resto é o material do Landscape).
- **Landscape**: os pesos (3 bytes por ponto) em `<nome>.rlw` ao lado do `.rland`; os blocos ganham `RMESH_COLORS` (bytes
  sRGB: a decodificação do mesh.vert devolve o peso). A primeira pintura cria a grade e marca todos os blocos. Ferramentas
  Paint e Erase (Shift troca), `landscape_set_paint_layer`; uma camada subindo empurra as outras (soma <= 1).
- **Desfazer**: um anel de 8 "antes" (alturas e pesos) tirado no começo de cada traço; Ctrl+Z no modo Landscape
  (`landscape_undo`), depois o desfazer do editor.
- **Exportar .r16**: `landscape_export_heightmap` (16 bits little-endian, o mais baixo 0, o mais alto 65535), botão nos
  Details.
- **Medidas**: `landscape_paint` (200 m, 3 manchas de 18 m) GPU 4,08-4,26 ms contra 3,68 ms sem camadas (+0,4-0,5 ms).
  Testes: `landscape` (pinta, confere 1,00 no centro e 0 longe, desfaz, exporta 132 098 bytes) e `landscape_paint` (as três
  camadas na tela, validado).
- **Falta**: LOD por bloco com costura, buracos, foliage sobre qualquer malha, PCG, terreno procedural liso com colisão, a
  neve e o molhado como camada, mais de 3 camadas.

## Sombra distante (Q21, 2026-11-18)
As alturas das Landscapes viram o heightfield da sombra distante do sol (`landscape_generation` refaz quando mudam):
[visao-distante.md](visao-distante.md).

## Ground Field (N2, 2026-11-26)
O solo sob cada Landscape em células de 25 cm (`src/ground_field.c/.h`, `shaders/ground_field.glsl`): o que as
ferramentas da fazenda (plugins S1/S3, notas-dev/plugins-genero.md) trabalham e o que as rodas (N3) leem.
- **Célula** (8 B): desnível int16 (0,5 mm), compactação, umidade, tipo de solo, etapa (Bruto, Arado, Gradeado, Semeado,
  Brotado, Crescendo, Maduro, Colhido), fertilidade, direção do sulco. Célula intocada = valores padrão (`GF_DEF_*`).
- **Esparso**: tiles de 32 x 32 células (8 m) num pool comum aos campos; a tabela de cada campo guarda o índice + 1.
  Um Landscape que ninguém mexeu não tem tile nem custo. A célula se alinha à borda do Landscape (lado/células).
- **Pincéis** (`ground_field_brush`, thread do jogo): retângulo orientado; Arar (profundidade em Value), Gradear, Semear,
  Compactar, Trilha de Roda (afunda Value cm), Molhar/Secar/Adubar (Força, arredondamento com dither por célula),
  Aplanar, Definir Etapa/Tipo, Redefinir; (N3) Cavar (`GF_OP_DIG`: desce Value cm a partir de onde está, fora do menu
  do Grafo). A Trilha de Roda é "no mínimo": nunca mais rasa nem mais frouxa. Um pincel que não muda a célula não cria tile. Dos workers:
  `ground_field_stamp` (fila sem lock de 4096, aplicada no próximo `ground_field_update`). `ground_field_sample` é
  bilinear (desnível e 0-1) e serve a qualquer thread entre updates.
- **Play**: cópia na escrita. `base_table` é o do nível; um tile mudado no Play ganha cópia; Stop volta a base. Save
  Progress grava o chunk **GRND** (cada tile diferente da base como delta do N12) e Load guarda o chunk até o campo do
  nível existir (o Open Level vem antes do Landscape).
- **Arquivo**: `<Landscape>.rgf` ao lado do `.rland` (cabeçalho + delta de cada tile contra um tile intocado), gravado
  0,5 s depois da última mudança no editor e no Ctrl+S; o jogo nunca grava. Entra no pacote, nas referências e no LFS.
- **GPU**: um buffer [bits das malhas dos blocos (65536 slots) | tabelas | tiles]; só os tiles sujos sobem (staging de
  1 MB por quadro em voo), as tabelas só depois dos tiles delas. Campo novo = buffer novo enquanto os quadros usam o
  antigo (destruído 3 quadros depois); pool maior = cópia do buffer na GPU (sem piscar). `GpuFrame.gf_*` (+144 B).
- **Visual** (`gf_shade` no mesh.frag, todas as variantes, só nos blocos do Landscape): terra arada da cor do tipo
  (fértil mais escura), áspera; sulcos analíticos pela direção (32 cm arado com a fatia inclinada, 14 cm gradeado,
  75 cm fileiras), sombreados no fundo, apagados antes do serrilhado; fileiras da plantação pela etapa; o desnível vira
  normal (inclinação até 0,8); compactado mais liso e escuro; molhado escuro com brilho fosco (rugosidade 0,55: poça é do
  water.c). Sem regravar a malha (célula de 25 cm < quad de 47-78 cm: relevo só na normal).
- **Nós**: Apply Ground Brush (EGroundOp), Get Ground State, Get Ground Stage Coverage (EGroundStage). API v2:
  `ground_sample`, `ground_brush`, `RE_GROUND_*`, `RE_SOIL_*`, `RE_STAGE_*`.

### Medidas (RTX, 1440p, teste `ground_field`)
- Pincel de arado 3 x 20 m (1032 células): 0,04-0,08 ms; trilha de 10 m (132 células): 0,004-0,012 ms; update 0,001 ms.
- `.rgf` de 10 tiles (80 KB crus): 14 KB, gravado em 0,30-0,36 ms, lido em 0,13-0,18 ms.
- Chunk GRND (faixa do Play + 2000 carimbos dos workers): 23,5 KB, escrito em 0,016 ms, lido em 0,008 ms.
- GPU: 2,8 MB (buffer + staging); custo no passe principal com o campo na tela: 0,07-0,09 ms (1,10 contra 1,03 ms);
  sem campo, 0 (o ramo nem roda: `gf_count` = 0). Editor a 560 fps na cena.

### Limites / próximos
- Relevo só na normal (sem deslocar vértices); um sulco fundo visto de lado não recorta a silhueta.
- Sem pincel no modo Landscape do editor (os pincéis vêm de Blueprint, scripts e plugins); a chuva molha só o desenho
  (N18, abaixo), não a Umidade das células.

## Cultivos na GPU (N6, 26/11/2026)
O que está plantado no Ground Field vira planta de verdade sem entidade: `crops.c` (no `re_render`) pega a cada quadro os
tiles de 8 m com algo em pé (semeado a colhido, mato: `ground_field_crop_tiles`, um byte por tile recalculado só quando o
tile muda) perto da câmera e no seu cone horizontal, perto (18 m: 10 talos por célula de 25 cm, 3 segmentos) e longe
(45 m: 3 por célula, mais largos); além disso o próprio chão (ground_field.glsl) mostra as fileiras. `crop.vert` monta
cada talo pelo `gl_VertexIndex` (fita virada para a câmera, como o cabelo) a partir do estágio e do tipo da célula
(`crop.glsl`: altura e cor por estágio e por tipo, espiga, fileiras de 18 cm, inclinação própria, vento pelo quadrado da
altura); `crop.frag` acende como o tecido (céu, sol com as sombras virtuais, luz atravessando as folhas, mais escuro no
pé). Um passe só, com profundidade, sem sombra própria nem RT. Colher (o estágio das células) some no quadro seguinte.
- Tipo de cultura por célula: o nibble alto do byte de solo (`GF_OP_SET_KIND`, `GroundSample.kind`); 0 = trigo, os níveis
  e saves antigos continuam trigo. Tipos: 0 trigo, 1 cevada, 2 milho, 3 canola, 4 capim.
- Teste `farm_crops` (farm_test.c): campo de 40x40 m brotado (baixo), crescendo (alto), maduro, metade colhida; talos
  contados na GPU (`crops_count`): 132.608 talos em pé (8 tiles perto + 24 longe), metade colhida some no quadro seguinte;
  GPU 0,74 ms com o campo enchendo a vista de perto, CPU 0,008 ms. Na cena `farm` (trigal maduro de 50x40 m + campo
  crescendo): 266 fps em 1440p (RTX 3060), cultivos 0,23 ms.

## Chão que deforma, subsolador e solo irregular (N16, 26/11/2026)
- **Por preset** (`landscape_fine_quality`, do `render_scalability`): Baixo e Médio sem blocos finos (o normal map, custo
  zero); Alto só os de 26 cm, 12 até 40 m (~0,35 ms na cena farm: 201-204 fps); Épico 12 de 13 cm até 35 m e 36 de 26 cm
  até 90 m; Cinemático 45 e 140 m. Medido (26/11, cena farm): Alto 209 fps, Épico 168 fps com tudo ligado.
- **Blocos finos por demanda** (`landscape_fine.inc`, o padrão, sem nada a marcar): onde o Ground Field foi trabalhado
  (um tile tocado a até 1 m do bloco), perto da câmera (`landscape_set_view`, do render.c), o bloco grosso dá lugar a
  blocos de grade fina: 12 perto (até 35 m: 180 quads, ~13 cm na fazenda) e 36 mais longe (até 90 m: 90 quads, ~26 cm),
  o mais perto primeiro; longe o solo segue o normal map de antes (`gf_shade`). Um bloco = P quads grossos (P divide 90,
  passo fino perto de 12,5 cm; na fazenda P = 10, 23,4 m). O pool de malhas (`Content/Landscapes/_Deform6`, N_k/M_k,
  39 MB; 4 LODs sobre os mesmos vértices, passos 1/2/4/12 perto e 1/2/6/18 longe, erro 1,2% do espaçamento: o perto passa a
  ~26 cm em ~5,5 m, ~50 cm em ~11 m e ~150 cm em ~33 m (com 4% custava +1,3 ms no Épico: os triângulos mesmos, não o
  deslocamento do mesh.vert; com 1,2%, +0,7 ms); limites do pool justos (26x26 m, ±4 m: o cull.comp escolhe o LOD pela
  distância à superfície da esfera, e 50 m de limites deixavam tudo a 36 m no LOD 0); `.rlod` com Nanite desligado e `fallback` 1, a BLAS no LOD mais grosso; vértices do arquivo a 1 km
  abaixo, então a BLAS e as cópias da CPU nunca os encontram) é escrito uma vez e lido com o resto (as pastas `_Deform`,
  `_Deform2` e `_Deform3` antigas são apagadas). Saias: cada borda do bloco tem uma fita de 15 cm para baixo, nas duas
  faces e em todo LOD (`fine_edge`), e dois blocos vizinhos em LODs ou grades diferentes não deixam fresta (as lascas
  brancas que o tester viu no ground_deform). Sem o pool (nível perto das 1023 malhas, `REALENGINE_NO_FINE=1`) nada muda.
  RE_DEFORM em todo pipeline de malha desde o início (`REALENGINE_DEFORM_OFF=1`: o caminho antigo): ligá-lo quando o campo
  chegava refazia 31 pipelines com o quadro esperando 1,5 s; sem campo o código sai no primeiro teste (heavy_mesh GPU
  2,27 contra 2,32 ms desligado). Um worker monta os
  vértices (cópia das alturas em volta); no quadro seguinte, num só quadro, `render_mesh_vertices_write` põe os vértices
  no lugar, `render_mesh_indices_write` corta os quads grossos debaixo (índices degenerados) e o peso do bloco sobe de 0
  a 1 em 0,4 s (em 0 a forma é a do grosso: sem pop). Saindo, o peso volta a 0 e os quads voltam. Um reload de malhas
  limpa tudo isso na GPU: `render_mesh_generation` muda e os blocos são escritos de novo. As entidades dos blocos são
  filhos do landscape (`FINE_NODE` + vaga), `TRANSFORM_NO_COLLISION` (a física e os traces seguem no grosso).
- **Peso e costura**: um byte por bloco (`landscape_deform_table`), na GPU logo depois da tabela de tiles de cada campo
  (ground_field.c `dmir`); o peso de um vértice é o menor entre o do bloco e o dos vizinhos a até 1 m (cada um subido pela
  distância / 1 m): um bloco fino encontra um grosso sem deformar, sem fresta (`gf_deform_w`, gêmeo de `fine_weight`).
- **Deformable** (`CLandscape.deformable`, no fim do componente: níveis antigos leem 0; sem mudança no `.rgf`/`.rland`):
  pré-gera o landscape inteiro fino: `write_chunk` grava o bloco numa grade fina (`Land.sub` = passo de ~25 cm, limitado a
  `LAND_DEFORM_TRIS` = 6 M triângulos); acima de 16384 triângulos o bloco entra sozinho na DAG de clusters (a Q17 não é
  forçada). Peso 1 em tudo, sem blocos finos.
- **Chão que não é Landscape** (uma Static Mesh como chão de campo): fica de fora. O Ground Field vive na grade de um
  Landscape (células de 25 cm sobre a área dele, o `.rgf` por landscape); uma malha qualquer não tem essa grade nem altura
  por célula, e a física dela é a malha. Para um campo, use um Landscape (o heightmap da malha pode ser importado).
- **Deslocamento**: `mesh.vert` (`n16_deform`, constante 23 `RE_DEFORM`, só nas variantes de malha quando algo deforma:
  sem isso o pipeline é o de antes, custo zero) soma `peso × gf_surface` (ground_field.glsl) ao z dos vértices das malhas
  marcadas por `ground_field_mesh_bits` (os blocos grossos e o pool), com a flag `GF_FLAG_DEFORM` do quadro. `o_disp_bias`
  sobe para 14 cm nas sombras por raio (a BLAS é a do grosso: o relevo não flutua nem fura). VSM e LSM deslocam igual.
- **A mesma superfície na física**: `ground_field_surface_cm(x, y)` = altura do campo + relevo miúdo
  (`ground_field_relief_cm`: ruído por estágio, tipo e compactação; sulcos de 35 cm no arado), vezes o peso, nos vértices
  da grade fina, interpolado no triângulo que o bloco desenha (diagonal a,b,c / b,d,c como `land_at`); fora dos blocos
  finos, o valor no ponto (como antes do N16); `soil_contact` (vehicle_sim.inc) lê isso no centro do pneu e, nos pneus de
  30 cm ou mais, em dois pontos de lado (0,6 o mais alto + 0,4 a média).
- **Subsolador**: `GF_OP_SUBSOIL` (compactação até 22, levanta 15% da profundidade, células cruas viram Aradas);
  `VTOOL_SUBSOILER` (5) puxa por haste pela ASABE (`226 + 1,8·v²` por haste e cm, vezes a dureza pela compactação e
  pela profundidade acima de 25 cm). `plugins/FarmTillage/Content/VH_Subsoiler.rvehicle`: 4 hastes, 50 cm.
- **Solo irregular**: `VState.accel_z` (aceleração vertical da cabine) e `VehInfo.accel_z`.
- **Teste**: `farm_subsoiler` (força acima da do arado na mesma profundidade, compactação em 50 cm cai, superfície sobe),
  `farm_rough` (RMS da aceleração vertical arado > gradeado > estrada), `ground_deform` (um landscape grosso trabalhado
  pela primeira vez, como um arado anda, um metro por quadro: os blocos finos chegam, o percentil 95 dos quadros até 2 ms
  acima do de antes e o main thread do N16 até 2 ms (o pior quadro sozinho é o ruído da máquina de teste: 5-13 ms com os
  blocos desligados também); a sonda na GPU `gf_probe.comp`, peso × superfície, contra `ground_field_surface_cm` nos
  vértices, ±1 cm; pares de 0,2 mm atravessando a borda dos tiles do campo e a dos blocos, ±1 cm); cena `farm` com os
  blocos finos (`REALENGINE_FARM_NO_DEFORM=1` ou `REALENGINE_NO_FINE=1`: sem eles, para medir; `=2`: o landscape inteiro
  Deformable). O `farm_subsoiler` usa o VH_Tractor 4x4 e com 5 t de lastro (em memória): o de fábrica (2WD, 4,5 t) não
  puxa os 30 kN do subsolador de 3 hastes a 50 cm.
- **Relevo contínuo**: a amplitude e os sulcos do micro-relevo são bilineares entre as 4 células, como a altura (o da
  célula mais próxima fazia um degrau de 1 cm na borda de um tile alocado ou de uma faixa arada).
- Medidas (RTX 3060, 2560x1417, 26/11): `ground_deform`: o 1º bloco em 0,02 s, todos com peso 1 em 1 s, um bloco montado
  pelo worker em 4-5 ms, main thread do N16 0,7-0,9 ms no quadro da escrita (1 MB) e 0,01 ms nos outros; superfície
  desenhada = física em 0,002 cm, costura 0,006 cm; percentil 95 +0,4-0,8 ms. Cena `farm` no Alto: 219 e 216 fps com os
  blocos (GPU 4,41 ms) contra GPU 3,86-3,94 ms sem eles: o N16 custa ~0,5 ms de GPU. Reload de malhas: a BLAS do pool
  +2 ms (fallback 1%; 13 ms sem ele). Pool 39 MB de GPU. `farm_subsoiler`: 30,6 kN contra 25,8 kN do arado a 50 cm,
  compactação 0,79 -> 0,12, superfície +4,3 cm na linha da haste, patinagem 0,14.

## Lavoura: sombra, horizonte e rajadas (N19, N20, N21, 26/11/2026)
- **Sombra (N19)**: os tiles perto entram na camada dinâmica da VSM do sol (`crops_draw_shadow`, ao lado do tecido no
  `VSM_PASS`; `crop.vert` com `pc.pad` bit 16: a fita virada para o sol, a posição no nível da VSM), no LOD 1 (3 talos
  por célula), a caixa deles marcada suja a cada quadro (`vsm_dirty_box`: o vento os move). Preset (`crops_set_quality`,
  do `render_scalability`): até o Alto sem (a cena farm no Alto perdia os 200 fps: ~0,7 ms sobre o trigal); Épico 17 m (o nível 1 cobre 16 m),
  2 níveis, um talo em três com 3,6 vezes a largura (bit 17); Cinemático todos. Oclusão do dossel em `crop.vert` pela densidade do estágio (maduro 0,78, crescendo 0,7, broto 0,25)
  no alfa da cor. O GTAO e o contato já liam a profundidade dos talos (rodam depois do passe principal): nada a fazer lá.
- **Horizonte (N20)**: `crop_shell.vert/frag`, `crops_draw_shell` depois dos talos: tiles com lavoura de ~37 m até o
  alcance do preset (Médio 150, Alto 250, Épico 400, Cinemático 600 m), grade de 16x16 quads até 120 m e 8x8 além; cada
  vértice na média das 4 células (altura do estágio e do tipo, `crop.glsl`), afundado onde nada está de pé; normal pelas
  faces (dFdx) e grão das espigas que some antes de cintilar; luz como a dos talos. Os talos do LOD longe rareiam nos
  últimos 8 m (`T.o.w` = o alcance deles) afinando até sumir enquanto a casca sobe do chão (geomorph da altura em
  `crop_shell.vert`; sem pontilhado desde o pedido do usuário de 26/11). Grão e manchas da casca por ruído suave (derivada
  contínua), cada oitava girada e deslocada: nada de grade de células nem pontos regulares longe. `CROP_SHELL_ON` 1.
- **Rajadas (N21)**: `crop_gust` (`crop.glsl`): manchas de ruído que andam a 3 m/s na direção do vento das nuvens
  (`cloud1.xy`); os talos curvam mais e tremem mais rápido nelas, a casca clareia e inclina. `crops_set_gusts(false)`
  (`pc.pad` bit 1) mede sem.
- Testes (`farm_veg_test.inc`, câmera do editor fixa e exposição manual: o mouse e a exposição automática mudavam as
  fotos): `farm_crop_shadow` (o campo mais escuro com a sombra, custo no Alto), `farm_crop_far` (tiles, fotos diferentes,
  custo, `farm_crop_far.png`), `farm_crop_gust` (a mudança entre fotos 0,25 s com e sem rajadas).
- Medidas (RTX 3060, 1440p, Alto): sombra +0,29-0,32 ms (campo 4-6% mais escuro); dossel 0,09-0,12 ms de GPU, 0,04 ms
  de CPU para ~240 tiles.
- **Chão sob a lavoura (N19)**: `gf_shade` escurece o solo pela densidade do estágio (maduro 0,8, crescendo 0,7, broto
  0,2; x0,85): as lascas claras na base da fileira mais próxima (o Lead, `farm_crop_shot_2.png`) eram o chão entre as
  fileiras visto ao longo delas. Fotos: `--farm-test cropshots` grava `farm_crop_shot_1..4.png` (a 20 m da borda, zoom na
  base, a 35 m, de dentro do trigal: a passagem talos -> dossel não aparece).
- **Para o N29 (beira de campo)**: a borda do campo é um corte reto; uma borda real tem talos mais baixos e esparsos,
  terra e mato entre eles (pedido do Lead, 26/11).

- **Aparência do trigo (N19b, 26/11)**: a planta em `crop.vert` tem partes (`o_part`):
  - **perto, até 6 m** (`pc.pass` 0, 11 quads): colmo em 3, uma folha em 2, outra folha, espiga em 2 (contorno pela
    geometria: 0,6 na base, cheia no meio, 0,35 na ponta) e 3 barbas como fitas opacas em leque (mínimo de meio pixel);
  - **6 a 18 m** (`pc.pass` 2, 5 quads): colmo em 2, espiga em 2 e o tufo;
  - **longe** (`pc.pass` 1, 4 quads): colmo em 2, espiga em 1 (mais largos) e o tufo;
  - **sombra**: só o colmo (2 quads); no Épico esparso, 1 planta por célula (3,6x mais larga) em vez de 3 com 2 saindo.

  **Base no solo (T2, 27/11)**: os "dentes claros" na borda não eram colmo afinando: eram os corredores entre as fileiras
  de 18 cm (plantas puxadas 85% à fileira) vistos de ponta, com o solo claro (brilho rasante do sol; `gf_shade` só escurece
  o albedo). Agora cada planta é puxada 10-55%, o pé do cereal abre em perfilhos (base deslocada até +-4,5 cm e mais
  grossa; não na sombra) e os LODs médio (5 quads) e longe (4 quads) têm um tufo seco no pé. A base fica 2,5 cm enterrada
  e segue `gf_surface` x `gf_deform_w` onde a malha segue o solo (como `mesh.vert`). Oclusão no pé 0,35. Sobram pontos
  claros nos ~3-8 px de baixo da borda: pedem oclusão do especular do solo (`mesh.frag`) ou a beira do N29.

  **Sem pontilhado (pedido do usuário, 26/11: "dá para ver quadradinhos")**: nada é descartado nem pontilhado em
  `crop.frag`/`crop_shell.frag`; o rareamento longe é morph da largura, a troca talos -> dossel é geomorph da altura, os
  grãos da espiga somem pelo `fwidth` antes de serrilhar. Medida de padrão: `tools/pattern_measure.py img.png x0 y0 x1 y1` (energia de
  alta frequência e o maior pico da FFT contra a mediana, num recorte do campo).

  Colmo fino (0,32 cm; milho 2,2), folhas que saem dos nós e caem (mais quando secas), espiga que inclina madura (a cevada
  mais), barbas em leque, grãos em fileiras.
  Brotos, restolho, mato e capim continuam lâminas. Variação por planta: tom, tamanho, ~14% de plantas tardias mais verdes
  entre as maduras. Luz: as folhas e as barbas deixam o sol de trás passar (mais quente), cera fraca no rasante. Base: AO de
  contato no pé. 7 plantas por célula perto. Os tiles perto vão em ordem de distância (os de 6 m primeiro; os da sombra, um
  prefixo). Ruído das rajadas com hash inteiro (o `sin` pesava no vertex shader).
- **Chão sob a lavoura**: as fileiras pintadas no chão (para longe, onde não há talo) somem entre 15 e 35 m da câmera. Perto
  só aparece o solo na sombra do dossel; as lascas claras entre as fileiras eram essas fileiras pintadas ao sol. O dossel do
  N20 é mais escuro (a sombra do próprio dossel), para combinar com os talos visto entre as fileiras.
- Medidas (RTX 3060, 1440p):
  - `farm_crops` (trigal maduro enchendo a vista, Médio): 0,74 ms com as fitas, 1,44 ms com a planta (limite do teste 1,5);
  - cena `farm`: Alto 210-212 fps, Épico 170 fps;
  - `farm_crop_shadow`: mediana de 3 rodadas, 0,43 ms;
  - `ground_deform`: o pico agora é medido contra o estado estável depois (o custo dos blocos no lugar é o do N16, não é
    travada).
- Falta a comparação lado a lado com fotos CC0 de trigo maduro: baixar as fotos depende do ok do usuário.

### Trigo, sobras (27/11): rajada, base da borda, espigas, barbas
- **`farm_crop_gust` determinístico:** com o relógio de parede a razão variava 1,14 a 1,87x (6 rodadas) e, sem rajada,
  0,66 a 1,27x (6): a fase da rajada e o jitter do TSR decidiam. Agora o tempo dos cultivos é fixado
  (`crops_set_clock`, `pc.pad` bit 2, 1/64 s do bit 3; `crop_time` em `crop.glsl`): a amostra k das três janelas é o
  mesmo instante, 12 por janela, 8 quadros por amostra. Antes das espigas novas: 1,88/1,88/1,93x com rajada e
  0,84 a 0,92x sem (6). Com elas: 1,63 a 1,67x com e 0,83 a 0,93x sem. Limiar 1,5x mantido.
  `REALENGINE_TEST_NO_GUST=1` tira a rajada (o teste tem de falhar). `--bench 32`. Pede GPU quieta.
- **Pontos claros na base:** era o brilho do solo (Fresnel/céu e sol rasante); o dossel só escurecia o albedo.
  `gf_shade` devolve `open` (1 solo nu; até 0,08 sob o dossel) e `mesh.frag` (só RE_EXT) o aplica ao especular das luzes
  e ao reflexo. Foto 3: pixel mais claro da faixa 222,209,180 -> 185,172,133 (igual ao solo à frente). Sobra a silhueta
  serrilhada de ~3 px dos pés contra o solo limpo (beira de campo: N29).
- **Espigas:** inclinação própria e curva (a metade de cima pende; cevada mais), 10,5 cm, silhueta em fuso com ponta,
  normais das bordas abertas (cilindro), espiguetas em espinha com sulco, pé sombreado; mais claras que a palha, folhas
  e pescoço do colmo mais escuros. Sem vértice novo.
- **Barbas (`farm_crop_awns`, `--farm-test cropawns`):** vento parado, câmera parada e andando 0,4 mm por quadro, com e
  sem barbas (`crops_set_awns`); % de pixels que saltam > 20/255 entre fotos. Parada: Épico 0,13-1,0 (sem: 0,12-0,87),
  Alto 0,14-0,16 (sem: 0,12-0,14). Andando: Épico 2,5-2,9 (sem 1,7-2,2), Alto 1,75-2,3 (sem 1,1-1,4). Não cintilam
  parado e, na foto ampliada, são linhas contínuas: T3 (alpha-to-coverage + MSAA) não foi feito. Limite 2% parado.
- **Medida:** `farm_crops` 1,388/1,404/1,417 ms (limite 1,5); sombra 0,420 ms (mediana de 3); cena `farm` 236 fps;
  `farm_crop_far`, `ground_deform`, `ground_field`, `spec_leak` PASS. `pattern_measure` (Épico/Alto): picos FFT foto 1
  59x/79x, foto 3 167x/190x, foto 4 18x/19x (antes no T2: 150/131, 215/225, 18/20); a energia de alta frequência subiu
  nas fotos 1 e 4 pelo contraste das espigas, sem pico regular novo.

## Torrões e textura do solo (N17, 27/11)
Tudo procedural em `shaders/ground_field.glsl`; nenhum asset, nenhum formato mudou (`.rgf` igual).
- **Uma função para a leiva** (`gf_leiva_at` / `gf_leiva_prof`, gêmeo em ground_field.c `relief_parts`): período 32 cm,
  perfil inclinado (2º harmônico), cerca de 4 cm do fundo ao topo, fileiras entortadas por dois ruídos (70 e 23 cm) e
  altura variando ao longo da fatia (45 cm). Substitui o sulco de 35 cm da geometria e o de 32 cm/6 cm do shading.
- **Geometria e física**: ruído de 25/11 cm como antes; a leiva só nos blocos perto (passo <= 16 cm). O byte de peso do
  bloco virou 7 bits de peso + bit 7 "perto" (`landscape_fine.inc`, `gf_deform_w` devolve (peso, parte com leiva);
  `landscape_deform_near`). A leiva some com a margem de 1 m na divisa com um bloco médio. Fora da grade fina (preset sem
  blocos) a física lê tudo no ponto. Deformable: só se o passo da grade for <= 16 cm (flag 2 da tabela).
- **Só na luz** (`gf_shade`, só variantes RE_EXT): gradiente analítico do ruído e da leiva; torrões em grades giradas
  (13, 7 e 3,4 cm; 10,5 no Cinemático; um hash por grade; no máximo um torrão por quadrado, tamanho, lugar e inclinação
  próprios), cada um com duas faces cortadas e o topo inclinado (e um ruído no contorno no Épico), agrupados em manchas;
  os grumos somam-se sobre os torrões; pedras (hash por 50 cm, ~3%, cascalho 19%);
  manchas de úmido/seco (260 e 83 cm), topo do torrão claro e fresta escura, lama nos baixos. Tudo some pelo tamanho do
  pixel antes de serrilhar, mantendo o brilho médio. Linhas da grade tortas e de força variável. Sem pontilhado.
- **Preset** (`ground_field_set_quality`, chamado por `landscape_fine_quality`; bits 0-2 de `GpuFrame.gf_flags`): Baixo
  leiva e manchas; Médio torrões grandes e médios; Alto pedras e grumos da grade; Épico torrões mais cheios, contorno
  irregular e grumos em tudo.
  `REALENGINE_NO_CLODS=1` desenha como o Baixo.
- **Teste `farm_clods`** (`--farm-test clods --scalability 3`; grava `clods_1..9.png`): textura vista de cima com x sem
  torrões (argila > areia), autocorrelação a duas fileiras ou mais (< 0,55: nada se repete), parado < 1% de pixels
  saltando, rugosidade da física (arado > grade, argila > areia), leiva só no bloco perto, custo no Alto (orçamento
  0,15; o teste acusa acima de 0,18: a diferença entre execuções é de ~0,03 ms).
  Espera o solo aparecer (cache de pipeline frio: o conjunto RE_EXT compila em segundo plano).
- **Limites**: torrões não recortam a silhueta; a leiva na geometria usa LOD 1 (~26 cm) além de ~5,5 m (alias de até
  4 cm na forma, a normal é analítica); texturas CC0 (2ª etapa do desenho) não feitas. Não usar a derivada de ruído de
  valor em detalhe pequeno (grão de 1,5 cm virou pontilhado em grade; como deslocamento juntou os grumos em rosetas).
  De muito perto o chão entre torrões é liso e o torrão parece mais facetado que terra de verdade; a faixa gradeada a
  média distância mostra as linhas finas da grade (14 cm), regulares como as de verdade.
- **Medidas** (RTX 3060, 2560x1417, 27/11): torrões sobre o Baixo, com o solo enchendo a vista de perto, Alto
  0,105-0,153 ms entre execuções (típico 0,14-0,15), Épico 0,16-0,24 ms. Cena `farm` no Épico 178-179 fps (5,60 ms)
  com e 174-175 fps (5,73 ms) com `REALENGINE_NO_CLODS=1` (dentro do ruído; muito abaixo de 11,1 ms). `farm_rough`:
  RMS arado 3,18, gradeado 1,27, estrada 0,56 m/s2. `ground_deform`: desenho = física em 0,002 cm. Pico regular da FFT
  (`pattern_measure`, antes -> depois): de cima 186x -> 24x, rasante 35x -> 23x.

## Água no campo: poças, lama e secagem (N18, 27/11)
Sem memória de GPU nova, sem formato e sem `.h` novos: usa a água rasa do Rain (`water.c`) e o Ground Field.
- **Simulação no relevo real** (`water_sim.comp` passe 0, `gf_height`): onde o raio de cima bate num bloco de Landscape
  sobre solo trabalhado ou afundado, a superfície da chuva desce com os rastros e leva no `z` (antes só 1 = pronta) a
  altura das células e a água que o relevo miúdo segura (`soil_z`: `0,05·amplitude + 0,7·leiva` cm). Ali não há mais o
  micro relevo inventado, e o fluxo só leva a água acima do que os sulcos seguram: o arado guarda a dele; o gradeado
  escorre para os rastros.
- **Por pixel** (`gf_shade` deixa o relevo em `g_soil_a/b`; `water.glsl` `rain_soil`, só RE_EXT chovendo): o nível da água
  nas 4 células em volta (altura + lâmina, só as molhadas) menos a altura no pixel dá a lâmina média; ela enche o relevo
  miúdo (ruído, leiva, torrões, pedras) de baixo para cima. Relevo menor que o pixel vira fração coberta (sem
  pontilhado, sem serrilhado). Faixa saturada em volta da borda: lama escura e lisa pela maciez (argila e franco 1,
  turfa 0,85, areia 0,3, cascalho 0,2, menos onde compactado). Água barrenta, normal plana, anéis da chuva. Fora da
  janela da chuva, a lâmina é a do mapa persistente.
- **Reflexo:** o caminho do raio segue o filme do solo (cristas secando não traçam raio).
- **Secar:** a lâmina some por Infiltração + Evaporação; o molhado pelo Dry Time.
- **Preset:** Baixo = só a simulação no relevo (a poça antiga desenha); Médio em diante, o preenchimento por pixel.
- Molhado sem chuva (`gf_shade`): a lama de solo macio ficou mais lisa nos baixos (rugosidade 0,3 a 0,55).
- `REALENGINE_NO_SOIL_WATER=1`: como antes. `REALENGINE_WATER_MASK=1` (com a vista Sem Iluminação): a água em branco.
- **Teste `farm_puddles`** (`--farm-test puddles --scalability 3`, `farm_puddles_test.inc`): arado e gradeado com um
  rastro de 10 cm e 4 mm de água. Exige água no quarto mais baixo do relevo e não nas cristas (> 4x), água no rastro,
  secagem a menos da metade, custo e quadro <= 11,1 ms. Com `REALENGINE_NO_SOIL_WATER=1` ele falha. Fotos
  `puddles_*.png` e `n20.png` (lavoura madura até o horizonte, N20).
- **Falta (pede contrato):** a chuva gravar a Umidade nas células (a física das rodas não sente a chuva); a roda empurrar
  a borda e respingar; poça por solo encharcado sem Rain; sem ray query a água não segue o relevo do campo; infiltração
  por tipo de solo.
- **Custo no shader:** o código da água no `mesh.frag`, vivo no pipeline, custava ~0,4 ms ao campo SECO. Por isso
  `RE_SOIL_WATER` (constante 24, `PipeDesc.sw_off`) fica falso até haver campo e chuva no mesmo quadro (render.c refaz o
  conjunto RE_EXT em segundo plano, como no `RE_GF`). Os dados vão em 4 registradores (`g_soil`, meias).
- **Raios:** o raio de reflexo sai acima da malha grossa (`soil_ray_lift`) e, se erra, vê o céu (a GI difusa dava o céu
  como escondido dentro dos sulcos: poça marrom no Alto e no Épico).
- **Medidas** (RTX 3060, 2560x1417, 27/11, com o OVRServer aberto): na vista do teste a água nova fica 0,2 a 0,39 ms mais
  barata que o caminho antigo (as cristas deixam de traçar raio), quadro de 6,5 ms; cena `farm` no Épico 180-181 fps
  (5,5 ms). `farm_puddles`: água em 42% do quarto baixo e 0,0% das cristas (antes 87% e 88%); rastro 93% contra 16% ao
  lado (antes 30% e 24%); secou de 10,6% para 0,0%. `farm_clods` (limite 0,18 no Alto) deu 0,169 a 0,214 entre execuções
  com o shader seco (antes 0,139 a 0,159): margem estreita, instável nesta máquina.
- Cache frio: o conjunto RE_EXT com chuva leva 50-80 s para compilar (o chão aparece liso até lá).

### Custo dos torrões no campo seco depois do N18 (conferência de 27/11)
- **O N18 quase não pôs código no caminho seco:** com `--shader-stats`, o `mesh_rt_x` / `mesh_rt_t_x` com a
  `RE_SOIL_WATER` falsa têm o mesmo binário (681856 / 683520 bytes, 192 / 112 de memória local) de um shader com a água
  retirada na compilação. Fora da guarda só a rugosidade da lama (maciez x baixo): 128 bytes, sem mudar spill, e vale
  para o Baixo também (não entra na diferença Alto - Baixo).
- **A medida oscila:** com o mesmo binário o Alto deu 0,154 a 0,214 ms entre execuções (janelas de 1,2 s sobre um passe
  de ~2 ms: o relógio da GPU varia de 1905 a 1995 MHz e há outros programas na GPU). Alternando 18 janelas, mediana de
  0,176 ms. Desligar partes (pedras, uma grade de torrões, os lados quebrados, a normal) ficou dentro do ruído.
- **Pendente:** a meta de <= 0,16 ms em 3 rodadas não foi alcançada (final 0,179 / 0,177 / 0,160; o limite 0,18 passa
  com folga curta). Nenhum shader mudado: repetir com a máquina quieta (sem Blender nem navegador) antes de cortar
  detalhe dos torrões.
- **`rain_clear_drops` (cena `rain`, Épico), corrige o item anterior desta lista: quase tudo era o ambiente.** O
  `build/Release/Content` tem sobras dos testes (83 `.rmesh`; o `build-release` tem 1): a cena de culling ia de 0,047 a
  0,165 ms ("cena (TLAS, culling)", `--gpu-passes`). O mesmo exe com um Content limpo: 0,047-0,053, como a 0.52. Com
  Content limpo e `--gpu-passes`, 5 rodadas alternadas, medianas: quadro 189 x 188 fps e GPU 5,244 x 5,281 ms (atual x
  0.52); só o passe de malhas ficou +0,098 (compensado nos outros; dentro do vaivém de ~0,1 ms). Meça fps num Content
  limpo.
- **`mesh.vert` (26624 -> 75776 B) não é a causa:** `REALENGINE_DEFORM_OFF=1` devolve os 26624 B e não muda o passe de
  malhas (< 0,004 ms, 6 rodadas alternadas). O `RE_DEFORM` fica ligado desde o início (desligado, o primeiro campo
  refaz os pipelines e trava ~1,5 s).
- **Fragment:** a água do solo nos `mesh.frag` sem `RE_EXT` já saía no driver (binário igual); o padrão de
  `W_SOIL_WATER` em `water.glsl` agora é `false`. A diferença de ~1,9 KB contra a 0.52 não é dela (não isolada).
- **`exposure.comp`:** a leitura dos 64 bins numa invocação só (correção do GPU-AV) custava +0,015 a 0,025 ms; agora
  são 16 leituras de `uvec4` (0,069 -> 0,047 ms; `spawn_churn_gpuav` PASS).
- **Ainda sem prova de >= 200 fps:** na tarde de 27/11 (Blender aberto) a própria 0.52 deu 157 a 203 fps. Última série
  alternada: atual (Content limpo) 180 / 179 / 177, 0.52 181 / 183 / 180, ctest no `build` sujo 171 / 173 / 176.
- **`farm_clods` na última série (mesma tarde):** falhou 4 de 4, Alto 0,189 / 0,201 / 0,197 / 0,224 ms, com rodadas de
  0,126 a 0,292 dentro da mesma execução (os `mesh.frag` com `RE_EXT` não mudaram nessa etapa).
- **Retomada (27/11, fim da tarde; Blender e OVRServer abertos, build do Tlender em parte do tempo):** árvore íntegra
  (sem instrumentação), build ALL Release em `build` sem erros. `rain_clear_drops` FALHOU 6/6 pelo ctest (127/189/111 e
  121/160/134 fps; limite 200 mantido). A/B alternado, Content limpo, `--gpu-passes`: a 0.52 também não chegou a 200
  (130-198). Medianas, atual - 0.52: série calma (6 rodadas) quadro +0,10 ms, GPU mínima +0,056, cache da GI +0,055,
  malhas +0,030; série posterior (6) quadro -0,39, GPU mínima +0,078, malhas +0,076, cena -0,010. O +0,25 ms no passe
  principal não se repetiu; o resto está no vaivém (não isolado, nenhum código mudado). Content sujo, 4 rodadas com a
  CPU carregada: cena 0,170 (atual) x 0,105 (0.52), inconclusivo. PASS: `farm_puddles`, `farm_scene`, `ground_field`,
  `ground_deform`, `spec_leak`, `spec_leak_low`, `render_ref_baixo/rt`. `render_ref_epico/alto`: 1ª rodada falhou (1 e
  178 fps; diferença 14,57 e 1,06), depois épico 2/3 (0,80 1x falhou, 0,80, 0,66) e alto 3/3 (0,73-0,76; limite 0,8).
  `farm_clods` 0/3 (Alto 0,198 / 0,227 / 0,301 ms; limite 0,18). Repetir tudo de fps com a máquina quieta.

## Plantas acamadas e palha em leira (S3 / N21)
- Base 373104ae9b00bae47a55f8d883ca3b775ea33aa9. Contrato em ground_field.h e plugin_api.h.
- Solo: roda acama no sentido de viagem, colheita e preparo limpam o estado anterior, leira e recolhimento usam o mesmo nibble. O visual usa a mesma dobra no desenho normal e na sombra. O dossel baixa com o nível. O chão recebe cor, relevo na normal e supressão de brilho da leira. Os talos usam os slots do restolho a partir do Médio.
- Harvester: Saída da palha em Leira ou Picar (padrão). FarmBales recolhe com WINDROW. Assistente em pt/en/es.
- Build ALL Release concluído com o SDK 10.0.28000.0 explícito. O teste ground_field passou com 15 células maduras após o RUT, níveis 3 e 2 no centro e na borda do pneu, 35 cm de palha no centro contra 20 cm na borda e migração de RGF e GRND v1/v2.
- farm_lay no Alto: 107.072 plantas nas duas medidas, 107.072 → 0 altas. O brilho da leira foi 1,956× o restolho no Alto e 1,851× no Baixo. Deltas medidos em ms na RTX 3060: CPU +0,000, acamamento −0,016, talos −0,424 e cor/normal −0,033. O teste aguarda o pipeline RE_EXT. Blender estava aberto.
- Com REALENGINE_TEST_NO_LAY=1 houve 107.072 → 107.072 talos altos e farm_lay reprovou pelo critério de acamamento. farm_crops passou com 1,449 ms de GPU. farm_bales passou na repetição com 1.464 células recolhidas, 0 restantes e 10 fardos.
- Oito fotos 2560×1417 em build/s3, com o trator e a colheitadeira da cena de teste, perto e rasante. farm_harvest passou com 1.059 células com palha em 3.662 colhidas e 179 kg de grão transferidos.
- Regressões aprovadas: farm_crops, farm_crop_gust, farm_crop_shadow, farm_crop_awns, farm_clods, farm_puddles, farm_scene, ground_field, ground_deform, farm_rough e farm_subsoiler. farm_clods ficou em +0,170 ms no Alto (limite +0,180).
- O sandbox negou a execução do Python 3.12 configurado. assistant_pack e i18n_audit ficaram sem execução oficial. A base local equivalente reuniu 351 artigos e o teste do Assistente passou com ela. i18n passou e os quatro textos novos foram conferidos nas duas tabelas.

### Beira de campo (N29, 27/11)
- **O quê:** perto do contorno a lavoura de pé (semeada a madura) fica mais rala e baixa, com mato e solo, num contorno
  irregular; talos, a sombra deles e o dossel pela mesma função (`crop.glsl crop_edge`). Sem byte por célula, sem formato
  novo, sem pontilhado (o descarte é por planta).
- **Fora do campo:** célula intocada, além do landscape ou estágio na máscara `ground_field_set_edge_outside` (padrão cru,
  arado, gradeado; colhido não: o corte da colheitadeira segue reto).
- **Grade:** `ground_field.c edge_build`: por tile do pool, 9 x 9 distâncias (2 cm por passo, até 300 cm). Janela de
  56 x 56 células em bits; um canto e o ponto mais perto de uma célula são pontos da malha, então a transformada de
  distância (x pelo bit mais próximo, depois y) é exata (o teste compara com força bruta). Refaz o tile e os 8 vizinhos
  só quando a classe fora/dentro muda; no máximo 8 por chamada de `ground_field_crop_tiles`; cópia do Play leva a grade.
- **GPU:** `crops.c`: `[CropGpuTile 48 B x N][CropGpuEdge x 16][até 1024 grades]` por slot; os tiles de borda mais perto
  primeiro. Interior: um teste de palavra. Ruído do contorno com 1 oitava no Baixo, 2 do Médio em diante.
- **Dev:** `crops_set_edge` (16 tipos), `crop_edge_set/get` no `plugin_api.h`, nó **Set Crop Edge** (FarmCropTypes). Não
  há Detalhes de cultura no motor. `re_core` ganhou os includes do Vulkan (plugins_v2.inc inclui `crops.h`).
- **Testes:** `ground_field` (grades, em CPU), `farm_crop_edge` (`--farm-test cropedge`, Alto; `REALENGINE_NO_CROP_EDGE=1`
  reprova).
- **Medidas (RTX 3060, 1440p):** `farm_crop_edge` (Alto) faixa de 3 m 5522 talos contra 8856 (37,6% menos); passes dos
  cultivos +0,004/+0,005 ms, `crops_fill` +0,003/+0,005 ms (2 rodadas; Tlender aberto, quieto nelas); 8 grades 0,071 ms;
  `farm_crops` 1,415 ms. `pattern_measure` no mesmo recorte, com / sem: perto 20x/30x, rasante 52x/53x, faixa 34x/29x,
  20 m 30x/28x (sem pico repetido novo). Fotos `build/s4/antes_*`, `depois_*`.

## Cena farm_realism (N31, 28/11)
Prova do plano de realismo: `src/farm_realism_test.inc` (incluído por `farm_test.c`), sem assets de terceiros. Fim de
tarde; faixa arada molhada com dois sulcos de roda e poças (ator Rain sem gotas, `soil_wetting` 0: o solo do trigo fica
seco e a colheitadeira levanta poeira); trigal maduro 80 x 40 m com a beira N29; VH_Harvester com Work Dust cortando uma
raia e deixando a leira (N21); o trator do `machine_wear` (`wear_test_tractor_*`, wear_test.h). A viewport vai a
2560 x 1440 (painéis escondidos, janela sem borda ajustada em volta). Nada é medido antes de a cena estar inteira (6 s
sem pipeline sendo feito; com cache frio o chão sai liso até o RE_EXT entrar); a colheitadeira só anda depois disso.
- `--scene farm_realism` / `farm_realism_still` (parada, relógio da lavoura fixo, exposição fixa) e `--farm-test realism`
  (fotos em `REALENGINE_FARM_SHOTS`; no CTest `build/31`). Plugins: FarmHarvester, FarmBulkCargo, FarmDust.
- Testes: `farm_realism` (fotos; 2560 x 1440, trigo e beira na vista, corte e leira crescem, poeira, poças nos sulcos,
  trator sujo), `budget_farm` (Épico, TSR 75%, `--budget 11.1 --min-fps 90`), `farm_realism_flicker` (cena parada:
  medido 0,18% e 0,34-0,39% de vai e vem; limites 0,3 e 0,65).
- **Estado do orçamento: reprovado** (RTX 3060, duas medidas): GPU 14,08-14,35 ms, 70-71 fps, CPU 3,1-3,4 ms. Maiores:
  passe principal (malhas) 8,87-8,96; Cultivos 0,82; filtro das sombras 0,60-0,73; GI cache 0,56; tone map 0,44; nuvens
  na tela 0,42; froxels 0,33; água 0,31; GI sondas 0,31. Fatias acima: geometria 10,0 de 3,33; volumes/água/céu 1,31-1,34
  de 1,11; reconstrução e UI 1,06-1,18 de 0,78. Orçamento não afrouxado; otimização ainda por fazer.
- Visto nas fotos, do motor (não mexido): borda clara fina no contorno da faixa trabalhada com água; a lâmina d'água no
  chão não trabalhado espelha a colheitadeira como um retângulo; o dossel ao longe (N20) aparece como um bloco liso.
