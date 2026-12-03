// (2026-11-26, Q23-9) References, the Reference Viewer, Duplicate, Migrate, the imports' sources and Reimport
// (content_refs.h)
#include "content_refs.h"

#include "anim.h"
#include "async.h"
#include "blueprint.h"
#include "content.h"
#include "i18n.h"
#include "ui_icons.h"
#include "material.h"
#include "platform.h"
#include "platform_files.h"
#include "theme.h"
#include "ui_tips.h"

#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RVPATH 512

// the Content Browser's (content.c)
uint32_t content_generation(void);
bool content_run_importer(const char* src, const char* folder_vpath, char* msg, size_t mcap);

// ---------------------------------------------------------------------------------------------------------------------
// The index
// ---------------------------------------------------------------------------------------------------------------------
typedef struct RefSrc { int owner; bool folder; char src[1024]; int64_t mtime, seen; uint64_t size; } RefSrc;
typedef struct RefIdx {
    char root[1024];
    int n, cap;
    char (*vp)[RVPATH];   // the assets' "/Content/..." paths
    char (*folder)[RVPATH]; // (the sources' folders: their own table, not assets)
    int nfolder;
    int ne, ecap;
    int (*e)[2];          // from uses to
    int ns, scap;
    RefSrc* src;
    // keys: a path, the path without its extension, the file's name, its stem -> the assets
    uint32_t kcap;
    struct { uint32_t h; int asset; const char* key; } *keys;
    char* strs;           // the keys' text
    size_t nstr, strcap;
    double ms;
} RefIdx;

static RefIdx* g_ri;            // the current index (main thread)
static volatile bool g_building;
static uint32_t g_built_gen = ~0u; // (none built yet)

static uint32_t fnv(const char* s, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ (uint8_t)s[i]) * 16777619u;
    return h ? h : 1;
}
static void ri_free(RefIdx* r) {
    if (!r) return;
    free(r->vp), free(r->folder), free(r->e), free(r->src), free(r->keys), free(r->strs);
    free(r);
}
static const char* ri_str(RefIdx* r, const char* s, size_t n) {
    if (r->nstr + n + 1 > r->strcap) { // (the keys point into it: grown before any key is made, by the caller's estimate)
        return NULL;
    }
    char* p = r->strs + r->nstr;
    memcpy(p, s, n), p[n] = 0;
    r->nstr += n + 1;
    return p;
}
static void ri_key(RefIdx* r, const char* s, size_t n, int asset) {
    if (n < 3) return;
    uint32_t h = fnv(s, n), m = r->kcap - 1;
    for (uint32_t k = h & m;; k = (k + 1) & m) {
        if (!r->keys[k].h) {
            const char* t = ri_str(r, s, n);
            if (!t) return;
            r->keys[k].h = h, r->keys[k].asset = asset, r->keys[k].key = t;
            return;
        }
        if (r->keys[k].h == h && r->keys[k].asset == asset && !strncmp(r->keys[k].key, s, n) && !r->keys[k].key[n]) return;
    }
}
// every asset a key names; the count
static int ri_find(const RefIdx* r, const char* s, size_t n, int* out, int cap) {
    if (n < 3 || !r->kcap) return 0;
    uint32_t h = fnv(s, n), m = r->kcap - 1;
    int c = 0;
    for (uint32_t k = h & m; r->keys[k].h; k = (k + 1) & m)
        if (r->keys[k].h == h && !strncmp(r->keys[k].key, s, n) && !r->keys[k].key[n] && c < cap) out[c++] = r->keys[k].asset;
    return c;
}
static uint32_t g_seen_used; // (the set's fill: past 3/4 the pairs go in unchecked rather than loop)
static void ri_edge(RefIdx* r, int a, int b, uint32_t* seen, uint32_t scap) {
    if (a == b || a < 0 || b < 0) return;
    for (int i = r->ne - 1; i >= 0 && i >= r->ne - 8; i--) // (the same pair again right away: the usual repeat)
        if (r->e[i][0] == a && r->e[i][1] == b) return;
    if (g_seen_used > scap / 4 * 3) goto add;
    uint32_t h = (uint32_t)a * 2654435761u ^ (uint32_t)b * 40503u, m = scap - 1; // (a set: each pair once)
    for (uint32_t k = h & m;; k = (k + 1) & m) {
        if (!seen[k * 2]) {
            seen[k * 2] = (uint32_t)a + 1, seen[k * 2 + 1] = (uint32_t)b + 1, g_seen_used++;
            break;
        }
        if (seen[k * 2] == (uint32_t)a + 1 && seen[k * 2 + 1] == (uint32_t)b + 1) return;
    }
add:
    if (r->ne == r->ecap) {
        int nc = r->ecap ? r->ecap * 2 : 1024;
        void* q = realloc(r->e, sizeof *r->e * (size_t)nc);
        if (!q) return;
        r->e = q, r->ecap = nc;
    }
    r->e[r->ne][0] = a, r->e[r->ne][1] = b, r->ne++;
}

typedef struct WalkCtx {
    RefIdx* r;
    char abs[1024], rel[RVPATH];
    // the files to read: asset index (or -1 for a source record), its disk path
    int nf, fcap;
    struct RefFile { int asset; bool record, folder_record; char path[1100]; } *files;
} WalkCtx;

