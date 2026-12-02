// (2026-11-26, Q23-5) Included by mat_editor.c after touch(): the Material Editor's editing operations.
//   * Undo / Redo (Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z): every edit of the graph, whatever made it (a drag, a field, a node
//     added or deleted, a link, a comment): at each frame's end, when no button is held and no field is active, a graph
//     unlike the last picture (its view and its selection aside) makes that picture one step; 64 steps per material.
//   * Copy (Ctrl+C), Paste (Ctrl+V, at the mouse; into any material: one clipboard), Duplicate (Ctrl+D): the selected
//     nodes and the links between them; a material's single Material Output is never doubled.
//   * Comment boxes (C over a selection, as Unreal's): a titled frame behind the nodes; its title drags it with the nodes
//     inside, its corner resizes it, a double-click renames it, Delete removes it.
//   * Node search (Ctrl+F): the nodes whose name, label, parameter or image has the words; Enter goes to the next one.

typedef struct MatSnap {
    int nn, nl, nc;
    MatNode* nodes;
    MatLink* links;
    MatComment comments[MAT_MAX_COMMENTS];
} MatSnap;

static void snap_free(MatSnap* s) {
    if (!s) return;
    free(s->nodes), free(s->links), free(s);
}
static MatSnap* snap_take(const MatGraph* g) {
    MatSnap* s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->nn = g->node_count, s->nl = g->link_count, s->nc = g->comment_count;
    s->nodes = malloc(sizeof(MatNode) * (s->nn ? s->nn : 1));
    s->links = malloc(sizeof(MatLink) * (s->nl ? s->nl : 1));
    if (!s->nodes || !s->links) return snap_free(s), NULL;
    memcpy(s->nodes, g->nodes, sizeof(MatNode) * s->nn);
    for (int i = 0; i < s->nn; i++) s->nodes[i].selected = false; // (the selection isn't an edit)
    memcpy(s->links, g->links, sizeof(MatLink) * s->nl);
    memcpy(s->comments, g->comments, sizeof(MatComment) * s->nc);
    return s;
}
static bool snap_same(const MatSnap* s, const MatGraph* g) {
    if (!s || s->nn != g->node_count || s->nl != g->link_count || s->nc != g->comment_count) return false;
    for (int i = 0; i < s->nn; i++) {
        MatNode n = g->nodes[i];
        n.selected = false;
        if (memcmp(&n, &s->nodes[i], sizeof n)) return false;
    }
    return !memcmp(s->links, g->links, sizeof(MatLink) * s->nl) && !memcmp(s->comments, g->comments, sizeof(MatComment) * s->nc);
}
static void snap_put(const MatSnap* s, MatGraph* g) { // (its view kept)
    g->node_count = s->nn, g->link_count = s->nl, g->comment_count = s->nc;
    memcpy(g->nodes, s->nodes, sizeof(MatNode) * s->nn);
    memcpy(g->links, s->links, sizeof(MatLink) * s->nl);
    memcpy(g->comments, s->comments, sizeof(MatComment) * s->nc);
}
static void stack_push(MatSnap** st, int* n, MatSnap* s) {
    if (*n == MED_UNDO) snap_free(st[0]), memmove(st, st + 1, sizeof *st * (MED_UNDO - 1)), (*n)--;
    st[(*n)++] = s;
}
static void hist_clear(MatEd* e) {
    for (int i = 0; i < e->nundo; i++) snap_free(e->undo[i]);
    for (int i = 0; i < e->nredo; i++) snap_free(e->redo[i]);
    snap_free(e->base);
    e->nundo = e->nredo = 0, e->base = NULL;
}
// the frame's end: an edit finished since the last picture becomes a step (the picture before it)
static void hist_frame(void) {
    if (!E.m || !E.m->graph) return;
    MatGraph* g = E.m->graph;
    if (!E.base) {
        E.base = snap_take(g);
        return;
    }
    if (igGetCurrentContext() && (igIsAnyItemActive() || igIsMouseDown_Nil(ImGuiMouseButton_Left) || igIsMouseDown_Nil(ImGuiMouseButton_Right))) return; // (an edit going on: one step when it ends)
    if (snap_same(E.base, g)) return;
    MatSnap* now = snap_take(g);
    if (!now) return;
    stack_push(E.undo, &E.nundo, E.base);
    for (int i = 0; i < E.nredo; i++) snap_free(E.redo[i]);
    E.nredo = 0;
    E.base = now;
}
static bool hist_step(bool redo) {
    MatSnap** from = redo ? E.redo : E.undo;
    int* nfrom = redo ? &E.nredo : &E.nundo;
    if (!E.m || !E.m->graph || !*nfrom) return false;
    hist_frame(); // (an edit not yet pictured: its step first)
    if (!*nfrom) return false;
    MatSnap* s = from[--*nfrom];
    MatSnap* cur = E.base ? E.base : snap_take(E.m->graph);
    stack_push(redo ? E.undo : E.redo, redo ? &E.nundo : &E.nredo, cur);
    snap_put(s, E.m->graph);
    E.base = s;
    E.sel = -1, E.csel = -1;
    memset(E.msel, 0, sizeof E.msel);
    touch();
    snprintf(E.status, sizeof E.status, "%s", redo ? TR("Redone.") : TR("Undone."));
    return true;
}

