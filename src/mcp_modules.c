
#include "mcp_module.h"
#include "mcp_files.h"
#include "mcp_editor.h"

#include "mcp_uictl.h"

const McpModule* const g_mcp_modules[] = { &g_mcp_module_files, &g_mcp_module_editor, &g_mcp_module_ui, NULL };
