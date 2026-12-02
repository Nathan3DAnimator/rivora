// (N5, lote 3 fazenda; notas-dev/veiculos.md "Peças com vida") A vehicle's parts as components with a life, taken off
// and put back in play. Included by vehicle.c after vehicle_bin.inc (VState, place() and the step's hooks are there).
//  - each part has its health (1 new .. 0 broken) and what it did (vehicle_sim.inc's step counts it: meters rolled or
//    dragged through the soil, kJ of work, hours running, its load now). Broken: a wheel goes flat (a fifth of its radius,
//    little grip, it drags), an engine stalls (a worn one has less power), a gearbox gives no drive, a tool works no
//    more. What wears it and how fast is the plugins' (Farm: Wear & Parts): the engine only keeps the numbers;
//  - taken off (vehicle_part_detach): its component hidden, a loose actor made in its place (the same mesh, material and
//    scale, a rigid body of the part's mass: it falls and lies on the ground); that corner of the vehicle rests on it no
//    more (a wheel: no force; the chassis sags onto the others);
//  - put back (vehicle_part_attach): that loose actor (or a spare made by vehicle_part_spare) destroyed and the part in
//    its place again, at the health it brings (1: new). Nothing allocates per frame; the loose actors are the Play's
//    (the snapshot takes them away on Stop).

static float part_mass(const VehicleAsset* a, const VehPart* p) { // kg (a tire and rim by its size; the rest by kind)
    switch (p->kind) {
    case VP_WHEEL: { float r = p->p[0] / 40.0f; return fmaxf(12.0f, 40.0f * r * r * fmaxf(p->p[1], 10.0f) / 25.0f); }
    case VP_ENGINE: return fmaxf(a->mass * 0.08f, 60.0f);
    case VP_GEARBOX: return fmaxf(a->mass * 0.04f, 30.0f);
    case VP_TOOL: return fmaxf(p->p[1] * 0.3f, 20.0f);
    default: return 20.0f;
    }
}

// a loose actor shaped as the part's component (its world place now), a rigid body that falls
static Entity loose_make(World* w, VState* s, uint32_t i, const float* at) {
    const VehPart* p = &s->a->parts[i];
    Entity ce = s->part_ent[i];
    const CTransform* ct = ce && ecs_alive(w, ce) ? ecs_get(w, ce, COMP_TRANSFORM) : NULL;
    const CStaticMesh* cm = ct ? ecs_get(w, ce, COMP_STATIC_MESH) : NULL;
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_STATIC_MESH) | COMP_BIT(COMP_RIGID_BODY));
    if (!e) return ENTITY_NONE;
    const CName* vn = ecs_get(w, s->e, COMP_NAME);
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s_%s", vn ? vn->text : "Vehicle", p->name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    CStaticMesh* m = ecs_get(w, e, COMP_STATIC_MESH);
    if (ct) memcpy(t->location, ct->location, 12), memcpy(t->rotation, ct->rotation, 12), memcpy(t->scale, ct->scale, 12);
    else { // (no component: a basic shape of its kind at the part's place)
        const CTransform* vt = ecs_get(w, s->e, COMP_TRANSFORM);
        Mat R = qmat(s->q);
        Vec pw = vadd(vmul(vof(vt->location), 0.01f), mv(&R, vmul(vof(p->pos), 0.01f)));
        t->location[0] = pw.x * 100.0f, t->location[1] = pw.y * 100.0f, t->location[2] = pw.z * 100.0f;
        float d = p->kind == VP_WHEEL ? p->p[0] / 50.0f : 0.5f;
        t->scale[0] = t->scale[1] = t->scale[2] = d;
    }
    if (at) memcpy(t->location, at, 12);
    t->flags = MOBILITY_MOVABLE;
    if (cm) *m = *cm;
    else m->mesh = p->kind == VP_WHEEL ? SHAPE_CYLINDER : SHAPE_CUBE, m->base_color[0] = m->base_color[1] = m->base_color[2] = 0.08f, m->roughness = 0.8f, m->uv_scale = 1.0f, m->cast_shadow = 1;
    CRigidBody* rb = ecs_get(w, e, COMP_RIGID_BODY);
    memset(rb, 0, sizeof *rb);
    rb->simulate = 1, rb->enable_gravity = 1, rb->mass = part_mass(s->a, p);
    rb->linear_damping = 0.05f, rb->angular_damping = 0.2f, rb->friction = 0.8f, rb->restitution = 0.1f;
    rb->collision_shape = p->kind == VP_WHEEL ? COLSHAPE_AUTO : COLSHAPE_BOX;
    Vec pv = vadd(s->v, vcross(s->w, vsub(vmul(vof(t->location), 0.01f), s->x))); // (it leaves moving as it was)
    rb->velocity[0] = pv.x * 100.0f, rb->velocity[1] = pv.y * 100.0f, rb->velocity[2] = pv.z * 100.0f;
    return e;
}
static void comp_hidden(World* w, Entity ce, bool hidden) {
    CTransform* t = ce && ecs_alive(w, ce) ? ecs_get(w, ce, COMP_TRANSFORM) : NULL;
    if (!t) return;
    t->flags = hidden ? t->flags | TRANSFORM_HIDDEN_GAME : t->flags & ~TRANSFORM_HIDDEN_GAME;
    ecs_touch(w, ce);
}