static bool binary_kind(const char* name) { // (pixels, samples, vertices: no names inside worth a read)
    static const char* const X[] = { ".png", ".jpg", ".jpeg", ".tga", ".bmp", ".tif", ".tiff", ".gif", ".hdr", ".exr", ".dds", ".rudim",
                                     ".rmesh", ".rsound", ".wav", ".ogg", ".mp3", ".flac", ".rlight", ".rland", ".rlw", ".rgf", ".mp4", ".vdb", ".ply" };
    const char* dot = strrchr(name, '.');
    for (size_t k = 0; dot && k < sizeof X / sizeof X[0]; k++)
        if (!_stricmp(dot, X[k])) return true;
    return false;
}
static void add_file(WalkCtx* w, int asset, bool record, bool folder_record, const char* path) {
    if (w->nf == w->fcap) {
        int nc = w->fcap ? w->fcap * 2 : 1024;
        void* q = realloc(w->files, sizeof *w->files * (size_t)nc);
        if (!q) return;
        w->files = q, w->fcap = nc;
    }
    struct RefFile* f = &w->files[w->nf++];
    f->asset = asset, f->record = record, f->folder_record = folder_record;
    snprintf(f->path, sizeof f->path, "%s", path);
}
static int add_asset(RefIdx* r, const char* vp) {
    if (r->n == r->cap) {
        int nc = r->cap ? r->cap * 2 : 1024;
        void* q = realloc(r->vp, sizeof *r->vp * (size_t)nc);
        if (!q) return -1;
        r->vp = q, r->cap = nc;
    }
    snprintf(r->vp[r->n], RVPATH, "%s", vp);
    return r->n++;
}
static void walk_dir(WalkCtx* w);
static void walk_entry(void* user, const ReDirEntry* e) {
    WalkCtx* w = user;
    size_t al = strlen(w->abs), rl = strlen(w->rel);
    if (e->is_dir) {
        if (e->name[0] == '.') return; // (.git, caches)
        snprintf(w->abs + al, sizeof w->abs - al, "/%s", e->name);
        snprintf(w->rel + rl, sizeof w->rel - rl, "/%s", e->name);
        walk_dir(w);
        w->abs[al] = 0, w->rel[rl] = 0;
        return;
    }
    char path[1100];
    snprintf(path, sizeof path, "%s/%s", w->abs, e->name);
    if (e->name[0] == '.') { // a hidden file: a source record or an asset's own (read with it, after the walk)
        const char* dot = strrchr(e->name, '.');
        if (dot && !_stricmp(dot, ".rsrc")) add_file(w, -1, true, !strcmp(e->name, ".import.rsrc"), path);
        else add_file(w, -2, false, false, path); // (its owner found once every asset is known)
        return;
    }
    if (!_stricmp(e->name, "desktop.ini") || !_stricmp(e->name, "thumbs.db")) return;
    char vp[RVPATH];
    snprintf(vp, sizeof vp, "/Content%s/%s", w->rel, e->name);
    int a = add_asset(w->r, vp);
    if (a >= 0 && !binary_kind(e->name)) add_file(w, a, false, false, path);
}
static void walk_dir(WalkCtx* w) { re_dir_walk(w->abs, walk_entry, w); }

static int asset_of_vpath(const RefIdx* r, const char* vp) {
    int out[4];
    int n = ri_find(r, vp, strlen(vp), out, 4);
    for (int i = 0; i < n; i++)
        if (!strcmp(r->vp[out[i]], vp)) return out[i];
    return -1;
}
// a hidden file's owner: "<dir>/.Rock.png.rtex" -> "<dir>/Rock.png"
static int owner_of_hidden(const RefIdx* r, const char* path) {
    const char* rootc = r->root;
    size_t rl = strlen(rootc);
    if (_strnicmp(path, rootc, rl)) return -1;
    char vp[RVPATH];
    const char* rel = path + rl;
    const char* base = strrchr(rel, '/');
    if (!base) return -1;
    const char* name = base + 1;
    const char* last = strrchr(name, '.');
    if (!last || last == name) return -1;
    snprintf(vp, sizeof vp, "/Content%.*s/%.*s", (int)(base - rel), rel, (int)(last - name - 1), name + 1);
    return asset_of_vpath(r, vp);
}

static void scan_text(RefIdx* r, int from, const char* d, size_t n, uint32_t* seen, uint32_t scap) {
    int hits[16];
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)d[i];
        if (c == '/' && i + 9 <= n && !memcmp(d + i, "/Content/", 9)) { // a path: as long as it goes
            size_t j = i + 9;
            while (j < n && d[j] != '"' && d[j] && d[j] != '\n' && d[j] != '\r' && d[j] != ',' && d[j] != '}' && d[j] != ']' && d[j] != '\\' &&
                   d[j] != '\'' && j - i < RVPATH - 1)
                j++;
            int k = ri_find(r, d + i, j - i, hits, 16); // (with or without its extension: both are keys)
            size_t end = j;
            while (!k && end > i + 9) { // shorter, at a space or a control byte: the longest prefix that is an asset
                end--;
                while (end > i + 9 && d[end] != ' ' && (unsigned char)d[end] >= 32) end--;
                if (end > i + 9) k = ri_find(r, d + i, end - i, hits, 16);
            }
            for (int q = 0; q < k; q++) ri_edge(r, from, hits[q], seen, scap);
            i = k ? end : i + 9;
            continue;
        }
        if (isalnum(c) || c == '_') { // a name: an asset's stem ("SK_Mannequin", "BP_Door")
            size_t j = i;
            bool letter = false;
            while (j < n && (isalnum((unsigned char)d[j]) || d[j] == '_')) letter |= isalpha((unsigned char)d[j]) != 0, j++;
            if (letter && j - i >= 3 && j - i < 128) {
                int k = ri_find(r, d + i, j - i, hits, 16);
                for (int q = 0; q < k; q++) ri_edge(r, from, hits[q], seen, scap);
            }
            i = j;
            continue;
        }
        i++;
    }
}