// --- the clipboard: one for every material (a copy goes into another) ---
static struct {
    int nn, nl;
    MatNode nodes[MAT_MAX_NODES];
    MatLink links[MAT_MAX_LINKS];
    float minx, miny;
} g_clip;
static bool node_selected(int i) { return i == E.sel || (i < 256 && (E.msel[i >> 6] >> (i & 63) & 1ull)); }
static int copy_selection(void) {
    MatGraph* g = E.m->graph;
    int map[MAT_MAX_NODES];
    g_clip.nn = g_clip.nl = 0, g_clip.minx = g_clip.miny = 1e30f;
    for (int i = 0; i < g->node_count; i++) {
        map[i] = -1;
        if (!node_selected(i)) continue;
        map[i] = g_clip.nn;
        g_clip.nodes[g_clip.nn++] = g->nodes[i];
        g_clip.minx = fminf(g_clip.minx, g->nodes[i].x), g_clip.miny = fminf(g_clip.miny, g->nodes[i].y);
    }
    for (int l = 0; l < g->link_count; l++) // (the links between them; a link from outside stays out)
        if (map[g->links[l].from] >= 0 && map[g->links[l].to] >= 0)
            g_clip.links[g_clip.nl++] = (MatLink){ (int16_t)map[g->links[l].from], g->links[l].from_sock, (int16_t)map[g->links[l].to], g->links[l].to_sock };
    return g_clip.nn;
}
// the clipboard into this material at (x, y) (its top left corner there); the pasted nodes selected. The count pasted
static int paste_at(float x, float y) {
    MatGraph* g = E.m->graph;
    bool has_out = false;
    for (int i = 0; i < g->node_count; i++) has_out |= g->nodes[i].type == NODE_OUTPUT_MATERIAL;
    int map[MAT_MAX_NODES], made = 0;
    memset(E.msel, 0, sizeof E.msel);
    for (int i = 0; i < g_clip.nn; i++) {
        map[i] = -1;
        if ((g_clip.nodes[i].type == NODE_OUTPUT_MATERIAL && has_out) || g->node_count >= MAT_MAX_NODES) continue; // (one output)
        int k = g->node_count++;
        g->nodes[k] = g_clip.nodes[i];
        g->nodes[k].x = x + (g_clip.nodes[i].x - g_clip.minx), g->nodes[k].y = y + (g_clip.nodes[i].y - g_clip.miny);
        g->nodes[k].selected = false;
        map[i] = k, made++;
        if (k < 256) E.msel[k >> 6] |= 1ull << (k & 63);
        E.sel = k;
    }
    for (int l = 0; l < g_clip.nl; l++) {
        const MatLink* L = &g_clip.links[l];
        if (map[L->from] >= 0 && map[L->to] >= 0) mat_graph_link(g, map[L->from], L->from_sock, map[L->to], L->to_sock);
    }
    if (made) touch();
    return made;
}
static int duplicate_selection(void) {
    static int nn_keep, nl_keep; // (the clipboard as it was: a duplicate doesn't change what Ctrl+V pastes)
    static MatNode keep_nodes[MAT_MAX_NODES];
    static MatLink keep_links[MAT_MAX_LINKS];
    static float kx, ky;
    nn_keep = g_clip.nn, nl_keep = g_clip.nl, kx = g_clip.minx, ky = g_clip.miny;
    memcpy(keep_nodes, g_clip.nodes, sizeof(MatNode) * (size_t)nn_keep);
    memcpy(keep_links, g_clip.links, sizeof(MatLink) * (size_t)nl_keep);
    int made = copy_selection() ? paste_at(g_clip.minx + 40.0f, g_clip.miny + 40.0f) : 0;
    g_clip.nn = nn_keep, g_clip.nl = nl_keep, g_clip.minx = kx, g_clip.miny = ky;
    memcpy(g_clip.nodes, keep_nodes, sizeof(MatNode) * (size_t)nn_keep);
    memcpy(g_clip.links, keep_links, sizeof(MatLink) * (size_t)nl_keep);
    return made;
}