static VState* parts_of(World* w, Entity v, int part) {
    VState* s = VS.playing ? state_of(v) : NULL;
    (void)w;
    return s && part >= 0 && (uint32_t)part < s->a->nparts ? s : NULL;
}
int vehicle_part_index(World* w, Entity v, const char* part) {
    (void)w;
    VState* s = VS.playing ? state_of(v) : NULL;
    if (s) return part ? part_named(s->a, part) : -1;
    const CVehicle* c = ecs_alive(w, v) ? ecs_get(w, v, COMP_VEHICLE) : NULL;
    const VehicleAsset* a = c ? veh_find(c->asset) : NULL;
    return a && part ? part_named(a, part) : -1;
}
uint32_t vehicle_part_count(World* w, Entity v) {
    VState* s = VS.playing ? state_of(v) : NULL;
    if (s) return s->a->nparts;
    const CVehicle* c = ecs_alive(w, v) ? ecs_get(w, v, COMP_VEHICLE) : NULL;
    const VehicleAsset* a = c ? veh_find(c->asset) : NULL;
    return a ? a->nparts : 0u;
}
bool vehicle_part_state(World* w, Entity v, int part, VehPartState* o) {
    VState* s = parts_of(w, v, part);
    if (!s || !o) return false;
    memset(o, 0, sizeof *o);
    const VehPart* p = &s->a->parts[part];
    o->kind = p->kind, o->name = p->name;
    o->health = s->part_hp[part], o->off = s->part_off[part] != 0, o->broken = s->part_hp[part] <= 0.0f;
    o->use_m = s->part_use_m[part], o->use_kj = s->part_use_kj[part], o->use_h = s->part_use_h[part], o->load = s->part_load[part];
    o->loose = s->part_loose[part] && ecs_alive(w, s->part_loose[part]) ? s->part_loose[part] : ENTITY_NONE;
    o->mass = part_mass(s->a, p), o->comp = s->part_ent[part];
    // where it sits on the vehicle now (world cm): its component's place, else the part's point
    const CTransform* ct = s->part_ent[part] ? ecs_get(w, s->part_ent[part], COMP_TRANSFORM) : NULL;
    if (ct) memcpy(o->pos, ct->location, 12);
    else {
        const CTransform* vt = ecs_get(w, s->e, COMP_TRANSFORM);
        Mat R = qmat(s->q);
        Vec pw = vadd(vmul(vof(vt->location), 0.01f), mv(&R, vmul(vof(p->pos), 0.01f)));
        o->pos[0] = pw.x * 100.0f, o->pos[1] = pw.y * 100.0f, o->pos[2] = pw.z * 100.0f;
    }
    return true;
}
void vehicle_part_set_health(World* w, Entity v, int part, float hp) {
    VState* s = parts_of(w, v, part);
    if (s) s->part_hp[part] = clampf(hp, 0.0f, 1.0f);
}
void vehicle_part_reset_use(World* w, Entity v, int part) {
    VState* s = parts_of(w, v, part);
    if (s) s->part_use_m[part] = s->part_use_kj[part] = s->part_use_h[part] = 0.0f;
}
Entity vehicle_part_detach(World* w, Entity v, int part) {
    VState* s = parts_of(w, v, part);
    if (!s || s->part_off[part]) return ENTITY_NONE;
    Entity e = loose_make(w, s, (uint32_t)part, NULL);
    if (!e) return ENTITY_NONE;
    s->part_off[part] = 1, s->part_loose[part] = e;
    comp_hidden(w, s->part_ent[part], true);
    return e;
}
Entity vehicle_part_spare(World* w, Entity v, int part, const float at[3]) {
    VState* s = parts_of(w, v, part);
    if (!s || !at) return ENTITY_NONE;
    Entity e = loose_make(w, s, (uint32_t)part, at);
    if (e) {
        CRigidBody* rb = ecs_get(w, e, COMP_RIGID_BODY);
        memset(rb->velocity, 0, sizeof rb->velocity);
        CName* n = ecs_get(w, e, COMP_NAME);
        size_t l = strlen(n->text);
        snprintf(n->text + l, RE_NAME_MAX - l, "%s", "_New");
    }
    return e;
}
bool vehicle_part_attach(World* w, Entity v, int part, Entity piece, float health) {
    VState* s = parts_of(w, v, part);
    if (!s || !s->part_off[part]) return false;
    if (piece && ecs_alive(w, piece)) ecs_destroy(w, piece); // (it is the vehicle's again; a spare put on: the old one stays where it lies)
    s->part_loose[part] = ENTITY_NONE;
    s->part_off[part] = 0, s->part_hp[part] = clampf(health, 0.0f, 1.0f), s->part_said[part] = 0;
    s->part_use_m[part] = s->part_use_kj[part] = s->part_use_h[part] = 0.0f;
    s->wh[part].comp = s->wh[part].comp_prev = 0.0f, s->wh[part].omega = 0.0f;
    comp_hidden(w, s->part_ent[part], false);
    return true;
}
void vehicle_set_power_scale(World* w, Entity v, float scale) {
    (void)w;
    VState* s = VS.playing ? state_of(v) : NULL;
    if (s) s->power_scale = clampf(scale, 0.0f, 2.0f);
}