static RefIdx* ri_build(const char* content_dir, volatile bool* cancel) {
    double t0 = re_time_seconds();
    RefIdx* r = calloc(1, sizeof *r);
    if (!r) return NULL;
    snprintf(r->root, sizeof r->root, "%s", content_dir);
    for (char* p = r->root; *p; p++)
        if (*p == '\\') *p = '/';
    size_t rl = strlen(r->root);
    while (rl && r->root[rl - 1] == '/') r->root[--rl] = 0;
    WalkCtx w = { 0 };
    w.r = r;
    snprintf(w.abs, sizeof w.abs, "%s", r->root);
    walk_dir(&w);
    // the keys: the path, the path without its extension, the name, the stem
    r->kcap = 64;
    while (r->kcap < (uint32_t)r->n * 8u) r->kcap *= 2;
    r->keys = calloc(r->kcap, sizeof *r->keys);
    r->strcap = (size_t)r->n * (RVPATH * 2 + 256) / 2 + 4096;
    r->strs = malloc(r->strcap);
    if (!r->keys || !r->strs) {
        free(w.files);
        ri_free(r);
        return NULL;
    }
    for (int a = 0; a < r->n; a++) {
        const char* vp = r->vp[a];
        size_t n = strlen(vp);
        const char* name = strrchr(vp, '/') + 1;
        const char* dot = strrchr(name, '.');
        ri_key(r, vp, n, a);
        ri_key(r, name, strlen(name), a);
        if (dot) ri_key(r, vp, (size_t)(dot - vp), a), ri_key(r, name, (size_t)(dot - name), a);
    }
    uint32_t scap = 4096;
    while (scap < (uint32_t)r->n * 16u) scap *= 2;
    uint32_t* seen = calloc((size_t)scap * 2, sizeof *seen);
    g_seen_used = 0;
    char* buf = malloc(16u << 20);
    for (int f = 0; seen && buf && f < w.nf && !(cancel && *cancel); f++) {
        struct RefFile* rf = &w.files[f];
        int from = rf->asset == -2 ? owner_of_hidden(r, rf->path) : rf->asset;
        if (!rf->record && from < 0) continue;
        FILE* fp = re_fopen(rf->path, "rb");
        if (!fp) continue;
        size_t n = fread(buf, 1, (16u << 20) - 1, fp);
        fclose(fp);
        buf[n] = 0;
        if (rf->record) { // a source record: "<source path>\n<its mtime>"
            if (r->ns == r->scap) {
                int nc = r->scap ? r->scap * 2 : 64;
                void* q = realloc(r->src, sizeof *r->src * (size_t)nc);
                if (!q) continue;
                r->src = q, r->scap = nc;
            }
            RefSrc* s = &r->src[r->ns];
            memset(s, 0, sizeof *s);
            char* nl = strchr(buf, '\n');
            if (nl) *nl = 0;
            snprintf(s->src, sizeof s->src, "%s", buf);
            for (char* c = s->src; *c; c++)
                if (*c == '\r') *c = 0;
            s->mtime = nl ? _atoi64(nl + 1) : 0;
            char* nl2 = nl ? strchr(nl + 1, '\n') : NULL;
            s->size = nl2 ? (uint64_t)_atoi64(nl2 + 1) : 0;
            s->folder = rf->folder_record;
            if (s->folder) { // its folder's path
                char vp[RVPATH];
                const char* sl = strrchr(rf->path, '/');
                snprintf(vp, sizeof vp, "/Content%.*s", (int)(sl - rf->path - strlen(r->root)), rf->path + strlen(r->root));
                if (r->nfolder % 64 == 0) {
                    void* q = realloc(r->folder, sizeof *r->folder * (size_t)(r->nfolder + 64));
                    if (!q) continue;
                    r->folder = q;
                }
                snprintf(r->folder[r->nfolder], RVPATH, "%s", vp);
                s->owner = r->nfolder++;
            } else s->owner = owner_of_hidden(r, rf->path);
            if (s->src[0] && (s->folder || s->owner >= 0)) r->ns++;
            continue;
        }
        scan_text(r, from, buf, n, seen, scap);
    }
    free(buf), free(seen), free(w.files);
    r->ms = (re_time_seconds() - t0) * 1000.0;
    return r;
}

bool refs_build_now(const char* content_dir, double* ms) {
    if (!content_dir || !content_dir[0]) return false;
    RefIdx* r = ri_build(content_dir, NULL);
    if (!r) return false;
    ri_free(g_ri);
    g_ri = r;
    g_built_gen = content_generation();
    if (ms) *ms = r->ms;
    return true;
}

typedef struct BuildJob { char root[1024]; RefIdx* out; uint32_t gen; } BuildJob;
static void build_work(AsyncTask* t, void* arg) {
    BuildJob* j = arg;
    async_status(t, "%s", TR("Indexing the references..."));
    j->out = ri_build(j->root, NULL);
}
static void build_done(AsyncTask* t, void* arg, bool ok) {
    (void)t;
    BuildJob* j = arg;
    if (ok && j->out && !strcmp(j->root, content_root())) {
        ri_free(g_ri);
        g_ri = j->out;
        g_built_gen = j->gen;
        printf("[RealEngine] References: %d assets, %d references indexed in %.1f ms (a worker)\n", g_ri->n, g_ri->ne, g_ri->ms);
    } else ri_free(j->out);
    free(j);
    g_building = false;
}
void refs_request(void) {
    if (g_building || !content_root() || !content_root()[0] || (g_ri && g_built_gen == content_generation())) return;
    BuildJob* j = calloc(1, sizeof *j);
    if (!j) return;
    snprintf(j->root, sizeof j->root, "%s", content_root());
    j->gen = content_generation();
    g_building = true;
    if (!async_ready()) { // (no workers: now)
        build_work(NULL, j);
        build_done(NULL, j, true);
        return;
    }
    async_run(TR("References"), build_work, build_done, j, ASYNC_QUIET);
}
bool refs_ready(void) { return g_ri && g_built_gen == content_generation(); }
int refs_asset_count(void) { return g_ri ? g_ri->n : 0; }
int refs_edge_count(void) { return g_ri ? g_ri->ne : 0; }

static int ri_index(const char* vpath) { return g_ri && vpath ? asset_of_vpath(g_ri, vpath) : -1; }
int refs_dependencies(const char* vpath, const char** out, int cap) {
    int a = ri_index(vpath), c = 0;
    for (int i = 0; a >= 0 && i < g_ri->ne; i++)
        if (g_ri->e[i][0] == a && c < cap) out[c++] = g_ri->vp[g_ri->e[i][1]];
    return c;
}
int refs_referencers(const char* vpath, const char** out, int cap) {
    int a = ri_index(vpath), c = 0;
    for (int i = 0; a >= 0 && i < g_ri->ne; i++)
        if (g_ri->e[i][1] == a && c < cap) out[c++] = g_ri->vp[g_ri->e[i][0]];
    return c;
}
int refs_closure(const char* vpath, const char** out, int cap) {
    int a = ri_index(vpath);
    if (a < 0 || cap <= 0) return 0;
    int* q = malloc(sizeof(int) * (size_t)g_ri->n);
    uint8_t* in = calloc((size_t)g_ri->n, 1);
    int nq = 0, head = 0, c = 0;
    if (!q || !in) return free(q), free(in), 0;
    q[nq++] = a, in[a] = 1;
    while (head < nq) {
        int x = q[head++];
        if (c < cap) out[c++] = g_ri->vp[x];
        for (int i = 0; i < g_ri->ne; i++)
            if (g_ri->e[i][0] == x && !in[g_ri->e[i][1]]) in[g_ri->e[i][1]] = 1, q[nq++] = g_ri->e[i][1];
    }
    free(q), free(in);
    return c;
}

// ---------------------------------------------------------------------------------------------------------------------
// Sources and Reimport
// ---------------------------------------------------------------------------------------------------------------------
static bool g_auto_reimport;
void content_set_auto_reimport(bool on) { g_auto_reimport = on; }
bool content_auto_reimport(void) { return g_auto_reimport; }

