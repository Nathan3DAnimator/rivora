// (2026-11-26, lote 3 terror, N9) Shapeshifting in the game (notas-dev/animacao.md "Trocar de forma em jogo"): an actor's
// Skeletal Mesh swapped for another while it plays, on the same instance (its Anim Blueprint, its montage, its time go
// on). Three things make it seamless:
//  - the live retarget: the old form's last pose is captured by its pose job and moved onto the new skeleton by an IK
//    Retargeter between the two (the project's, or one made by the rigs' roles the first time: retarget_live); the
//    sequences of the old skeleton the graph still plays go through the same retargeter as they're sampled (anim.c rt_of);
//  - the blend: the new form starts in that pose and eases into its own animation over Blend Time (smoothstep);
//  - the size: with Morph Size the new form starts at the old one's height and grows (or shrinks) to its own.
// The material: one given replaces its parts' and skins' (0: the new mesh's own); a Copy Form copies another actor's
// form, its parts' materials and its IK Rig / Physics Asset. The voice: a sound and a pitch per actor (Set Voice, Play
// Voice, Copy Voice): a shapeshifter speaks with the voice it copied.
// Read on the pose jobs (shift_pose: each instance its own slot), written on the main thread (anim_update: shift_main).
// No allocation: SHIFT_MAX slots (one per actor shifting at once) and VOICE_MAX voices.
#define SHIFT_MAX 8
#define VOICE_MAX 64
typedef struct ShiftSlot {
    Entity e;                    // the Skeletal Mesh entity (0: free)
    Entity copy;                 // a Copy Form's model (its parts' materials, its IK Rig / Physics Asset)
    uint32_t to_mesh, material;  // the new Skeletal Mesh; the material over its parts (0: its own)
    float blend, t;              // seconds; since the swap
    float s0, scale[3];          // Morph Size: the start's scale (old height / new) and the entity's own
    bool captured, swapped, morph;
    uint32_t nfrom, from_cap;
    AnimXf* from; // from_cap bones: the old form's pose (captured), then as the new skeleton's; made (main thread) when the
                  // shift is asked, for the bigger of the two skeletons; kept by the slot for the next one
} ShiftSlot;
static ShiftSlot g_shift[SHIFT_MAX];
static struct { Entity e; uint32_t sound; float pitch; } g_voice[VOICE_MAX];
static uint32_t g_nvoice;
static AnimShiftStats g_shift_stats;

// (lote 3 terror, T14) servo steps: an actor's pose updated only Steps a second, held between (a machine's jerky motion);
// Stall: the chance a step hangs two to four times as long (a joint that catches). Read by anim_update's loop
#define SERVO_MAX 32
static struct { Entity e; float fps, stall, hold; uint32_t steps, seed; } g_servo[SERVO_MAX];
static uint32_t g_nservo;
static int servo_slot(Entity e) {
    for (uint32_t i = 0; i < g_nservo; i++)
        if (g_servo[i].e == e) return (int)i;
    return -1;
}
// true: hold the pose this frame (its time keeps adding up: the next step catches up)
static bool servo_hold(const AnimInst* in) {
    if (!g_nservo) return false;
    int i = servo_slot(in->e);
    if (i < 0 && in->actor) i = servo_slot(in->actor);
    if (i < 0 || g_servo[i].fps <= 0.0f) return false;
    if (in->acc < g_servo[i].hold) return true;
    g_servo[i].seed = g_servo[i].seed * 1664525u + 1013904223u; // (the next step's length)
    float r = (float)(g_servo[i].seed >> 8) / 16777216.0f;
    g_servo[i].hold = (1.0f / g_servo[i].fps) * (r < g_servo[i].stall ? 2.0f + 2.0f * (r / fmaxf(g_servo[i].stall, 1e-4f)) : 1.0f);
    g_servo[i].steps++;
    return false;
}
uint32_t anim_servo(Entity actor, float steps_per_second, float stall) {
    int i = servo_slot(actor);
    if (i < 0) {
        if (steps_per_second <= 0.0f || g_nservo >= SERVO_MAX || !actor) return 0;
        i = (int)g_nservo++;
        memset(&g_servo[i], 0, sizeof g_servo[i]);
        g_servo[i].e = actor, g_servo[i].seed = actor * 2654435761u;
    }
    g_servo[i].fps = steps_per_second, g_servo[i].stall = fminf(fmaxf(stall, 0.0f), 1.0f);
    return g_servo[i].steps;
}