// --- comment boxes ---
static int comment_from_selection(void) { // around the selected nodes (none: at the view's center); its index
    MatGraph* g = E.m->graph;
    if (g->comment_count >= MAT_MAX_COMMENTS) return -1;
    float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
    for (int i = 0; i < g->node_count; i++) {
        if (!node_selected(i)) continue;
        const MatNodeDef* d = mat_node_def(g->nodes[i].type);
        x0 = fminf(x0, g->nodes[i].x), y0 = fminf(y0, g->nodes[i].y);
        x1 = fmaxf(x1, g->nodes[i].x + (d ? d->width : 160.0f)), y1 = fmaxf(y1, g->nodes[i].y + node_h(g->nodes[i].type));
    }
    if (x0 > x1) x0 = -g->view[0] / (g->view[2] > 0.1f ? g->view[2] : 1.0f) - 150.0f, y0 = -g->view[1] - 100.0f, x1 = x0 + 300.0f, y1 = y0 + 200.0f;
    MatComment* c = &g->comments[g->comment_count++];
    memset(c, 0, sizeof *c);
    c->x = x0 - 30.0f, c->y = y0 - 50.0f, c->w = x1 - x0 + 60.0f, c->h = y1 - y0 + 80.0f;
    c->color[0] = 0.25f, c->color[1] = 0.32f, c->color[2] = 0.45f, c->color[3] = 0.35f;
    snprintf(c->text, sizeof c->text, "%s", TR("Comment"));
    E.csel = g->comment_count - 1;
    touch();
    return E.csel;
}
static void comment_delete(int k) {
    MatGraph* g = E.m->graph;
    if (k < 0 || k >= g->comment_count) return;
    memmove(&g->comments[k], &g->comments[k + 1], sizeof(MatComment) * (size_t)(g->comment_count - k - 1));
    g->comment_count--;
    E.csel = -1;
    touch();
}
// drawn behind the links and the nodes; its title and corner take the mouse when no node is under it (true: taken)
static bool comments_canvas(MatGraph* g, ImDrawList* dl, ImVec2 o, float z, ImVec2 mouse, bool hovered, const Geo* geo) {
    bool over_node = false;
    for (int i = 0; i < g->node_count && !over_node; i++)
        over_node = mat_node_def(g->nodes[i].type) && mouse.x >= geo[i].p0.x && mouse.x <= geo[i].p1.x && mouse.y >= geo[i].p0.y && mouse.y <= geo[i].p1.y;
    bool taken = false;
    float th = 24.0f * z;
    for (int k = 0; k < g->comment_count; k++) {
        MatComment* c = &g->comments[k];
        ImVec2 p0 = V2(o.x + c->x * z, o.y + c->y * z), p1 = V2(p0.x + c->w * z, p0.y + c->h * z);
        ImU32 fill = igColorConvertFloat4ToU32((ImVec4){ c->color[0], c->color[1], c->color[2], c->color[3] });
        ImU32 band = igColorConvertFloat4ToU32((ImVec4){ c->color[0], c->color[1], c->color[2], fminf(c->color[3] * 2.2f, 1.0f) });
        ImDrawList_AddRectFilled(dl, p0, p1, fill, 4.0f * z, 0);
        ImDrawList_AddRectFilled(dl, p0, V2(p1.x, p0.y + th), band, 4.0f * z, ImDrawFlags_RoundCornersTop);
        ImDrawList_AddRect(dl, p0, p1, k == E.csel ? TH(TK_ACCENT) : THA(TK_N12, 120), 4.0f * z, k == E.csel ? 2.0f : 1.0f, 0);
        ImDrawList_AddText_Vec2(dl, V2(p0.x + 8.0f * z, p0.y + (th - igGetFontSize()) * 0.5f), TH(TK_N15), c->text, NULL);
        ImVec2 h0 = V2(p1.x - 12.0f * z, p1.y - 12.0f * z);
        ImDrawList_AddTriangleFilled(dl, V2(p1.x, h0.y), p1, V2(h0.x, p1.y), THA(TK_N12, 160));
        if (!hovered || over_node || taken || E.cdrag >= 0) continue;
        bool on_title = mouse.x >= p0.x && mouse.x <= p1.x && mouse.y >= p0.y && mouse.y <= p0.y + th;
        bool on_corner = mouse.x >= h0.x && mouse.x <= p1.x && mouse.y >= h0.y && mouse.y <= p1.y;
        if ((on_title || on_corner) && igIsMouseDoubleClicked_Nil(ImGuiMouseButton_Left) && on_title) {
            E.csel = k, E.crename = true, taken = true;
            continue;
        }
        if ((on_title || on_corner) && igIsMouseClicked_Bool(ImGuiMouseButton_Left, false)) {
            E.csel = k, E.cdrag = k, E.cresize = on_corner, E.cpress = mouse;
            E.cstart[0] = c->x, E.cstart[1] = c->y, E.cstart[2] = c->w, E.cstart[3] = c->h;
            for (int i = 0; i < g->node_count && i < MAT_MAX_NODES; i++) { // (the nodes inside move with it)
                const MatNodeDef* d = mat_node_def(g->nodes[i].type);
                float w = d ? d->width : 160.0f;
                E.cinside[i] = !on_corner && g->nodes[i].x >= c->x && g->nodes[i].y >= c->y && g->nodes[i].x + w <= c->x + c->w &&
                               g->nodes[i].y + node_h(g->nodes[i].type) <= c->y + c->h;
                E.move_start[i][0] = g->nodes[i].x, E.move_start[i][1] = g->nodes[i].y;
            }
            taken = true;
        }
    }
    if (E.cdrag >= 0 && E.cdrag < g->comment_count) { // dragged: moved (with its nodes) or resized
        if (igIsMouseDown_Nil(ImGuiMouseButton_Left)) {
            MatComment* c = &g->comments[E.cdrag];
            float dx = (mouse.x - E.cpress.x) / z, dy = (mouse.y - E.cpress.y) / z;
            if (E.cresize) c->w = fmaxf(E.cstart[2] + dx, 80.0f), c->h = fmaxf(E.cstart[3] + dy, 60.0f);
            else {
                c->x = E.cstart[0] + dx, c->y = E.cstart[1] + dy;
                for (int i = 0; i < g->node_count; i++)
                    if (E.cinside[i]) g->nodes[i].x = E.move_start[i][0] + dx, g->nodes[i].y = E.move_start[i][1] + dy;
            }
            E.unsaved = true;
            taken = true;
        } else E.cdrag = -1;
    }
    if (E.crename && E.csel >= 0 && E.csel < g->comment_count) { // (a double-click on its title: its text)
        igOpenPopup_Str("mat_comment_rename", 0);
        E.crename = false;
    }
    if (igBeginPopup("mat_comment_rename", 0)) {
        if (E.csel >= 0 && E.csel < g->comment_count) {
            if (igIsWindowAppearing()) igSetKeyboardFocusHere(0);
            if (igInputText("##ctext", g->comments[E.csel].text, sizeof g->comments[E.csel].text, ImGuiInputTextFlags_EnterReturnsTrue, NULL, NULL))
                igCloseCurrentPopup();
            igColorEdit4("##ccolor", g->comments[E.csel].color, ImGuiColorEditFlags_NoInputs); // tips: none (a comment's color)
        } else igCloseCurrentPopup();
        igEndPopup();
    }
    return taken;
}

