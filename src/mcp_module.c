
#include "mcp_module.h"

#include <string.h>

static const McpTool* g_builtin;
static int g_builtin_count;

void mcp_module_set_builtin(const McpTool* tools, int count) {
    g_builtin = tools;
    g_builtin_count = count;
}

int mcp_tool_count(void) {
    int count = g_builtin_count;
    for (int i = 0; g_mcp_modules[i]; ++i) count += g_mcp_modules[i]->count;
    return count;
}

const McpTool* mcp_tool_at(int index) {
    if (index < 0) return NULL;
    if (index < g_builtin_count) return &g_builtin[index];
    index -= g_builtin_count;
    for (int i = 0; g_mcp_modules[i]; ++i) {
        const McpModule* m = g_mcp_modules[i];
        if (index < m->count) return &m->tools[index];
        index -= m->count;
    }
    return NULL;
}

int mcp_tool_index(const char* name) {
    for (int i = 0, count = mcp_tool_count(); name && i < count; ++i)
        if (!strcmp(name, mcp_tool_at(i)->name)) return i;
    return -1;
}

const McpTool* mcp_tool_find(const char* name) {
    return mcp_tool_at(mcp_tool_index(name));
}

void mcp_modules_reset(void) {
    for (int i = 0; g_mcp_modules[i]; ++i)
        if (g_mcp_modules[i]->reset) g_mcp_modules[i]->reset();
}
