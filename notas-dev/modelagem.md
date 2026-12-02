# Modelagem, Mesh Paint e Merge Actors (lote 2, 26/11/2026)

Itens Q23-4, Q23-8 (parte) e Q23-10 (parte) da [auditoria-artista.md](auditoria-artista.md). O que foi feito: o Modo
Modelagem (Shift+5), o Mesh Paint (Shift+4) e o Ator > Juntar Atores. Também saíram dos seletores de material as
Material Functions (`.rmatfunc`).

## Arquivos
- `src/modeling.c/.h`: a malha editável e as operações. Não usa a GPU nem o editor; o teste roda sem janela.
  - `ModelMesh` tem as posições compartilhadas, uma UV por canto e um PolyGroup por triângulo.
  - As soldas são feitas numa grade de 1e-3 cm.
  - Os PolyGroups saem pelo ângulo entre faces vizinhas (union-find pelas arestas).
- `src/modeling_test.inc`: os testes `model_extrude` e `model_bool`.
- `src/mesh_paint.c/.h`: o pincel sobre as seções do `.rmesh`, lidas como o arquivo as tem (a ordem dos vértices é a
  do render).
- `src/merge_actors.c/.h`: o Juntar Atores e o teste `merge_actors`. A segunda parte desse teste exercita os modos pelo
  editor.
- `src/modeling_ui.c/.h`: os dois modos no editor (painel Modos, viewport, desfazer próprio).
- Ligações:
  - `editor.c`: Shift+4/5, o menu de modos, as linhas do painel Modos, o Ctrl+Z/Y dos modos e o Ator > Juntar Atores.
  - `editor_viewport.c`: o gancho ao lado da Folhagem.
  - `render.c`: `render_mesh_colors_write` e `render_mesh_has_colors`.

## Modo Modelagem (Shift+5)
- **A sessão**:
  - Segue o ator selecionado e carrega a LOD 0 da seção 0 pelo `render_mesh_cpu`.
  - A primeira operação grava `Content/Meshes/Modeling/SM_<ator>.rmesh`; o asset original nunca é sobrescrito. Essa troca
    de malha é um passo do desfazer do nível. As operações seguintes regravam o mesmo arquivo, e cada uma pede
    `render_meshes_reload_async`.
- **As operações** (`modeling.h`): Extrudar, Inset, Chanfrar, Apagar e Mesclar faces, Laço de arestas, Espelhar,
  Booleanos e Gerar PolyGroups.
  - Extrudar, Inset e Chanfrar usam o mesmo núcleo, `region_offset`, e trabalham sobre os PolyGroups selecionados.
    - A borda da região são as arestas usadas uma vez.
    - Cada vértice anda pela normal média da região. No inset, ele anda para dentro pelas perpendiculares das duas bordas,
      com correção de canto `(p1 + p2) / (1 + p1·p2)`.
    - As laterais são um quad por aresta da borda, juntos num PolyGroup quando a aresta seguinte segue reta.
    - No Chanfrar, o contorno original afunda a largura pela normal, o que dá o chanfro de 45 graus.
  - O Laço de arestas é um plano (eixo e posição) que corta todo triângulo que atravessa. O ponto em cada aresta é
    compartilhado com o vizinho, então a malha fecha sem fenda.
  - O Espelhar faz a cópia refletida com a ordem dos cantos trocada. Os vértices no plano são soldados, e as faces deitadas
    no plano saem.
  - Os Booleanos usam árvores BSP de polígonos convexos (o CSG clássico do csg.js, em C). B é levado ao espaço de A pela
    inversa das transformações. O resultado vem em leque e é soldado.
    - Pode deixar junções em T (um vértice no meio da aresta vizinha). O volume e a forma ficam certos; a malha só não fica
      "fechada" pelo critério de aresta dupla.
- **Normais na gravação**: são suavizadas entre faces com menos de 40 graus e duras acima disso. A UV2 tem uma célula por
  triângulo, como a do importador.
- **Desfazer**: 32 cópias da `ModelMesh` (Ctrl+Z/Y no modo). O desfazer regrava o asset.
- **Viewport**:
  - Mostra as bordas de todos os PolyGroups (fracas), o grupo sob o mouse (verde) e a seleção (laranja), projetados pelo
    ImDrawList. A lista de arestas só é refeita quando a malha ou a seleção muda.
  - Clique seleciona, Shift soma, Ctrl tira. O clique fora da malha seleciona outro ator (é o segundo ator do booleano).

## Mesh Paint (Shift+4)
- **A sessão**:
  - Pinta o asset da malha (todas as seções).
  - Uma malha sem cores ganha cores brancas, é gravada e o render a lê de novo (`render_mesh_has_colors` avisa quando as
    cores chegaram).
  - Uma forma básica precisa antes do **Criar Asset de Malha**, que grava pela modelagem.
