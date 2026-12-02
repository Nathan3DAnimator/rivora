// (2026-11-26, Q24.5) Included at the end of bp_vm.c: the NavMesh's Smart Links on the Blueprint side (navmesh.h). An AI
// agent come to a smart link runs the link actor's Event On Smart Link Reached; Set / Is Smart Link Enabled turn the link
// on and off (its CNav.link_flags: the paths go round it at once, nothing rebuilt).
#include "navmesh.h"

static void nav_smart_link_event(World* w, Entity link, Entity agent, const float dest[3]) {
    if (!V.playing || V.w != w) return;
    Inst* in = inst_of(w, link);
    int32_t pc = in ? find_entry(in->cls, BPK_EVENT_SMART_LINK_REACHED, NULL) : -1;
    if (pc < 0) return;
    BpValue* s = V.stage; // (the event's outputs: Agent, Destination)
    memset(s, 0, 2 * sizeof *s);
    set_ent(&s[0], agent);
    memcpy(s[1].v, dest, 12);
    run((uint32_t)(in - insts()), (uint32_t)pc);
}

// (Q24.1) a State Tree's Blueprint Event task: the pawn's Custom Event of that name
static void st_bp_event(World* w, Entity pawn, const char* name) {
    if (V.playing && V.w == w) bp_call_event_args(w, pawn, name, NULL, 0);
}

static bool nav_bp_native(Inst* in, uint32_t kind, const BpValue* A, const BpValue* B, const BpValue* C, BpValue* D) {
    World* w = V.w;
    (void)C;
    if (kind == BPK_RUN_EQS_QUERY) { // (Q24.2) Query Template, Querier (none: self), Target -> Request
        Entity qe = ent_of(B) ? ent_of(B) : in->e, te = ent_of(C) != qe ? ent_of(C) : ENTITY_NONE;
        memset(&D[0], 0, sizeof D[0]), D[0].v[0] = V.editor_cs ? 0.0f : (float)eqs_run(w, str_of(in, A), qe, te);
        return true;
    }
    if (kind == BPK_GET_EQS_RESULT) { // Request -> Status, Location, Actor, Score
        uint32_t id = A->v[0] > 0.0f ? (uint32_t)A->v[0] : 0u;
        int st = eqs_status(id);
        float p[3] = { 0, 0, 0 }, sc = 0.0f;
        Entity ae = ENTITY_NONE;
        eqs_result(id, p, &ae, &sc);
        memset(D, 0, sizeof *D * 4);
        set_str(&D[0], st == EQS_RUNNING ? "Running" : st == EQS_SUCCEEDED ? "Succeeded" : "Failed");
        memcpy(D[1].v, p, 12), set_ent(&D[2], ae), D[3].v[0] = sc;
        return true;
    }
    if (kind == BPK_SEND_STATE_TREE_EVENT || kind == BPK_GET_STATE_TREE_STATE) { // (Q24.1) Pawn (none: self)
        Entity p = ent_of(A) ? ent_of(A) : in->e;
        if (kind == BPK_SEND_STATE_TREE_EVENT) memset(&D[0], 0, sizeof D[0]), D[0].v[0] = state_tree_send_event(w, p, str_of(in, B)) ? 1.0f : 0.0f;
        else set_str(&D[0], state_tree_active_name(p));
        return true;
    }
    Entity e = ent_of(A) ? ent_of(A) : in->e;
    CNav* nv = w && e && ecs_alive(w, e) ? ecs_get(w, e, COMP_NAV) : NULL;
    if (nv && nv->kind != NAV_LINK_PROXY) nv = NULL;
    switch (kind) {
    case BPK_SET_SMART_LINK_ENABLED: // Target, Enabled
        if (nv) nv->link_flags = B->v[0] != 0.0f ? nv->link_flags & ~NAV_LINK_DISABLED : nv->link_flags | NAV_LINK_DISABLED;
        return true;
    case BPK_IS_SMART_LINK_ENABLED:
        memset(D, 0, sizeof *D), D->v[0] = nv && !(nv->link_flags & NAV_LINK_DISABLED) ? 1.0f : 0.0f;
        return true;
    default: return false;
    }
}
