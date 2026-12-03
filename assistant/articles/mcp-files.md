
id: mcp-files
kind: howto
title: Gerenciar arquivos do projeto pelo MCP | Manage project files through MCP | Gestionar archivos del proyecto mediante MCP
keys: mcp, arquivo, arquivos, file, files, acesso total ao disco, full disk access, lixeira, trash, restaurar, restore, file_access, list_files, read_file, write_file, edit_file, search_files, make_folder, copy_path, move_path, delete_path
--- pt
Em **Ferramentas > Conexão com IA (MCP)**, ligue o servidor e copie a configuração do cliente. A configuração HTTP inclui um token. A ponte `rivora_mcp.exe` lê o token do perfil automaticamente. Use **Novo token** para trocar a credencial e depois copie de novo as configurações HTTP.

- Chame `file_access` para consultar as raízes e os limites.
- Use `list_files` e `search_files` para localizar arquivos. `read_file` lê texto ou base64 em trechos e retorna um hash.
- Use `write_file` para criar, substituir ou anexar conteúdo. Use `edit_file` para substituir texto exato. Informe `expect_hash` com o hash da leitura para detectar edições feitas no intervalo.
- `make_folder`, `copy_path` e `move_path` organizam os arquivos. Para mover assets com referências, use as operações do artigo **Gerenciar assets e projetos pelo MCP** (`mcp-editor`).
- `delete_path` move itens do projeto para a lixeira do projeto. Use `trash` para listar e restaurar itens e cópias recuperáveis. A janela do MCP permite esvaziar essa lixeira.

Por padrão, `/Project` e `/Content` permitem leitura e gravação, e `/Engine` permite leitura. **Acesso total ao disco** amplia o escopo durante a sessão. O token, as preferências e outros caminhos protegidos continuam bloqueados. As exclusões fora do projeto vão para a Lixeira do Windows e podem ser restauradas pelo usuário.
--- en
In **Tools > AI Connection (MCP)**, enable the server and copy your client setup. HTTP setup includes a token. The `rivora_mcp.exe` bridge reads it from your profile automatically. Use **New token** to replace it and copy HTTP setups again.

- Call `file_access` for the roots and limits.
- Use `list_files` and `search_files` to find files. `read_file` reads text or base64 in chunks and returns a hash.
- Use `write_file` to create, replace or append content. Use `edit_file` for exact text replacements. Pass the previous hash in `expect_hash` to detect intervening edits.
- Use `make_folder`, `copy_path` and `move_path` to organize files. See **Manage assets and projects through MCP** (`mcp-editor`) for moving assets with references.
- `delete_path` moves project items to its trash. Use `trash` to list and restore items and recoverable backups. The MCP window can empty the trash.

By default, `/Project` and `/Content` allow reading and writing, and `/Engine` allows reading. **Full disk access** extends the scope for the session. The token, preferences and other protected paths remain blocked. Deletions outside the project go to the Windows Recycle Bin for the user to restore.
--- es
En **Herramientas > Conexión con IA (MCP)**, activa el servidor y copia la configuración del cliente. La configuración HTTP incluye un token. El puente `rivora_mcp.exe` lo lee del perfil de usuario. Tras pulsar **Nuevo token**, copia de nuevo las configuraciones HTTP.

Usa `file_access` para ver las raíces y los límites. `list_files` y `search_files` localizan archivos. `read_file` devuelve texto o base64 y un hash. `write_file` escribe contenido y `edit_file` reemplaza texto exacto. Envía ese hash en `expect_hash` para detectar cambios posteriores a la lectura. `make_folder`, `copy_path` y `move_path` organizan archivos. `delete_path` envía elementos a la papelera del proyecto y `trash` permite listarlos y restaurarlos.

`/Project` y `/Content` permiten leer y escribir y `/Engine` permite leer. **Acceso completo al disco** amplía el alcance durante la sesión. El token, las preferencias y otras rutas protegidas siguen bloqueados. Las eliminaciones fuera del proyecto van a la Papelera de reciclaje del sistema.
