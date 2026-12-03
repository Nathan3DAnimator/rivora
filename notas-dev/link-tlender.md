# Link Rivora <-> Tlender (viewport de link) — protocolo v1

Pedido do usuário (02/12/2026): com os dois programas abertos, um botão **Conectar** em cada um abre uma telinha que mostra,
por modelo, o que é igual e o que é diferente (malha, UV, materiais, texturas, esqueleto, cada animação), e deixa enviar
itens avulsos nos dois sentidos. Fechar o arquivo no Tlender fecha o link; abrir outro e conectar recomeça, e a Rivora diz
se já tem o modelo ou se é o primeiro envio. Pastas organizadas por modelo. Sistema modular.

**Contrato de bytes:** `src/tlink.h` da Rivora. A PARTE 1 (o fio) é copiada pelo Tlender como está (o mesmo arranjo do
`io_rasset.h`, ao contrário): nada nela depende da Rivora. A PARTE 2 é só da Rivora. Este arquivo explica o porquê e o que
cada lado faz. O Tlender é vizinho: a Rivora não altera o Tlender; a sessão do Tlender implementa o lado dela (o contrato
dos campos novos do `.tlend` é dela; aqui só o que o fio precisa).
Revisão 2 (02/12, revisão da sessão do Tlender): max_blob nos dois sentidos, imagem codificada, bloco `link` no `.tlend`
109, blob canônico, limites do que o Tlender recebe, lote = 1 desfazer, pareamento por comparação de números (seção 2).

## 1. O que já existe e foi aproveitado
- **Formato do bloco `link` no `.tlend` 109 (decisão do Tlender, 03/12; fim da cena, antes do `end`):**
  `link <uuid32> <nmodelos> <nitens>` / `lmodel <uuid32> <0 objeto|1 coleção> <nome>` / `litem 1 <id hex16> <nome do objeto>` /
  `linkend`. Só tipo MESH; UV derivado (não gravado). O `tlend_import.c` da Rivora (R3) lê e ignora/usa esse bloco.
- Tlender: `.tlend` é texto ("TLENDER <versão>": o publicado, beta 0.51_b na branch `integracao`, é 108; a main está atrasada em 105; o link sobe para
109, e o leitor da Rivora trata 105–108 como formatos reais antes do bloco `link`; juntar o link na `integracao` depende
do ok do usuário na sessão do Tlender), sem id de arquivo nem de modelo; nenhuma struct (Object, Mesh,
  Material, Action, Armature, imagem) tem id: tudo por **nome** (com `.001`). Exporta `.rasset` v1 e **não importa**
  (`rasset_view` só lê para teste). Servidor MCP em HTTP 127.0.0.1:47823 (uma requisição por vez, sem push, token Bearer
  que é segredo do usuário). `mocap_link.h`: TCP 39640/39641, cabeçalho de **12 bytes**: `"TLMC"` (4 bytes) + u16 tipo +
  u16 0 + u32 tamanho, LE, strings como u32 tamanho + bytes. Não há pipe nomeado nem notificação para fora. Tem SHA-256,
  mas não HMAC, comparação em tempo constante nem aleatório seguro exposto. `app_busy_run` é modal na thread principal;
  o desfazer captura a cena inteira. O export de animação amostra a cena (só a action da camada 0, thread principal).
- Rivora: `rasset_import`/`tlend_import` (tlend_import.h, rodam num worker), `anim_bones.h` (até 65535 ossos, índice
  int32), `re_crypto.h` (SHA-256 por CNG), `platform.h` (threads, `re_replace_file`), servidor MCP próprio (porta 47860),
  recarga de assets (`anim_mesh_reload`, `anim_reload_folder`, recarga de malhas do render).
- **Decisões por isso:** canal novo e próprio (o MCP não serve: uma por vez, sem push, e o token é do usuário); quadro
  binário parecido com o do `TLMC`, mas de 16 bytes (magia `TLNK`, u16 tipo, u16 flags, u32 request, u32 tamanho); no fio
  um só formato de modelo, o **`.rasset` v1 parcial**; texturas como imagem codificada. O `.tlend` não vai no fio.