// (S11) a workshop's lift: held (still, its wheels free) and raised rise cm above where it stood when it was taken; let go
void vehicle_hold(World* w, Entity v, bool on, float rise_cm) {
    (void)w;
    VState* s = VS.playing ? state_of(v) : NULL;
    if (!s) return;
    if (on && !s->held) s->hold_base = s->x.z;
    if (!on && s->held) s->v = vv(0, 0, 0), s->w = vv(0, 0, 0);
    s->held = on, s->hold_z = s->hold_base + fmaxf(rise_cm, 0.0f) * 0.01f;
}
bool vehicle_held(World* w, Entity v, float* rise_cm) {
    (void)w;
    VState* s = VS.playing ? state_of(v) : NULL;
    if (rise_cm) *rise_cm = s && s->held ? (s->x.z - s->hold_base) * 100.0f : 0.0f;
    return s && s->held;
}
// (S18) the cab view: the eye at seat (cm, in the vehicle), free look; off: the chase camera
void vehicle_set_cab_view(World* w, Entity v, bool on, const float seat[3]) {
    (void)w;
    VState* s = VS.playing ? state_of(v) : NULL;
    if (!s) return;
    if (on && !s->cab_on) s->cam_yaw_off = 0.0f, s->cab_pitch = -8.0f;
    s->cab_on = on;
    if (seat) memcpy(s->cab_seat, seat, 12);
}
// the player's view from the cab of the vehicle it drives: the ray through the middle of the screen, the left button
bool vehicle_cab_ray(World* w, float o[3], float d[3], bool* down) {
    for (uint32_t i = 0; VS.playing && i < VS.n; i++) {
        VState* s = VS.s[i];
        float yaw, pitch;
        if (!s->player_drives || !s->cab_on || !vehicle_camera(w, s->e, o, &yaw, &pitch)) continue;
        float yr = yaw * (VS_PI / 180.0f), pr = pitch * (VS_PI / 180.0f);
        d[0] = cosf(pr) * cosf(yr), d[1] = cosf(pr) * sinf(yr), d[2] = sinf(pr);
        if (down) *down = bp_key_held(500);
        return true;
    }
    return false;
}
// (S18) a component of the vehicle's actor (a cab's dashboard: a Plane that rides with it): its entity
Entity vehicle_add_component(World* w, Entity v, const char* name, int shape, const float loc[3], const float rot[3], const float scale[3]) {
    static const float grey[3] = { 0.5f, 0.5f, 0.5f };
    return ecs_alive(w, v) ? component(w, v, 0, name, shape, loc, rot, scale, grey, 0.0f, 0.6f) : ENTITY_NONE;
}
// (S31) a machine's options: its tires (grip on the ground, width: wider sinks less and shows wider), ballast (kg); its paint
// (every component's color but its wheels')
void vehicle_tires(World* w, Entity v, float grip, float width) {
    (void)w;
    VState* s = VS.playing ? state_of(v) : NULL;
    if (s) s->tire_grip = clampf(grip, 0.2f, 2.0f), s->tire_width = clampf(width, 0.5f, 2.5f);
}
void vehicle_ballast(World* w, Entity v, float kg) {
    (void)w;
    VState* s = VS.playing ? state_of(v) : NULL;
    if (s) s->ballast_kg = fmaxf(kg, 0.0f);
}
bool vehicle_paint(World* w, Entity v, const float rgb[3]) {
    VState* s = VS.playing ? state_of(v) : NULL;
    if (!rgb || !ecs_alive(w, v)) return false;
    uint32_t n = 0;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        EcsArchetype* ar = &w->archetypes[ai];
        const uint64_t need = COMP_BIT(COMP_ATTACH) | COMP_BIT(COMP_STATIC_MESH);
        if ((ar->mask & need) != need || !ar->count) continue;
        const CAttach* at = ecs_arch_column(ar, COMP_ATTACH);
        CStaticMesh* m = ecs_arch_column(ar, COMP_STATIC_MESH);
        const Entity* ents = ecs_arch_entities(ar);
        for (uint32_t r = 0; r < ar->count; r++) {
            if (at[r].owner != v || m[r].widget) continue;
            bool wheel = false;
            for (uint32_t k = 0; s && k < s->a->nparts && !wheel; k++) wheel = s->part_ent[k] == ents[r] && s->a->parts[k].kind == VP_WHEEL;
            const CName* nm = ecs_get(w, ents[r], COMP_NAME);
            if (wheel || (nm && (strstr(nm->text, "Wheel") || strstr(nm->text, "Tire")))) continue;
            memcpy(m[r].base_color, rgb, 12), m[r].material = 0;
            ecs_touch(w, ents[r]), n++;
        }
    }
    return n > 0;
}

