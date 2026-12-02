// (Q23-7) Pose editing in the animation editor: the selected bone's rotation gizmo over the viewport (three rings, its
// own axes; a drag keys the bone at the playhead: Auto Key), the Pose section (the key's turn in degrees, Key, the
// bone's keys, Bake Keys) and the Control Rig section (its controls: FK on a bone, IK on a chain ending at the bone;
// each value keyed at the playhead; IK targets dragged in the viewport; Record to Sequence). Included by anim_editor.c.
#include "control_rig.h"

static struct {
    int hot, drag;          // the ring under the mouse / being dragged (-1: none)
    float last_angle;       // the drag's last screen angle (radians)
    float sign;             // the ring's turn on screen against the bone's
    ControlRig rig;         // the sequence's mesh's Control Rig (loaded / made here)
    bool rig_loaded, show_rig;
    int ik_drag;            // an IK target being dragged (control index; -1)
    char rig_for[ANIM_NAME];
} PE = { .hot = -1, .drag = -1, .show_rig = true, .ik_drag = -1 };

static void pe_qmul(const float a[4], const float b[4], float o[4]) {
    float r[4] = { a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                   a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2] };
    memcpy(o, r, sizeof r);
}
static void pe_axis_angle(int axis, float rad, float q[4]) {
    q[0] = q[1] = q[2] = 0.0f, q[3] = cosf(rad * 0.5f);
    q[axis] = sinf(rad * 0.5f);
}

// the rig file beside the mesh: <mesh folder>/CR_<mesh>.rcrig
static void pe_rig_path(const SkelMesh* m, char* out, size_t cap) {
    snprintf(out, cap, "%s", m->path);
    char* sl = strrchr(out, '/');
    if (sl) snprintf(sl + 1, cap - (size_t)(sl + 1 - out), "CR_%s.rcrig", m->name);
}

static void pe_rig_ensure(const SkelMesh* m) {
    if (PE.rig_loaded && !strcmp(PE.rig_for, m->name)) return;
    char path[600];
    pe_rig_path(m, path, sizeof path);
    if (!crig_load(path, &PE.rig)) {
        memset(&PE.rig, 0, sizeof PE.rig);
        snprintf(PE.rig.path, sizeof PE.rig.path, "%s", path);
        snprintf(PE.rig.skeleton, sizeof PE.rig.skeleton, "%s", m->name);
    }
    snprintf(PE.rig_for, sizeof PE.rig_for, "%s", m->name);
    PE.rig_loaded = true;
}

// The pose shown with the rig over it (anim_editor.c's preview of a sequence)
static void pe_pose(const SkelMesh* m, AnimXf* pose) {
    if (!m || E.kind != ED_SEQ) return;
    pe_rig_ensure(m);
    if (PE.show_rig && PE.rig.ncontrols) crig_apply(&PE.rig, m, E.time, pose);
}