## 2. Transporte, ameaça e pareamento
- **TCP só em 127.0.0.1**, porta padrão **47871** (configurável). A Rivora escuta, presa ao loopback (nunca 0.0.0.0, nunca
  rede local); o Tlender conecta. Nada vai a serviço externo; nenhuma porta aberta com o link desligado. A Rivora só escuta
  depois do botão **Conectar ao Tlender** (ou de "Esperar o Tlender ao abrir o editor", desligado por padrão). No Tlender,
  **Conectar à Rivora** conecta; opcional "Atender quando a Rivora chamar" (tenta a cada 2 s com arquivo aberto; desligado).
- **Ameaça declarada:** *outro usuário local* (outra conta do Windows, um serviço) **está no escopo**: ele pode ocupar a
  porta 47871 antes da Rivora. No desenho anterior (código de 8 letras digitado e AUTH enviado antes de o servidor se
  provar), quem ocupasse a porta recebia um HMAC do código e o quebrava offline (40 bits = minutos numa GPU), ficando com
  a chave de par. *Um programa do mesmo usuário* fica **fora** do escopo (lê os arquivos e a memória desse usuário de
  qualquer jeito).
- **Decisão (recomendada e adotada): pareamento por comparação de números (como o Bluetooth "comparação numérica" e o
  ZRTP).** Nada de baixa entropia passa no fio, então não há o que quebrar offline; a pessoa só olha dois números de 6
  dígitos e clica "São iguais" nos dois programas — mais simples que digitar código. Alternativas descartadas: código
  maior (chato de digitar e ainda quebrável se curto), PAKE (SPAKE2/CPace exigem aritmética de curva em ponto que nenhum
  dos dois tem; mais código e mais risco que o X25519 + comparação).
  - **Par novo (PAIR_NEW):** HELLO leva o nonce e o **compromisso** `SHA-256("TLNK1-commit" || pub_T || nc)`; CHALLENGE leva
    `pub_R` e o nonce; AUTH revela `pub_T` (a Rivora confere o compromisso). Os dois fazem X25519, derivam
    `h = SHA-256("TLNK1-h" || nc || ns || pub_T || pub_R || shared)` e `K = HMAC(shared, "TLNK1-k" || h)`, e mostram
    `SAS = u32_LE(HMAC(K, "TLNK1-sas")[0..4]) % 1000000` ("482 913"). A pessoa clica "São iguais" em cada lado -> CONFIRM
    (`HMAC(K, "TLNK1-ok-c"/"-s" || h)`), conferido; "São diferentes" ou 60 s -> recusado. Então WELCOME com `pair_id` novo e
    os dois guardam `chave_par = HMAC(K, "TLNK1-pair" || pair_id)`. O compromisso obriga o intermediário a escolher a chave
    antes de ver a do outro: acerto forçado de 1 em 1.000.000 por tentativa (e 5 falhas em 60 s bloqueiam por 60 s).
  - **Par conhecido (PAIR_KEY, chave de 256 bits):** CHALLENGE já traz `server_mac = HMAC(pk, "TLNK1-s" || nc || ns ||
    pair_id)` — **o servidor se prova primeiro**; o Tlender confere e, se errado, fecha sem mandar nada com chave. Depois
    AUTH com `HMAC(pk, "TLNK1-c" || ns || nc || pair_id)` e WELCOME.
- **Chaves de par:** arquivo por usuário cifrado com **DPAPI** (`CryptProtectData`, `CRYPTPROTECT_UI_FORBIDDEN`): Rivora
  `%APPDATA%\RealEngine\tlink_pairs.bin`, Tlender `%APPDATA%\Tlender\tlink_pairs.bin`. Nunca no `userpref.ini` (texto
  puro), nunca em projeto, repositório ou mensagem. "Esquecer pareamentos" apaga nos dois.
- **Cripto de cada lado:** SHA-256, HMAC-SHA256 (RFC 2104), comparação em tempo constante, aleatório do SO
  (`BCryptGenRandom`), X25519 (RFC 7748; uma implementação C pequena de domínio público copiada em cada repositório).
  Teste com os vetores da RFC 4231 (HMAC) e da RFC 7748 §5.2/§6.1 (X25519) nos dois lados, mais um vetor do handshake
  inteiro (nonces e chaves fixos -> h, K, SAS, macs) gerado pelo `tlink_proto` da Rivora e colado no teste do Tlender.
