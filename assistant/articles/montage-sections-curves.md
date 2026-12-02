id: montage-sections-curves
kind: howto
title: Seções de Montage, curvas, aditivo e Pose Asset | Montage sections, curves, additive and Pose Asset | Secciones de Montage, curvas, aditivo y Pose Asset
keys: secao de montage, montage section, set next section, jump to section, montage jump to section, play montage at section, laco de montage, montage loop, get curve value, curva de animacao, animation curve, aditivo, additive, pose base, base pose, pose asset, rpose, expressao facial, facial expression, seccion de montage
--- pt
**Seções** dividem uma Montage (ataque 1, ataque 2, laço de espera...). No editor de Montage, ao lado de cada seção, escolha o que toca depois dela: a **próxima no tempo**, **uma seção** (ela mesma: um laço) ou **End** (a Montage termina ali).
- **Play Montage at Section**: toca a partir de uma seção. **Montage Jump to Section**: vai para uma seção na hora. **Montage Set Next Section**: troca o que vem depois de uma seção enquanto toca (sair de um laço). **Get Current Montage Section**: em que seção está.
- **Get Curve Value**: lê uma curva das animações que posam o ator (misturada como elas: a da Montage, a da máquina de estados). Crie a curva no editor da animação.
- **Apply Additive** (Anim Graph): escolha a **Animação da Pose Base** e o **Tempo da Pose Base**: o movimento é medido a partir dessa pose (vazio: o primeiro quadro).
- **Pose Asset**: clique com o botão direito numa animação, **Criar > Pose Asset** (quadros dela viram poses com nome). No Anim Graph, o nó **Pose Asset** soma uma pose à entrada pelo **Peso** (uma expressão, a pegada da mão).

```diagram steps
seções na Montage | o próximo de cada uma (laço, End) | Play Montage at Section | Set Next Section ou Jump to Section | Get Curve Value
```
--- en
**Sections** split a Montage (attack 1, attack 2, an idle loop...). In the Montage editor, beside each section, pick what plays after it: **the next in time**, **a section** (itself: a loop) or **End** (the Montage ends there).
- **Play Montage at Section**: plays from a section. **Montage Jump to Section**: goes to a section at once. **Montage Set Next Section**: changes what follows a section while it plays (leaving a loop). **Get Current Montage Section**: which section it is in.
- **Get Curve Value**: reads a curve of the animations posing the actor (blended as they are: the Montage's, the state machine's). Make the curve in the animation's editor.
- **Apply Additive** (Anim Graph): pick the **Base Pose Animation** and **Base Pose Time**: the motion is measured from that pose (empty: the first frame).
- **Pose Asset**: right click an animation, **Create > Pose Asset** (its frames become named poses). In the Anim Graph, the **Pose Asset** node adds a pose on the input by its **Weight** (an expression, a hand's grip).

```diagram steps
sections in the Montage | each one's next (loop, End) | Play Montage at Section | Set Next Section or Jump to Section | Get Curve Value
```
--- es
Las **secciones** dividen un Montage (ataque 1, ataque 2, un bucle de espera...). En el editor de Montage, junto a cada sección, elige lo que se reproduce después: **la siguiente en el tiempo**, **una sección** (ella misma: un bucle) o **End** (el Montage termina ahí).
- **Reproducir Montage en la Sección**: desde una sección. **Montage Saltar a Sección**: va a una sección enseguida. **Montage Definir Siguiente Sección**: cambia lo que sigue a una sección mientras se reproduce (salir de un bucle). **Obtener Sección Actual del Montage**: en qué sección está.
- **Obtener Valor de la Curva**: lee una curva de las animaciones que posan al actor (mezclada como ellas: la del Montage, la de la máquina de estados). Crea la curva en el editor de la animación.
- **Apply Additive** (Anim Graph): elige la **Animación de la Pose Base** y el **Tiempo de la Pose Base**: el movimiento se mide desde esa pose (vacío: el primer fotograma).
- **Pose Asset**: clic derecho en una animación, **Crear > Pose Asset** (sus fotogramas se vuelven poses con nombre). En el Anim Graph, el nodo **Pose Asset** suma una pose a la entrada por su **Peso** (una expresión, el agarre de la mano).

```diagram steps
secciones en el Montage | la siguiente de cada una (bucle, End) | Reproducir Montage en la Sección | Definir Siguiente Sección o Saltar a Sección | Obtener Valor de la Curva
```