- **O pincel**: raio, força, queda, canais RGBA e Apagar (ou Shift).
  - A cada quadro aplica `1 - (1 - força·peso)^(dt·30)`.
  - **Mistura de Texturas** pinta um canal de 0 a 1, que o Color Attribute do material lê como peso do Mix.
  - **Preencher** aplica na malha inteira.
- **Os vértices**: ficam numa grade espacial CSR (cerca de 16 por célula, até 64 células por lado), e a pincelada visita
  só as células da caixa do pincel. Com escala uniforme a conta é feita no espaço da malha, sem transformar cada vértice.
- **Na GPU**: `render_mesh_colors_write` enfileira só a faixa de vértices que mudou. O `scene_record` envia a fila no
  começo do quadro (`vkCmdUpdateBuffer` em pedaços de 64 KB, com barreiras antes e depois). Uma recarga das malhas
  descarta a fila, porque o arquivo já tem as cores.
- **Desfazer e gravação**: 32 cópias das cores, um passo por traço. Cada traço é gravado no `.rmesh` (v5, com o bloco de
  cores) quando termina.

## Juntar Atores
- **Entrada**: a seleção de atores Static Mesh, sem skins e sem as peças de seção (essas vêm pelo dono).
- **Montagem**:
  - Pega todas as seções de cada ator na LOD 0 e as leva ao mundo: posição, normal pelos cofatores e UV vezes a escala de
    UV do ator. Uma transformação espelhada inverte a ordem dos cantos.
  - Agrupa por material, até 8 seções.
  - Cada grupo é montado por `mesh_build_corners` (soldas e LODs) e gravado por `rmesh_write_sections`. Os materiais vão
    para o arquivo ao lado (`content_mesh_materials_set_disk`).
- **No nível**:
  - O ator novo fica no centro da base da seleção, com o visual do primeiro ator e os slots preenchidos.
  - Os originais são apagados, num passo do desfazer.
  - Os atores sem material ficam com as cores do primeiro (um slot sem material não guarda cor).

## Medidas (Release, build_builder-basic, 26/11/2026)

| Operação | Tempo |
|---|---|
| Extrudar uma caixa | 0,029 ms |
| Extrudar uma grade de 51 200 triângulos | 5,7 ms (meta < 16 ms) |
| Gravar o `.rmesh` | 0,32 ms |
| Booleano de duas caixas | 0,07 a 0,12 ms |
| Extrudar no editor, gravar e o render reler (síncrono, no teste) | 11-12 ms |
| Pincelada de raio de 1 m numa grade de 100 489 vértices | 0,18 a 0,31 ms (meta < 0,5 ms; 0,47 ms antes da grade) |
| Juntar 3 atores (2 232 triângulos) e gravar | 2,9 ms |

O Juntar Atores dos 3 atores fez os draws deles caírem de 3 para 2.

## Testes
- **`model_extrude`** (sem GPU):
  - Os volumes conferidos à mão: extrudar dá 1,5 M cm³, o chanfro 981 333,33 cm³ e o espelho 2 M cm³.
  - Contagens de triângulos e PolyGroups; nenhuma aresta aberta.
  - O laço deixa 8 vértices no plano; apagar faces deixa 8 arestas abertas.
  - Abre um `.rmesh` v1 escrito à mão e grava e relê um v5.
  - A grade de 51 200 triângulos tem que ficar abaixo de 16 ms.
- **`model_bool`** (sem GPU): união, subtração e interseção de caixas sobrepostas, um oco girado de 30 graus, e um B maior
  que A.
- **`mesh_paint`** (sem GPU):
  - Cores pela queda (o verde a 75 cm bate com a conta a ±1).
  - O número de vértices que a pincelada mudou.
  - Desfazer e refazer, o Preencher da Mistura de Texturas, força 0,5 em 3 quadros (223 de 223,1).
  - A gravação e a releitura.
  - A pincelada tem que ficar abaixo de 0,5 ms.
- **`merge_actors`** (GPU, `--validation`):
  - 3 atores viram 1 malha de 2 seções, com os materiais certos nos slots, os mesmos triângulos e as mesmas posições de
    mundo (erro 0), e um draw a menos. O desfazer traz os atores de volta.
  - A segunda parte passa pelos modos: escolhe o topo do cubo, extruda (o render passa a ver o topo a 70 cm), desfaz
    (volta a 50 cm), pinta (as cores chegam à GPU) e desfaz a pintura.

## O que ficou de fora (para depois)
- Pintura por instância (um override no ator, salvo no nível).
- Pesos do tecido e do soft body pintados.
- A queda do pincel na Paisagem.
- Primitivas com parâmetros.
- Ponte e solda de vértices.
- Desdobrar UV.
- Pivô editável.
- Converter o blockout `proto` em malha (dá para fazer hoje pelo Juntar Atores).
- Consertar as junções em T dos booleanos.
- Modelar além da primeira seção.