// --- the node search (Ctrl+F) ---
static bool node_matches(const MatNode* n, const char* q) {
    const MatNodeDef* d = mat_node_def(n->type);
    return (d && (find_match(d->name, q) || find_match(L(d->name, d->label), q))) || (n->label[0] && find_match(n->label, q)) ||
           (n->param[0] && find_match(n->param, q)) || (n->image[0] && find_match(n->image, q));
}
// the next node that matches after the selected one: selected, the view centered on it (-1: none)
static int search_next(MatGraph* g, const char* q, ImVec2 size) {
    if (!q[0] || !g->node_count) return -1;
    for (int k = 1; k <= g->node_count; k++) {
        int i = (E.sel + k + g->node_count) % g->node_count;
        if (!node_matches(&g->nodes[i], q)) continue;
        float z = g->view[2] > 0.1f ? g->view[2] : 1.0f;
        const MatNodeDef* d = mat_node_def(g->nodes[i].type);
        g->view[0] = -(g->nodes[i].x + (d ? d->width : 160.0f) * 0.5f) * z;
        g->view[1] = -(g->nodes[i].y + node_h(g->nodes[i].type) * 0.5f) * z;
        (void)size;
        memset(E.msel, 0, sizeof E.msel);
        E.sel = i;
        return i;
    }
    return -1;
}
static void search_bar(MatGraph* g, ImVec2 origin, ImVec2 size) {
    if (!E.search_open) return;
    igSetCursorScreenPos(V2(origin.x + 8.0f, origin.y + 8.0f));
    igSetNextItemWidth(igGetFontSize() * 16.0f);
    if (E.search_focus) igSetKeyboardFocusHere(0), E.search_focus = false;
    bool enter = igInputTextWithHint("##mat_find_nodes", TR("Find nodes (Enter: next)"), E.search, sizeof E.search, ImGuiInputTextFlags_EnterReturnsTrue, NULL, NULL);
    ui_tip_last_item("Find nodes");
    int hits = 0;
    for (int i = 0; i < g->node_count; i++) hits += E.search[0] && node_matches(&g->nodes[i], E.search);
    igSameLine(0, 6);
    igTextDisabled(TR("%d found"), hits);
    if (enter) {
        if (search_next(g, E.search, size) < 0) snprintf(E.status, sizeof E.status, "%s", TR("No node has that."));
        E.search_focus = true; // (Enter again: the next one)
    }
    if (igIsKeyPressed_Bool(ImGuiKey_Escape, false)) E.search_open = false;
}