- Recusas: primeiro quadro que não seja um `HELLO` válido (um navegador com "GET /", um scanner) fecha na hora; AUTH fora
  de ordem = PROTO; handshake 10 s; PING a cada 5 s parado; 20 s sem quadro = link morto. Sem MAC por quadro depois do
  handshake (outro usuário não injeta numa conexão TCP de loopback já aberta).
- **Plataformas:** só PC. No Android (Tlender Mobile) o link fica oculto; a Rivora editor é só PC; o fio é só loopback.

## 3. Quadros e mensagens
`TlinkFrame` (16 bytes) + até 1 MiB; mensagem de controle maior continua com `TLINK_FRAME_MORE` (até 16 MiB). Ids: Rivora
pares, Tlender ímpares. Mensagens: `HELLO, CHALLENGE, AUTH, CONFIRM, WELCOME, FILE_OPEN, FILE_CLOSED, LIST_REQ, LIST,
CHANGED, DIFF, PULL, SEND_BEGIN, SEND_DATA, SEND_END, PROGRESS, RESULT, CANCEL, ERROR, PING, PONG, BYE, THUMB`.
- **Limites dos dois lados:** `HELLO.max_blob` (o Tlender lê o blob inteiro na memória) e `CHALLENGE.max_blob` (Rivora).
  Quem envia nunca começa item maior que o limite do receptor (no diff: Incompatível, "grande demais").
- **O que cada um aceita:** `HELLO.accept` (Tlender: ANIMATION, TEXTURE, MATERIAL, UV, MESH; `MESH_NEW_ONLY`) e
  `WELCOME.accept_in`/`offer_out` (Rivora, pelas configurações do dev).
- **Listar:** `LIST_REQ` -> `LIST` (modelos + itens + strings). `CHANGED` (cap) manda só o que mudou e os removidos.
- **Diff:** a Rivora calcula e manda `DIFF`; as duas telinhas mostram o mesmo.
- **Lotes:** um `PULL` (ou um envio de vários itens sem pedido) é um **lote** (`SendBegin.batch`); o último item leva
  `TLINK_SEND_LAST`. O Tlender aplica o lote como **um passo de desfazer** (não um por item).
- **Transferência:** `SEND_BEGIN` (tipo, formato, tamanho, SHA-256 do blob, hash de conteúdo, nome) -> `SEND_DATA` (até
  1 MiB cada) -> `SEND_END` -> `PROGRESS` (até 10/s) e `RESULT` (código, estado, hash de conteúdo do receptor depois de
  aplicar e, se ele criou um item novo em vez de substituir, `new_item_id`/`new_name`). Uma por vez em cada sentido; fila
  de até 64. `CANCEL` (0 = tudo) apaga o parcial. `ERROR` traz o código; cada UI mostra o seu texto TR.

## 4. Identidade (proposta para o Tlender; o formato é decisão dele)
- **`.tlend` 109:** a versão sobe; o Tlender novo abre os antigos; **o antigo não abre o novo** (ele recusa versão maior,
  não ignora linhas). Um **bloco `link` único no fim da cena** (o leitor pula até `end` se não o entender), com: id do
  arquivo (UUID v4), um registro por modelo (UUID v4 + nome do objeto raiz ou da coleção) e um por item (tipo + id u64
  hex + nome). Os ids ficam por nome porque nenhuma struct do Tlender tem id; renomear no Tlender atualiza o bloco.
- **Decisões:** malha compartilhada por vários objetos -> o id da MALHA fica no **objeto** (um item por objeto); id do UV
  **derivado** do id da malha, sem gravar (`tlink_uv_item_id`); arquivo com várias cenas -> **só os modelos da cena
  ativa**; **colar, anexar, importar e duplicar zeram o id** (ganha outro no próximo link); id repetido ao abrir: o segundo
  ganha outro. Ids feitos agora marcam o arquivo como modificado (`ID_NEW`/`UUID_NEW`).
- **Modelo** = objeto raiz (armature ou malha sem pai) com os descendentes e as malhas que a armature deforma, ou uma
  coleção marcada "Modelo do link".
