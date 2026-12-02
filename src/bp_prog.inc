// (2026-11-26, lote 2: Programação) Included at the end of bp_vm.c: the game tests' nodes (game_tests.h), the hot reload
// of a class compiled again while playing (its live instances keep their variables by name), and the breakpoints'
// conditions and hit counts (bp_debug.h). notas-dev/blueprints.md "Function Library, testes do jogo, hot reload".
#include "voice.h"  // (lote 3)
#include "replay.h" // (lote 3)

// --- the game tests' nodes: the editor's runner hooks them (game_tests.c); without it (the packaged game) a failed
// assert is a warning in the log ---

static BpTestHooks g_test_hooks;
void bp_set_test_hooks(const BpTestHooks* h) {
    if (h) g_test_hooks = *h;
    else memset(&g_test_hooks, 0, sizeof g_test_hooks);
}
static void test_assert(Entity e, bool ok, const char* msg) {
    if (g_test_hooks.assert_fn) g_test_hooks.assert_fn(V.w, e, ok, msg);
    else if (!ok) printf("[RealEngine] aviso: Assert failed: %s\n", msg && msg[0] ? msg : "(no message)");
}

static bool prog_native(Inst* in, uint32_t kind, const BpValue* A, const BpValue* B, const BpValue* C, BpValue* D) {
    (void)D;
    switch (kind) {
    case BPK_ASSERT_TRUE: // Condition, Message
        test_assert(in->e, A->v[0] != 0.0f, str_of(in, B));
        return true;
    case BPK_ASSERT_EQUAL: { // Actual, Expected, Tolerance, Message
        float tol = C->v[0] > 0.0f ? C->v[0] : 1e-4f;
        bool ok = fabsf(A->v[0] - B->v[0]) <= tol;
        char m[320];
        snprintf(m, sizeof m, "%s (actual %g, expected %g)", str_of(in, &V.np[0]), (double)A->v[0], (double)B->v[0]);
        test_assert(in->e, ok, m);
        return true;
    }
    case BPK_SET_NIAGARA_FLOAT: case BPK_SET_NIAGARA_VECTOR: case BPK_SET_NIAGARA_COLOR: { // (lote 3) Target, Parameter, Value
        float v[4] = { C->v[0], C->v[1], C->v[2], kind == BPK_SET_NIAGARA_COLOR ? C->v[3] : 0.0f };
        if (kind == BPK_SET_NIAGARA_FLOAT) v[1] = v[2] = 0.0f;
        Entity t = ent_of(A) ? ent_of(A) : in->e;
        const char* pname = str_of(in, B);
        if (!V.editor_cs && !particles_set_param(V.w, t, pname, v)) message("%s: Set Niagara Parameter: no User Parameter \"%s\" on its Particle System", in->cls->name, pname);
        return true;
    }
    // (lote 3) the voice chat and replays
    case BPK_VOICE_SET_ENABLED: voice_set_enabled(A->v[0] != 0.0f); return true;
    case BPK_VOICE_SET_PTT: voice_set_push_to_talk(A->v[0] != 0.0f); return true;
    case BPK_VOICE_SET_TALKING: voice_set_talking(A->v[0] != 0.0f); return true;
    case BPK_VOICE_MUTE_PLAYER: voice_set_muted((int)A->v[0], B->v[0] != 0.0f); return true;
    case BPK_VOICE_IS_TALKING: {
        float lv = voice_talker_level((int)A->v[0]);
        memset(D, 0, sizeof *D * 2);
        D[0].v[0] = lv > 0.01f && !voice_muted((int)A->v[0]) ? 1.0f : 0.0f, D[1].v[0] = lv;
        return true;
    }
    case BPK_REPLAY_START_RECORDING: {
        char path[300];
        replay_path_of(str_of(in, A), path, sizeof path);
        if (!V.editor_cs) replay_record_start(V.w, path, "");
        return true;
    }
    case BPK_REPLAY_STOP_RECORDING: memset(&D[0], 0, sizeof D[0]), D[0].v[0] = replay_record_stop() ? 1.0f : 0.0f; return true;
    case BPK_REPLAY_PLAY: {
        char path[300];
        replay_path_of(str_of(in, A), path, sizeof path);
        memset(&D[0], 0, sizeof D[0]), D[0].v[0] = !V.editor_cs && replay_open(V.w, path) ? 1.0f : 0.0f;
        return true;
    }
    case BPK_REPLAY_STOP: replay_close(V.w); return true;
    case BPK_REPLAY_SET_PAUSED: replay_set_paused(A->v[0] != 0.0f); return true;
    case BPK_REPLAY_SET_SPEED: replay_set_speed(A->v[0]); return true;
    case BPK_REPLAY_SET_FREE_CAMERA: replay_set_free_camera(A->v[0] != 0.0f); return true;
    // (lote 3 terror, N9) shapeshifting and the voices
    case BPK_SHAPESHIFT: // Target, Skeletal Mesh, Material, Blend Time, Morph Size
        memset(&D[0], 0, sizeof D[0]);
        D[0].v[0] = !V.editor_cs && anim_shapeshift_named(V.w, ent_of(A) ? ent_of(A) : in->e, str_of(in, B), str_of(in, C), V.np[0].v[0], V.np[1].v[0] != 0.0f) ? 1.0f : 0.0f;
        return true;
    case BPK_COPY_FORM: // Target, From, Blend Time
        memset(&D[0], 0, sizeof D[0]);
        D[0].v[0] = !V.editor_cs && ent_of(B) && anim_shapeshift_copy(V.w, ent_of(A) ? ent_of(A) : in->e, ent_of(B), C->v[0]) ? 1.0f : 0.0f;
        return true;
    case BPK_GET_SHAPESHIFT: {
        float s = anim_shapeshift_state(V.w, ent_of(A) ? ent_of(A) : in->e);
        memset(D, 0, sizeof *D * 2);
        D[0].v[0] = s >= 0.0f ? 1.0f : 0.0f, D[1].v[0] = s >= 0.0f ? s : 0.0f;
        return true;
    }
    case BPK_SET_VOICE: anim_voice_set(ent_of(A) ? ent_of(A) : in->e, str_of(in, B), C->v[0]); return true;
    case BPK_PLAY_VOICE: if (!V.editor_cs) anim_voice_play(V.w, ent_of(A) ? ent_of(A) : in->e, B->v[0]); return true;
    case BPK_COPY_VOICE: if (ent_of(B)) anim_voice_copy(ent_of(A) ? ent_of(A) : in->e, ent_of(B)); return true;
    case BPK_FINISH_TEST: // Passed, Message
        if (g_test_hooks.finish_fn) g_test_hooks.finish_fn(V.w, in->e, A->v[0] != 0.0f, str_of(in, B));
        return true;
    }
    return false;
}