// The gizmo over the viewport at (at, size): the selected bone's three rings; the IK targets' handles
static void pe_gizmo(const SkelMesh* m, const AnimXf* pose, ImVec2 at, ImVec2 size) {
    if (!m || !E.seq || E.kind != ED_SEQ || E.bone < 0 || E.bone >= (int)m->nbones) return;
    const float id[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 } };
    float rows[1][3][4]; // (only the selected bone's rows are kept: the world rows of all of them are scratch, released at once)
    {
        size_t mk = anim_scratch_mark();
        float(*all)[3][4] = anim_scratch_rows(m->nbones);
        if (!all) return;
        anim_world(m, pose, id, all);
        memcpy(rows[0], all[E.bone], sizeof rows[0]);
        anim_scratch_release(mk);
    }
    float c[3] = { rows[0][0][3], rows[0][1][3], rows[0][2][3] }, cs[2];
    if (!avp_to_screen(&E.vp, c, cs)) return;
    float px[3];
    avp_screen_delta(&E.vp, c, 1.0f, 0.0f, px);
    float cm_px = sqrtf(px[0] * px[0] + px[1] * px[1] + px[2] * px[2]), R = 60.0f * (cm_px > 1e-5f ? cm_px : 0.1f);
    float ax[3][3];
    for (int j = 0; j < 3; j++) {
        float l = sqrtf(rows[0][0][j] * rows[0][0][j] + rows[0][1][j] * rows[0][1][j] + rows[0][2][j] * rows[0][2][j]);
        for (int i = 0; i < 3; i++) ax[j][i] = l > 1e-6f ? rows[0][i][j] / l : (float)(i == j);
    }
    ImDrawList* dl = igGetWindowDrawList();
    ImGuiIO* io = igGetIO_Nil();
    ImVec2 mp = io->MousePos;
    bool inside = mp.x >= at.x && mp.y >= at.y && mp.x < at.x + size.x && mp.y < at.y + size.y;
    static const int col[3] = { TK_RED, TK_GREEN, TK_BLUE };
    enum { N = 48 };
    int hot = -1;
    float best = 7.0f, signs[3] = { 1.0f, 1.0f, 1.0f };
    for (int a = 0; a < 3; a++) {
        const float* u = ax[(a + 1) % 3]; // (the ring of axis a: in the plane of the other two)
        const float* v = ax[(a + 2) % 3];
        ImVec2 pts[N + 1];
        bool ok = true;
        for (int i = 0; i <= N && ok; i++) {
            float th = 6.2831853f * (float)i / N, p[3], s[2];
            for (int k = 0; k < 3; k++) p[k] = c[k] + R * (cosf(th) * u[k] + sinf(th) * v[k]);
            ok = avp_to_screen(&E.vp, p, s);
            pts[i] = (ImVec2){ s[0], s[1] };
        }
        if (!ok) continue;
        // its turn on screen: the first step's angle about the center (counterclockwise on screen is +)
        float a0 = atan2f(pts[0].y - cs[1], pts[0].x - cs[0]), a1 = atan2f(pts[1].y - cs[1], pts[1].x - cs[0]), da = a1 - a0;
        while (da > 3.14159265f) da -= 6.2831853f;
        while (da < -3.14159265f) da += 6.2831853f;
        signs[a] = da >= 0.0f ? 1.0f : -1.0f;
        for (int i = 0; i < N && inside && PE.drag < 0; i++) { // (the nearest ring under the mouse)
            float ex = pts[i + 1].x - pts[i].x, ey = pts[i + 1].y - pts[i].y, l2 = ex * ex + ey * ey;
            float t = l2 > 1e-6f ? fminf(fmaxf(((mp.x - pts[i].x) * ex + (mp.y - pts[i].y) * ey) / l2, 0.0f), 1.0f) : 0.0f;
            float dx = pts[i].x + ex * t - mp.x, dy = pts[i].y + ey * t - mp.y, d = sqrtf(dx * dx + dy * dy);
            if (d < best) best = d, hot = a;
        }
        bool lit = (PE.drag < 0 ? hot == a : PE.drag == a);
        ImDrawList_AddPolyline(dl, pts, N + 1, TH(col[a]), lit ? 3.5f : 1.8f, 0);
    }
    PE.hot = PE.drag < 0 ? hot : PE.drag;
    float ang = atan2f(mp.y - cs[1], mp.x - cs[0]);
    if (PE.drag < 0 && hot >= 0 && igIsMouseClicked_Bool(ImGuiMouseButton_Left, false))
        PE.drag = hot, PE.last_angle = ang, PE.sign = signs[hot], E.playing = false;
    if (PE.drag >= 0) {
        if (!igIsMouseDown_Nil(ImGuiMouseButton_Left)) PE.drag = -1;
        else {
            float d = ang - PE.last_angle;
            while (d > 3.14159265f) d -= 6.2831853f;
            while (d < -3.14159265f) d += 6.2831853f;
            PE.last_angle = ang;
            if (fabsf(d) > 1e-5f) { // Auto Key: the bone's key at the playhead turned about its own axis
                float cur[4], r[4], nq[4];
                anim_bone_key_offset(E.seq, m->bones[E.bone].name, E.time, cur);
                pe_axis_angle(PE.drag, d * PE.sign, r);
                pe_qmul(cur, r, nq);
                anim_bone_key_set(E.seq, m->bones[E.bone].name, E.time, nq);
                E.unsaved = true;
            }
        }
    }
}

