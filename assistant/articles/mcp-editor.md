id: mcp-editor
kind: howto
title: Gerenciar assets e projetos pelo MCP | Manage assets and projects through MCP | Gestionar recursos y proyectos mediante MCP
keys: mcp, asset_import, asset_reimport, asset_create, asset_info, asset_move, asset_delete, asset_open, save_all, project, package, editor_command
--- pt
Use **Ferramentas > Conexão com IA (MCP)** para conectar seu cliente. No MCP, chame `tool_help` com o nome da ferramenta para ver seus argumentos e exemplos.

- `asset_import` recebe arquivos ou pastas e um destino em `/Content`. Use `asset_reimport` para ler a origem registrada. Cada origem precisa estar no escopo mostrado por `file_access`.
- `asset_create` com `list:true` mostra os tipos e as operações a partir de outro asset. Use `asset_info` para consultar a origem, as dependências e os referenciadores.
- `asset_move` move ou renomeia o asset com seus arquivos auxiliares. Revise os referenciadores retornados. `asset_delete` exige `force:true` quando há referências. Os itens excluídos podem ser recuperados com `trash` e os IDs retornados.
- `asset_open` abre o editor do asset. `level` cria, abre e salva níveis. Dê um caminho ao nível antes de usar `save_all`.
- `project` consulta e salva configurações, cria e abre projetos. Salve as alterações antes de trocar de projeto ou confirme o descarte com `discard_changes:true`.
- `package` inicia um empacotamento para Windows, Android ou Quest. Consulte `action:"status"` para acompanhar. Android e Quest exigem que o usuário já tenha configurado a assinatura.
- `editor_command` com `list:true` mostra os comandos do editor e seus argumentos.
--- en
Connect your client in **Tools > AI Connection (MCP)**. Call `tool_help` with a tool's name to see its arguments and examples.

- `asset_import` takes files or folders and a destination under `/Content`. Use `asset_reimport` to read the recorded source. Each source must be within the scope shown by `file_access`.
- Call `asset_create` with `list:true` to see the asset types and what you can make from a source asset. Use `asset_info` to look up sources, dependencies and referencers.
- `asset_move` moves or renames an asset with its sidecars. Review the returned referencers. `asset_delete` requires `force:true` for referenced assets. Restore deleted items with `trash` and the returned IDs.
- `asset_open` opens the asset's editor. `level` creates, opens or saves a level. Give an untitled level a path before calling `save_all`.
- `project` reads and saves settings, creates and opens projects. Save changes before switching projects or explicitly discard them with `discard_changes:true`.
- `package` starts a Windows, Android or Quest build. Poll `action:"status"` to track progress. Android and Quest require signing to be configured by the user first.
- Call `editor_command` with `list:true` for the editor command names and arguments.
--- es
Conecta tu cliente en **Herramientas > Conexión con IA (MCP)**. Usa `tool_help` con el nombre de una herramienta para ver sus argumentos y ejemplos.

- `asset_import` recibe archivos o carpetas y un destino en `/Content`. Usa `asset_reimport` para volver a leer el origen registrado. Consulta el alcance con `file_access`.
- Usa `asset_create` con `list:true` para ver los tipos y las operaciones disponibles. `asset_info` muestra el origen, las dependencias y las referencias entrantes.
- `asset_move` mueve o renombra los recursos y sus archivos auxiliares. Revisa las referencias devueltas. `asset_delete` requiere `force:true` si hay referencias. Restaura los archivos con `trash` y los identificadores devueltos.
- `asset_open` abre el editor del recurso. `level` crea, abre o guarda niveles. Asigna una ruta al nivel antes de usar `save_all`.
- `project` consulta y guarda ajustes, crea y abre proyectos. Guarda los cambios antes de cambiar de proyecto o confirma que quieres descartarlos con `discard_changes:true`.
- `package` inicia el empaquetado para Windows, Android o Quest. Consulta el progreso con `action:"status"`. Android y Quest requieren que el usuario haya configurado la firma.
- Usa `editor_command` con `list:true` para ver los comandos y sus argumentos.
