id: mcp-ui
kind: howto
title: Controlar a interface pelo MCP | Drive the editor interface through MCP | Controlar la interfaz mediante MCP
keys: mcp, interface, ui_screenshot, ui_find, ui_windows, ui_click, ui_drag, ui_scroll, ui_type, ui_key, ui_menu, ui_window
--- pt
Conecte o cliente em **Ferramentas > Conexão com IA (MCP)** e chame `get_started`. Quando faltar uma ferramenta própria para uma tarefa do editor, a IA pode trabalhar nos menus, painéis e campos pela interface.

- `ui_screenshot` com `items:true` mostra a janela inteira e informa os retângulos dos itens visíveis. Multiplique as coordenadas da imagem pelos fatores de `scale` antes de passá-las para uma ferramenta de entrada.
- `ui_find` procura um rótulo em inglês ou no idioma da interface. Use `window` e o `index` retornado para distinguir itens com o mesmo nome.
- Use `ui_click`, `ui_drag` e `ui_scroll` para o mouse, `ui_type` para texto e `ui_key` para atalhos como `ctrl+s`.
- `ui_menu` percorre caminhos como `["File","Save All"]`. `ui_windows` mostra o foco e os painéis destacados. `ui_window` pode focar, fechar ou encaixar de volta um painel.
- Para operações que abrem um seletor nativo, passe o caminho à ferramenta de projeto, nível ou importação. O usuário controla as preferências da conexão MCP, o acesso total ao disco e o token.
--- en
Connect the client in **Tools > AI Connection (MCP)** and call `get_started`. When a task has no dedicated tool, the AI can operate the editor's menus, panels and fields through the interface.

- Call `ui_screenshot` with `items:true` for the entire editor window and the visible items' rectangles. Multiply picture coordinates by the returned `scale` values before passing them to an input tool.
- Use `ui_find` with an English or displayed label. Use `window` and the returned `index` to distinguish items with the same name.
- Use `ui_click`, `ui_drag` and `ui_scroll` for the mouse, `ui_type` for text and `ui_key` for shortcuts such as `ctrl+s`.
- `ui_menu` follows menu paths such as `["File","Save All"]`. `ui_windows` lists focus and detached panels. `ui_window` can focus, close or dock a panel.
- For actions that open a native file dialog, pass a path to the project, level or import tool. The user controls MCP connection preferences, full disk access and the token.
--- es
Conecta el cliente en **Herramientas > Conexión con IA (MCP)** y usa `get_started`. Si una tarea del editor carece de herramienta específica, la IA puede actuar en los menús, paneles y campos de la interfaz.

- Usa `ui_screenshot` con `items:true` para ver la ventana y los rectángulos de los controles. Multiplica las coordenadas de la imagen por los valores de `scale` para enviar una acción de ratón.
- Busca rótulos con `ui_find`. Usa `window` e `index` si hay duplicados.
- Usa `ui_click`, `ui_drag`, `ui_scroll`, `ui_type` y `ui_key` para interactuar. `ui_menu` recorre rutas de menú. `ui_windows` enumera los paneles y `ui_window` permite enfocarlos, cerrarlos o acoplarlos.
- Para operaciones con un selector nativo, pasa la ruta a la herramienta de proyecto, nivel o importación. El usuario controla la conexión MCP, el acceso completo al disco y el token.
