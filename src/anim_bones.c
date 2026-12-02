// No bone limit (anim_bones.h): a skeleton's block, the instances' size, the threads' pose scratch, the limit's error and
// the stats. Stage E1: the animation core runs on it (the cap ANIM_MAX_BONES still applies where the loaders cut).
#include "anim_bones.h"
#include "anim.h"
#include "i18n.h"
#include "platform.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ALIGN16(x) (((size_t)(x) + 15u) & ~(size_t)15u)
#define SCRATCH_SPARE 4u // threads beyond the pool's (a loader, the editor's): they take an arena too

static AnimBoneStats g_st;

// --- The check and the message ---

AnimBoneErr anim_bones_check(uint32_t nbones) {
    if (nbones > ANIM_BONE_LIMIT) {
        g_st.refused++;
        return ANIM_BONES_OVER_LIMIT;
    }
    return ANIM_BONES_OK;
}

const char* anim_bones_err_text(AnimBoneErr e, const char* name, uint32_t nbones, char* buf, size_t cap) {
    if (!buf || !cap) return "";
    const char* nm = name && name[0] ? name : "?";
    switch (e) {
    case ANIM_BONES_OK: buf[0] = 0; break;
    case ANIM_BONES_OVER_LIMIT:
        snprintf(buf, cap, TR("The skeleton %s has %u bones; the limit is %u bones per skeleton. Nothing of it was imported."), nm, nbones,
                 (uint32_t)ANIM_BONE_LIMIT);
        break;
    case ANIM_BONES_NO_MEMORY:
        snprintf(buf, cap, TR("The skeleton %s: no memory for %u bones (%.0f MB). Nothing of it was imported."), nm, nbones,
                 (double)anim_bones_memory(nbones, (uint32_t)re_pool_threads() + SCRATCH_SPARE, 4) / (1024.0 * 1024.0));
        break;
    case ANIM_BONES_BAD_PARENT:
        snprintf(buf, cap, TR("The skeleton %s: a bone comes before its parent (the file's order must be parents first)."), nm);
        break;
    default: buf[0] = 0; break;
    }
    return buf;
}

// --- The sizes ---

static size_t skel_bytes_of(uint32_t cap) { return ALIGN16((size_t)cap * sizeof(AnimBone)) + 2u * (size_t)cap * sizeof(float[3][4]); }

size_t anim_instance_bytes(uint32_t nbones, uint32_t nclips) {
    size_t words = ANIM_BONE_WORDS(nbones);
    size_t b = ALIGN16((size_t)ANIM_MAX_NODES * words * 8u);   // node masks
    b += ALIGN16((size_t)nbones * sizeof(AnimBoneId));          // mirror_of
    b += ALIGN16(words * 8u);                                   // upper_mask
    b += ALIGN16(3u * (size_t)nbones * sizeof(AnimXf));         // the inertialization's 3 poses
    b += ALIGN16((size_t)nclips * nbones * sizeof(AnimBoneId)); // the clip maps
    return b;
}

size_t anim_bones_memory(uint32_t nbones, uint32_t threads, uint32_t nclips) {
    return skel_bytes_of(nbones) + (size_t)threads * ANIM_SCRATCH_POSES * nbones * 48u + anim_instance_bytes(nbones, nclips);
}

// --- The threads' pose scratch ---

typedef struct Arena {
    uint8_t* base;
    size_t top;
} Arena;
static Arena* g_arena;
static uint32_t g_narena;
static size_t g_arena_cap;       // bytes of each
static uint32_t g_arena_bones;   // the bones they were made for
static uint32_t g_pending_bones; // a growth asked while a scratch was in use: done at the next reserve
static volatile int32_t g_next_arena;
static _Thread_local int32_t t_arena = -1;

static Arena* arena_here(void) {
    if (t_arena < 0) t_arena = re_atomic_add(&g_next_arena, 1) - 1;
    return (uint32_t)t_arena < g_narena ? &g_arena[t_arena] : NULL;
}