// the keys over the canvas: Ctrl+Z / Y, Ctrl+C / V / D, C, Ctrl+F; Delete on a selected comment
static void ops_keys(MatGraph* g, ImVec2 mouse_graph, ImVec2 size) {
    ImGuiIO* io = igGetIO_Nil();
    if (!igIsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || io->WantTextInput) return;
    if (igIsKeyChordPressed_Nil(ImGuiMod_Ctrl | ImGuiKey_Z)) hist_step(false);
    if (igIsKeyChordPressed_Nil(ImGuiMod_Ctrl | ImGuiKey_Y) || igIsKeyChordPressed_Nil(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z)) hist_step(true);
    if (igIsKeyChordPressed_Nil(ImGuiMod_Ctrl | ImGuiKey_C)) {
        int n = copy_selection();
        snprintf(E.status, sizeof E.status, TR("%d node(s) copied."), n);
    }
    if (igIsKeyChordPressed_Nil(ImGuiMod_Ctrl | ImGuiKey_V) && g_clip.nn) paste_at(mouse_graph.x, mouse_graph.y);
    if (igIsKeyChordPressed_Nil(ImGuiMod_Ctrl | ImGuiKey_D)) duplicate_selection();
    if (igIsKeyChordPressed_Nil(ImGuiMod_Ctrl | ImGuiKey_F)) E.search_open = true, E.search_focus = true;
    if (!io->KeyCtrl && igIsKeyPressed_Bool(ImGuiKey_C, false)) comment_from_selection();
    if (E.csel >= 0 && E.sel < 0 && igIsKeyPressed_Bool(ImGuiKey_Delete, false)) comment_delete(E.csel);
    (void)size, (void)g;
}