// the IK targets as handles in the viewport, dragged in the view's plane (keyed at the playhead)
static void pe_ik_handles(const SkelMesh* m, ImVec2 at, ImVec2 size) {
    if (!m || E.kind != ED_SEQ || !PE.show_rig) return;
    ImDrawList* dl = igGetWindowDrawList();
    ImGuiIO* io = igGetIO_Nil();
    ImVec2 mp = io->MousePos;
    bool inside = mp.x >= at.x && mp.y >= at.y && mp.x < at.x + size.x && mp.y < at.y + size.y;
    for (uint32_t i = 0; i < PE.rig.ncontrols; i++) {
        CrigControl* c = &PE.rig.controls[i];
        if (c->kind != CRIG_IK || !c->enabled) continue;
        float v[3], s[2];
        crig_value(&PE.rig, (int)i, E.time, v);
        if (!avp_to_screen(&E.vp, v, s)) continue;
        float dx = mp.x - s[0], dy = mp.y - s[1];
        bool hot = inside && dx * dx + dy * dy < 64.0f;
        ImDrawList_AddCircle(dl, (ImVec2){ s[0], s[1] }, 7.0f, TH(TK_ORANGE), 16, hot || PE.ik_drag == (int)i ? 3.0f : 1.8f);
        if (hot && PE.drag < 0 && PE.hot < 0 && igIsMouseClicked_Bool(ImGuiMouseButton_Left, false)) PE.ik_drag = (int)i, E.playing = false;
    }
    if (PE.ik_drag >= 0) {
        if (!igIsMouseDown_Nil(ImGuiMouseButton_Left)) PE.ik_drag = -1;
        else if (io->MouseDelta.x != 0.0f || io->MouseDelta.y != 0.0f) {
            float v[3], d[3];
            crig_value(&PE.rig, PE.ik_drag, E.time, v);
            avp_screen_delta(&E.vp, v, io->MouseDelta.x, io->MouseDelta.y, d);
            for (int k = 0; k < 3; k++) v[k] += d[k];
            crig_key(&PE.rig, PE.ik_drag, E.time, v);
        }
    }
}

