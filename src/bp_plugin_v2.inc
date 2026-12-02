// (2026-11-26, N1) Included at the end of bp_vm.c: a plugin's event (plugin_api.h fire_event) runs the Graphs' Plugin
// Event nodes of its name, on one actor (its instance and its Actor Components') or on every Blueprint, with the
// plugin's values as the node's outputs (a string made a play string).
static void plugin_event_bp(const PluginEvent* ev, uint32_t actor, const RePluginValue* vals, uint32_t n) {
    World* w = V.w;
    if (!V.playing || !w || !ev) return;
    BpValue args[8];
    memset(args, 0, sizeof args);
    for (uint32_t i = 0; i < ev->nout && i < 8 && i < n; i++) {
        uint8_t t = ev->out_type[i];
        if (t == PLUGIN_PT_STRING || t == PLUGIN_PT_NAME || t == PLUGIN_PT_OBJECT) set_str(&args[i], re_value_string(&vals[i]));
        else memcpy(args[i].v, vals[i].v, sizeof args[i].v);
    }
    for (uint32_t i = 0; i < V.ninst; i++) {
        Inst* in = &insts()[i];
        if (!in->alive || !ecs_alive(w, in->e)) continue;
        if (actor && in->e != actor && bp_component_owner(w, in->e) != actor) continue;
        for (uint32_t k = 0; k < in->cls->nentry; k++) {
            if (in->cls->entries_code[k].kind != BPK_EVENT_PLUGIN || strcmp(in->cls->entries_code[k].name, ev->name)) continue;
            memcpy(V.stage, args, sizeof args);
            run(i, in->cls->entries_code[k].pc);
        }
    }
}
