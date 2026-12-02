// (2026-11-26, Q24) Included at the end of bp_vm.c: the AI's Blueprint side (ai.h). Q24.4: the perception's events
// reach the AI's pawn (Event On Target Perception Updated / Forgotten) and Get Perceived Actors reads its memory.

static void ai_perception_event(World* w, Entity pawn, int ev, Entity actor, int sense, bool sensed, const float loc[3], float age) {
    if (!V.playing || V.w != w) return;
    Inst* in = inst_of(w, pawn);
    uint16_t kind = ev == AI_PERCEPTION_UPDATED ? BPK_EVENT_AI_PERCEPTION_UPDATED : BPK_EVENT_AI_PERCEPTION_FORGOTTEN;
    int32_t pc = in ? find_entry(in->cls, kind, NULL) : -1;
    if (pc < 0) return;
    BpValue* s = V.stage; // (the event's outputs)
    memset(s, 0, 5 * sizeof *s);
    set_ent(&s[0], actor);
    if (ev == AI_PERCEPTION_UPDATED) {
        set_str(&s[1], ai_sense_name(sense));
        s[2].v[0] = sensed ? 1.0f : 0.0f;
        memcpy(s[3].v, loc, 12);
        s[4].v[0] = age;
    }
    run((uint32_t)(in - insts()), (uint32_t)pc);
}

static int g_bt_cond = -1; // (Q24.8) the last Finish Condition Check's answer (-1: none)
static bool ai_bp_native(Inst* in, uint32_t kind, const BpValue* A, const BpValue* B, const BpValue* C, BpValue* D) {
    World* w = V.w;
    (void)C;
    switch (kind) {
    case BPK_AI_GET_PERCEIVED: { // Target (none: self), Sense -> Out Actors, Count
        Entity e = ent_of(A) ? ent_of(A) : in->e;
        AiPerceived p[AI_MAX_PERCEIVED];
        uint32_t n = ai_perceived(w, e, ai_sense_of(str_of(in, B)), p, AI_MAX_PERCEIVED);
        Arr* out = arr_get(D);
        if (out) out->count = 0;
        for (uint32_t i = 0; i < n && out; i++) {
            BpValue v;
            memset(&v, 0, sizeof v);
            set_ent(&v, p[i].actor);
            arr_push(in, out, &v);
        }
        memset(&D[1], 0, sizeof D[1]), D[1].v[0] = (float)n;
        return true;
    }
    case BPK_AI_MOVE_TO_LATENT: { // (Q24.8) Pawn, Destination, Target Actor, Acceptance Radius (np[0]): the request its OP_LATENT2 waits on
        Entity p = ent_of(A) ? ent_of(A) : in->e;
        V.ai_move.pawn = p;
        Entity goal = ent_of(C) != p ? ent_of(C) : ENTITY_NONE; // (an actor pin not wired reads self: no Target Actor)
        V.ai_move.req = V.editor_cs ? 0u : ai_move_request(w, p, B->v, goal, V.np[0].v[0]);
        return true;
    }
    case BPK_AI_STOP_MOVEMENT: ai_stop_movement(w, ent_of(A) ? ent_of(A) : in->e); return true;
    case BPK_BT_FINISH_EXECUTE: ai_bt_finish_execute(w, in->e, A->v[0] != 0.0f); return true;
    case BPK_BT_FINISH_CONDITION: g_bt_cond = A->v[0] != 0.0f ? 1 : 0; return true;
    default: return false;
    }
}

// (Q24.8) the Behavior Tree's Blueprint tasks and decorators (ai.h AiBtHooks): an actor of the class, its events run
static Entity bt_hook_spawn(World* w, const char* cls, Entity pawn) {
    BpAsset* c = bp_find_name(BPA_CLASS, cls);
    const CTransform* t = ecs_get(w, pawn, COMP_TRANSFORM);
    if (!c || !V.playing || V.w != w) return ENTITY_NONE;
    float at[3] = { 0, 0, -100000.0f }, rot[3] = { 0, 0, 0 };
    if (t) memcpy(at, t->location, 12);
    return bp_spawn(w, c, at, rot);
}
static void bt_hook_event(World* w, Entity task, Entity pawn, uint16_t kind) {
    if (!V.playing || V.w != w) return;
    Inst* in = inst_of(w, task);
    int32_t pc = in ? find_entry(in->cls, kind, NULL) : -1;
    if (pc < 0) return;
    BpValue* s = V.stage;
    memset(s, 0, 2 * sizeof *s);
    set_ent(&s[0], pawn), set_ent(&s[1], pawn); // (Owner Controller: no controllers here, the pawn itself)
    run((uint32_t)(in - insts()), (uint32_t)pc);
}
static void bt_hook_execute(World* w, Entity task, Entity pawn) { bt_hook_event(w, task, pawn, BPK_EVENT_BT_EXECUTE); }
static void bt_hook_abort(World* w, Entity task, Entity pawn) { bt_hook_event(w, task, pawn, BPK_EVENT_BT_ABORT); }
static bool bt_hook_condition(World* w, Entity deco, Entity pawn) {
    g_bt_cond = -1;
    bt_hook_event(w, deco, pawn, BPK_EVENT_BT_CONDITION);
    return g_bt_cond == 1; // (no Finish Condition Check: false)
}