bool bp_class_is_test(const BpAsset* a) {
    for (int depth = 0; a && a->kind == BPA_CLASS && depth < 8; depth++, a = bp_find_name(BPA_CLASS, a->parent))
        for (uint32_t g = 0; g < a->ngraphs; g++)
            for (uint32_t i = 0; i < a->graphs[g].nnodes; i++)
                if (a->graphs[g].nodes[i].kind == BPK_EVENT_RUN_TEST) return true;
    return false;
}

bool bp_run_test_event(World* w, Entity e) {
    if (!V.playing || V.w != w) return false;
    Inst* in = inst_of(w, e);
    int32_t pc = in ? find_entry(in->cls, BPK_EVENT_RUN_TEST, NULL) : -1;
    if (pc < 0) return false;
    run((uint32_t)(in - insts()), (uint32_t)pc);
    return true;
}

bool bp_instance_waiting(World* w, Entity e) {
    Inst* in = V.playing && V.w == w ? inst_of(w, e) : NULL;
    if (!in) return false;
    uint32_t ii = (uint32_t)(in - insts());
    for (uint32_t k = 0; k < in->cls->nlatent; k++)
        if (in->lat_pc[k]) return true; // (a Delay, a latent node waiting)
    for (uint32_t t = 0; t < V.ntimers; t++)
        if (V.timers[t].inst == ii) return true;
    for (uint32_t k = 0; k < in->cls->ntlc; k++)
        if (in->tls[k].playing) return true;
    return false;
}

// --- hot reload: a class compiled again while playing ---

typedef struct HrVar { char name[BP_NAME]; uint8_t type, cont; uint16_t w; uint32_t at; } HrVar;
static struct {
    const BpAsset* cls;
    uint32_t* inst;   // the instances (indices) being moved
    uint32_t ninst;
    HrVar* var;       // the class's variables as they were
    uint32_t nvar;
    BpValue* val;     // their values: per instance, nvals each
    uint32_t nvals;
} HR;
static BpHotReloadStats g_hr_st;

const BpHotReloadStats* bp_hot_reload_stats(void) { return &g_hr_st; }

static void hr_free(void) {
    free(HR.inst), free(HR.var), free(HR.val);
    memset(&HR, 0, sizeof HR);
}