// --- a Material Function's node in the Details: which function, its inputs and outputs ---
static bool function_node_details(MatNode* n) {
    bool ch = false;
    if (n->type == NODE_MAT_FUNCTION) {
        const char* shown = n->image[0] ? strrchr(n->image, '/') ? strrchr(n->image, '/') + 1 : n->image : TR("(none)");
        if (igBeginCombo(TR("Function"), shown, 0)) {
            for (uint32_t i = 0; i < mat_count(); i++) {
                const Material* f = mat_at(i);
                char vp[MAT_PATH + 16];
                if (!f || !f->function || !mat_vpath(f, vp, sizeof vp)) continue;
                if (igSelectable_Bool(f->name, !strcmp(vp, n->image), 0, (ImVec2){ 0, 0 })) { // tips: none (a Material Function of the project)
                    snprintf(n->image, sizeof n->image, "%s", vp);
                    float defs[MAT_FUNC_MAX_IO][4];
                    int types[MAT_FUNC_MAX_IO];
                    int k = mat_function_io(vp, false, NULL, types, defs, MAT_FUNC_MAX_IO);
                    for (int s = 0; s < k; s++) memcpy(n->in[s], defs[s], sizeof n->in[s]); // (its defaults as the node's values)
                    ch = true;
                }
            }
            igEndCombo();
        }
        ui_tip_last_item("Function");
        char names[MAT_FUNC_MAX_IO][MAT_NAME];
        int types[MAT_FUNC_MAX_IO];
        memset(names, 0, sizeof names);
        int ni = mat_function_io(n->image, false, names, types, NULL, MAT_FUNC_MAX_IO);
        int no = mat_function_io(n->image, true, names + 0, NULL, NULL, 0); // (the count only)
        (void)no;
        for (int s = 0; s < ni; s++) {
            char lb[96];
            snprintf(lb, sizeof lb, "%s##fin%d", names[s][0] ? names[s] : "?", s);
            if (types[s] == 0) ch |= igDragFloat(lb, &n->in[s][0], 0.01f, 0.0f, 0.0f, "%.3f", 0);
            else if (types[s] == 2) ch |= igColorEdit3(lb, n->in[s], 0);
            else ch |= igDragFloat3(lb, n->in[s], 0.01f, 0.0f, 0.0f, "%.3f", 0);
        }
        igTextDisabled("%s", TR("Its inputs' values when nothing is linked to them. Double-click a function in the Content Browser to edit it."));
    } else if (n->type == NODE_FUNC_INPUT || n->type == NODE_FUNC_OUTPUT) {
        igTextDisabled("%s", n->type == NODE_FUNC_INPUT ? TR("An input of this Material Function: its Label is its name on the node that calls it; Type, Order; Default: its value in the preview.")
                                                       : TR("An output of this Material Function: its Label is its name on the node that calls it; Order: its place there."));
    }
    return ch;
}
// a function call's socket names on the canvas (its function's), else the generic ones
static const char* function_socket_name(const MatNode* n, bool out, int s) {
    // (8 functions' names kept, read again every half second: a function edited shows its new names)
    static struct { char path[MAT_PATH]; int frame; char names[2][MAT_FUNC_MAX_IO][MAT_NAME]; } cache[8];
    static int next;
    if (n->type != NODE_MAT_FUNCTION || !n->image[0]) return NULL;
    int now = igGetCurrentContext() ? igGetFrameCount() : 0, k = -1;
    for (int i = 0; i < 8 && k < 0; i++)
        if (!strcmp(cache[i].path, n->image)) k = i;
    if (k < 0 || now - cache[k].frame > 30 || now < cache[k].frame) {
        if (k < 0) k = next, next = (next + 1) % 8;
        memset(cache[k].names, 0, sizeof cache[k].names);
        mat_function_io(n->image, false, cache[k].names[0], NULL, NULL, MAT_FUNC_MAX_IO);
        mat_function_io(n->image, true, cache[k].names[1], NULL, NULL, MAT_FUNC_MAX_IO);
        snprintf(cache[k].path, sizeof cache[k].path, "%s", n->image);
        cache[k].frame = now;
    }
    int w = out ? 1 : 0;
    return s >= 0 && s < MAT_FUNC_MAX_IO && cache[k].names[w][s][0] ? cache[k].names[w][s] : "";
}