static void shift_reset(void) {
    for (int i = 0; i < SHIFT_MAX; i++) free(g_shift[i].from);
    memset(g_shift, 0, sizeof g_shift);
    g_nvoice = 0, g_nservo = 0;
}
static ShiftSlot* shift_of(Entity e) {
    for (int i = 0; i < SHIFT_MAX; i++)
        if (g_shift[i].e == e && e) return &g_shift[i];
    return NULL;
}
// a skeleton's height at its bind (cm): its bones' span on z
static float mesh_height(const SkelMesh* m) {
    float lo = 1e30f, hi = -1e30f;
    for (uint32_t b = 0; m && b < m->nbones; b++) lo = fminf(lo, m->bind_world[b][2][3]), hi = fmaxf(hi, m->bind_world[b][2][3]);
    return m && m->nbones && hi > lo ? hi - lo : 0.0f;
}

// (the pose jobs) the old form's pose kept; the new one blended from it
static void shift_pose(const AnimInst* in, const SkelMesh* m, AnimXf* pose) {
    ShiftSlot* s = shift_of(in->e);
    if (!s) return;
    if (!s->swapped) {
        if (!s->captured && s->from && s->from_cap >= m->nbones) memcpy(s->from, pose, sizeof(AnimXf) * m->nbones), s->nfrom = m->nbones, s->captured = true;
        return;
    }
    if (s->t < s->blend && s->nfrom == m->nbones) {
        float k = s->t / s->blend;
        anim_blend(s->from, pose, k * k * (3.0f - 2.0f * k), m->nbones, pose);
    }
}

static AnimInst* inst_of_entity(World* w, Entity e) {
    const CSkeletalMesh* c = ecs_get(w, e, COMP_SKELETAL_MESH);
    if (!c || !c->inst || c->inst > A.ninst) return NULL;
    AnimInst* in = &insts()[c->inst - 1];
    return in->e == e ? in : NULL;
}
static void set_materials(World* w, const AnimInst* in, uint32_t material, const AnimInst* like) {
    for (uint32_t i = 0; i < in->nparts + in->nskins; i++) {
        Entity pe = i < in->nparts ? in->parts[i] : in->skins[i - in->nparts];
        CStaticMesh* sm = ecs_get(w, pe, COMP_STATIC_MESH);
        if (!sm) continue;
        uint32_t mat = material;
        if (!mat && like) { // (a Copy Form: the model's part at the same place)
            Entity le = i < in->nparts ? (i < like->nparts ? like->parts[i] : 0) : (i - in->nparts < like->nskins ? like->skins[i - in->nparts] : 0);
            const CStaticMesh* lm = le ? ecs_get(w, le, COMP_STATIC_MESH) : NULL;
            if (lm) mat = lm->material, memcpy(sm->base_color, lm->base_color, 12), sm->roughness = lm->roughness, sm->metallic = lm->metallic;
        }
        if (mat) sm->material = mat;
        ecs_touch(w, pe);
    }
}

