id: voice-chat
kind: howto
title: Chat de voz no multiplayer | Voice chat in multiplayer | Chat de voz en multijugador
keys: chat de voz, voice chat, voz, voice, microfone, microphone, falar, talk, push to talk, apertar para falar, ptt, mutar jogador, mute player, mudo, voz posicional, positional voice, proximity chat, voip, banda, bandwidth, delta, compressao delta, delta compression, bytes por segundo
--- pt
```diagram steps
Numa sessão: Set Voice Chat Enabled (verdadeiro) | Push To Talk: Set Talking enquanto a tecla está segurada | Os outros ouvem na posição do seu pawn | Mute Player cala alguém só para você
```
## Ligar a voz
- **Set Voice Chat Enabled** liga a voz deste jogador. Numa sessão, o microfone padrão de comunicação do Windows abre. A voz começa desligada: nenhum microfone abre sozinho.
- **Set Push To Talk** escolhe o modo:
  - **Ligado**: a voz só sai enquanto **Set Talking** está verdadeiro. Ligue numa tecla: Pressed define verdadeiro, Released falso.
  - **Desligado**: microfone aberto. Ele manda quando ouve uma voz (acima de cerca de -45 dB) e segue aberto mais 0,3 s.
- **Mute Player** cala a voz de um jogador só para você. **Is Player Talking** diz se alguém fala agora e o volume (para um ícone ou medidor).

## Como soa
- A voz de cada jogador toca **no pawn dele**, pelo mixer da engine: some com a distância e vem da direção certa. Um jogador sem pawn é ouvido sem posição.
- Ela viaja num canal próprio, não confiável e sequenciado: um pedaço atrasado é descartado em vez de travar a conversa. Um buffer pequeno, de 60 ms, cobre a variação da rede.
- O codec é IMA ADPCM, 16 kHz, cerca de 65 kbps enquanto se fala; em silêncio, nada é enviado. O servidor repassa a voz de cada cliente aos outros.

## Menos banda nos estados replicados
- Os estados dos atores (posição, giro, velocidade) vão como **diferença do último estado que o cliente confirmou**: só os campos que mudaram, em poucos bytes. No teste com 64 atores e 10 % de perda, isso dá cerca de 49 % menos bytes por segundo, com o resultado exato do outro lado.
--- en
```diagram steps
In a session: Set Voice Chat Enabled (true) | Push To Talk: Set Talking while the key is held | The others hear it at your pawn | Mute Player silences someone for you only
```
## Turning the voice on
- **Set Voice Chat Enabled** turns this player's voice on. In a session, Windows' default communications microphone opens. The voice starts off: no microphone opens by itself.
- **Set Push To Talk** picks the mode:
  - **On**: the voice goes out only while **Set Talking** is true. Wire it to a key: Pressed sets true, Released false.
  - **Off**: an open mic. It sends when it hears a voice (over about -45 dB) and stays open 0.3 s more.
- **Mute Player** silences a player's voice for you only. **Is Player Talking** says whether someone is talking now and how loud (for an icon or a meter).

## How it sounds
- Each player's voice plays **at their pawn**, through the engine's mixer: it fades with distance and comes from the right side. A player without a pawn is heard without a position.
- It travels on its own channel, unreliable and sequenced: a late piece is dropped instead of stalling the talk. A small 60 ms buffer covers the network's jitter.
- The codec is IMA ADPCM, 16 kHz, about 65 kbps while talking; in silence nothing is sent. The server passes each client's voice on to the others.

## Less bandwidth for the replicated states
- The actors' states (position, turn, velocity) go as the **difference from the last state the client confirmed**: only the fields that changed, in a few bytes. In the test with 64 actors and 10% loss, that comes to about 49% fewer bytes a second, exact on the other side.
--- es
```diagram steps
En una sesión: Set Voice Chat Enabled (verdadero) | Push To Talk: Set Talking mientras la tecla está pulsada | Los demás lo oyen en tu pawn | Mute Player silencia a alguien solo para ti
```
## Activar la voz
- **Set Voice Chat Enabled** activa la voz de este jugador. En una sesión, se abre el micrófono de comunicaciones predeterminado de Windows. La voz empieza desactivada: ningún micrófono se abre solo.
- **Set Push To Talk** elige el modo:
  - **Activado**: la voz solo sale mientras **Set Talking** es verdadero. Conéctalo a una tecla: Pressed pone verdadero, Released falso.
  - **Desactivado**: micrófono abierto. Envía cuando oye una voz (por encima de unos -45 dB) y sigue abierto 0,3 s más.
- **Mute Player** silencia la voz de un jugador solo para ti. **Is Player Talking** dice si alguien habla ahora y su volumen (para un icono o un medidor).

## Cómo suena
- La voz de cada jugador suena **en su pawn**, por el mezclador del motor: se apaga con la distancia y viene del lado correcto. Un jugador sin pawn se oye sin posición.
- Viaja en un canal propio, no confiable y secuenciado: un trozo atrasado se descarta en vez de trabar la charla. Un búfer pequeño, de 60 ms, cubre la variación de la red.
- El códec es IMA ADPCM, 16 kHz, unos 65 kbps mientras se habla; en silencio no se envía nada. El servidor pasa la voz de cada cliente a los demás.

## Menos ancho de banda en los estados replicados
- Los estados de los actores (posición, giro, velocidad) van como **diferencia del último estado que el cliente confirmó**: solo los campos que cambiaron, en pocos bytes. En la prueba con 64 actores y 10 % de pérdida, eso da cerca de un 49 % menos de bytes por segundo, exacto del otro lado.
