// (2026-12-02, LINK Rivora <-> Tlender, stage R5) The link's window with the Tlender's simulator on the other end, in the
// real editor (--tlink-ui-test <folder>, ctest tlink_ui): the button off and waiting, a new pairing's 6 digits, the list
// with items that are equal, different, only on one side, in conflict and not compatible, the conflict's choice, a marked
// item sent back, the settings, the file closed. A picture of each into the folder; a project of the test's own.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GLFW/glfw3.h>

#include "anim.h"
#include "anim_editor.h"
#include "content.h"
#include "crashlog.h"
#include "editor.h"
#include "platform.h"
#include "platform_files.h"
#include "tlink_core.h"
#include "vkctx.h"
#include "tlink_ui.h"

#define TIGER "/Content/Tlender/Tiger"

typedef struct Item {
    uint64_t id;
    uint32_t kind;
    const char* name;
    uint8_t ver;
} Item;
enum { I_MESH = 0, I_UV, I_MAT, I_TEX, I_SKEL, I_WALK, I_RUN, I_COUNT };

static struct {
    bool on, ok;
    int step, frames, quiet, sub, shots, phase;
    double since;
    char dir[600], files[700], content[700], sim_log[4096], script[512];
    int port;
    ReThread* sim;
    bool sim_ok;
    Item item[I_COUNT];
    char shot[8][800];
    char walk[512]; // the received animation's asset, loaded while the link replaces it
    const AnimSeq* seq;
    char hang[1100]; // the watchdog's last report as the window was minimized
} T;

static const uint8_t UUID[16] = { 1, 2, 3, 4, 5, 6, 0x47, 8, 0x89, 10, 11, 12, 13, 14, 15, 17 };
// 8 x 8 PNGs of one color each: orange (the first send), blue (edited in the Rivora)
static const uint8_t PNG_A[74] = { 137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,8,0,0,0,8,8,2,0,0,0,75,109,41,220,0,0,0,17,73,68,65,84,120,218,99,56,17,160,129,21,49,12,45,9,0,106,153,80,1,178,33,239,190,0,0,0,0,73,69,78,68,174,66,96,130 };
static const uint8_t PNG_B[74] = { 137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,8,0,0,0,8,8,2,0,0,0,75,109,41,220,0,0,0,17,73,68,65,84,120,218,99,208,168,56,129,21,49,12,45,9,0,2,213,90,1,185,126,228,179,0,0,0,0,73,69,78,68,174,66,96,130 };

bool tlink_ui_test_running(void) { return T.on; }

void tlink_ui_test_start(const char* out_dir) {
    memset(&T, 0, sizeof T);
    T.on = T.ok = true;
    snprintf(T.dir, sizeof T.dir, "%s", out_dir && out_dir[0] ? out_dir : "tlink_shots");
    static const Item items[I_COUNT] = { { 11, TLINK_KIND_MESH, "Body", 1 },        { 0, TLINK_KIND_UV, "Body", 1 },     { 13, TLINK_KIND_MATERIAL, "Skin", 1 },
                                         { 14, TLINK_KIND_TEXTURE, "T_Skin.png", 1 }, { 15, TLINK_KIND_SKELETON, "Armature", 1 }, { 16, TLINK_KIND_ANIMATION, "Walk", 1 },
                                         { 17, TLINK_KIND_ANIMATION, "Run", 1 } };
    memcpy(T.item, items, sizeof items);
    T.item[I_UV].id = tlink_uv_item_id(11);
}

static void fail(const char* what) {
    printf("[RealEngine] FAIL: Tlink UI test: %s (step %d.%d; link state %u, message \"%s\"; sim: %s)\n", what, T.step, T.sub, tlink_status()->state,
           tlink_status()->message, T.sim_log);
    T.ok = false;
}