void bp_hot_reload_begin(const BpAsset* a) {
    hr_free();
    if (!V.playing || !a || a->kind != BPA_CLASS || !a->compiled) return;
    uint32_t live = 0;
    for (uint32_t i = 0; i < V.ninst; i++) live += insts()[i].alive && insts()[i].cls == a;
    if (!live || !a->ndbg_vars) return;
    double t0 = re_time_seconds();
    HR.inst = malloc(4u * live), HR.var = malloc(sizeof(HrVar) * a->ndbg_vars);
    uint32_t w = 0;
    for (uint32_t d = 0; d < a->ndbg_vars; d++) w += bp_var_width(&a->dbg_vars[d].owner->vars[a->dbg_vars[d].var]);
    HR.val = malloc(sizeof(BpValue) * (size_t)w * live + sizeof(BpValue));
    if (!HR.inst || !HR.var || !HR.val) {
        hr_free();
        return;
    }
    HR.cls = a, HR.nvals = w;
    for (uint32_t d = 0, at = 0; d < a->ndbg_vars; d++) {
        const BpVar* v = &a->dbg_vars[d].owner->vars[a->dbg_vars[d].var];
        HrVar* h = &HR.var[HR.nvar++];
        snprintf(h->name, sizeof h->name, "%s", v->name);
        h->type = v->type, h->cont = v->cont, h->w = (uint16_t)bp_var_width(v), h->at = at;
        at += h->w;
    }
    for (uint32_t i = 0; i < V.ninst; i++) {
        Inst* in = &insts()[i];
        if (!in->alive || in->cls != a) continue;
        BpValue* dst = HR.val + (size_t)HR.ninst * HR.nvals;
        for (uint32_t d = 0; d < HR.nvar; d++) {
            memcpy(dst + HR.var[d].at, in->r + a->dbg_vars[d].slot, sizeof(BpValue) * HR.var[d].w);
            // (a text in the class's own strings: kept as the VM's, the class's table is made again)
            if (bp_type_stringish(HR.var[d].type) && !HR.var[d].cont && HR.var[d].w == 1 && dst[HR.var[d].at].v[1] != 1.0f)
                set_str(&dst[HR.var[d].at], str_of(in, &dst[HR.var[d].at]));
        }
        HR.inst[HR.ninst++] = i;
    }
    g_hr_st.snapshot_ms = (re_time_seconds() - t0) * 1000.0;
}

void bp_hot_reload_end(BpAsset* a, bool ok) {
    if (!HR.cls || HR.cls != a) return;
    if (!ok) { // (the new code didn't compile: the instances wait for one that does; nothing moved)
        printf("[RealEngine] aviso: Blueprint %s didn't compile while playing: its %u instances keep running the last code\n", a->name, HR.ninst);
        hr_free();
        return;
    }
    double t0 = re_time_seconds();
    uint32_t moved = 0, kept = 0, dropped = 0;
    for (uint32_t k = 0; k < HR.ninst; k++) {
        uint32_t ii = HR.inst[k];
        Inst* in = &insts()[ii];
        if (!in->alive || in->cls != a) continue;
        BpValue* r = re_arena_alloc(&V.mem, (size_t)a->nslots * sizeof(BpValue) + (size_t)a->nlatent * 8u + (size_t)a->ntlc * 12u + 8u);
        if (!r) continue;
        if (a->nslots) memcpy(r, a->init, (size_t)a->nslots * sizeof(BpValue));
        set_ent(&r[0], in->e);
        for (uint32_t s = 0; s < a->narr; s++) { // its own containers (the new layout's)
            const BpArrSlot* as = &a->arr[s];
            uint8_t vt = as->def ? as->def->vtype : 0;
            r[as->slot] = (BpValue){ { (float)arr_new(as->cont, as->w, as->w2, as->type, vt) } };
        }
        // the variables by name (same type and width): their values as they were
        const BpValue* old = HR.val + (size_t)k * HR.nvals;
        for (uint32_t d = 0; d < a->ndbg_vars; d++) {
            const BpVar* v = &a->dbg_vars[d].owner->vars[a->dbg_vars[d].var];
            uint32_t vw = bp_var_width(v);
            const HrVar* h = NULL;
            for (uint32_t q = 0; q < HR.nvar && !h; q++)
                if (!strcmp(HR.var[q].name, v->name) && HR.var[q].type == v->type && HR.var[q].cont == v->cont && HR.var[q].w == vw) h = &HR.var[q];
            if (!h) {
                dropped++;
                continue;
            }
            memcpy(r + a->dbg_vars[d].slot, old + h->at, sizeof(BpValue) * vw);
            kept++;
        }
        in->r = r;
        in->lat_t = (float*)(r + a->nslots);
        in->lat_pc = (uint32_t*)(in->lat_t + a->nlatent);
        memset(in->lat_t, 0, (size_t)a->nlatent * 8u); // (its Delays and latent nodes start over: their places are the old code's)
        in->tls = (struct TlState*)(in->lat_pc + a->nlatent);
        for (uint32_t t = 0; t < a->ntlc; t++) {
            in->tls[t] = (struct TlState){ 0.0f, 1.0f, 0, { 0 } };
            if (a->tlc[t].tl && a->tlc[t].tl->autoplay) in->tls[t].playing = 1;
        }
        in->tick = find_entry(a, BPK_EVENT_TICK, NULL);
        for (uint32_t t = 0; t < V.ntimers;) // (its timers were the old code's)
            if (V.timers[t].inst == ii) V.timers[t] = V.timers[--V.ntimers];
            else t++;
        moved++;
    }
    g_hr_st.instances = moved, g_hr_st.vars_kept = kept, g_hr_st.vars_dropped = dropped, g_hr_st.reloads++;
    g_hr_st.swap_ms = (re_time_seconds() - t0) * 1000.0;
    printf("[RealEngine] Hot reload: %s, %u instances moved to the new code (%u values kept, %u new or changed), %.3f ms\n", a->name, moved, kept, dropped,
           g_hr_st.snapshot_ms + g_hr_st.swap_ms);
    hr_free();
}