static void vp_abs(const char* vpath, char* out, size_t cap) {
    if (!strncmp(vpath, "/Content", 8)) snprintf(out, cap, "%s%s", content_root(), vpath + 8);
    else snprintf(out, cap, "%s", vpath);
}
static void record_path(const char* owner_abs, bool folder, char* out, size_t cap) {
    if (folder) {
        snprintf(out, cap, "%s/.import.rsrc", owner_abs);
        return;
    }
    const char* sl = strrchr(owner_abs, '/');
    const char* bs = strrchr(owner_abs, '\\');
    if (bs && (!sl || bs > sl)) sl = bs;
    if (sl) snprintf(out, cap, "%.*s/.%s.rsrc", (int)(sl - owner_abs), owner_abs, sl + 1);
    else snprintf(out, cap, ".%s.rsrc", owner_abs);
}
void content_source_record(const char* owner_abs, const char* src, bool folder) {
    if (!owner_abs || !src || !src[0]) return;
    char rp[1200];
    record_path(owner_abs, folder, rp, sizeof rp);
    int64_t mt = 0;
    uint64_t sz = 0;
    re_file_stat(src, &sz, &mt, NULL);
    FILE* f = re_fopen(rp, "wb");
    if (!f) return;
    fprintf(f, "%s\n%lld\n%llu\n", src, (long long)mt, (unsigned long long)sz);
    fclose(f);
}
static bool read_record(const char* rp, char* src, size_t cap, int64_t* mt) {
    FILE* f = re_fopen(rp, "rb");
    if (!f) return false;
    char line[1200] = "", m[64] = "";
    bool ok = fgets(line, sizeof line, f) != NULL;
    if (ok && fgets(m, sizeof m, f) && mt) *mt = _atoi64(m);
    fclose(f);
    char* nl = strpbrk(line, "\r\n");
    if (nl) *nl = 0;
    if (src) snprintf(src, cap, "%s", line);
    return ok && line[0];
}
// its own record, else its folder's (a model's), up to the Content
bool content_source_of(const char* vpath, char* src, size_t cap, bool* folder_owner, char* owner_vpath, size_t ocap) {
    char abs[1100], rp[1200];
    vp_abs(vpath, abs, sizeof abs);
    record_path(abs, false, rp, sizeof rp);
    if (read_record(rp, src, cap, NULL)) {
        if (folder_owner) *folder_owner = false;
        if (owner_vpath) snprintf(owner_vpath, ocap, "%s", vpath);
        return true;
    }
    char vp[RVPATH];
    snprintf(vp, sizeof vp, "%s", vpath);
    for (char* sl = strrchr(vp, '/'); sl && sl > vp + 8; sl = strrchr(vp, '/')) {
        *sl = 0;
        vp_abs(vp, abs, sizeof abs);
        record_path(abs, true, rp, sizeof rp);
        if (read_record(rp, src, cap, NULL)) {
            if (folder_owner) *folder_owner = true;
            if (owner_vpath) snprintf(owner_vpath, ocap, "%s", vp);
            return true;
        }
    }
    return false;
}

static bool is_image(const char* p) {
    static const char* const X[] = { ".png", ".jpg", ".jpeg", ".tga", ".bmp", ".tif", ".tiff", ".gif", ".hdr", ".exr", ".dds" };
    const char* dot = strrchr(p, '.');
    for (size_t k = 0; dot && k < sizeof X / sizeof X[0]; k++)
        if (!_stricmp(dot, X[k])) return true;
    return false;
}
static int g_reimports; // (the tests count them)
bool content_reimport_any(const char* vpath, bool ask) {
    if (!vpath || strncmp(vpath, "/Content", 8)) return false;
    char src[1024] = "", owner[RVPATH] = "";
    bool folder = false, have = content_source_of(vpath, src, sizeof src, &folder, owner, sizeof owner);
    const char* dot = strrchr(vpath, '.');
    if ((!have || !re_file_stat(src, NULL, NULL, NULL)) && dot && !_stricmp(dot, ".rskm") && ask) return content_reimport(vpath); // (its own source)
    if (!have || !re_file_stat(src, NULL, NULL, NULL)) { // (moved, or imported before the sources were kept: asked)
        if (!ask || !platform_file_dialog_ext(NULL, false, TR("Reimport from"), is_image(vpath) ? "png;jpg;jpeg;tga;bmp;tif;tiff;exr;hdr"
                                                                                               : "tlend;fbx;glb;gltf;obj;wav;ogg;mp3;flac",
                                              src, sizeof src))
            return false;
        folder = !is_image(vpath);
        if (folder) {
            snprintf(owner, sizeof owner, "%s", vpath);
            char* sl = strrchr(owner, '/');
            if (sl) *sl = 0;
        } else snprintf(owner, sizeof owner, "%s", vpath);
    }
    char abs[1100], msg[300] = "";
    vp_abs(owner, abs, sizeof abs);
    bool ok;
    if (!folder && dot && !_stricmp(dot, ".rsound")) {
        char target[RVPATH];
        snprintf(target, sizeof target, "%.*s", (int)(dot - vpath), vpath);
        ok = content_run_importer(src, target, msg, sizeof msg);
    } else if (!folder) { // a texture (or any copied file): copied again, its materials baked again
        char tmp[1200];
        snprintf(tmp, sizeof tmp, "%s.reimport", abs);
        ok = re_copy_file(src, tmp);
        if (ok && !re_replace_file(tmp, abs)) {
            re_remove_file(tmp);
            ok = false;
        }
        if (ok) {
            int nm = mat_source_reload(owner);
            snprintf(msg, sizeof msg, TR("Reimported %s (%d material(s) baked again)."), strrchr(owner, '/') + 1, nm);
        }
    } else ok = content_run_importer(src, owner, msg, sizeof msg); // a model's or a sound's folder: its importer again
    if (ok) {
        content_source_record(abs, src, folder);
        g_reimports++;
        content_mark_dirty();
    }
    content_message("%s", ok ? msg : TR("Reimport failed."));
    printf("[RealEngine] Reimport %s from %s: %s\n", vpath, src, ok ? "ok" : "failed");
    return ok;
}

