// (2026-11-26, Q24.7) The AI's Visual Logger (ai_vlog.h)
#include "ai_vlog.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "components.h"
#include "platform.h"
#include "platform_files.h"

bool g_vlog_on;
static struct {
    VlogEntry* ring;        // VLOG_CAP, made at the first recording
    uint32_t head, n;       // the next write; how many
    uint32_t frame;
    double time, cost_ms;
    // an opened log: its entries and its owners' names (shown instead of the recording)
    VlogEntry* loaded;
    uint32_t nloaded;
    struct { Entity e; char name[48]; } names[512];
    uint32_t nnames;
    bool show_loaded;
} L;
// (the window's, ai_vlog_ui.c)
bool vlog_loaded_shown(void) { return L.show_loaded; }

void vlog_set_recording(bool on) {
    if (on && !L.ring) L.ring = calloc(VLOG_CAP, sizeof(VlogEntry)); // (the first recording, not a frame)
    g_vlog_on = on && L.ring;
    if (g_vlog_on) L.show_loaded = false, L.cost_ms = 0.0;
}
void vlog_clear(void) {
    L.head = L.n = 0, L.frame = 0, L.cost_ms = 0.0;
    L.show_loaded = false;
}
void vlog_frame(double time) {
    if (!g_vlog_on) return;
    L.frame++, L.time = time;
}
static VlogEntry* add(Entity owner, int kind, int cat, uint32_t color) {
    VlogEntry* e = &L.ring[L.head];
    L.head = (L.head + 1) % VLOG_CAP;
    if (L.n < VLOG_CAP) L.n++;
    memset(e, 0, sizeof *e);
    e->time = L.time, e->frame = L.frame, e->owner = owner, e->kind = (uint8_t)kind, e->cat = (uint8_t)cat, e->color = color;
    return e;
}
void vlog_text(Entity owner, int cat, uint32_t color, const char* fmt, ...) {
    if (!g_vlog_on) return;
    double t0 = re_time_seconds();
    VlogEntry* e = add(owner, VLOG_TEXT, cat, color);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->text, sizeof e->text, fmt, ap);
    va_end(ap);
    L.cost_ms += (re_time_seconds() - t0) * 1000.0;
}
void vlog_arrow(Entity owner, int cat, const float a[3], const float b[3], uint32_t color, const char* label) {
    if (!g_vlog_on) return;
    double t0 = re_time_seconds();
    VlogEntry* e = add(owner, VLOG_ARROW, cat, color);
    memcpy(e->a, a, 12), memcpy(e->b, b, 12);
    if (label) snprintf(e->text, sizeof e->text, "%s", label);
    L.cost_ms += (re_time_seconds() - t0) * 1000.0;
}
void vlog_sphere(Entity owner, int cat, const float c[3], float r, uint32_t color, const char* label) {
    if (!g_vlog_on) return;
    double t0 = re_time_seconds();
    VlogEntry* e = add(owner, VLOG_SPHERE, cat, color);
    memcpy(e->a, c, 12), e->r = r;
    if (label) snprintf(e->text, sizeof e->text, "%s", label);
    L.cost_ms += (re_time_seconds() - t0) * 1000.0;
}
void vlog_path(Entity owner, int cat, const float (*pts)[3], uint32_t n, uint32_t color) {
    if (!g_vlog_on) return;
    double t0 = re_time_seconds();
    for (uint32_t i = 1; i < n && i <= 16; i++) {
        VlogEntry* e = add(owner, VLOG_SEGMENT, cat, color);
        memcpy(e->a, pts[i - 1], 12), memcpy(e->b, pts[i], 12);
    }
    L.cost_ms += (re_time_seconds() - t0) * 1000.0;
}
double vlog_cost_ms(void) { return L.cost_ms; }

uint32_t vlog_count(void) { return L.show_loaded ? L.nloaded : L.n; }
const VlogEntry* vlog_at(uint32_t i) {
    if (L.show_loaded) return i < L.nloaded ? &L.loaded[i] : NULL;
    if (i >= L.n || !L.ring) return NULL;
    return &L.ring[(L.head + VLOG_CAP - L.n + i) % VLOG_CAP];
}
uint32_t vlog_frames(uint32_t* first, uint32_t* last) {
    uint32_t n = vlog_count();
    if (!n) return *first = *last = 0, 0;
    *first = vlog_at(0)->frame, *last = vlog_at(n - 1)->frame;
    return *last - *first + 1;
}
const char* vlog_owner_name(Entity owner) {
    for (uint32_t i = 0; i < L.nnames; i++)
        if (L.names[i].e == owner) return L.names[i].name;
    return "";
}
static void remember_name(struct World* w, Entity e) {
    for (uint32_t i = 0; i < L.nnames; i++)
        if (L.names[i].e == e) return;
    if (L.nnames >= 512) return;
    const CName* nm = w ? ecs_get(w, e, COMP_NAME) : NULL;
    L.names[L.nnames].e = e;
    snprintf(L.names[L.nnames++].name, sizeof L.names[0].name, "%s", nm ? nm->text : "AI");
}

