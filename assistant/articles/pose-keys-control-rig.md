id: pose-keys-control-rig
kind: howto
title: Editar a pose: chaves de osso e Control Rig | Editing the pose: bone keys and Control Rig | Editar la pose: claves de hueso y Control Rig
keys: chave de osso, bone key, key bone, editar pose, edit pose, gizmo de osso, bone gizmo, auto key, assar chaves, bake keys, control rig, rig de controle, controle fk, fk control, controle ik, ik control, gravar na sequencia, record to sequence, ajustar animacao, tweak animation, rcrig, editar animacion
--- pt
No editor de animação (duplo clique numa sequência) dá para mexer na pose sem sair da engine:
- **Chave de osso**: clique num osso na viewport; aparecem **três anéis** (os eixos dele). Arraste um anel no tempo que quiser: o osso gira e uma chave é gravada ali (Auto Key). Na seção **Pose** dos Detalhes: a **Rotação da Chave** em graus, **Key**, a lista de chaves do osso (clique vai ao tempo, x remove).
- As chaves são uma camada por cima do clipe: entre duas chaves a rotação mistura suave. **Assar Chaves** coloca a camada nos quadros da animação.
- **Control Rig** (seção dos Detalhes): **Adicionar Controle FK** gira o osso selecionado; **Adicionar Controle IK** cria um alvo que o osso (com o pai e o avô: uma mão, um pé) alcança. Arraste o círculo laranja na viewport e use **Key** para gravar no tempo.
- **Gravar na Sequência**: cria uma sequência nova (`<nome>_Rig`) com o rig aplicado quadro a quadro. **Salvar Control Rig** grava o `CR_<malha>.rcrig` ao lado da Skeletal Mesh.

```diagram steps
abra a sequência | selecione o osso | arraste um anel (Auto Key) | ou adicione um controle FK/IK | Assar Chaves ou Gravar na Sequência
```
--- en
In the animation editor (double click a sequence) you can change the pose without leaving the engine:
- **Bone key**: click a bone in the viewport; **three rings** show (its axes). Drag a ring at any time: the bone turns and a key is set there (Auto Key). In the Details' **Pose** section: the **Key Rotation** in degrees, **Key**, the bone's keys (a click goes to its time, x removes it).
- The keys are a layer over the clip: between two keys the turn blends smoothly. **Bake Keys** puts the layer into the animation's frames.
- **Control Rig** (a Details section): **Add FK Control** turns the selected bone; **Add IK Control** makes a target the bone (with its parent and grandparent: a hand, a foot) reaches. Drag the orange circle in the viewport and use **Key** to key it in time.
- **Record to Sequence**: makes a new sequence (`<name>_Rig`) with the rig applied frame by frame. **Save Control Rig** writes `CR_<mesh>.rcrig` beside the Skeletal Mesh.

```diagram steps
open the sequence | select the bone | drag a ring (Auto Key) | or add an FK/IK control | Bake Keys or Record to Sequence
```
--- es
En el editor de animación (doble clic en una secuencia) puedes cambiar la pose sin salir del motor:
- **Clave de hueso**: haz clic en un hueso del viewport; aparecen **tres anillos** (sus ejes). Arrastra un anillo en el tiempo que quieras: el hueso gira y se pone una clave ahí (Auto Key). En la sección **Pose** de los Detalles: la **Rotación de la Clave** en grados, **Key**, las claves del hueso (un clic va a su tiempo, x la quita).
- Las claves son una capa sobre el clip: entre dos claves el giro se mezcla suave. **Hornear Claves** pone la capa en los fotogramas de la animación.
- **Control Rig** (una sección de los Detalles): **Añadir Control FK** gira el hueso seleccionado; **Añadir Control IK** crea un objetivo que el hueso (con su padre y su abuelo: una mano, un pie) alcanza. Arrastra el círculo naranja en el viewport y usa **Key** para ponerle clave.
- **Grabar en Secuencia**: crea una secuencia nueva (`<nombre>_Rig`) con el rig aplicado fotograma a fotograma. **Guardar Control Rig** guarda `CR_<malla>.rcrig` junto a la Skeletal Mesh.

```diagram steps
abre la secuencia | selecciona el hueso | arrastra un anillo (Auto Key) | o añade un control FK/IK | Hornear Claves o Grabar en Secuencia
```