// Auto Reimport: one source checked a frame against the time it was imported at
static int g_poll_next;
static double g_poll_at;
void content_refs_poll(void) {
    if (g_auto_reimport) refs_request();
    if (!g_auto_reimport || !g_ri || !g_ri->ns) return;
    double now = re_time_seconds();
    if (now < g_poll_at) return;
    g_poll_at = now + 0.05; // (20 a second: 200 sources in 10 s)
    RefSrc* s = &g_ri->src[g_poll_next++ % g_ri->ns];
    int64_t mt = 0;
    uint64_t sz = 0;
    if (!re_file_stat(s->src, &sz, &mt, NULL)) return;
    // changed: newer, or the same second with another size (the clock counts seconds)
    if ((mt < s->mtime || (mt == s->mtime && sz == s->size)) || (mt == s->seen && sz == s->size)) return;
    s->seen = mt;
    const char* owner = s->folder ? g_ri->folder[s->owner] : s->owner >= 0 && s->owner < g_ri->n ? g_ri->vp[s->owner] : NULL;
    if (!owner) return;
    char probe[RVPATH + 8];
    snprintf(probe, sizeof probe, "%s%s", owner, s->folder ? "/x" : ""); // (a folder's: any file in it finds its record)
    printf("[RealEngine] Auto Reimport: %s changed\n", s->src);
    if (s->folder) {
        char msg[300] = "", abs[1100];
        vp_abs(owner, abs, sizeof abs);
        if (content_run_importer(s->src, owner, msg, sizeof msg)) content_source_record(abs, s->src, true), g_reimports++, content_mark_dirty();
        content_message("%s", msg);
    } else content_reimport_any(owner, false);
    s->mtime = mt, s->size = sz;
}

// ---------------------------------------------------------------------------------------------------------------------
// Duplicate, Migrate
// ---------------------------------------------------------------------------------------------------------------------
typedef struct HiddenCopy { const char* dir; const char* from_name; const char* to_name; int n; } HiddenCopy;
static void hidden_walk(void* user, const ReDirEntry* e) { // ".<from>.x" -> ".<to>.x"
    HiddenCopy* h = user;
    size_t fl = strlen(h->from_name);
    if (e->is_dir || e->name[0] != '.' || strncmp(e->name + 1, h->from_name, fl) || e->name[1 + fl] != '.') return;
    if (!_stricmp(e->name + 1 + fl, ".rsrc")) return; // (a copy isn't imported)
    char a[1200], b[1200];
    snprintf(a, sizeof a, "%s/%s", h->dir, e->name);
    snprintf(b, sizeof b, "%s/.%s%s", h->dir, h->to_name, e->name + 1 + fl);
    if (re_copy_file(a, b)) h->n++;
}
bool content_duplicate(const char* vpath, char* out, size_t cap) {
    if (!vpath || strncmp(vpath, "/Content", 8)) return false;
    char abs[1100];
    vp_abs(vpath, abs, sizeof abs);
    bool is_dir = false;
    if (!re_file_stat(abs, NULL, NULL, &is_dir) || is_dir) return false;
    const char* name = strrchr(vpath, '/') + 1;
    const char* dot = strrchr(name, '.');
    int stem = dot ? (int)(dot - name) : (int)strlen(name);
    char nvp[RVPATH], nabs[1100], nname[256];
    for (int k = 1; k < 1000; k++) {
        if (k == 1) snprintf(nname, sizeof nname, "%.*s_Copy%s", stem, name, dot ? dot : "");
        else snprintf(nname, sizeof nname, "%.*s_Copy%d%s", stem, name, k, dot ? dot : "");
        snprintf(nvp, sizeof nvp, "%.*s%s", (int)(name - vpath), vpath, nname);
        vp_abs(nvp, nabs, sizeof nabs);
        if (!re_file_stat(nabs, NULL, NULL, NULL)) break;
    }
    bool ok;
    if (dot && !_stricmp(dot, ".rbp")) { // a Blueprint: its name inside is the new one (classes are found by name)
        size_t n = 0;
        FILE* f = re_fopen(abs, "rb");
        char* t = NULL;
        if (f) {
            _fseeki64(f, 0, SEEK_END), n = (size_t)_ftelli64(f), _fseeki64(f, 0, SEEK_SET);
            t = malloc(n + 1);
            if (t && fread(t, 1, n, f) != n) free(t), t = NULL;
            fclose(f);
        }
        ok = t != NULL;
        if (ok) {
            t[n] = 0;
            char key[300], rep[300];
            snprintf(key, sizeof key, "\"name\":\"%.*s\"", stem, name);
            snprintf(rep, sizeof rep, "\"name\":\"%.*s\"", (int)(strrchr(nname, '.') ? strrchr(nname, '.') - nname : (long long)strlen(nname)), nname);
            char* at = strstr(t, key);
            FILE* o = re_fopen(nabs, "wb");
            ok = o != NULL;
            if (o) {
                if (at) fwrite(t, 1, (size_t)(at - t), o), fputs(rep, o), fputs(at + strlen(key), o);
                else fwrite(t, 1, n, o);
                ok = fclose(o) == 0;
            }
            free(t);
        }
        if (ok) bp_load(nvp); // (registered: the Content Browser and the class pickers see it)
    } else ok = re_copy_file(abs, nabs);
    if (ok) { // its hidden files (".<name>.mat", ".<name>.rtex"...)
        char dir[1100];
        snprintf(dir, sizeof dir, "%.*s", (int)(strlen(abs) - strlen(name) - 1), abs);
        HiddenCopy h = { dir, name, nname, 0 };
        re_dir_walk(dir, hidden_walk, &h);
        content_mark_dirty();
        if (out) snprintf(out, cap, "%s", nvp);
    }
    printf("[RealEngine] Duplicate %s -> %s: %s\n", vpath, nvp, ok ? "ok" : "failed");
    return ok;
}