// The Pose and Control Rig sections of a sequence's Details
static void pe_panel(SkelMesh* m, AnimSeq* s) {
    if (!m || !s) return;
    if (av_section("Pose", "pose bone key gizmo rotate bake auto key")) {
        const char* bone = E.bone >= 0 && E.bone < (int)m->nbones ? m->bones[E.bone].name : NULL;
        av_row(TR("Bone"), "%s", bone ? bone : TR("(pick a bone in the viewport)"));
        if (bone) {
            float q[4], e[3];
            anim_bone_key_offset(s, bone, E.time, q);
            anim_quat_euler(q, e);
            if (igDragFloat3(TR("Key Rotation"), e, 0.5f, -180.0f, 180.0f, "%.1f", 0)) {
                anim_euler_quat(e, q);
                anim_bone_key_set(s, bone, E.time, q), E.unsaved = true;
            }
            ui_item_tip(TR("The bone's turn keyed at the playhead (degrees, after the animation's): the rings in the viewport set it too."));
            if (igButton(TR("Key##bonekey"), (ImVec2){ 0, 0 })) anim_bone_key_set(s, bone, E.time, q), E.unsaved = true;
            ui_item_tip(TR("Keys the bone at the playhead with its turn now."));
            igSameLine(0, 8);
            uint32_t nk = 0;
            for (uint32_t i = 0; i < s->nbkeys; i++) nk += !strcmp(s->bkeys[i].bone, bone);
            igTextDisabled(TR("%u keys on this bone"), nk);
            for (uint32_t i = 0; i < s->nbkeys; i++) {
                if (strcmp(s->bkeys[i].bone, bone)) continue;
                igPushID_Int((int)i);
                char lab[48];
                snprintf(lab, sizeof lab, "%.2f s", s->bkeys[i].time);
                if (igSelectable_Bool(lab, fabsf(s->bkeys[i].time - E.time) < 1e-3f, 0, (ImVec2){ igGetFontSize() * 6.0f, 0 })) E.time = s->bkeys[i].time, E.playing = false; // tips: none (a key: a click goes to its time)
                igSameLine(0, 6);
                if (igSmallButton("x")) anim_bone_key_remove(s, i), E.unsaved = true; // tips: none (removes the key on its row)
                igPopID();
            }
        }
        if (s->nbkeys && igButton(TR("Bake Keys"), (ImVec2){ 0, 0 })) {
            uint32_t n = anim_bake_bone_keys(s, m);
            snprintf(E.status, sizeof E.status, TR("%u keys baked into the frames."), n);
            E.unsaved = true;
        }
        ui_item_tip(TR("Puts the bone keys into the animation's frames (the layer emptied): Save keeps them."));
    }
    if (av_section("Control Rig", "control rig fk ik controls record sequence")) {
        pe_rig_ensure(m);
        igCheckbox(TR("Show Control Rig"), &PE.show_rig);
        ui_item_tip(TR("The controls pose the preview (off: the animation alone)."));
        const char* bone = E.bone >= 0 && E.bone < (int)m->nbones ? m->bones[E.bone].name : NULL;
        if (igButton(TR("Add FK Control"), (ImVec2){ 0, 0 }) && bone) crig_add_fk(&PE.rig, m, bone);
        ui_item_tip(TR("A control that turns the selected bone after the animation (degrees)."));
        igSameLine(0, 8);
        if (igButton(TR("Add IK Control"), (ImVec2){ 0, 0 }) && bone && E.bone > 0) { // (the chain: the bone, its parent and grandparent)
            int b = E.bone, p = m->bones[b].parent, g = p >= 0 ? m->bones[p].parent : -1;
            if (g >= 0) crig_add_ik(&PE.rig, m, m->bones[g].name, m->bones[p].name, m->bones[b].name);
        }
        ui_item_tip(TR("A target the selected bone reaches by IK (it, its parent and grandparent: a hand, a foot); drag its circle in the viewport."));
        for (uint32_t i = 0; i < PE.rig.ncontrols; i++) {
            CrigControl* c = &PE.rig.controls[i];
            igPushID_Int((int)i);
            igCheckbox("##on", &c->enabled); // tips: none (the control on or off: its row's name says which)
            igSameLine(0, 6);
            igTextUnformatted(c->name, NULL);
            float v[3];
            crig_value(&PE.rig, (int)i, E.time, v);
            if (igDragFloat3("##v", v, c->kind == CRIG_IK ? 0.5f : 0.5f, -10000.0f, 10000.0f, "%.1f", 0)) crig_key(&PE.rig, (int)i, E.time, v); // tips: none (the control's value: degrees for FK, cm for IK)
            igSameLine(0, 6);
            if (igSmallButton(TR("Key##bonekey"))) crig_key(&PE.rig, (int)i, E.time, v);
            igPopID();
        }
        if (igButton(TR("Save Control Rig"), (ImVec2){ 0, 0 }))
            snprintf(E.status, sizeof E.status, "%s", crig_save(&PE.rig) ? TR("Saved.") : TR("Could not save."));
        ui_item_tip(TR("Writes the Control Rig beside the Skeletal Mesh (CR_<mesh>.rcrig)."));
        igSameLine(0, 8);
        if (igButton(TR("Record to Sequence"), (ImVec2){ 0, 0 })) {
            char path[700];
            snprintf(path, sizeof path, "%s", s->path);
            char* dot = strrchr(path, '.');
            if (dot) *dot = 0;
            strncat(path, "_Rig.ranim", sizeof path - strlen(path) - 1);
            bool ok = crig_record(&PE.rig, m, s, path);
            snprintf(E.status, sizeof E.status, "%s", ok ? TR("Recorded to a new sequence (<name>_Rig).") : TR("Could not record."));
        }
        ui_item_tip(TR("A new sequence: this animation with the Control Rig over it, frame by frame (<name>_Rig)."));
    }
}
