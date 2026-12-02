// (C1 / N11, net_coop.h NCOOP_VEHICLE; vehicle.c includes this after vehicle_parts.inc) A vehicle's state for the co-op:
// the server's write, a client's apply on its proxy, the proxy switch and the remote hook. Everything quantized as the wire
// carries it (both sides compare the same bytes). Nothing allocated.

static uint8_t q255(float v) { return (uint8_t)(clampf(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

// A wheel's suspension compression 0..1 of its travel (p[4], cm)
static float wheel_comp01(const VehPart* p, const WheelState* ws) {
    return p->p[4] > 0.01f && ws->down ? clampf(ws->comp * 100.0f / p->p[4], 0.0f, 1.0f) : 0.0f;
}
static bool part_moves(const VehPart* p) { return p->kind == VP_HINGE || p->kind == VP_SLIDER || p->kind == VP_PISTON; }

bool vehicle_net_write(World* w, Entity v, VehNetState* out) {
    VState* s = VS.playing && out ? state_of(v) : NULL;
    if (!s || !ecs_alive(w, v)) return false;
    memset(out, 0, sizeof *out);
    const VehicleAsset* a = s->a;
    out->engine_on = s->engine_on, out->pto_on = s->pto_on, out->manual = s->manual;
    out->nparts = (uint8_t)(a->nparts < VEH_MAX_PARTS ? a->nparts : VEH_MAX_PARTS);
    out->gear = (int8_t)clampf((float)s->gear, -127.0f, 127.0f);
    out->steer = (int8_t)lroundf(clampf(s->in.steer, -1.0f, 1.0f) * 127.0f);
    out->throttle = q255(s->in.throttle), out->brake = q255(s->in.brake);
    out->rpm = (uint16_t)clampf(s->rpm * 0.25f, 0.0f, 65535.0f);
    out->hitch_lift = s->hitch >= 0 ? q255(s->part_t[s->hitch]) : 0u;
    // who drives: the local player here (online_local_player + 1); a remote driver is net_coop.c's to fill in (it knows the peers)
    out->driver = s->player_drives && online_local_player() >= 0 ? (uint8_t)(online_local_player() + 1) : 0u;
    out->towed_by = hitched(s) ? online_net_key(w, s->leader->e) : 0u;
    for (uint32_t i = 0; i < out->nparts; i++) {
        const VehPart* p = &a->parts[i];
        if (part_moves(p)) out->part_value[i] = q255(s->part_t[i]);
        else if (p->kind == VP_WHEEL) out->part_value[i] = q255(wheel_comp01(p, &s->wh[i]));
        out->part_health[i] = q255(s->part_hp[i]);
        out->part_flags[i] = (uint8_t)((s->part_off[i] ? VEH_NET_OFF : 0u) | (s->part_hp[i] <= 0.0f ? VEH_NET_BROKEN : 0u));
    }
    return true;
}

void vehicle_net_apply(World* w, Entity v, const VehNetState* in) {
    VState* s = VS.playing && in ? state_of(v) : NULL;
    if (!s || !ecs_alive(w, v)) return;
    const VehicleAsset* a = s->a;
    s->engine_on = in->engine_on != 0, s->pto_on = in->pto_on != 0, s->manual = in->manual != 0;
    s->gear = in->gear, s->rpm = (float)in->rpm * 4.0f;
    s->in.steer = (float)in->steer / 127.0f, s->in.throttle = (float)in->throttle / 255.0f, s->in.brake = (float)in->brake / 255.0f;
    if (s->hitch >= 0) s->part_t[s->hitch] = s->part_goal[s->hitch] = (float)in->hitch_lift / 255.0f;
    // the hitch drawn joined: its tower (the replicated one; no joint is solved on a proxy)
    VState* tower = NULL;
    if (in->towed_by) {
        const Entity te = online_net_entity(w, in->towed_by);
        tower = te ? state_of(te) : NULL;
    }
    s->leader = tower != s ? tower : NULL;
    const uint32_t n = in->nparts < a->nparts ? in->nparts : a->nparts;
    for (uint32_t i = 0; i < n && i < VEH_MAX_PARTS; i++) {
        const VehPart* p = &a->parts[i];
        if (part_moves(p)) s->part_goal[i] = (float)in->part_value[i] / 255.0f; // (place() moves it there at its own speed)
        else if (p->kind == VP_WHEEL) {
            WheelState* ws = &s->wh[i];
            const float c01 = (float)in->part_value[i] / 255.0f;
            ws->down = c01 > 0.0f, ws->comp = c01 * p->p[4] * 0.01f;
        }
        s->part_hp[i] = (float)in->part_health[i] / 255.0f;
    }
    // the player is the driver here (the server seated it): possess the vehicle; no longer: back to the pawn
    const int me = online_local_player();
    const bool mine = in->driver && me >= 0 && in->driver == (uint8_t)(me + 1);
    const Entity player = bp_player(w);
    if (mine && player != v) enter_local(w, s, v);
    else if (!mine && player == v && s->proxy && s->driver) exit_local(w, s);
}

void vehicle_set_proxy(World* w, Entity v, bool on) {
    VState* s = VS.playing ? st(w, v) : NULL;
    if (!s) return;
    if (s->proxy == on) return;
    s->proxy = on, s->px_ok = false;
    if (!on) s->leader = NULL, s->v = vv(0, 0, 0), s->w = vv(0, 0, 0); // (simulating again from where the replication left it)
    if (on) { // (no forces on it from here: the contacts' state is the server's)
        s->v = vv(0, 0, 0), s->w = vv(0, 0, 0);
        for (uint32_t i = 0; i < s->a->nparts; i++) s->wh[i].soil = false;
    } else { // (the body from its transform: where the actor stands now)
        const CTransform* t = ecs_get(w, v, COMP_TRANSFORM);
        if (t) {
            const Mat R = rot_mat(t->rotation);
            s->q = matq(&R), s->x = vadd(vmul(vof(t->location), 0.01f), mv(&R, vmul(vof(s->a->com), 0.01f)));
        }
    }
}

void vehicle_set_remote(VehRemoteFn fn) { g_veh_remote = fn; }