bool anim_scratch_reserve(uint32_t max_bones) {
    if (g_pending_bones > max_bones) max_bones = g_pending_bones;
    if (max_bones < 1u) max_bones = 1u;
    uint32_t threads = (uint32_t)re_pool_threads() + SCRATCH_SPARE;
    bool more_bones = max_bones > g_arena_bones, more_threads = threads > g_narena;
    if (!more_bones && !more_threads) return true;
    if (more_bones)
        for (uint32_t i = 0; i < g_narena; i++)
            if (g_arena[i].top) { // (a scratch is in use on this thread: its memory must not move; later)
                g_pending_bones = max_bones;
                more_bones = false;
            }
    if (!more_bones && !more_threads) return true;
    uint32_t bones = more_bones ? max_bones : g_arena_bones;
    uint32_t nthreads = more_threads ? threads : g_narena;
    size_t cap = (size_t)ANIM_SCRATCH_POSES * bones * 48u;
    Arena* na = calloc(nthreads, sizeof(Arena)); // (at a load, never in a steady frame)
    if (!na) return false;
    for (uint32_t i = 0; i < nthreads; i++) {
        if (i < g_narena && !more_bones) { // (kept: only more threads)
            na[i] = g_arena[i];
            continue;
        }
        na[i].base = calloc(1, cap);
        if (!na[i].base) {
            for (uint32_t k = 0; k < i; k++)
                if (!(k < g_narena && !more_bones)) free(na[k].base);
            free(na);
            return false;
        }
    }
    if (more_bones)
        for (uint32_t i = 0; i < g_narena; i++) free(g_arena[i].base);
    free(g_arena);
    g_arena = na, g_narena = nthreads, g_arena_cap = cap, g_arena_bones = bones;
    if (more_bones) g_pending_bones = 0;
    g_st.scratch_bytes = (uint64_t)nthreads * cap;
    g_st.scratch_grows++;
    return true;
}

void anim_scratch_shutdown(void) {
    for (uint32_t i = 0; i < g_narena; i++) free(g_arena[i].base);
    free(g_arena);
    g_arena = NULL, g_narena = 0, g_arena_cap = 0, g_arena_bones = 0, g_pending_bones = 0;
    g_st.scratch_bytes = 0;
}

size_t anim_scratch_mark(void) {
    Arena* a = arena_here();
    return a ? a->top : 0;
}
void anim_scratch_release(size_t mark) {
    Arena* a = arena_here();
    if (a && mark <= a->top) a->top = mark;
}
void* anim_scratch_take(size_t bytes) {
    Arena* a = arena_here();
    size_t n = ALIGN16(bytes ? bytes : 1u);
    if (!a || a->top + n > g_arena_cap) {
        static bool said;
        g_st.scratch_full++;
        if (!said) said = true, printf("[RealEngine] anim: the pose scratch is full (%u bones, %u arenas): that pose keeps its bind\n", g_arena_bones, g_narena);
        return NULL;
    }
    void* p = a->base + a->top;
    a->top += n;
    return p;
}
AnimXf* anim_scratch_pose(uint32_t nbones) { return anim_scratch_take((size_t)nbones * sizeof(AnimXf)); }
float (*anim_scratch_rows(uint32_t nbones))[3][4] { return anim_scratch_take((size_t)nbones * sizeof(float[3][4])); }
AnimBoneId* anim_scratch_ids(uint32_t nbones) { return anim_scratch_take((size_t)nbones * sizeof(AnimBoneId)); }
uint64_t* anim_scratch_mask(uint32_t nbones) {
    size_t n = (size_t)ANIM_BONE_WORDS(nbones) * 8u;
    uint64_t* p = anim_scratch_take(n);
    if (p) memset(p, 0, n);
    return p;
}

// --- A skeleton's block ---

AnimBoneErr anim_skel_reserve(SkelMesh* m, uint32_t nbones) {
    AnimBoneErr e = anim_bones_check(nbones);
    if (e != ANIM_BONES_OK) return e;
    if (nbones > g_st.max_bones) {
        if (!anim_scratch_reserve(nbones)) return g_st.refused++, ANIM_BONES_NO_MEMORY;
        g_st.max_bones = nbones;
    }
    if (nbones <= m->bone_cap && m->bones) return ANIM_BONES_OK;
    uint32_t cap = nbones ? nbones : 1u;
    uint8_t* blk = calloc(1, skel_bytes_of(cap)); // (a load, not a frame)
    if (!blk) return g_st.refused++, ANIM_BONES_NO_MEMORY;
    AnimBone* nb = (AnimBone*)blk;
    float(*nw)[3][4] = (float(*)[3][4])(blk + ALIGN16((size_t)cap * sizeof(AnimBone)));
    float(*ni)[3][4] = nw + cap;
    if (m->bones) {
        uint32_t keep = m->nbones < m->bone_cap ? m->nbones : m->bone_cap;
        if (keep > cap) keep = cap;
        memcpy(nb, m->bones, (size_t)keep * sizeof(AnimBone));
        memcpy(nw, m->bind_world, (size_t)keep * sizeof(float[3][4]));
        memcpy(ni, m->bind_inv, (size_t)keep * sizeof(float[3][4]));
        g_st.skel_bytes -= skel_bytes_of(m->bone_cap);
        free(m->bones);
    }
    m->bones = nb, m->bind_world = nw, m->bind_inv = ni, m->bone_cap = cap;
    g_st.skel_bytes += skel_bytes_of(cap);
    return ANIM_BONES_OK;
}