// .rvlog: "RVLG", version, the count of names then each (entity, 48 bytes), the count of entries then each (VlogEntry)
bool vlog_save(const char* path, struct World* w) {
    FILE* f = re_fopen(path, "wb");
    if (!f) return false;
    uint32_t n = vlog_count();
    for (uint32_t i = 0; i < n; i++) remember_name(w, vlog_at(i)->owner);
    uint32_t hdr[4] = { 0x474C5652u /* RVLG */, 1u, L.nnames, n };
    bool ok = fwrite(hdr, sizeof hdr, 1, f) == 1;
    for (uint32_t i = 0; i < L.nnames && ok; i++) ok = fwrite(&L.names[i].e, 4, 1, f) == 1 && fwrite(L.names[i].name, 48, 1, f) == 1;
    for (uint32_t i = 0; i < n && ok; i++) ok = fwrite(vlog_at(i), sizeof(VlogEntry), 1, f) == 1;
    return fclose(f) == 0 && ok;
}
bool vlog_load(const char* path) {
    FILE* f = re_fopen(path, "rb");
    if (!f) return false;
    uint32_t hdr[4];
    bool ok = fread(hdr, sizeof hdr, 1, f) == 1 && hdr[0] == 0x474C5652u && hdr[1] == 1u && hdr[2] <= 512u && hdr[3] <= 4u * VLOG_CAP;
    VlogEntry* e = ok ? malloc(sizeof(VlogEntry) * (hdr[3] ? hdr[3] : 1)) : NULL; // (an opened file, not a frame)
    if (ok && e) {
        L.nnames = 0;
        for (uint32_t i = 0; i < hdr[2] && ok; i++) {
            ok = fread(&L.names[i].e, 4, 1, f) == 1 && fread(L.names[i].name, 48, 1, f) == 1;
            L.names[i].name[47] = 0;
            L.nnames = i + 1;
        }
        ok = ok && fread(e, sizeof(VlogEntry), hdr[3], f) == hdr[3];
    }
    fclose(f);
    if (!ok || !e) {
        free(e);
        return false;
    }
    free(L.loaded);
    L.loaded = e, L.nloaded = hdr[3], L.show_loaded = true;
    return true;
}

// --vlog-selftest: the ring wraps, a log is saved and opened again the same
int vlog_selftest(void) {
    int fails = 0;
    vlog_clear();
    vlog_set_recording(true);
    if (!g_vlog_on) return printf("[RealEngine] FAIL: vlog: no memory for the ring\n"), 1;
    for (uint32_t f = 0; f < 100; f++) {
        vlog_frame(f * 0.016);
        for (uint32_t k = 0; k < 700; k++) vlog_text((Entity)(k % 7 + 1), VLOG_CAT_BT, 0xFF00FF00u, "frame %u entry %u", f, k);
    }
    vlog_set_recording(false);
    vlog_text(1, VLOG_CAT_BT, 0, "not recorded");
    uint32_t a, b, nf = vlog_frames(&a, &b);
    const VlogEntry* lastd = vlog_at(vlog_count() - 1);
    if (vlog_count() != VLOG_CAP || !lastd || strcmp(lastd->text, "frame 99 entry 699")) fails++, printf("[RealEngine] FAIL: vlog: the ring (%u)\n", vlog_count());
    char p[1024];
    snprintf(p, sizeof p, "%s/re_vlog_selftest.rvlog", getenv("TEMP") ? getenv("TEMP") : ".");
    VlogEntry keep_first = *vlog_at(0);
    if (!vlog_save(p, NULL) || !vlog_load(p)) fails++, printf("[RealEngine] FAIL: vlog: save / load\n");
    else if (vlog_count() != VLOG_CAP || memcmp(vlog_at(0), &keep_first, sizeof keep_first)) fails++, printf("[RealEngine] FAIL: vlog: the opened log differs\n");
    remove(p);
    printf("[RealEngine] vlog: %u entries over %u frames (%u..%u), saved and opened again\n", VLOG_CAP, nf, a, b);
    vlog_clear();
    return fails;
}