// --- --mat-ops-test (ctest mat_undo, mat_copy_paste): the operations on real materials, the editor not drawn ---
static uint32_t graph_hash(const MatGraph* g) {
    uint32_t h = 2166136261u;
    MatSnap* s = snap_take(g);
    if (!s) return 0;
    const uint8_t* p = (const uint8_t*)s->nodes;
    for (size_t i = 0; i < sizeof(MatNode) * (size_t)s->nn; i++) h = (h ^ p[i]) * 16777619u;
    p = (const uint8_t*)s->links;
    for (size_t i = 0; i < sizeof(MatLink) * (size_t)s->nl; i++) h = (h ^ p[i]) * 16777619u;
    h ^= (uint32_t)s->nc * 2654435761u;
    snap_free(s);
    return h;
}
int mat_editor_ops_selftest(const char* which) {
    int fails = 0;
    MatEd* keep = g_me;
    static MatEd t1, t2;
    char p1[MAT_PATH * 2], p2[MAT_PATH * 2];
    snprintf(p1, sizeof p1, "%s\\M_OpsTestA.rmat", mat_root());
    snprintf(p2, sizeof p2, "%s\\M_OpsTestB.rmat", mat_root());
    Material* a = mat_create(p1, false, NULL);
    Material* b = mat_create(p2, false, NULL);
    if (!a || !b || !a->graph || !b->graph) return printf("[RealEngine] FAIL: mat ops: the materials\n"), 1;
    t1 = g_med_init, t2 = g_med_init;
    t1.m = a, t2.m = b, t1.csel = t2.csel = t1.cdrag = t2.cdrag = -1;
    g_me = &t1;
    MatGraph* g = a->graph;
    if (!strcmp(which, "undo")) {
        // edits one after another, each a step; then all undone (the graph as it began), all redone (as it ended)
        hist_frame();
        uint32_t h0 = graph_hash(g);
        int bsdf = -1;
        for (int i = 0; i < g->node_count; i++)
            if (g->nodes[i].type == NODE_BSDF_PRINCIPLED) bsdf = i;
        uint32_t steps_h[8];
        int n = 0;
        int noise = mat_graph_add(g, NODE_TEX_NOISE, -500, 0); // 1. a node
        hist_frame(), steps_h[n++] = graph_hash(g);
        mat_graph_link(g, noise, 1, bsdf, 0); // 2. a link
        hist_frame(), steps_h[n++] = graph_hash(g);
        g->nodes[noise].in[2][0] = 12.0f; // 3. a value
        hist_frame(), steps_h[n++] = graph_hash(g);
        g->nodes[noise].x += 200.0f; // 4. a move
        hist_frame(), steps_h[n++] = graph_hash(g);
        E.sel = noise;
        comment_from_selection(); // 5. a comment
        hist_frame(), steps_h[n++] = graph_hash(g);
        mat_graph_remove(g, noise); // 6. the node deleted
        hist_frame(), steps_h[n++] = graph_hash(g);
        hist_frame(); // (nothing changed: no step)
        int pushed = E.nundo;
        bool back = true;
        for (int k = n - 2; k >= -1; k--) { // undo, each step's graph again
            hist_step(false);
            back &= graph_hash(g) == (k >= 0 ? steps_h[k] : h0);
        }
        int under = E.nundo;
        bool extra = !hist_step(false); // (nothing left)
        bool fwd = true;
        for (int k = 0; k < n; k++) {
            hist_step(true);
            fwd &= graph_hash(g) == steps_h[k];
        }
        printf("[RealEngine] mat ops: undo: %d edits made %d steps; undone one by one to the start (each step's graph: %s), redone to the end (%s); %d left\n",
               n, pushed, back ? "the same" : "DIFFERENT", fwd ? "the same" : "DIFFERENT", under);
        if (pushed != n || !back || !fwd || under != 0 || !extra) fails++;
    } else {
        // copy three linked nodes (two links between them, one to the outside), paste into another material, duplicate here
        int bsdf = -1, out = -1;
        for (int i = 0; i < g->node_count; i++) {
            if (g->nodes[i].type == NODE_BSDF_PRINCIPLED) bsdf = i;
            if (g->nodes[i].type == NODE_OUTPUT_MATERIAL) out = i;
        }
        int tc = mat_graph_add(g, NODE_TEX_COORD, -900, 0), noise = mat_graph_add(g, NODE_TEX_NOISE, -650, 0), mix = mat_graph_add(g, NODE_MIX, -400, 0);
        g->nodes[noise].in[2][0] = 7.5f;
        mat_graph_link(g, tc, 3, noise, 0), mat_graph_link(g, noise, 1, mix, 6), mat_graph_link(g, mix, 2, bsdf, 0);
        memset(E.msel, 0, sizeof E.msel);
        E.msel[0] |= 1ull << tc | 1ull << noise | 1ull << mix | 1ull << out; // (the Material Output too: never doubled)
        E.sel = mix;
        hist_frame();
        int copied = copy_selection();
        int nb0 = b->graph->node_count, lb0 = b->graph->link_count;
        g_me = &t2;
        hist_frame();
        int pasted = paste_at(100.0f, 300.0f);
        hist_frame();
        int nb1 = b->graph->node_count, lb1 = b->graph->link_count;
        const MatNode* pn = &b->graph->nodes[nb0 + 1]; // (the Noise: the second pasted)
        bool same_value = pn->type == NODE_TEX_NOISE && pn->in[2][0] == 7.5f;
        float dx = pn->x - 100.0f, want_dx = -650.0f - -900.0f;
        bool undone = hist_step(false) && b->graph->node_count == nb0 && b->graph->link_count == lb0;
        g_me = &t1;
        int na0 = g->node_count, la0 = g->link_count;
        int dup = duplicate_selection();
        int na1 = g->node_count, la1 = g->link_count;
        bool dup_moved = dup == 3 && fabsf(g->nodes[na0].x - (-900.0f + 40.0f)) < 0.01f;
        printf("[RealEngine] mat ops: copy %d node(s) (the Material Output with them); pasted into another material %d (+%d nodes, +%d links), the Noise's Scale %s, "
               "placed %.0f cm right (wanted %.0f); undone there; duplicated here +%d nodes, +%d links%s\n",
               copied, pasted, nb1 - nb0, lb1 - lb0, same_value ? "kept" : "LOST", dx, want_dx, na1 - na0, la1 - la0, dup_moved ? ", 40 off" : "");
        if (copied != 4 || pasted != 3 || nb1 - nb0 != 3 || lb1 - lb0 != 2 || !same_value || fabsf(dx - want_dx) > 0.01f || !undone || na1 - na0 != 3 ||
            la1 - la0 != 2 || !dup_moved)
            fails++;
    }
    hist_clear(&t1), hist_clear(&t2);
    g_me = keep;
    remove(p1), remove(p2);
    printf("[RealEngine] mat ops %s: %s\n", which, fails ? "FAILED" : "ok");
    return fails;
}