- **Hash de conteúdo canônico** (SHA-256): igual conteúdo = igual hash, **independente do quadro, da seleção e da hora**.
  MALHA/UV/ESQUELETO em **pose de descanso** com a transformação própria (não animada) do objeto (hoje o NODE leva o TRS
  do quadro: o blob canônico não pode). ANIMAÇÃO amostrada no próprio intervalo **numa cena temporária** (uma Action
  avulsa, não só a da camada 0 no quadro atual). TEXTURA: a imagem codificada. MATERIAL: termos PBR + nomes das texturas.
  Calculado fora do quadro, com cache por geração de edição; enquanto calcula, `HASH_PENDING`.
- Rivora: o store do modelo (`.tlink/manifest.rtlink`, versão 1) guarda uuid, id/nome de cada item, o asset e dois hashes
  da última sincronização: `base_src` (do Tlender) e `base_local` (da Rivora, `tlink_local_hash`). O `tlend_import` da
  Rivora passa a abrir o `.tlend` 109 (lê o bloco `link`; um modelo importado por arquivo e depois linkado é reconhecido).

## 5. Comparação (três vias)
| Tlender x base | Rivora x base | Estado |
|---|---|---|
| igual | igual | **Igual** |
| mudou | igual | **Tlender mais novo** (receber) |
| igual | mudou | **Rivora mais nova** (enviar) |
| mudou | mudou | **Conflito** (a pessoa escolhe) |
| existe só no Tlender | | **Só no Tlender** |
| | existe só na Rivora | **Só na Rivora** |
Mais: **Incompatível** (UV com topologia mudada; animação sem metade dos ossos; tipo desligado; grande demais; nome
inválido; travado; **não suportado** pelo receptor) e **Calculando**; **Substituído** (cinza: action antiga do Tlender que
virou `<nome>_rivora`). Asset com edição não salva no editor conta como "Rivora mudou". Veredito do modelo: **Primeiro
envio**, **Já existe em /Content/Tlender/X**, **Parece o mesmo modelo: adotar?**, **Ignorado**.

## 6. Blobs
`RASSET` = `.rasset` v1 **parcial** (`header.flags` bit 0; `axes` 0 e `meters_per_unit` 1 sempre; `source` 1 Tlender /
2 Rivora). `IMAGE` = imagem **codificada** no formato que `ext` declara (png, jpg, tga, exr, hdr): os bytes do arquivo
quando a imagem é um desses; imagem gerada/pintada sem arquivo, DDS ou outro formato sai **codificada em PNG** na hora
(EXR se for float).
| Item | Blocos | Tlender -> Rivora | Rivora -> Tlender |
|---|---|---|---|
| MESH | NODE (descanso), MESH, MATL (só nomes), SKEL (nomes p/ pesos), MRPH | atualiza o asset | só **objeto novo** (`SEND_AS_NEW`): triangulada, 1 UV, 4 ossos/vértice |
| UV | layout do MESH (`SEND_UV_ONLY`) | troca só as UVs (mesma topologia) | pelo mapa `source` |
| MATERIAL | MATL (1), TEXR (referências), `TLND` opcional | refaz o `.rmat` | termos PBR (`RMAT_APPROXIMATED`) |
| TEXTURE | IMAGE | atualiza a imagem | atualiza a imagem |
| SKELETON | NODE, SKEL | atualiza o `.rskm` | **não suportado** |
| ANIMATION | NODE, SKEL (nomes), ANIM (1), MRPH (nomes), MWGT | atualiza o `.ranim` | chaves assadas numa action **nova `<nome>_rivora`** (nunca substitui) |
Contagens e índices de osso são u32 no fio; o limite real é o da pele (u16: 65535 ossos), com erro claro. O Tlender
precisa de um **importador de `.rasset` parcial** (o formato continua o `.rasset`).

## 7. Importação na Rivora (pastas e atualização)
```
Content/Tlender/<Modelo>/
  Mesh/        .rmesh / .rskm (geometria, UVs, pele, esqueleto, morphs)
  Materials/   .rmat
  Textures/    imagens
  Animations/  .ranim (uma por action)
  Rig/         o que a pessoa deriva do esqueleto (IK Rig, Physics Asset, Retargeter, Pose Asset) — o link nunca grava nem apaga aqui
  .tlink/      manifest.rtlink, incoming/, outgoing/, backup/<aaaammdd-hhmmss>/
```
- UV e esqueleto vivem no asset de `Mesh/` (sem pasta `UV/`, que ficaria vazia).
- Nomes: regras do dev, caracteres proibidos -> `_`, nomes reservados do Windows com `_`, até 64 bytes, vazio -> "Model";
  pasta repetida -> `<Nome>_2`. A pasta é achada pelo **uuid**.