void anim_skel_release(SkelMesh* m) {
    if (!m || !m->bones) return;
    g_st.skel_bytes -= skel_bytes_of(m->bone_cap);
    free(m->bones);
    m->bones = NULL, m->bind_world = NULL, m->bind_inv = NULL, m->bone_cap = 0;
}

AnimBoneErr anim_skel_copy(SkelMesh* dst, const SkelMesh* src) {
    if (dst == src) return ANIM_BONES_OK;
    anim_skel_release(dst);
    *dst = *src; // (the plain fields; the block below is dst's own. rig: shared as before, the caller's to clear)
    dst->bones = NULL, dst->bind_world = NULL, dst->bind_inv = NULL, dst->bone_cap = 0;
    AnimBoneErr e = anim_skel_reserve(dst, src->nbones);
    if (e != ANIM_BONES_OK) {
        dst->nbones = 0;
        return e;
    }
    if (src->bones) {
        memcpy(dst->bones, src->bones, (size_t)src->nbones * sizeof(AnimBone));
        memcpy(dst->bind_world, src->bind_world, (size_t)src->nbones * sizeof(float[3][4]));
        memcpy(dst->bind_inv, src->bind_inv, (size_t)src->nbones * sizeof(float[3][4]));
    }
    return ANIM_BONES_OK;
}

// (anim.c: its instances' blocks count here too)
void anim_bones_note_instance(int64_t delta_bytes) { g_st.instance_bytes = (uint64_t)((int64_t)g_st.instance_bytes + delta_bytes); }

const AnimBoneStats* anim_bone_stats(void) { return &g_st; }

// --- The self test (E1: the pieces; the whole rig's run is E5's) ---

extern bool bones_cpu_check(const char* scratch_dir); // (bones_test.c, E5)
bool anim_bones_selftest(const char* scratch_dir) {
    bool ok = true;
    ok &= anim_bones_check(ANIM_BONE_LIMIT) == ANIM_BONES_OK && anim_bones_check(ANIM_BONE_LIMIT + 1u) == ANIM_BONES_OVER_LIMIT;
    SkelMesh* a = calloc(1, sizeof *a);
    SkelMesh* b = calloc(1, sizeof *b);
    if (!a || !b) return free(a), free(b), false;
    ok &= anim_skel_reserve(a, 2000) == ANIM_BONES_OK && a->bone_cap >= 2000;
    if (ok) {
        a->nbones = 2000;
        for (uint32_t i = 0; i < 2000; i++) a->bones[i].parent = (AnimBoneId)i - 1, a->bones[i].bind.q[3] = 1.0f, a->bind_world[i][0][3] = (float)i;
        ok &= anim_skel_copy(b, a) == ANIM_BONES_OK && b->nbones == 2000 && b->bones != a->bones && b->bones[1999].parent == 1998 &&
              b->bind_world[1999][0][3] == 1999.0f;
        ok &= anim_skel_reserve(a, 3000) == ANIM_BONES_OK && a->bones[1999].parent == 1998; // (growing keeps the bones)
    }
    size_t mk = anim_scratch_mark();
    AnimXf* p = anim_scratch_pose(2000);
    uint64_t* mask = anim_scratch_mask(2000);
    ok &= p && mask && ((uintptr_t)p & 15u) == 0 && anim_scratch_mark() > mk;
    anim_scratch_release(mk);
    ok &= anim_scratch_mark() == mk;
    anim_skel_release(a), anim_skel_release(b);
    free(a), free(b);
    printf("[RealEngine] bones selftest (E1 pieces): %s\n", ok ? "ok" : "FAIL");
    if (scratch_dir && scratch_dir[0]) ok &= bones_cpu_check(scratch_dir); // (E5: the whole rigs, bones_test.c)
    return ok;
}