// ---- The simulator's files ----
static void sim_path(const char* name, char* out) { snprintf(out, 900, "%s/%s", T.files, name); }
static void write_file(const char* disk, const void* p, size_t n) {
    FILE* f = re_fopen(disk, "wb");
    if (!f) return;
    fwrite(p, 1, n, f);
    fclose(f);
}
static void item_hash(const Item* i, uint8_t h[32]) {
    memset(h, 0, 32);
    h[0] = (uint8_t)i->kind, h[1] = i->ver, h[2] = (uint8_t)i->id, h[3] = 0xA5;
}
static void make_list(uint32_t n) {
    static uint8_t b[8192];
    char str[1024];
    uint32_t sn = 1;
    memset(b, 0, sizeof b);
    str[0] = 0;
#define ADD(dst, v) do { (dst) = sn; size_t l_ = strlen(v) + 1; memcpy(str + sn, v, l_); sn += (uint32_t)l_; } while (0)
    TlinkListHead* hd = (TlinkListHead*)b;
    TlinkModel* m = (TlinkModel*)(b + sizeof *hd);
    TlinkItem* it = (TlinkItem*)(m + 1);
    memcpy(m->uuid, UUID, 16);
    ADD(m->name, "Tiger");
    m->item_count = n, m->bone_count = 3;
    for (uint32_t i = 0; i < n; i++) {
        const Item* s = &T.item[i];
        it[i].item_id = s->id, it[i].kind = s->kind, it[i].parent = s->kind == TLINK_KIND_UV ? 0 : TLINK_NONE;
        ADD(it[i].name, s->name);
        item_hash(s, it[i].hash);
        if (s->kind == TLINK_KIND_MESH) it[i].detail[0] = 10, it[i].detail[1] = 8;
        if (s->kind == TLINK_KIND_UV) it[i].detail[0] = 10, it[i].detail[1] = 1;
        if (s->kind == TLINK_KIND_MATERIAL) it[i].detail[0] = 1;
        if (s->kind == TLINK_KIND_TEXTURE) it[i].detail[0] = it[i].detail[1] = 8, it[i].detail[2] = 3;
        if (s->kind == TLINK_KIND_SKELETON) it[i].detail[0] = it[i].detail[1] = 3, it[i].detail[2] = 1;
        if (s->kind == TLINK_KIND_ANIMATION) it[i].detail[0] = 10 + s->ver, it[i].detail[1] = 30000, it[i].detail[2] = 3;
    }
#undef ADD
    hd->model_count = 1, hd->item_count = n, hd->string_bytes = sn;
    memcpy(it + n, str, sn);
    char p[900];
    sim_path("list.bin", p);
    write_file(p, b, sizeof *hd + sizeof *m + sizeof *it * n + sn);
}
static void make_begin(const char* file, const Item* i, const char* ext) {
    TlinkSendBegin b;
    memset(&b, 0, sizeof b);
    memcpy(b.model, UUID, 16);
    b.item_id = i->id, b.kind = i->kind;
    b.format = i->kind == TLINK_KIND_TEXTURE ? TLINK_FMT_IMAGE : TLINK_FMT_RASSET;
    b.flags = i->kind == TLINK_KIND_UV ? TLINK_SEND_UV_ONLY : 0;
    snprintf(b.name, sizeof b.name, "%s", i->name);
    snprintf(b.ext, sizeof b.ext, "%s", ext);
    item_hash(i, b.content_hash);
    char p[900];
    sim_path(file, p);
    write_file(p, &b, sizeof b);
}
static bool make_blob(const char* file, TlinkTestBlob t) {
    char p[900];
    sim_path(file, p);
    return tlink_test_make_blob(&t, p);
}
static bool setup(void) {
    char abs_files[700];
    snprintf(abs_files, sizeof abs_files, "%s/files", T.dir);
    re_make_dirs(abs_files);
    snprintf(T.files, sizeof T.files, "%s", abs_files);
    snprintf(T.content, sizeof T.content, "%s", content_root());
    char p[900];
    snprintf(p, sizeof p, "%s%s", T.content, TIGER "/.tlink/manifest.rtlink" + 8);
    if (tlink_file_exists(p)) return fail("the test project is not new (delete it first)"), false;
    sim_path("tex.png", p);
    write_file(p, PNG_A, sizeof PNG_A);
    bool ok = make_blob("mesh.bin", (TlinkTestBlob){ TLINK_KIND_MESH, 3, 0, 0, 4, 0, 0, "Body", NULL }) &&
              make_blob("uvbad.bin", (TlinkTestBlob){ TLINK_KIND_UV, 3, 0, 0, 5, 0.25f, 0, "Body", NULL }) &&
              make_blob("mat.bin", (TlinkTestBlob){ TLINK_KIND_MATERIAL, 0, 0, 0, 0, 0, 0, "Skin", "T_Skin.png" }) &&
              make_blob("skel.bin", (TlinkTestBlob){ TLINK_KIND_SKELETON, 3, 0, 0, 0, 0, 0, "Armature", NULL }) &&
              make_blob("anim.bin", (TlinkTestBlob){ TLINK_KIND_ANIMATION, 3, 0, 11, 0, 0, 0, "Walk", NULL });
    make_begin("b_mesh.bin", &T.item[I_MESH], "rasset");
    make_begin("b_tex.bin", &T.item[I_TEX], "png");
    make_begin("b_mat.bin", &T.item[I_MAT], "rasset");
    make_begin("b_skel.bin", &T.item[I_SKEL], "rasset");
    make_begin("b_anim.bin", &T.item[I_WALK], "rasset");
    tlink_sim_dir_set(T.files);
    snprintf(p, sizeof p, "%s/pairs.bin", T.files);
    re_remove_file(p);
    tlink_ui_test_override(p, 0);
    if (!ok) fail("the test blobs");
    return ok;
}