- **Atualizar sem perder nada:** mesmo caminho (referências continuam valendo); animação mantém notifies, curvas e sync
  markers (`keep_notifies`); malha mantém sockets e materiais por slot (`keep_sockets`); osso sumido -> aviso com o
  Retargeter/IK Rig que o usa; material editado nunca é trocado sem escolha; Material Instances continuam no `.rmat`.
- **Backup:** o arquivo antigo é movido para `.tlink/backup/<carimbo>/` (últimos 5; ajustável; 0 desliga).
- **Conflito:** Perguntar (padrão) | Manter o da Rivora | Usar o do Tlender | Manter os dois (`<nome>_tlender`) | Sempre o da Rivora.
- Duas fases: o worker grava `<arquivo>.tlink-new`, faz o FlushFileBuffers e **copia** o antigo para o backup; o thread
  principal só faz um rename atomico por arquivo, sem write-through, e avisa o editor para recarregar (um rename por
  quadro: ~0,3-0,6 ms na maquina de desenvolvimento, o custo do proprio NTFS; antes ate 14 ms).

### Envio Rivora -> Tlender (R4, `tlink_export.c`)
- Blob só dos arquivos (asset, store e blobs guardados em `.tlink/source/`): canonico. Nomes de osso e de textura/material
  voltam aos do Tlender. Animacao: só trilhas de osso (bone keys assadas); notifies e curvas de morph nao vao (avisado).
- MALHA: sempre objeto novo, com mapa `source` (solda por posicao); o blob enviado vira o guardado do id novo. Morphs,
  partes rigidas e sockets nao vao. Uma malha alterada (`RV_NEWER`) continua Incompativel (MESH_NEW_ONLY): vai por PULL ou
  quando só a Rivora a tem.
- UV: precisa do blob guardado e dos mesmos triangulos; vertice movido = outra topologia (recusado com o motivo).
- Material: termos do Principled + referencias (o resto: `RMAT_APPROXIMATED`); instancia/funcao e UDIM nao vao. Textura:
  o arquivo; outro formato legivel vira PNG. Limites do Tlender (max_blob, 128 slots, 4 M vertices) conferidos antes.

## 8. Ciclo de vida
Desligado -> Esperando -> Pareando (só no par novo: os 6 dígitos) -> Conectado (FILE_OPEN, DIFF) -> Transferindo.
- O Tlender não tem "Fechar arquivo": manda `FILE_CLOSED` + `BYE(FILE_CLOSED)` em **Novo, Abrir, Reverter e Sair**. A Rivora
  cancela as transferências, apaga parciais e volta a Esperando.
- Outro arquivo: Conectar de novo -> handshake novo (chave de par, sem números) -> `FILE_OPEN` -> vereditos.
- Desconectar: `BYE(USER)`. Link morto: "Conexão perdida" nos dois.

## 9. Limites e validações
Quadro <= 1 MiB; controle <= 16 MiB; blob <= o `max_blob` do receptor (Rivora: 1 GiB padrão, até 4 GiB); <= 4096 modelos
e 262144 itens; nome <= 255 bytes UTF-8 sem controle; fila <= 64; textura <= 16384 px. Toda gravação passa por
`tlink_path_inside`. Blob conferido inteiro antes de usar. **Nada é executado** (drivers, expressões, scripts, Python
ignorados; `TLND` só como dados).

## 10. Modular (o dev escolhe)
Tipos aceitos em cada sentido; atualização automática por tipo (padrão manual; nunca em conflito); conflito padrão;
backups; regras de nome ("mixamorig:" -> ""); mapeamento manual item <-> asset; porta; esperar o Tlender ao abrir; colocar
no nível no primeiro envio; manter notifies/sockets. Rivora: `TlinkSettings` nas preferências do projeto.

