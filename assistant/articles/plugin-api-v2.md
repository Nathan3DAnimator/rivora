id: plugin-api-v2
kind: howto
title: API de plugin v2: textos, atores, eventos, componentes, Content e save | Plugin API v2: strings, actors, events, components, Content and saves | API de plugin v2: textos, actores, eventos, componentes, Content y guardado
keys: plugin, plugins, api de plugin, plugin api, plugin_api.h, dll, re_plugin_init, add_event, fire_event, add_component, component_get, component_set, set_string, re_value_string, re_value_actor, add_save_chunk, content_path, plugin v2, pluginv2example, evento de plugin, plugin event, componente de plugin, plugin component, nodo de plugin
--- pt
```diagram steps
plugin.json + DLL em Plugins/<Nome> | re_plugin_init: nós, eventos, componentes | Detalhes > Adicionar: o componente | Grafo: Evento do plugin
```
## O que a versão 2 acrescenta
Um plugin (`plugin_api.h`, confira `api->version >= 2`) agora pode:
- **Pinos de texto e de ator**: `string`, `name`, `actor`, `object` (o caminho de um asset). Leia com `re_value_string` e `re_value_actor`; escreva um texto de saída com `api->set_string`.
- **Eventos**: `add_event` cria um nó **Evento** na paleta do Grafo; `fire_event` roda esse evento num ator (ou em todos os Blueprints) com os valores do plugin.
- **Componentes**: `add_component(..., "float:Speed=90,bool:On=1,string:Label,actor:Target")`. O componente aparece em **Detalhes > Adicionar**, os campos são editados nos Detalhes e vão junto com o nível, o Play, o Desfazer e o Ctrl+D. O plugin lê e escreve com `component_get` e `component_set` e lista os atores com `component_actors`.
- **Atores**: `actor_name`, `actor_location`, `actor_set_location`, `actor_has_tag`.
- **Content próprio**: a pasta `Content` do plugin aparece como **/Content/Plugins/<Nome>**.
- **Save**: `add_save_chunk` grava um bloco do plugin nos saves de progresso.

O exemplo **PluginV2Example** (Editar > Plugins) mostra tudo isso: Greet, Actor Label, o componente Example Spinner e o evento On Example Pulse.
--- en
```diagram steps
plugin.json + DLL in Plugins/<Name> | re_plugin_init: nodes, events, components | Details > Add: the component | Graph: the plugin's Event
```
## What version 2 adds
A plugin (`plugin_api.h`, check `api->version >= 2`) can now have:
- **String and actor pins**: `string`, `name`, `actor`, `object` (an asset's path). Read them with `re_value_string` and `re_value_actor`; write a string output with `api->set_string`.
- **Events**: `add_event` makes an **Event** node in the Graph's palette; `fire_event` runs it on one actor (or on every Blueprint) with the plugin's values.
- **Components**: `add_component(..., "float:Speed=90,bool:On=1,string:Label,actor:Target")`. It shows in **Details > Add**, its fields are edited in the Details and go with the level, Play, Undo and Ctrl+D. The plugin reads and writes them with `component_get` and `component_set` and lists the actors with `component_actors`.
- **Actors**: `actor_name`, `actor_location`, `actor_set_location`, `actor_has_tag`.
- **Its own Content**: the plugin's `Content` folder shows as **/Content/Plugins/<Name>**.
- **Saves**: `add_save_chunk` writes a block of the plugin's into the progress saves.

The example **PluginV2Example** (Edit > Plugins) shows all of it: Greet, Actor Label, the Example Spinner component and the On Example Pulse event.
--- es
```diagram steps
plugin.json + DLL en Plugins/<Nombre> | re_plugin_init: nodos, eventos, componentes | Detalles > Añadir: el componente | Grafo: el Evento del plugin
```
## Qué añade la versión 2
Un plugin (`plugin_api.h`, comprueba `api->version >= 2`) ahora puede tener:
- **Pines de texto y de actor**: `string`, `name`, `actor`, `object` (la ruta de un asset). Léelos con `re_value_string` y `re_value_actor`; escribe un texto de salida con `api->set_string`.
- **Eventos**: `add_event` crea un nodo **Evento** en la paleta del Grafo; `fire_event` lo ejecuta en un actor (o en todos los Blueprints) con los valores del plugin.
- **Componentes**: `add_component(..., "float:Speed=90,bool:On=1,string:Label,actor:Target")`. Aparece en **Detalles > Añadir**, sus campos se editan en los Detalles y van con el nivel, el Play, Deshacer y Ctrl+D. El plugin los lee y escribe con `component_get` y `component_set` y lista los actores con `component_actors`.
- **Actores**: `actor_name`, `actor_location`, `actor_set_location`, `actor_has_tag`.
- **Su propio Content**: la carpeta `Content` del plugin aparece como **/Content/Plugins/<Nombre>**.
- **Guardado**: `add_save_chunk` escribe un bloque del plugin en los guardados de progreso.

El ejemplo **PluginV2Example** (Editar > Plugins) lo muestra todo: Greet, Actor Label, el componente Example Spinner y el evento On Example Pulse.