// --- the breakpoints' conditions ("Health < 10", "State == 2", "Alive == false") ---

static bool dbg_cond_holds(Entity e, const char* cond) {
    static const char* const ops[] = { "<=", ">=", "==", "!=", "<", ">", "=" };
    const char* at = NULL;
    int op = -1;
    for (int k = 0; k < 7 && !at; k++)
        if ((at = strstr(cond, ops[k]))) op = k;
    if (!at) return true; // (not a condition: the breakpoint stops)
    char name[BP_NAME], rhs[64];
    size_t nl = (size_t)(at - cond);
    while (nl && cond[nl - 1] == ' ') nl--;
    const char* c0 = cond;
    while (*c0 == ' ' && nl) c0++, nl--;
    snprintf(name, sizeof name, "%.*s", (int)nl, c0);
    const char* r = at + strlen(ops[op]);
    while (*r == ' ') r++;
    snprintf(rhs, sizeof rhs, "%s", r);
    for (size_t n = strlen(rhs); n && rhs[n - 1] == ' ';) rhs[--n] = 0;
    char nm[BP_NAME], val[128];
    for (uint32_t i = 0; i < 256; i++) {
        nm[0] = 0;
        bool have = bp_debug_var_text(e, i, nm, sizeof nm, val, sizeof val);
        if (!nm[0]) break;
        if (!have || _stricmp(nm, name)) continue;
        float a = !_stricmp(val, "true") ? 1.0f : !_stricmp(val, "false") ? 0.0f : (float)atof(val);
        float b = !_stricmp(rhs, "true") ? 1.0f : !_stricmp(rhs, "false") ? 0.0f : (float)atof(rhs);
        switch (op) {
        case 0: return a <= b;
        case 1: return a >= b;
        case 2: case 6: return fabsf(a - b) <= 1e-5f * fmaxf(1.0f, fabsf(b));
        case 3: return fabsf(a - b) > 1e-5f * fmaxf(1.0f, fabsf(b));
        case 4: return a < b;
        default: return a > b;
        }
    }
    return false; // (no such variable: it never holds)
}

bool bp_debug_set_condition(const BpAsset* owner, uint32_t graph, uint32_t node_id, const char* cond, uint32_t hit_count) {
    int32_t i = break_index(owner, graph, node_id);
    if (i < 0) return false;
    snprintf(D.brk[i].cond, sizeof D.brk[i].cond, "%s", cond ? cond : "");
    D.brk[i].hit_count = hit_count;
    D.brk[i].passes = 0;
    return true;
}
bool bp_debug_get_condition(const BpAsset* owner, uint32_t graph, uint32_t node_id, char* cond, size_t cap, uint32_t* hit_count, uint32_t* passes) {
    int32_t i = break_index(owner, graph, node_id);
    if (i < 0) return false;
    if (cond && cap) snprintf(cond, cap, "%s", D.brk[i].cond);
    if (hit_count) *hit_count = D.brk[i].hit_count;
    if (passes) *passes = D.brk[i].passes;
    return true;
}