typedef struct MigCopy { const char* src_dir; const char* dst_dir; const char* name; int n; } MigCopy;
static void mig_hidden(void* user, const ReDirEntry* e) {
    MigCopy* m = user;
    size_t fl = strlen(m->name);
    if (e->is_dir || e->name[0] != '.' || strncmp(e->name + 1, m->name, fl) || e->name[1 + fl] != '.') return;
    char a[1200], b[1200];
    snprintf(a, sizeof a, "%s/%s", m->src_dir, e->name);
    snprintf(b, sizeof b, "%s/%s", m->dst_dir, e->name);
    if (re_copy_file(a, b)) m->n++;
}
int content_migrate(const char* vpath, const char* dst_content, bool overwrite, char* msg, size_t mcap) {
    if (msg && mcap) msg[0] = 0;
    if (!vpath || !dst_content || !dst_content[0]) return -1;
    double ms = 0.0;
    if (!refs_ready()) refs_build_now(content_root(), &ms);
    const char* list[4096];
    int n = refs_closure(vpath, list, 4096);
    if (!n) {
        if (msg) snprintf(msg, mcap, "%s", TR("Nothing to migrate."));
        return -1;
    }
    char dst_root[1024];
    snprintf(dst_root, sizeof dst_root, "%s", dst_content);
    size_t dl = strlen(dst_root);
    while (dl && (dst_root[dl - 1] == '/' || dst_root[dl - 1] == '\\')) dst_root[--dl] = 0;
    { // (a project's folder picked: its Content)
        char probe[1100];
        snprintf(probe, sizeof probe, "%s/Content", dst_root);
        bool d = false;
        const char* tail = dl >= 7 ? dst_root + dl - 7 : "";
        if (_stricmp(tail, "Content") && re_file_stat(probe, NULL, NULL, &d) && d) snprintf(dst_root, sizeof dst_root, "%s", probe);
    }
    if (!_stricmp(dst_root, content_root())) {
        if (msg) snprintf(msg, mcap, "%s", TR("That is this project's own Content."));
        return -1;
    }
    int copied = 0, kept = 0, failed = 0;
    for (int i = 0; i < n; i++) {
        char a[1100], b[1100], dir[1100];
        vp_abs(list[i], a, sizeof a);
        snprintf(b, sizeof b, "%s%s", dst_root, list[i] + 8);
        snprintf(dir, sizeof dir, "%s", b);
        char* sl = strrchr(dir, '/');
        if (sl) *sl = 0;
        re_make_dirs(dir);
        if (re_file_stat(b, NULL, NULL, NULL) && !overwrite) {
            kept++;
            continue;
        }
        if (!re_copy_file(a, b)) {
            failed++;
            continue;
        }
        copied++;
        char sdir[1100];
        snprintf(sdir, sizeof sdir, "%s", a);
        sl = strrchr(sdir, '/');
        if (sl) *sl = 0;
        MigCopy mc = { sdir, dir, strrchr(list[i], '/') + 1, 0 };
        re_dir_walk(sdir, mig_hidden, &mc); // (its hidden files: the mesh's materials, the texture's settings)
    }
    if (msg)
        snprintf(msg, mcap, TR("Migrated %s: %d file(s) copied, %d already there, %d failed (%d with its dependencies)."), strrchr(vpath, '/') + 1,
                 copied, kept, failed, n);
    printf("[RealEngine] Migrate %s -> %s: %d of %d copied, %d kept, %d failed\n", vpath, dst_root, copied, n, kept, failed);
    return failed && !copied ? -1 : copied;
}

// ---------------------------------------------------------------------------------------------------------------------
// The Reference Viewer
// ---------------------------------------------------------------------------------------------------------------------
static struct {
    bool open;
    char center[RVPATH];
    char note[300];
} RV;
void refs_viewer_open(const char* vpath) {
    if (!vpath) return;
    snprintf(RV.center, sizeof RV.center, "%s", vpath);
    RV.open = true, RV.note[0] = 0;
    refs_request();
}
static void rv_list(const char* title, const char** v, int n, const char* id) {
    igSeparatorText(title);
    igBeginChild_Str(id, (ImVec2){ 0, 0 }, ImGuiChildFlags_None, 0);
    if (!n) igTextDisabled("%s", TR("(none)"));
    for (int i = 0; i < n; i++) {
        igPushID_Int(i);
        const char* name = strrchr(v[i], '/') ? strrchr(v[i], '/') + 1 : v[i];
        if (igSelectable_Bool(name, false, ImGuiSelectableFlags_AllowDoubleClick, (ImVec2){ 0, 0 })) { // tips: none (an asset of the list: its path on hover)
            if (igIsMouseDoubleClicked_Nil(ImGuiMouseButton_Left)) content_open_asset(v[i]);
            else snprintf(RV.center, sizeof RV.center, "%s", v[i]);
        }
        if (igIsItemHovered(0)) igSetTooltip("%s\n%s", v[i], TR("Click: center it. Double click: open it."));
        igPopID();
    }
    igEndChild();
}
void refs_viewer_draw(void) {
    content_refs_poll();
    if (!RV.open) return;
    char title[200];
    snprintf(title, sizeof title, "%s###ref_viewer", TR("Reference Viewer"));
    igSetNextWindowSize((ImVec2){ igGetFontSize() * 52.0f, igGetFontSize() * 26.0f }, ImGuiCond_FirstUseEver);
    if (!igBegin(title, &RV.open, ImGuiWindowFlags_NoCollapse)) {
        igEnd();
        return;
    }
    refs_request();
    const char* name = strrchr(RV.center, '/') ? strrchr(RV.center, '/') + 1 : RV.center;
    igTextColored(THV(TK_ACCENT), "%s", name);
    igSameLine(0, 10);
    igTextDisabled("%s", RV.center);
    if (igButton(TR("Find in Content Browser"), (ImVec2){ 0, 0 })) content_browse_to(RV.center);
    igSameLine(0, 6);
    if (igButton(TR("Open"), (ImVec2){ 0, 0 })) content_open_asset(RV.center);
    igSameLine(0, 6);
    if (igButton(TR("Migrate..."), (ImVec2){ 0, 0 })) {
        char dst[1024] = "";
        if (platform_folder_dialog(NULL, TR("Migrate to (a project's Content folder)"), dst, sizeof dst))
            content_migrate(RV.center, dst, false, RV.note, sizeof RV.note);
    }
    if (RV.note[0]) igTextDisabled("%s", RV.note);
    if (!refs_ready()) {
        igTextDisabled("%s", TR("Indexing the references..."));
        if (!g_ri) {
            igEnd();
            return;
        }
    }
    static const char* users[1024];
    static const char* deps[1024];
    int nu = refs_referencers(RV.center, users, 1024), nd = refs_dependencies(RV.center, deps, 1024);
    char hu[96], hd[96];
    snprintf(hu, sizeof hu, TR("Referenced by (%d)"), nu);
    snprintf(hd, sizeof hd, TR("Uses (%d)"), nd);
    if (igBeginTable("ref_cols", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV, (ImVec2){ 0, 0 }, 0)) {
        igTableNextColumn();
        rv_list(hu, users, nu, "rv_users");
        igTableNextColumn();
        rv_list(hd, deps, nd, "rv_deps");
        igEndTable();
    }
    igEnd();
}

