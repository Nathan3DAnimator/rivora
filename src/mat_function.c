// (2026-11-26, Q23-5) Material Functions (material.h): a call expanded into its function's nodes before the bake, so
// the material compiles as if the nodes had been put there by hand (the bake with a function = the expanded graph's).
#include "material.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool mat_graph_has_functions(const MatGraph* g) {
    for (int i = 0; g && i < g->node_count; i++)
        if (g->nodes[i].type == NODE_MAT_FUNCTION) return true;
    return false;
}

// "/Content/..." or a disk path: the function's material (its graph)
static const Material* load_function(const char* path) {
    if (!path || !path[0]) return NULL;
    char full[MAT_PATH * 2];
    const char* root = mat_root();
    if (!strncmp(path, "/Content", 8) && root) snprintf(full, sizeof full, "%s%s", root, path + 8);
    else snprintf(full, sizeof full, "%s", path);
    const Material* f = mat_load(full);
    return f && f->graph ? f : NULL;
}

int mat_function_io(const char* path, bool outputs, char (*names)[MAT_NAME], int* types, float (*defaults)[4], int cap) {
    const Material* f = load_function(path);
    int n = 0;
    for (int i = 0; f && i < f->graph->node_count; i++) {
        const MatNode* nd = &f->graph->nodes[i];
        if (nd->type != (outputs ? NODE_FUNC_OUTPUT : NODE_FUNC_INPUT)) continue;
        int k = outputs ? nd->prop[0] : nd->prop[1];
        if (k < 0 || k >= cap) continue;
        if (names) snprintf(names[k], MAT_NAME, "%s", nd->label[0] ? nd->label : outputs ? "Output" : "Input");
        if (types) types[k] = outputs ? 2 : nd->prop[0];
        if (defaults) memcpy(defaults[k], nd->in[0], sizeof defaults[k]);
        if (k + 1 > n) n = k + 1;
    }
    return n;
}

typedef struct Src { int node, sock; } Src;

static bool add_link(MatGraph* g, int from, int fs, int to, int ts) {
    if (from < 0 || to < 0 || g->link_count >= MAT_MAX_LINKS) return false;
    for (int l = 0; l < g->link_count; l++) // (an input takes one link)
        if (g->links[l].to == to && g->links[l].to_sock == ts) return true;
    g->links[g->link_count++] = (MatLink){ (int16_t)from, (int16_t)fs, (int16_t)to, (int16_t)ts };
    return true;
}

// one call (the node at c): its function's nodes in, the links through, the call gone. false: err
static bool expand_one(MatGraph* g, int c, char* err, size_t cap) {
    const MatNode call = g->nodes[c];
    const Material* fm = load_function(call.image);
    if (!fm) return snprintf(err, cap, "Material Function not found: %s", call.image[0] ? call.image : "(none)"), false;
    const MatGraph* f = fm->graph;
    // what feeds each of the call's inputs (-1: its own value, a constant made below)
    Src in_src[MAT_FUNC_MAX_IO];
    for (int k = 0; k < MAT_FUNC_MAX_IO; k++) in_src[k] = (Src){ -1, 0 };
    for (int l = 0; l < g->link_count; l++)
        if (g->links[l].to == c && g->links[l].to_sock < MAT_FUNC_MAX_IO) in_src[g->links[l].to_sock] = (Src){ g->links[l].from, g->links[l].from_sock };
    int map[MAT_MAX_NODES];
    for (int j = 0; j < f->node_count; j++) {
        map[j] = -1;
        const MatNode* fn = &f->nodes[j];
        if (fn->type == NODE_FUNC_OUTPUT) continue;
        if (fn->type == NODE_FUNC_INPUT) {
            int k = fn->prop[1];
            if (k >= 0 && k < MAT_FUNC_MAX_IO && in_src[k].node >= 0) continue; // (fed from outside: no node of its own)
            // unfed: a constant with the call's value for it (a number: a Value; a vector or a color: an RGB)
            if (g->node_count >= MAT_MAX_NODES) return snprintf(err, cap, "Too many nodes once the functions are put in"), false;
            int typ = fn->prop[0] == 0 ? NODE_VALUE : NODE_RGB;
            int nn = mat_graph_add(g, typ, call.x, call.y);
            const float* v = k >= 0 && k < MAT_FUNC_MAX_IO ? call.in[k] : fn->in[0];
            if (typ == NODE_VALUE) g->nodes[nn].value[0] = v[0];
            else memcpy(g->nodes[nn].value, v, sizeof g->nodes[nn].value), g->nodes[nn].value[3] = 1.0f;
            map[j] = nn;
            continue;
        }
        if (g->node_count >= MAT_MAX_NODES) return snprintf(err, cap, "Too many nodes once the functions are put in"), false;
        int nn = g->node_count++;
        g->nodes[nn] = *fn;
        g->nodes[nn].x += call.x, g->nodes[nn].y += call.y, g->nodes[nn].selected = false;
        map[j] = nn;
    }
    // a function's node's output as the graph's: through its inputs to what feeds the call
    Src out_src[MAT_FUNC_MAX_IO];
    for (int k = 0; k < MAT_FUNC_MAX_IO; k++) out_src[k] = (Src){ -1, 0 };
    for (int l = 0; l < f->link_count; l++) {
        const MatLink* L = &f->links[l];
        Src from = { map[L->from], L->from_sock };
        const MatNode* fa = &f->nodes[L->from];
        if (fa->type == NODE_FUNC_INPUT && map[L->from] < 0) { // (fed from outside)
            int k = fa->prop[1];
            from = k >= 0 && k < MAT_FUNC_MAX_IO ? in_src[k] : (Src){ -1, 0 };
        } else if (fa->type == NODE_FUNC_INPUT)
            from.sock = 0;
        const MatNode* fb = &f->nodes[L->to];
        if (fb->type == NODE_FUNC_OUTPUT) {
            int k = fb->prop[0];
            if (k >= 0 && k < MAT_FUNC_MAX_IO) out_src[k] = from;
            continue;
        }
        if (from.node >= 0 && map[L->to] >= 0 && !add_link(g, from.node, from.sock, map[L->to], L->to_sock))
            return snprintf(err, cap, "Too many links once the functions are put in"), false;
    }
    // what read the call's outputs reads the function's instead (its output unfed: the link goes)
    for (int l = 0; l < g->link_count; l++)
        if (g->links[l].from == c) {
            int k = g->links[l].from_sock;
            Src s = k >= 0 && k < MAT_FUNC_MAX_IO ? out_src[k] : (Src){ -1, 0 };
            if (s.node >= 0) g->links[l].from = (int16_t)s.node, g->links[l].from_sock = (int16_t)s.sock;
            else g->links[l].to = -1; // (dropped below)
        }
    int keep = 0;
    for (int l = 0; l < g->link_count; l++)
        if (g->links[l].to >= 0) g->links[keep++] = g->links[l];
    g->link_count = keep;
    mat_graph_remove(g, c); // (its input links go with it; the indices after it shift, links too)
    return true;
}

bool mat_graph_expand(const MatGraph* g, MatGraph* out, char* err, size_t cap) {
    *out = *g;
    out->comment_count = 0;
    for (int pass = 0; pass < 64; pass++) { // (8 nested 8 wide at most: a function calling itself stops here)
        int c = -1;
        for (int i = 0; i < out->node_count && c < 0; i++)
            if (out->nodes[i].type == NODE_MAT_FUNCTION) c = i;
        if (c < 0) return true;
        if (!expand_one(out, c, err, cap)) return false;
    }
    snprintf(err, cap, "A Material Function calls itself (or nests too deep)");
    return false;
}