## 11. Custo e threads (nunca travar o quadro)
- Rivora: thread de rede (blob direto para `.tlink/incoming/<id>.part`), worker de prioridade baixa (hash, diff, conversão,
  export, poda), thread principal só com `tlink_frame` (<= 0,2 ms; até 32 eventos e 8 renomeações por quadro; **sem
  malloc/free no quadro**).
- Rivora: os arquivos das linhas são vigiados no worker (tamanho + data a cada 0,5 s; `.rskm` com os `.rmesh` das skins;
  data recente, de menos de 2 s: confere os bytes depois). Mudou (pelo editor ou por fora) e parou de mudar: diff e
  `DIFF` de novo, sem o Tlender pedir (o "Atualizar" dele só manda `LIST` se o lado dele mudou).
- Tlender: rede numa thread própria (como o servidor MCP); **nada pelo `app_busy_run`** (modal); extração/aplicação na
  thread principal por `app_defer`/tasks em pedaços; amostrar a animação numa cena temporária; hash e codificação de PNG
  fora do quadro; um desfazer por lote.

## 12. A telinha (os dois lados)
- **Rivora:** botão **Conectar ao Tlender** na barra (cor pelo estado; tooltip) e **Janela > Link com o Tlender**. Topo:
  estado, arquivo, projeto, Desconectar. Pareando: os 6 dígitos grandes, "Confira se o Tlender mostra o mesmo número",
  [São iguais] [São diferentes], tempo restante, quem já confirmou. Esquerda: modelos (miniatura Tlender x Rivora,
  veredito, Adotar/Novo/Ignorar). Direita: itens por grupo, colunas [x] | Nome | Tlender | Rivora | Estado | Ação,
  filtro "Só diferentes". Rodapé: Receber/Enviar selecionados, Receber tudo o que mudou, progresso, Cancelar, engrenagem.
- **Tlender:** **Arquivo > Conectar à Rivora** (e um botão no cabeçalho), os mesmos 6 dígitos com [São iguais]/[São
  diferentes], a lista vinda do `DIFF`, Enviar/Receber, progresso, Desconectar, "Atender quando a Rivora chamar",
  "Esquecer pareamentos". Oculto no Android.

Textos (TR: chave em inglês; pt / es):
| en | pt | es |
|---|---|---|
| Connect to the Tlender | Conectar ao Tlender | Conectar a Tlender |
| Connect to the Rivora | Conectar à Rivora | Conectar a Rivora |
| Tlender Link | Link com o Tlender | Enlace con Tlender |
| Waiting for the Tlender | Esperando o Tlender | Esperando a Tlender |
| Check that the Tlender shows the same number | Confira se o Tlender mostra o mesmo número | Comprueba que Tlender muestra el mismo número |
| They match / They differ | São iguais / São diferentes | Coinciden / No coinciden |
| Waiting for the other side to confirm | Esperando o outro lado confirmar | Esperando la confirmación del otro lado |
| Connected: %s | Conectado: %s | Conectado: %s |
| The file was closed in the Tlender | O arquivo foi fechado no Tlender | El archivo se cerró en Tlender |
| Connection lost | Conexão perdida | Conexión perdida |
| Pairing refused | Pareamento recusado | Emparejamiento rechazado |
| Too many tries: wait a minute | Tentativas demais: espere um minuto | Demasiados intentos: espera un minuto |
| First send | Primeiro envio | Primer envío |
| Already in %s | Já existe em %s | Ya existe en %s |
| Same model? Adopt the folder | É o mesmo modelo? Adotar a pasta | ¿Es el mismo modelo? Adoptar la carpeta |
| Same / Different / Only in the Tlender / Only in the Rivora | Igual / Diferente / Só no Tlender / Só na Rivora | Igual / Diferente / Solo en Tlender / Solo en Rivora |
| Tlender is newer / Rivora is newer / Conflict / Incompatible / Superseded | Tlender mais novo / Rivora mais nova / Conflito / Incompatível / Substituído | Tlender más nuevo / Rivora más nueva / Conflicto / Incompatible / Sustituido |
| Receive / Send / Resolve / Cancel / Disconnect | Receber / Enviar / Resolver / Cancelar / Desconectar | Recibir / Enviar / Resolver / Cancelar / Desconectar |
| Receive everything that changed | Receber tudo o que mudou | Recibir todo lo que cambió |
| Keep mine / Use the Tlender's / Keep both / Always keep mine | Manter o meu / Usar o do Tlender / Manter os dois / Sempre o meu | Mantener el mío / Usar el de Tlender / Mantener ambos / Siempre el mío |
| The mesh changed: send the Mesh first | A malha mudou: envie a Malha primeiro | La malla cambió: envía la Malla primero |
| Too big for the other side | Grande demais para o outro lado | Demasiado grande para el otro lado |
| The Tlender does not take this | O Tlender não recebe isto | Tlender no acepta esto |
| %u bones not found: tracks left out | %u ossos não encontrados: trilhas descartadas | %u huesos no encontrados: pistas descartadas |
| The port %u is in use by another program | A porta %u está em uso por outro programa | El puerto %u está en uso por otro programa |
| Forget pairings | Esquecer pareamentos | Olvidar emparejamientos |
Todo controle novo com tooltip; artigo do Assistente (pt/en) + `coverage.txt` no mesmo trabalho.