// ---------------------------------------------------------------------------------------------------------------------
// --content-refs-test (ctest content_refs): a Content of its own in scratch_dir (5000 assets for the index's time), a
// material and a level naming a texture and a mesh, Blueprints naming each other; then Duplicate, Migrate and the sources
// ---------------------------------------------------------------------------------------------------------------------
static bool write_text(const char* path, const char* text) {
    char dir[1100];
    snprintf(dir, sizeof dir, "%s", path);
    char* sl = strrchr(dir, '/');
    if (sl) *sl = 0, re_make_dirs(dir);
    FILE* f = re_fopen(path, "wb");
    if (!f) return false;
    fputs(text, f);
    return fclose(f) == 0;
}
static bool has(const char** v, int n, const char* s) {
    for (int i = 0; i < n; i++)
        if (!strcmp(v[i], s)) return true;
    return false;
}
int content_refs_selftest(const char* scratch_dir) {
    int fails = 0;
#define RFAIL(...) do { printf("[RealEngine] FAIL: content refs: " __VA_ARGS__); printf("\n"); fails++; } while (0)
    const char* root = content_root();
    if (!root || !root[0]) {
        RFAIL("no project Content");
        return 1;
    }
    char p[1200], t[1200];
    snprintf(p, sizeof p, "%s/RefTest", root), re_remove_tree(p); // (a run cut short left them)
    snprintf(p, sizeof p, "%s/RefBulk", root), re_remove_tree(p);
    // the small world: T_Rock (a texture), SM_Rock (a mesh: its hidden .mat names M_Rock), M_Rock (a material naming
    // the texture by path), BP_Base / BP_Child (a class naming its parent by name), L_Test (a level naming the mesh)
    snprintf(p, sizeof p, "%s/RefTest/T_Rock.png", root), write_text(p, "PNG not really");
    snprintf(p, sizeof p, "%s/RefTest/M_Rock.rmat", root), write_text(p, "{\"version\":2,\"nodes\":[{\"type\":\"TEX_IMAGE\",\"image\":\"/Content/RefTest/T_Rock.png\"}]}");
    snprintf(p, sizeof p, "%s/RefTest/SM_Rock.rmesh", root), write_text(p, "RMSH binary SK_NotHere");
    snprintf(p, sizeof p, "%s/RefTest/.SM_Rock.rmesh.mat", root), write_text(p, "{\"material\":\"/Content/RefTest/M_Rock.rmat\"}");
    snprintf(p, sizeof p, "%s/RefTest/BP_RefBase.rbp", root), write_text(p, "{\"version\":1,\"kind\":\"rbp\",\"name\":\"BP_RefBase\",\"parent\":\"Actor\"}");
    snprintf(p, sizeof p, "%s/RefTest/BP_RefChild.rbp", root), write_text(p, "{\"version\":1,\"kind\":\"rbp\",\"name\":\"BP_RefChild\",\"parent\":\"BP_RefBase\"}");
    snprintf(p, sizeof p, "%s/RefTest/Maps/L_Test.rlevel", root), write_text(p, "RLVL\x01 mesh=/Content/RefTest/SM_Rock.rmesh bp=BP_RefChild");
    // 5000 more: a chain of files naming the next and the texture (the index's time)
    for (int i = 0; i < 5000; i++) {
        snprintf(p, sizeof p, "%s/RefBulk/F%02d/DA_Bulk%04d.rbulk", root, i / 100, i); // (not a Blueprint kind: the Blueprints' registry stays out of it)
        snprintf(t, sizeof t, "{\"version\":1,\"kind\":\"rbulk\",\"name\":\"DA_Bulk%04d\",\"next\":\"DA_Bulk%04d\",\"icon\":\"/Content/RefTest/T_Rock.png\"}", i,
                 (i + 1) % 5000);
        write_text(p, t);
    }
    content_mark_dirty();
    double ms = 0.0;
    if (!refs_build_now(root, &ms)) RFAIL("the index");
    printf("[RealEngine] content refs: %d assets, %d references indexed in %.1f ms\n", refs_asset_count(), refs_edge_count(), ms);
    static const char* v[8192]; // (T_Rock has 5001 users)
    int n = refs_dependencies("/Content/RefTest/M_Rock.rmat", v, 64);
    if (!has(v, n, "/Content/RefTest/T_Rock.png")) RFAIL("M_Rock doesn't use T_Rock (%d)", n);
    n = refs_dependencies("/Content/RefTest/SM_Rock.rmesh", v, 64);
    if (!has(v, n, "/Content/RefTest/M_Rock.rmat")) RFAIL("SM_Rock doesn't use M_Rock through its hidden .mat (%d)", n);
    n = refs_referencers("/Content/RefTest/BP_RefBase.rbp", v, 64);
    if (!has(v, n, "/Content/RefTest/BP_RefChild.rbp")) RFAIL("BP_RefChild doesn't use BP_RefBase by name (%d)", n);
    n = refs_referencers("/Content/RefTest/T_Rock.png", v, 8192);
    if (n != 5001) RFAIL("T_Rock is used by %d (wanted the material and 5000 data assets)", n);
    n = refs_closure("/Content/RefTest/Maps/L_Test.rlevel", v, 64);
    printf("[RealEngine] content refs: L_Test uses %d asset(s) all the way down\n", n - 1);
    if (n != 6 || !has(v, n, "/Content/RefTest/T_Rock.png") || !has(v, n, "/Content/RefTest/BP_RefBase.rbp")) RFAIL("L_Test's closure: %d", n);
    // rename BP_RefBase as the Content Browser does (the file and bp_renamed fix whoever names it): still referenced
    BpAsset* base = bp_load("/Content/RefTest/BP_RefBase.rbp");
    BpAsset* child = bp_load("/Content/RefTest/BP_RefChild.rbp");
    if (!base || !child) RFAIL("the Blueprints didn't load");
    else {
        char a[1200], b[1200];
        vp_abs("/Content/RefTest/BP_RefBase.rbp", a, sizeof a);
        vp_abs("/Content/RefTest/BP_RefRenamed.rbp", b, sizeof b);
        if (!re_move_path(a, b)) RFAIL("rename");
        bp_renamed("/Content/RefTest/BP_RefBase.rbp", "/Content/RefTest/BP_RefRenamed.rbp");
        content_mark_dirty();
        refs_build_now(root, NULL);
        n = refs_referencers("/Content/RefTest/BP_RefRenamed.rbp", v, 64);
        if (!has(v, n, "/Content/RefTest/BP_RefChild.rbp")) {
            char cf[1200], txt[300] = "";
            vp_abs("/Content/RefTest/BP_RefChild.rbp", cf, sizeof cf);
            FILE* f = re_fopen(cf, "rb");
            if (f) txt[fread(txt, 1, sizeof txt - 1, f)] = 0, fclose(f);
            RFAIL("after the rename BP_RefChild doesn't use BP_RefRenamed (%d; renamed in the index: %d; its file: %.200s)", n,
                  ri_index("/Content/RefTest/BP_RefRenamed.rbp"), txt);
        }
        else printf("[RealEngine] content refs: renamed BP_RefBase -> BP_RefRenamed, BP_RefChild still uses it\n");
    }
    // Duplicate: a material (its copy beside it) and a Blueprint (its name inside); the mesh with its hidden .mat
    char d[RVPATH];
    if (!content_duplicate("/Content/RefTest/M_Rock.rmat", d, sizeof d) || strcmp(d, "/Content/RefTest/M_Rock_Copy.rmat")) RFAIL("duplicate M_Rock: %s", d);
    if (!content_duplicate("/Content/RefTest/M_Rock.rmat", d, sizeof d) || strcmp(d, "/Content/RefTest/M_Rock_Copy2.rmat")) RFAIL("duplicate twice: %s", d);
    if (!content_duplicate("/Content/RefTest/SM_Rock.rmesh", d, sizeof d)) RFAIL("duplicate SM_Rock");
    vp_abs("/Content/RefTest/.SM_Rock_Copy.rmesh.mat", p, sizeof p);
    if (!re_file_stat(p, NULL, NULL, NULL)) RFAIL("the mesh's copy without its hidden .mat");
    if (!content_duplicate("/Content/RefTest/BP_RefChild.rbp", d, sizeof d)) RFAIL("duplicate BP_RefChild");
    else {
        BpAsset* c2 = bp_load(d);
        if (!c2 || strcmp(c2->name, "BP_RefChild_Copy") || strcmp(c2->parent, "BP_RefRenamed")) RFAIL("the Blueprint's copy: %s, parent %s", c2 ? c2->name : "-", c2 ? c2->parent : "-");
        else printf("[RealEngine] content refs: duplicated BP_RefChild -> %s (its parent kept: %s)\n", c2->name, c2->parent);
    }
    // Migrate L_Test into another Content: it and its 5 dependencies, at the same paths, the mesh's .mat with it
    char other[1100], mm[300];
    snprintf(other, sizeof other, "%s/MigrateTo/Content", scratch_dir);
    re_remove_tree(other);
    re_make_dirs(other);
    content_mark_dirty();
    refs_build_now(root, NULL);
    int c = content_migrate("/Content/RefTest/Maps/L_Test.rlevel", other, false, mm, sizeof mm);
    printf("[RealEngine] content refs: %s\n", mm);
    static const char* const WANT[] = { "/RefTest/Maps/L_Test.rlevel", "/RefTest/SM_Rock.rmesh", "/RefTest/.SM_Rock.rmesh.mat", "/RefTest/M_Rock.rmat",
                                        "/RefTest/T_Rock.png", "/RefTest/BP_RefChild.rbp", "/RefTest/BP_RefRenamed.rbp" };
    for (size_t k = 0; k < sizeof WANT / sizeof WANT[0]; k++) {
        snprintf(p, sizeof p, "%s%s", other, WANT[k]);
        if (!re_file_stat(p, NULL, NULL, NULL)) RFAIL("Migrate left out %s", WANT[k]);
    }
    if (c != 6) RFAIL("Migrate copied %d (wanted 6)", c);
    int again = content_migrate("/Content/RefTest/Maps/L_Test.rlevel", other, false, mm, sizeof mm);
    if (again != 0) RFAIL("a second Migrate copied %d over what was there", again);
    // sources: a texture imported from a file of the scratch folder, then the file changed: Reimport copies it again
    char srcf[1100];
    snprintf(srcf, sizeof srcf, "%s/src_rock.png", scratch_dir);
    write_text(srcf, "version 1");
    vp_abs("/Content/RefTest/T_Rock.png", p, sizeof p);
    content_source_record(p, srcf, false);
    char got[1024];
    bool folder = true;
    if (!content_source_of("/Content/RefTest/T_Rock.png", got, sizeof got, &folder, NULL, 0) || strcmp(got, srcf) || folder) RFAIL("the texture's source: %s", got);
    write_text(srcf, "version 2 of the rock");
    int before = g_reimports;
    if (!content_reimport_any("/Content/RefTest/T_Rock.png", false) || g_reimports != before + 1) RFAIL("Reimport of the texture");
    uint64_t sz = 0;
    re_file_stat(p, &sz, NULL, NULL);
    if (sz != strlen("version 2 of the rock")) RFAIL("the reimported texture has %llu bytes", (unsigned long long)sz);
    // a folder's source (a model's): any asset in it finds it
    char fold[1100];
    vp_abs("/Content/RefTest/Maps", fold, sizeof fold);
    content_source_record(fold, srcf, true);
    if (!content_source_of("/Content/RefTest/Maps/L_Test.rlevel", got, sizeof got, &folder, d, sizeof d) || !folder || strcmp(d, "/Content/RefTest/Maps"))
        RFAIL("the folder's source: %s (%s)", got, d);
    // Auto Reimport: the source changed again, the poll copies it
    content_mark_dirty();
    refs_build_now(root, NULL);
    write_text(srcf, "version 3: the auto reimport");
    int64_t now = re_unix_time();
    (void)now;
    content_set_auto_reimport(true);
    before = g_reimports;
    for (int k = 0; k < 400 && g_reimports == before; k++) g_poll_at = 0.0, content_refs_poll();
    content_set_auto_reimport(false);
    re_file_stat(p, &sz, NULL, NULL);
    if (g_reimports == before || sz != strlen("version 3: the auto reimport")) RFAIL("Auto Reimport didn't follow the source (%llu bytes)", (unsigned long long)sz);
    else printf("[RealEngine] content refs: Auto Reimport followed the changed source\n");
    // cleaned up
    vp_abs("/Content/RefTest", p, sizeof p), re_remove_tree(p);
    vp_abs("/Content/RefBulk", p, sizeof p), re_remove_tree(p);
    content_mark_dirty();
    printf("[RealEngine] content refs: %s\n", fails ? "FAILED" : "ok");
#undef RFAIL
    return fails;
}