// (the main thread, before the pose jobs) the swap once the old pose is in; the size easing back after it
static void shift_main(World* w, float dt) {
    double t0 = re_time_seconds();
    bool any = false;
    for (int i = 0; i < SHIFT_MAX; i++) {
        ShiftSlot* s = &g_shift[i];
        if (!s->e) continue;
        any = true;
        AnimInst* in = ecs_alive(w, s->e) ? inst_of_entity(w, s->e) : NULL;
        if (!in) {
            s->e = 0;
            continue;
        }
        if (!s->swapped) {
            if (!s->captured) continue; // (its pose job hasn't run yet: far meshes pose every few frames)
            SkelMesh *old = in->mesh, *nw = anim_mesh(s->to_mesh);
            CSkeletalMesh* c = ecs_get(w, s->e, COMP_SKELETAL_MESH);
            if (!nw || !c) {
                s->e = 0;
                continue;
            }
            double ts = re_time_seconds();
            // the old pose as the new skeleton's (the live retarget)
            size_t tmk = anim_scratch_mark();
            AnimXf* tmp = anim_scratch_pose(nw->nbones);
            if (!tmp || s->from_cap < nw->nbones) { // (no room for the live retarget: the shift is dropped)
                anim_scratch_release(tmk);
                s->e = 0;
                continue;
            }
            const Retargeter* r = old && old != nw ? retarget_live(old, nw) : NULL;
            if (old == nw) memcpy(tmp, s->from, sizeof(AnimXf) * nw->nbones);
            else if (r && s->nfrom == old->nbones) retarget_pose(r, s->from, tmp);
            else
                for (uint32_t b = 0; b < nw->nbones; b++) tmp[b] = nw->bones[b].bind;
            memcpy(s->from, tmp, sizeof(AnimXf) * nw->nbones), s->nfrom = nw->nbones;
            anim_scratch_release(tmk);
            float h0 = mesh_height(old), h1 = mesh_height(nw);
            // the new form on the same instance
            const CSkeletalMesh* cc = s->copy && ecs_alive(w, s->copy) ? ecs_get(w, s->copy, COMP_SKELETAL_MESH) : NULL;
            c->mesh = s->to_mesh;
            if (cc) c->ik_rig = cc->ik_rig, c->physics_asset = cc->physics_asset, c->simulate = 0;
            else if (old != nw) c->ik_rig = 0, c->physics_asset = 0; // (made for the old skeleton)
            build_parts(w, s->e, c);
            in->mesh = nw;
            inst_fit(in); // (the new skeleton's bones in the instance's block, made again when it has more)
            clip_set(&in->single, in->single.seq, nw);
            if (in->mclip.seq) clip_set(&in->mclip, in->mclip.seq, nw);
            in->ik_for = NULL, in->inert_ok = false, in->slide_ok = false, in->mm.db = NULL;
            if (in->graph) in->has_upper = bone_mask(nw, in->graph->upper_bone, in->upper_mask);
            find_parts(w, in);
            if (in->nskins) skin_pal_room(skin_pal(s->e, true), nw->nbones);
            set_materials(w, in, s->material, s->copy ? inst_of_entity(w, s->copy) : NULL);
            CTransform* t = ecs_get(w, s->e, COMP_TRANSFORM);
            if (t) memcpy(s->scale, t->scale, 12);
            s->s0 = s->morph && h0 > 1.0f && h1 > 1.0f ? h0 / h1 : 1.0f;
            if (t && s->s0 != 1.0f)
                for (int k = 0; k < 3; k++) t->scale[k] = s->scale[k] * s->s0;
            s->swapped = true, s->t = 0.0f;
            g_shift_stats.swaps++, g_shift_stats.swap_ms += (re_time_seconds() - ts) * 1000.0;
            continue;
        }
        s->t += dt;
        float k = s->blend > 0.0f ? fminf(s->t / s->blend, 1.0f) : 1.0f;
        CTransform* t = ecs_get(w, s->e, COMP_TRANSFORM);
        if (t && s->s0 != 1.0f) {
            float f = s->s0 + (1.0f - s->s0) * k * k * (3.0f - 2.0f * k);
            for (int q = 0; q < 3; q++) t->scale[q] = s->scale[q] * f;
        }
        if (k >= 1.0f) s->e = 0; // (done: its own pose, its own size)
    }
    if (any) g_shift_stats.frames++, g_shift_stats.ms += (re_time_seconds() - t0) * 1000.0;
}