// A new version of the Walk: its blob, its hash and the list that offers it
static bool walk_blob(uint8_t ver, uint32_t frames, const char* file) {
    T.item[I_WALK].ver = ver;
    make_list(I_COUNT);
    make_begin("b_walk.bin", &T.item[I_WALK], "rasset");
    if (!make_blob(file, (TlinkTestBlob){ TLINK_KIND_ANIMATION, 3, 0, frames, 0, 0, 0.1f * (float)ver, "Walk", NULL })) return fail("the new animation's blob"), false;
    return true;
}

static int sim_main(void* arg) {
    (void)arg;
    T.sim_ok = tlink_sim_run(T.port, T.script, T.sim_log, sizeof T.sim_log);
    return 0;
}

static void shot(Editor* ed, const char* name) {
    if (T.shots >= 8) return;
    snprintf(T.shot[T.shots], sizeof T.shot[0], "%s/%s", T.dir, name);
    re_remove_file(T.shot[T.shots]);
    vkctx_request_shot(ed->vk, T.shot[T.shots]);
    T.shots++;
}

static void next(void) { T.step++, T.sub = 0, T.frames = 0, T.quiet = 0, T.phase = 0, T.since = re_time_seconds(); }
// The picture once the window has faded in (by time: hundreds of frames a second here); true: taken a while ago, go on
static bool pictured(Editor* ed, const char* name) {
    double t = re_time_seconds() - T.since;
    if (!T.phase && t > 1.5) shot(ed, name), T.phase = 1;
    return T.phase && t > 1.9;
}
// The posted step done and the link idle for some frames
static bool idle(void) {
    if (tlink_sim_done() && !tlink_core_busy()) T.quiet++;
    else T.quiet = 0;
    return T.quiet > 12;
}
static const TlinkViewRow* row_of(int item, uint32_t* index) {
    const TlinkView* v = tlink_view();
    for (uint32_t i = 0; i < v->row_count; i++)
        if (v->rows[i].kind == T.item[item].kind && v->rows[i].item_id == T.item[item].id) {
            if (index) *index = i;
            return &v->rows[i];
        }
    return NULL;
}
static uint32_t row_state(int item) {
    const TlinkViewRow* r = row_of(item, NULL);
    return r ? r->state : 99u;
}
// The steps in T.sub order, each posted once the one before ended well; true: all done
static bool run_steps(const char* const* steps, int n) {
    if (T.sub && !idle()) return false;
    if (T.sub && !tlink_sim_ok()) fail(steps[T.sub - 1]);
    if (T.sub >= n || !T.ok) return true;
    tlink_sim_post(steps[T.sub++]);
    T.quiet = 0;
    return false;
}

// --- Minimized (the main loop calls the test from there too). REALENGINE_WATCHDOG=<s> turns the hang watchdog on ---
static bool minimized(const Editor* ed) { return glfwGetWindowAttrib(ed->window, GLFW_ICONIFIED) != 0; }
static void minimize(Editor* ed) {
    snprintf(T.hang, sizeof T.hang, "%s", crash_last_hang_report());
    glfwIconifyWindow(ed->window);
    T.since = re_time_seconds(), T.frames = 0;
}
static double watchdog_hold(void) { // longer than the watchdog's limit
    const char* w = getenv("REALENGINE_WATCHDOG");
    return (w ? atof(w) : 3.0) + 1.5;
}
static void check_no_hang(void) {
    if (strcmp(T.hang, crash_last_hang_report())) fail("the hang watchdog reported the minimized window's wait");
}

