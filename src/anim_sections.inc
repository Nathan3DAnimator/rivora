// (Q23-3) Montage sections (anim.h): a section's link (its asset's next, or Set Next Section's) taken at its end, Jump
// to Section, the section a montage is in. Included by anim.c (after the instances).

int anim_montage_section_index(const AnimMontage* mo, const char* name) {
    for (uint32_t i = 0; mo && name && i < mo->nsections; i++)
        if (!_stricmp(mo->sections[i].name, name)) return (int)i;
    return -1;
}

// the section a time is in (the latest start at or before it; 0 before them all)
static int sec_at(const AnimMontage* mo, float t) {
    int s = 0;
    float best = -1e30f;
    for (uint32_t i = 0; i < mo->nsections; i++)
        if (mo->sections[i].start <= t + 1e-5f && mo->sections[i].start > best) best = mo->sections[i].start, s = (int)i;
    return s;
}
// its end: the next start after it, else the clip's end
static float sec_end(const AnimMontage* mo, float len, int s) {
    float st = mo->nsections ? mo->sections[s].start : 0.0f, e = len;
    for (uint32_t i = 0; i < mo->nsections; i++)
        if (mo->sections[i].start > st + 1e-5f && mo->sections[i].start < e) e = mo->sections[i].start;
    return e;
}
// what follows a section: a section's index, -1 the end, -3 on into the next in time (no link)
static int sec_link(const AnimMontage* mo, const int8_t* next, int s) {
    if (next && s >= 0 && s < 8 && next[s] != -2) return next[s];
    const char* n = mo->nsections ? mo->sections[s].next : "";
    if (!n[0]) return -3;
    if (!_stricmp(n, "End")) return -1;
    int k = anim_montage_section_index(mo, n);
    return k >= 0 ? k : -3;
}

float anim_montage_advance(const AnimMontage* mo, const int8_t* next, float len, float t, float dt, float* cut, float* resume) {
    *cut = *resume = -1.0f;
    float t1 = t + dt;
    if (!mo || mo->nsections < 1 || dt <= 0.0f) return t1;
    int s = sec_at(mo, t);
    float e = sec_end(mo, len, s);
    if (t1 < e - 1e-6f) return t1;
    int l = sec_link(mo, next, s);
    if (l == -3) return t1;          // (on into the next section, or past the clip's end: the montage ends)
    if (l == -1) return fmaxf(e, t); // (the end: held at its section's end, the caller ends it)
    float over = t1 - e, st = mo->sections[l].start, span = sec_end(mo, len, l) - st;
    if (span > 1e-4f) over = fmodf(over, span); // (a long frame over a short loop)
    *cut = e, *resume = st;
    return st + over;
}

// the section the actor's montage stands in and whether it ends the montage at its end (link End) - the step's
static void sec_state(const AnimInst* in, float len, float* end, bool* ends_here, bool* jumps) {
    int s = sec_at(in->montage, in->mtime), l = sec_link(in->montage, in->mnext, s);
    *end = sec_end(in->montage, len, s), *ends_here = l == -1, *jumps = l >= 0;
}

static void sec_reset(AnimInst* in) { memset(in->mnext, -2, sizeof in->mnext); }

bool anim_play_montage_section(World* w, Entity actor, const char* montage, float rate, const char* section) {
    if (!anim_play_montage(w, actor, montage, rate)) return false;
    return !section || !section[0] || anim_montage_jump_to_section(w, actor, section);
}

bool anim_montage_jump_to_section(World* w, Entity actor, const char* section) {
    AnimInst* in = inst_of_actor(w, actor);
    if (!in || !in->montage) return false;
    int k = anim_montage_section_index(in->montage, section);
    if (k < 0) return false;
    in->mtime = in->montage->sections[k].start;
    in->mstopping = false, in->mcut = false; // (a jump back from its end: it plays on)
    struct ComboState* c = combo_of(actor ? actor : in->e, false);
    if (c) c->open = 0, c->input_t = -1.0f, c->stop_at = -1.0f; // (its windows start over)
    return true;
}

bool anim_montage_set_next_section(World* w, Entity actor, const char* from, const char* to) {
    AnimInst* in = inst_of_actor(w, actor);
    if (!in || !in->montage) return false;
    int a = anim_montage_section_index(in->montage, from);
    int b = to && !_stricmp(to, "End") ? -1 : anim_montage_section_index(in->montage, to);
    if (a < 0 || a >= 8 || (b < 0 && !(to && !_stricmp(to, "End")))) return false;
    in->mnext[a] = (int8_t)b;
    return true;
}

const char* anim_montage_current_section(World* w, Entity actor) {
    AnimInst* in = inst_of_actor(w, actor);
    if (!in || !in->montage || !in->montage->nsections) return NULL;
    return in->montage->sections[sec_at(in->montage, in->mtime)].name;
}

// (Q23-11) Get Curve Value: the curve the actor's last pose carried (blended with the poses that had it)
float anim_curve_value(World* w, Entity actor, const char* name, bool* found) {
    if (found) *found = false;
    AnimInst* in = name && name[0] ? inst_of_actor(w, actor) : NULL;
    if (!in || !in->mesh) return 0.0f;
    int slot = anim_morph_index(in->mesh, name);
    if (slot < 0) {
        int g = gcurve_index(name, false);
        if (g < 0 || in->mesh->nmorphs > GCURVE_FIRST) return 0.0f;
        slot = GCURVE_FIRST + g;
    }
    if (!((in->curve_set >> slot) & 1u)) return 0.0f;
    if (found) *found = true;
    return in->curve_w[slot];
}
void anim_apply_additive(const AnimXf* ref, const AnimXf* add, float a, uint32_t nb, AnimXf* out) {
    for (uint32_t b = 0; b < nb; b++) {
        float inv[4] = { -ref[b].q[0], -ref[b].q[1], -ref[b].q[2], ref[b].q[3] }, d[4], id[4] = { 0, 0, 0, 1 }, dq[4], r[4];
        q_mul(add[b].q, inv, d);
        q_nlerp(id, d, a, dq);
        q_mul(dq, out[b].q, r);
        memcpy(out[b].q, r, sizeof r);
        for (int k = 0; k < 3; k++) out[b].t[k] += (add[b].t[k] - ref[b].t[k]) * a;
    }
}