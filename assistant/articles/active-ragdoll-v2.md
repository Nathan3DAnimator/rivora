id: active-ragdoll-v2
kind: recipe
title: Ragdoll Ativo para criaturas | Active Ragdoll for creatures | Ragdoll Activo para criaturas
keys: ragdoll ativo quadrupede passo de recuperacao, ragdoll ativo v2, quadrupede, active ragdoll quadruped, recovery step, support polygon, poligono de apoio, centro de massa, tripod, tripode, paso de recuperacion, poligono de apoyo, cola, tail muscle
--- pt
Use **Ragdoll Ativo** em Detalhes > Simular Física ou o nó **Set Active Ragdoll**. O personagem precisa de um esqueleto e de um Physics Asset com corpos simulados nas extremidades que sustentam seu peso.

O motor usa pés e patas da pose de referência e os papéis do rig detectado. Durante um empurrão, compara a projeção do centro de massa, prevista pela velocidade, ao polígono formado pelos apoios próximos ao chão. Um deslocamento recuperável faz uma extremidade dar um passo. Um impacto forte pode derrubar a criatura e acionar a recuperação automática.

**Set Muscle Profile** aplica forças por cadeia de apoio, coluna, pescoço e cabeça, membros livres e cauda. Ajuste **Músculo** no corpo do Physics Asset para controlar uma extremidade específica. Use **Ao Perder o Equilíbrio** (**On Lost Balance**) para reagir ao início do tropeço e **Get Balance State** para consultar o estado atual. Configure montagens de levantar adequadas à anatomia, se disponíveis.
--- en
Choose **Active Ragdoll** under Details > Simulate Physics or use **Set Active Ragdoll**. The character needs a skeleton and a Physics Asset with simulated bodies at the ends that support its weight.

The engine uses feet and paws from the reference pose and roles from rig detection. During a push it compares the velocity-predicted center of mass with the polygon of supports near the ground. A recoverable displacement can trigger a step. A strong impact can knock the creature down and trigger automatic get-up.

**Set Muscle Profile** applies strength by support chain, spine, neck and head, free limbs, and tail. Tune **Muscle** on an individual Physics Asset body for finer control. Use **On Lost Balance** to react when a stumble begins and **Get Balance State** to query the current state. Assign get-up montages suited to the creature's anatomy when available.
--- es
Elige **Ragdoll Activo** en Detalles > Simular física o usa **Set Active Ragdoll**. El personaje necesita un esqueleto y un Physics Asset con cuerpos simulados en las extremidades que soportan su peso.

El motor usa los pies y patas de la pose de referencia y las funciones del rig detectado. Durante un empujón compara el centro de masa previsto por la velocidad con el polígono de apoyos próximos al suelo. Un desplazamiento recuperable puede provocar un paso. Un impacto fuerte puede derribar a la criatura y activar la recuperación automática.

**Set Muscle Profile** ajusta la fuerza de las cadenas de apoyo, la columna, el cuello y la cabeza, los miembros libres y la cola. Ajusta **Muscle** en cada cuerpo del Physics Asset para afinar el resultado. Usa **Al Perder el Equilibrio** (**On Lost Balance**) al comenzar el tropiezo y **Get Balance State** para consultar el estado actual. Si tienes montajes para levantarse, elige los adecuados para la anatomía de la criatura.