bool anim_shapeshift(World* w, Entity actor, uint32_t mesh, uint32_t material, float blend, bool morph_size) {
    Entity e = anim_mesh_entity(w, actor);
    if (!A.playing || !e || !anim_mesh(mesh)) return false;
    ShiftSlot* s = shift_of(e);
    for (int i = 0; !s && i < SHIFT_MAX; i++)
        if (!g_shift[i].e) s = &g_shift[i];
    if (!s) return false;
    if (s->e == e && s->swapped && s->s0 != 1.0f) { // (shifting again mid-blend: its own size first)
        CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
        if (t) memcpy(t->scale, s->scale, 12);
    }
    // the room for the old form's pose: the bigger of the two skeletons (the slot keeps it for its next shift)
    AnimInst* cur = inst_of_entity(w, e);
    uint32_t need = anim_mesh(mesh)->nbones;
    if (cur && cur->mesh && cur->mesh->nbones > need) need = cur->mesh->nbones;
    AnimXf* from = s->from;
    uint32_t from_cap = s->from_cap;
    if (!from || from_cap < need) {
        AnimXf* nf = realloc(from, sizeof(AnimXf) * (need ? need : 1u)); // (a shift's room: main thread, once per size)
        if (!nf) return false;
        from = nf, from_cap = need ? need : 1u;
    }
    memset(s, 0, sizeof *s);
    s->from = from, s->from_cap = from_cap;
    s->e = e, s->to_mesh = mesh, s->material = material, s->blend = blend > 0.0f ? blend : 0.0f, s->morph = morph_size;
    return true;
}
bool anim_shapeshift_copy(World* w, Entity actor, Entity from, float blend) {
    Entity fe = anim_mesh_entity(w, from);
    const CSkeletalMesh* fc = fe ? ecs_get(w, fe, COMP_SKELETAL_MESH) : NULL;
    if (!fc || !anim_shapeshift(w, actor, fc->mesh, 0, blend, true)) return false;
    shift_of(anim_mesh_entity(w, actor))->copy = fe;
    anim_voice_copy(actor, from);
    return true;
}
// by names (the nodes, the plugins): a Skeletal Mesh's name or "/Content/..." path; a material's name or path ("": its own)
bool anim_shapeshift_named(World* w, Entity actor, const char* mesh, const char* material, float blend, bool morph_size) {
    const SkelMesh* m = !mesh || !mesh[0] ? NULL : mesh[0] == '/' ? anim_mesh(anim_vpath_hash(mesh)) : anim_mesh_name(mesh);
    uint32_t mat = 0;
    if (material && material[0] == '/') mat = mat_vpath_hash(material);
    else if (material && material[0])
        for (uint32_t i = 0, n = mat_count(); i < n && !mat; i++) {
            const Material* q = mat_at(i);
            if (q && !strcmp(q->name, material)) mat = q->hash;
        }
    return m && anim_shapeshift(w, actor, m->hash, mat, blend, morph_size);
}
float anim_shapeshift_state(World* w, Entity actor) {
    const ShiftSlot* s = shift_of(anim_mesh_entity(w, actor));
    if (!s) return -1.0f;
    return !s->swapped ? 0.0f : s->blend > 0.0f ? fminf(s->t / s->blend, 1.0f) : 1.0f;
}
const AnimShiftStats* anim_shapeshift_stats(void) { return &g_shift_stats; }

// --- the voice ---
static int voice_slot(Entity e, bool make) {
    for (uint32_t i = 0; i < g_nvoice; i++)
        if (g_voice[i].e == e) return (int)i;
    if (!make || g_nvoice >= VOICE_MAX) return -1;
    g_voice[g_nvoice].e = e, g_voice[g_nvoice].sound = 0, g_voice[g_nvoice].pitch = 1.0f;
    return (int)g_nvoice++;
}
bool anim_voice_set(Entity actor, const char* sound, float pitch) {
    int i = actor ? voice_slot(actor, true) : -1;
    if (i < 0) return false;
    g_voice[i].sound = sound && sound[0] ? audio_sound_by_name(sound) : 0u;
    g_voice[i].pitch = pitch > 0.0f ? pitch : 1.0f;
    return g_voice[i].sound != 0;
}
bool anim_voice_get(Entity actor, uint32_t* sound, float* pitch) {
    int i = voice_slot(actor, false);
    if (i < 0) return false;
    if (sound) *sound = g_voice[i].sound;
    if (pitch) *pitch = g_voice[i].pitch;
    return true;
}
void anim_voice_copy(Entity dst, Entity src) {
    int s = voice_slot(src, false), d = s >= 0 ? voice_slot(dst, true) : -1;
    if (d >= 0) g_voice[d].sound = g_voice[s].sound, g_voice[d].pitch = g_voice[s].pitch;
}
uint32_t anim_voice_play(World* w, Entity actor, float volume) {
    int i = voice_slot(actor, false);
    if (i < 0 || !g_voice[i].sound || !ecs_alive(w, actor)) return 0;
    AudioPlay p;
    memset(&p, 0, sizeof p);
    p.sound = g_voice[i].sound, p.volume = volume > 0.0f ? volume : 1.0f, p.pitch = g_voice[i].pitch, p.bone = -1;
    p.spatial = true, p.follow = actor;
    const CTransform* t = ecs_get(w, actor, COMP_TRANSFORM);
    if (t) memcpy(p.pos, t->location, 12);
    return audio_play(&p);
}