## 13. Testes (Rivora: `--tlink-test`, ctest `tlink`; sem GPU nem janela)
Simulador do Tlender (`tlink_sim.c`) numa thread contra o listener real numa porta livre, projeto e arquivo de pares
temporários; servidor falso (`tlink_sim_fake_server`) para os casos do lado cliente.
1. Cripto: vetores RFC 4231 (HMAC) e RFC 7748 (X25519); vetor do handshake fixo (h, K, SAS, macs) — o mesmo vai ao Tlender.
2. Par novo: os dois SAS iguais; CONFIRM dos dois -> chave guardada (arquivo DPAPI, não legível em texto); reconexão sem números.
3. Par novo recusado: "São diferentes"; 60 s sem confirmar; compromisso que não bate com o `pub_T`; ponto de ordem baixa.
4. **AUTH antes do servidor:** AUTH enviado antes do CHALLENGE = PROTO; com o servidor falso, `server_mac` errado -> o
   cliente fecha **sem mandar AUTH**; servidor falso no par novo -> os SAS dos dois lados diferem.
5. Chave de par errada recusada; 10 falhas -> `AUTH_LOCKED`. "GET / HTTP/1.1" fechado sem resposta; só 127.0.0.1.
6. Modelo novo -> `MODEL_NEW`, primeiro envio cria as pastas + store. Reabrir com o mesmo uuid -> `KNOWN`, tudo `SAME`;
   sem uuid e mesmo nome -> `ADOPT_ASK`.
7. **`.tlend` 109:** fixture com o bloco `link` abre no `tlend_import`; o modelo importado é reconhecido no link (`KNOWN`).
8. Animação T->R: `.ranim` válido, trilhas por nome, osso a mais descartado e contado; `Rig/` intocado; notifies mantidos.
9. Textura: backup em `.tlink/backup`, mesmo caminho, material continua apontando; imagem gerada chega como PNG.
10. Conflito: sem escolha nada é gravado; `KEEP_BOTH` grava `_tlender`. UV com topologia mudada -> `INCOMPATIBLE`.
11. R->T: animação exportada; o simulador lê o `.rasset` parcial e responde `RESULT` com `new_name = Walk_rivora` -> o
    store segue o item novo e marca o antigo `SUPERSEDED`. Esqueleto R->T aparece `NOT_SUPPORTED`; malha só `SEND_AS_NEW`.
12. **Blob canônico:** exportar o mesmo asset com o tempo de prévia/seleção diferentes dá o mesmo `blob_hash` (do lado do
    Tlender: o mesmo com o playhead em outro quadro).
13. **max_blob:** o simulador anuncia 1 MiB no HELLO -> a Rivora não começa item maior (diff `TOO_BIG`); blob acima do
    limite da Rivora recusado.
14. Lote: um PULL de 3 itens chega com `batch` igual e `SEND_LAST` só no último.
15. Fechar (`FILE_CLOSED`) no meio de uma transferência: cancela, apaga o `.part`, volta a Esperando; outro arquivo +
    conectar = handshake novo.