static void finish(Editor* ed) {
    if (T.sim) {
        tlink_sim_post("quit");
        tlink_ui_close(); // (the sim's socket closes with the link)
        re_thread_join(T.sim);
        T.sim = NULL;
    } else tlink_ui_close();
    (void)ed;
    for (int i = 0; i < T.shots; i++)
        if (!tlink_file_exists(T.shot[i])) printf("[RealEngine] FAIL: Tlink UI test: no picture %s\n", T.shot[i]), T.ok = false;
    printf(T.ok ? "[RealEngine] Tlink UI test OK (%d pictures in %s)\n" : "[RealEngine] Tlink UI test: FAIL (%d pictures in %s)\n", T.shots, T.dir);
    fflush(stdout);
    T.on = false;
}

bool tlink_ui_test_frame(Editor* ed, bool* ok) {
    if (!T.on) return false;
    T.frames++;
    if (T.step && T.ok && re_time_seconds() - T.since > 25.0) fail("timed out");
    if (!T.ok) {
        finish(ed);
        *ok = false;
        return true;
    }
    switch (T.step) {
    case 0:
        if (T.frames < 150) break;
        if (setup()) next();
        break;
    case 1: // the toolbar's button, the link off
        if (pictured(ed, "tlink_0_botao_desligado.png")) {
            if (!tlink_ui_connect(ed) || tlink_status()->state != TLINK_LISTENING || !tlink_net_listens_on_loopback_only()) fail("connect: not listening on 127.0.0.1");
            *tlink_ui_show_flag() = false;
            next();
        }
        break;
    case 2:
        if (pictured(ed, "tlink_1_botao_esperando.png")) {
            tlink_sim_reset();
            T.port = tlink_net_port();
            snprintf(T.script, sizeof T.script, "connect; hello; challenge; auth; wait; confirm; welcome new; file Tiger.tlend; serve");
            T.sim = re_thread_start(sim_main, NULL);
            if (!T.sim) fail("the simulator's thread");
            next();
        }
        break;
    case 3: // the 6 digits
        if (tlink_status()->state != TLINK_PAIRING) break;
        if (!T.sub) T.sub = 1, T.since = re_time_seconds();
        if (pictured(ed, "tlink_2_pareamento.png")) {
            if (!*tlink_ui_show_flag()) fail("the window did not come forward for the numbers");
            if (strcmp(tlink_status()->sas, tlink_sim_sas())) fail("the two sides show different numbers");
            tlink_pair_answer(true), tlink_sim_go(), next();
        }
        break;
    case 4:
        if (tlink_status()->state == TLINK_CONNECTED) next();
        break;
    case 5: { // the first send
        static const char* const steps[] = { "list_file list.bin", "send_item begin=b_mesh.bin blob=mesh.bin expect=OK", "send_item begin=b_tex.bin blob=tex.png expect=OK",
                                             "send_item begin=b_mat.bin blob=mat.bin expect=OK", "send_item begin=b_skel.bin blob=skel.bin expect=OK",
                                             "send_item begin=b_anim.bin blob=anim.bin expect=OK" };
        if (T.sub == 0) make_list(I_RUN);
        if (run_steps(steps, 6)) next();
        break;
    }
    case 6: { // both sides move on: edits in the Rivora, new versions and a new animation in the Tlender
        if (T.sub == 0) {
            char p[900];
            snprintf(p, sizeof p, "%s%s", T.content, TIGER "/Textures/T_Skin.png" + 8);
            write_file(p, PNG_B, sizeof PNG_B);
            snprintf(p, sizeof p, "%s%s", T.content, TIGER "/Materials/Skin.rmat" + 8);
            FILE* f = re_fopen(p, "ab");
            if (f) fputs("\n ", f), fclose(f);
            else fail("no material to edit");
            T.item[I_MAT].ver = 2, T.item[I_WALK].ver = 2, T.item[I_UV].ver = 2;
            make_list(I_COUNT);
            make_begin("b_uv.bin", &T.item[I_UV], "rasset");
        }
        static const char* const steps[] = { "list_file list.bin", "send_item begin=b_uv.bin blob=uvbad.bin expect=INCOMPATIBLE" };
        if (run_steps(steps, 2)) next();
        break;
    }
    case 7: // the list
        if (T.frames == 1) {
            if (tlink_view()->model_count != 1 || tlink_view()->models[0].verdict != TLINK_MODEL_KNOWN) fail("the model is not known after the first send");
            if (row_state(I_MESH) != TLINK_SAME || row_state(I_TEX) != TLINK_RV_NEWER || row_state(I_MAT) != TLINK_CONFLICT || row_state(I_WALK) != TLINK_TL_NEWER ||
                row_state(I_RUN) != TLINK_ONLY_TL || row_state(I_UV) != TLINK_INCOMPATIBLE) {
                printf("[RealEngine] Tlink UI test: states mesh %u tex %u mat %u walk %u run %u uv %u\n", row_state(I_MESH), row_state(I_TEX), row_state(I_MAT),
                       row_state(I_WALK), row_state(I_RUN), row_state(I_UV));
                fail("the rows' states");
            }
            uint32_t i = 0;
            if (row_of(I_WALK, &i)) tlink_ui_select_row(i, true);
            if (row_of(I_RUN, &i)) tlink_ui_select_row(i, true);
        }
        if (pictured(ed, "tlink_3_lista.png")) next();
        break;
    case 8: { // the conflict
        uint32_t i = 0;
        if (T.frames == 1 && row_of(I_MAT, &i)) tlink_ui_open_conflict(i);
        if (pictured(ed, "tlink_4_conflito.png") && T.phase == 1) tlink_ui_resolve_open(TLINK_RESOLVE_KEEP_MINE), T.phase = 2;
        if (T.phase == 2 && row_state(I_MAT) == TLINK_RV_NEWER) next();
        break;
    }
    case 9: { // a marked item sent back (the window's own selection and button)
        if (T.sub == 0) {
            uint32_t i = 0;
            if (!row_of(I_TEX, &i)) {
                fail("no texture row");
                break;
            }
            tlink_ui_select_row(i, true);
            tlink_sim_post("recv_item save=got.png");
            T.sub = 1;
        } else if (T.sub == 1) {
            if (T.frames > 15) tlink_ui_request_selected(TLINK_DIR_SEND), T.sub = 2, T.quiet = 0;
        } else if (idle()) {
            if (!tlink_sim_ok() || tlink_sim_begin()->kind != TLINK_KIND_TEXTURE || tlink_sim_begin()->total != sizeof PNG_B) fail("the texture did not go to the Tlender");
            if (row_state(I_TEX) != TLINK_RV_NEWER) next(); // (RESULT OK: the store follows)
            else if (T.quiet > 200) fail("the texture still differs after it was sent");
        }
        break;
    }
    case 10: { // a loaded animation replaced by the link: the loaded one shows the new frames
        static const char* const steps[] = { "list_file list.bin", "send_item begin=b_walk.bin blob=walk20.bin expect=OK" };
        if (T.sub == 0) {
            const TlinkViewRow* r = row_of(I_WALK, NULL);
            if (!r || !r->asset[0]) {
                fail("no asset of the animation");
                break;
            }
            snprintf(T.walk, sizeof T.walk, "%s", r->asset);
            T.seq = anim_seq_load(T.walk);
            if (!T.seq || T.seq->nframes != 11) {
                fail("the first animation is not loaded with its 11 frames");
                break;
            }
            anim_editor_open(T.walk);
            if (!walk_blob(3, 20, "walk20.bin")) break;
        }
        if (run_steps(steps, 2) && T.ok) {
            const AnimSeq* s = anim_seq_load(T.walk);
            if (s != T.seq || s->nframes != 20) fail("the loaded animation still has the old frames after the link replaced it");
            next();
        }
        break;
    }
    case 11: { // edits not saved in the editor: the next version replaces nothing without the person's choice
        static const char* const steps[] = { "list_file list.bin", "send_item begin=b_walk.bin blob=walk30.bin expect=CONFLICT" };
        if (T.sub == 0) {
            AnimSeq* s = anim_seq_load(T.walk);
            s->notifies[0] = (AnimNotify){ .name = "Mine", .volume = 1.0f, .pitch = 1.0f };
            s->nnotifies = 1, s->dirty = true;
            if (!walk_blob(4, 30, "walk30.bin")) break;
        }
        if (run_steps(steps, 2) && T.ok) {
            const AnimSeq* s = anim_seq_load(T.walk);
            if (!s->dirty || s->nframes != 20 || s->nnotifies != 1 || strcmp(s->notifies[0].name, "Mine")) fail("the unsaved edits were overwritten");
            next();
        }
        break;
    }
    case 12: { // "Use the Tlender's": the person's choice drops the edits and the loaded one takes the new version
        if (T.sub == 0) {
            uint32_t i = 0;
            if (row_state(I_WALK) != TLINK_CONFLICT) {
                if (T.frames > 600) fail("the edited animation is not shown in conflict");
                break;
            }
            row_of(I_WALK, &i);
            if (!tlink_resolve(i, tlink_view()->generation, TLINK_RESOLVE_TAKE_THEIRS)) fail("resolve refused");
            T.sub = 1, T.quiet = 0;
        } else if (T.sub == 1) { // (the pull on its way: the Tlender answers it)
            if (!idle()) break;
            tlink_sim_post("send_item begin=b_walk.bin blob=walk30.bin expect=OK");
            T.sub = 2, T.quiet = 0;
        } else if (idle()) {
            const AnimSeq* s = anim_seq_load(T.walk);
            if (!tlink_sim_ok()) fail("the chosen version was refused");
            if (s != T.seq || s->dirty || s->nframes != 30 || s->nnotifies) fail("the chosen version did not replace the loaded animation");
            anim_editor_close();
            next();
        }
        break;
    }
    case 13: // minimized with the link on: an item arrives and is applied, the editor reads it once the window is back
        if (T.sub == 0) {
            T.seq = anim_seq_load(T.walk);
            if (!walk_blob(5, 40, "walk40.bin")) break;
            minimize(ed);
            T.sub = 1;
        } else if (T.sub == 1) {
            if (!minimized(ed)) break;
            tlink_sim_post("list_file list.bin");
            T.sub = 2, T.quiet = 0;
        } else if (T.sub == 2) {
            if (!idle()) break;
            if (!tlink_sim_ok()) fail("minimized: the list was refused");
            tlink_sim_post("send_item begin=b_walk.bin blob=walk40.bin expect=OK");
            T.sub = 3, T.quiet = 0;
        } else if (T.sub == 3) {
            if (!idle() || re_time_seconds() - T.since < watchdog_hold()) break;
            if (!minimized(ed)) fail("the window did not stay minimized");
            if (!tlink_sim_ok() || row_state(I_WALK) != TLINK_SAME) fail("minimized: the item sent was not applied");
            if (!T.seq || T.seq->nframes != 30) fail("minimized: the loaded animation was read outside a frame");
            check_no_hang();
            glfwRestoreWindow(ed->window);
            T.sub = 4, T.frames = 0;
        } else if (!minimized(ed) && T.frames > 5) {
            const AnimSeq* s = anim_seq_load(T.walk);
            if (s != T.seq || s->nframes != 40) fail("restored: the loaded animation did not take what arrived minimized");
            next();
        }
        break;
    case 14:
        if (T.frames == 1) tlink_ui_open_settings(true);
        if (pictured(ed, "tlink_5_ajustes.png")) tlink_ui_open_settings(false), next();
        break;
    case 15: // the file closed in the Tlender: the link ends and waits again
        if (T.sub == 0) tlink_sim_post("file_closed"), T.sub = 1;
        else if (pictured(ed, "tlink_6_arquivo_fechado.png")) {
            if (tlink_status()->state != TLINK_CLOSED && tlink_status()->state != TLINK_LISTENING) fail("the file's close did not end the link");
            next();
        }
        break;
    case 16: // minimized with the link off: the loop sleeps (a few passes) and the watchdog stays quiet
        if (T.sub == 0) {
            tlink_listen(false);
            minimize(ed);
            T.sub = 1;
        } else if (T.sub == 1) {
            double held = re_time_seconds() - T.since;
            if (held < watchdog_hold()) break;
            if (!minimized(ed)) fail("the window did not stay minimized");
            if (tlink_status()->state != TLINK_OFF) fail("the link did not go off");
            if ((double)T.frames > held * 6.0 + 4.0) fail("the minimized loop does not sleep with the link off");
            printf("[RealEngine] Tlink UI test: %d loop passes in %.1f s minimized, link off\n", T.frames, held);
            check_no_hang();
            glfwRestoreWindow(ed->window);
            T.sub = 2;
        } else if (!minimized(ed)) next();
        break;
    default:
        if (T.frames < 10) break;
        printf("[RealEngine] Tlink UI test: tlink_frame max %.3f ms\n", tlink_status()->frame_ms_max);
        finish(ed);
        *ok = T.ok;
        return true;
    }
    return false;
}
