// (2026-11-26, Q24.4) Included by ai.c after the agents: Unreal's AI Perception in full (ai.h "Perception"). Each agent
// keeps up to AI_MAX_PERCEIVED actors with, per sense, how long ago it sensed them; sight is sensed while seen, a noise
// and a hit for a moment; each sense ages from then and the actor is forgotten once every sense that sensed it is past
// its Max Age. The Blueprints hear of it through the hook (bp_vm.c): On Target Perception Updated / Forgotten.

static AiPerceptionHook g_perc_hook;
void ai_set_perception_hook(AiPerceptionHook fn) { g_perc_hook = fn; }

const char* ai_sense_name(int sense) {
    static const char* const N[AI_SENSE_COUNT] = { "Sight", "Hearing", "Damage" };
    return sense >= 0 && sense < AI_SENSE_COUNT ? N[sense] : "";
}
int ai_sense_of(const char* name) {
    for (int s = 0; name && name[0] && s < AI_SENSE_COUNT; s++)
        if (!_stricmp(name, ai_sense_name(s))) return s;
    return -1;
}

// its team: its AI's, else its AI.Team.<n> tag; the player without either: -1 (everyone's enemy, as before)
int ai_team_of(World* w, Entity e) {
    const CAIAgent* c = ecs_get(w, e, COMP_AI_AGENT);
    if (c && c->team) return (int)c->team;
    const CGameplayTags* g = ecs_get(w, e, COMP_GAMEPLAY_TAGS);
    for (uint32_t i = 0; g && i < g->count && i < GT_MAX_TAGS; i++)
        if (!_strnicmp(g->tags[i], "AI.Team.", 8)) return atoi(g->tags[i] + 8);
    if (c) return 0;
    return e == bp_player(w) ? -1 : 0;
}
int ai_affiliation(World* w, Entity agent, Entity other) {
    int ta = ai_team_of(w, agent), tb = ai_team_of(w, other);
    if (tb < 0) return ta < 0 ? AI_AFF_FRIENDLY : AI_AFF_HOSTILE; // (the player)
    if (ta <= 0 || tb == 0) return AI_AFF_NEUTRAL;                // (team 0 ignores the others; no team: neutral)
    return ta == tb ? AI_AFF_FRIENDLY : AI_AFF_HOSTILE;
}
static bool perc_detects(const CAIAgent* c, int aff) {
    uint32_t m = c->detect ? c->detect : (AI_DETECT_ENEMIES | AI_DETECT_NEUTRALS);
    return (m & (aff == AI_AFF_HOSTILE ? AI_DETECT_ENEMIES : aff == AI_AFF_NEUTRAL ? AI_DETECT_NEUTRALS : AI_DETECT_FRIENDLIES)) != 0;
}
static float perc_max_age(const CAIAgent* c, int sense) {
    float m = c->max_age[sense];
    if (m > 0.0f) return m;
    return sense == AI_SENSE_SIGHT ? (c->lose_sight_time > 0.0f ? c->lose_sight_time : 6.0f) : sense == AI_SENSE_HEARING ? 4.0f : 5.0f;
}
static void perc_event(World* w, Agent* a, int ev, const AiPerceived* p, int sense, bool sensed) {
    if (ev == AI_PERCEPTION_UPDATED) R.stats.perception_updated++;
    else R.stats.perception_forgotten++;
    if (vlog_recording()) { // (Q24.7) what it perceives: a line to it
        const CName* nm = ecs_get(w, p->actor, COMP_NAME);
        char lb[VLOG_TEXT_LEN];
        if (ev == AI_PERCEPTION_UPDATED) snprintf(lb, sizeof lb, "%s: %s %s", ai_sense_name(sense), nm ? nm->text : "?", sensed ? "sensed" : "lost");
        else snprintf(lb, sizeof lb, "forgot %s", nm ? nm->text : "?");
        const CTransform* t = ecs_get(w, a->pawn, COMP_TRANSFORM);
        if (t && ev == AI_PERCEPTION_UPDATED) vlog_arrow(a->pawn, VLOG_CAT_PERCEPTION, t->location, p->loc, sensed ? 0xFF66FF66u : 0xFF888888u, lb);
        else vlog_text(a->pawn, VLOG_CAT_PERCEPTION, 0xFF888888u, "%s", lb);
    }
    if (g_perc_hook) g_perc_hook(w, a->pawn, ev, p->actor, sense, sensed, p->loc, sense >= 0 ? p->age[sense] : 0.0f);
}
static AiPerceived* perc_find(Agent* a, Entity e) {
    for (uint32_t i = 0; i < a->nperc; i++)
        if (a->perc[i].actor == e) return &a->perc[i];
    return NULL;
}
// a sense senses e now (at loc): its entry made (full: the oldest one replaced), its age 0, the event when it starts
// (sight) or each time (a noise, a hit)
static void perc_sense(World* w, Agent* a, Entity e, int aff, int sense, const float loc[3]) {
    AiPerceived* p = perc_find(a, e);
    if (!p) {
        if (a->nperc < AI_MAX_PERCEIVED) p = &a->perc[a->nperc++];
        else { // (the one sensed longest ago)
            float worst = -1.0f;
            for (uint32_t i = 0; i < a->nperc; i++) {
                float young = 1e30f;
                for (int s = 0; s < AI_SENSE_COUNT; s++)
                    if (a->perc[i].ever & (1u << s)) young = fminf(young, a->perc[i].age[s]);
                if (young > worst) worst = young, p = &a->perc[i];
            }
        }
        memset(p, 0, sizeof *p);
        p->actor = e;
        for (int s = 0; s < AI_SENSE_COUNT; s++) p->age[s] = 1e9f;
    }
    bool was = (p->sensed & (1u << sense)) != 0;
    p->affiliation = (uint8_t)aff;
    p->sensed |= (uint8_t)(1u << sense), p->ever |= (uint8_t)(1u << sense);
    p->age[sense] = 0.0f;
    memcpy(p->loc, loc, 12);
    if (!was || sense != AI_SENSE_SIGHT) perc_event(w, a, AI_PERCEPTION_UPDATED, p, sense, true);
}
// after a look (dt: the time since the last): sight stops where seen[] says so (an event), a noise and a hit end at
// once (they were a moment), every sense ages, and what no sense still remembers is forgotten (an event)
static void perc_age(World* w, Agent* a, const CAIAgent* c, float dt, const Entity* seen, uint32_t nseen) {
    for (uint32_t i = 0; i < a->nperc;) {
        AiPerceived* p = &a->perc[i];
        bool alive = ecs_alive(w, p->actor);
        bool vis = false;
        for (uint32_t k = 0; k < nseen && !vis; k++) vis = seen[k] == p->actor;
        if ((p->sensed & 1u) && (!vis || !alive)) { // sight lost
            p->sensed &= (uint8_t)~1u;
            perc_event(w, a, AI_PERCEPTION_UPDATED, p, AI_SENSE_SIGHT, false);
        }
        bool any = false;
        for (int s = 0; s < AI_SENSE_COUNT; s++) {
            if (!(p->ever & (1u << s))) continue;
            if (s != AI_SENSE_SIGHT) p->sensed &= (uint8_t)~(1u << s); // (a moment: sensed when it came)
            if (!(p->sensed & (1u << s))) p->age[s] = fminf(p->age[s] + dt, perc_max_age(c, s));
            if ((p->sensed & (1u << s)) || p->age[s] < perc_max_age(c, s)) any = true;
        }
        if (!any || !alive) { // forgotten
            perc_event(w, a, AI_PERCEPTION_FORGOTTEN, p, -1, false);
            a->perc[i] = a->perc[--a->nperc];
            continue;
        }
        i++;
    }
}

uint32_t ai_perceived(World* w, Entity pawn, int sense, AiPerceived* out, uint32_t cap) {
    Agent* a = R.agents ? agent_of(w, pawn) : NULL;
    uint32_t n = 0;
    for (uint32_t i = 0; a && i < a->nperc; i++) {
        const AiPerceived* p = &a->perc[i];
        if (sense >= 0 && sense < AI_SENSE_COUNT && !(p->sensed & (1u << sense)) && sense == AI_SENSE_SIGHT) continue;
        if (sense > AI_SENSE_SIGHT && sense < AI_SENSE_COUNT && !(p->ever & (1u << sense))) continue; // (a noise / hit it still remembers)
        if (n < cap) out[n] = *p;
        n++;
    }
    return n < cap ? n : cap;
}

// the actors that are Stimuli Sources for sight (their tag), gathered once a frame
#define MAX_STIMULI 512
static Entity g_stim[MAX_STIMULI];
static uint32_t g_nstim;
static void stimuli_gather(World* w) { g_nstim = gt_find_actors(w, AI_STIMULI_SIGHT, true, g_stim, MAX_STIMULI); }