16. Validações: nome `..\x` e `CON`; `blob_hash` errado; `.rasset` danificado; magia de imagem errada; rig de 2000 ossos.
17. Custo: `tlink_frame` <= 0,2 ms (máximo) numa transferência de 200 MB; nenhum malloc no quadro.
Tlender: teste próprio com um simulador da Rivora (vetores de cripto, servidor se prova primeiro, hash canônico com
playhead diferente, `.tlend` 109 abre e o 105 também (versão atual do Tlender), aplicar lote = 1 desfazer, `FILE_CLOSED` em Novo/Abrir/Reverter/Sair).
Ponta a ponta manual com os dois abertos no fim (combinar a janela de GPU).

## 14. Etapas e ordem
| # | Rivora | Tlender |
|---|---|---|
| 1 | R1 `tlink_proto.c` + `tlink_crypto.c` (HMAC, X25519, aleatório, views, `tlink_state_of`, nomes/caminhos) + vetores | **T0** cripto: HMAC, tempo constante, aleatório do SO, X25519, DPAPI + os mesmos vetores |
| 2 | R2 `tlink_net.c`: listener, handshake, pares (DPAPI), PING/BYE + `tlink_sim` (casos 1–5) | T1 `.tlend` 109 com o bloco `link` e a definição de modelo |
| 3 | R3 `tlink_store.c` + `tlink_apply.c` + leitura do `.tlend` 109 no `tlend_import` (casos 6–10, 13–17) | T2a refatorar o export de animação (Action avulsa em cena temporária, fora da camada 0) |
| 4 | R4 `tlink_export.c` (casos 11–12) | T2b blobs canônicos por item (descanso) + hash em cache |
| 5 | R5 `tlink_ui.c` + botão/menu (editor.c/main.c por último), prefs, TR, Assistente, esta nota | T3 cliente do link (depois do T0): thread, quadros, par novo/conhecido, `FILE_CLOSED` |
| 6 | build-oracle + foto; ponta a ponta | T4a importador `.rasset` parcial: animação (`_rivora`) e textura · T4b material e UV · T4c malha nova |
| 7 | | T5 telinha do Tlender |
O R1/T0 travam bytes e vetores; T1/T2 correm em paralelo com R2/R3. Interoperação primeiro no handshake (R2+T3), depois os
blobs (R3+T2b, R4+T4a); telinhas por último.

## 15. R5: a telinha da Rivora (feita)
- `tlink_ui.c` (+ `tlink_ui.h`, interno): botao da barra (cor pelo estado, tooltip), Janela > Link com o Tlender, pagina
  em Preferencias do Editor, o lado do editor no `TlinkHost` (recarga de materiais/malhas, `asset_dirty` pelos nomes dos
  documentos nao salvos, colocar no nivel). O link nasce no primeiro Conectar e termina ao trocar de projeto ou sair.
  Preferencias `tlink_*` no `editor.ini` (por usuario). Oculto fora do Windows.
- `tlink.c`: `auto_out` ligado (uma vez por conteudo) e malha alterada enviavel como objeto novo por `tlink_request`.
- Teste `tlink_ui` (`--tlink-ui-test <pasta>`, GPU): pareamento, lista, conflito, envio, ajustes e fechar, com fotos.
- Recarga do que ja esta na memoria (2026-12-02): `.ranim` por `anim_seq_reload` (no lugar: refaz mapas, root paths, bancos
  de Motion Matching, caches de retarget); textura por `mat_source_reload` (descarta os pixels, refaz os bakes, nao rele o
  `.rmat`); malhas da pasta do modelo, menos as com edicao nao salva. Edicao nao salva (`AnimSeq.dirty`, `SkelMesh.dirty`
  ou documento aberto) recusa o recebimento E o commit (`commit_unsaved`, antes de cada rename): so "Usar o do Tlender"
  dado com a edicao ja existente a descarta. Teste: `tlink_ui`, casos 10-12.
- Janela minimizada (2026-12-02): o laco principal usa `glfwWaitEventsTimeout` (0,05 s com o link ligado, 0,5 s sem) e
  chama `tlink_frame` (arquivos gravados, manifesto, RESULT); a recarga no editor e a colocacao no nivel esperam o
  primeiro quadro (`tlink_ui.c`, `apply_later`). O vigia de travamento recebe heartbeat. Teste: `tlink_ui`, casos 13 e 16
  (`REALENGINE_WATCHDOG=3`).
- Ficou de fora: miniaturas; mapeamento manual item <-> asset (so regras de nome); multidao (crowd) ja assada.