// (lote 5 fazenda) S26's autopilot: steer (-1..1) and throttle (0..1; below 0 the brake) over the driver's while on; S30's
// winch, a tow: a force (N, world) at a point (world cm) on the chassis this frame (its torque about the center of mass)
void vehicle_override(World* w, Entity v, bool on, float steer, float throttle) {
    (void)w;
    VState* s = VS.playing ? state_of(v) : NULL;
    if (s) s->ov_on = on, s->ov_steer = clampf(steer, -1.0f, 1.0f), s->ov_throttle = clampf(throttle, -1.0f, 1.0f);
}
bool vehicle_add_force(World* w, Entity v, const float force_n[3], const float at[3]) {
    (void)w;
    VState* s = VS.playing && force_n ? state_of(v) : NULL;
    if (!s) return false;
    Vec f = vv(force_n[0], force_n[1], force_n[2]);
    s->ext_f = vadd(s->ext_f, f);
    if (at) s->ext_t = vadd(s->ext_t, vcross(vsub(vv(at[0] * 0.01f, at[1] * 0.01f, at[2] * 0.01f), s->x), f));
    return true;
}

// (N14, S19) the clutch, the manual gearbox, the drivetrain's state
void vehicle_set_clutch(World* w, Entity v, float pedal) {
    (void)w;
    VState* s = VS.playing ? state_of(v) : NULL;
    if (!s) return;
    s->clutch_ctl = pedal >= 0.0f, s->clutch = clampf(pedal, 0.0f, 1.0f);
}
void vehicle_set_manual(World* w, Entity v, bool on) {
    (void)w;
    VState* s = VS.playing ? state_of(v) : NULL;
    if (s) s->manual = on;
}
bool vehicle_drivetrain(World* w, Entity v, float out[8]) {
    (void)w;
    VState* s = VS.playing && out ? state_of(v) : NULL;
    if (!s) return false;
    const VehPart* eng = NULL;
    for (uint32_t i = 0; i < s->a->nparts && !eng; i++)
        if (s->a->parts[i].kind == VP_ENGINE) eng = &s->a->parts[i];
    Mat R = qmat(s->q);
    out[0] = s->manual, out[1] = s->clutch_ctl ? s->clutch : 0.0f, out[2] = s->stalled, out[3] = eng ? eng->p[3] : 0.0f, out[4] = eng ? eng->p[2] : 0.0f;
    out[5] = (float)s->a->ngears, out[6] = s->engine_on, out[7] = vdot(s->v, mv(&R, vv(1, 0, 0))) * 3.6f;
    return true;
}
