// (2026-11-26) The plugins' own icons (Edit > Plugins: each plugin shows what it is; notas-dev/icones-e-tooltips.md), included
// by ui_icons.c: the same grammar (a 16 grid, the stroke in col, the bodies in g_fill: the horror ones red, the farm
// ones green, the editor kit's in their asset families). icon_more's default comes here.
static void arc(ImDrawList* dl, float cx, float cy, float r, float a0, float a1, uint32_t col, float t) {
    ImDrawList_PathArcTo(dl, P(cx, cy), r, a0, a1, 14);
    ImDrawList_PathStroke(dl, col, t, 0);
}
static bool icon_plugins(ImDrawList* dl, UiIcon icon, float x, float y, float s, uint32_t col, float t) {
    float u = s / 16.0f, cx = x + s * 0.5f, cy = y + s * 0.5f;
    switch (icon) {
    // --- the editor kit's ---
    case ICON_SCREENSHOT: // a photo with its corner marks and a flash
        body_rect(dl, P(x + 2 * u, y + 4 * u), P(x + 14 * u, y + 13 * u), 1.0f * u, col, t, 0);
        ImDrawList_AddCircle(dl, P(cx, y + 8.5f * u), 2.6f * u, col, 0, t);
        ImDrawList_AddRectFilled(dl, P(x + 5 * u, y + 2.5f * u), P(x + 9 * u, y + 4 * u), col, 0.5f * u, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 12 * u, y + 6 * u), 0.8f * u, col, 0);
        break;
    case ICON_SAFE_FRAME: { // a screen's corners, the safe area inside dashed
        float a = 2 * u, b = 14 * u, l = 3.5f * u;
        float cs[4][2] = { { a, a }, { b, a }, { a, b }, { b, b } };
        ImDrawList_AddRectFilled(dl, P(x + 4.5f * u, y + 4.5f * u), P(x + 11.5f * u, y + 11.5f * u), g_fill, 0.5f * u, 0);
        for (int i = 0; i < 4; i++) {
            float sx = cs[i][0] < s * 0.5f ? 1.0f : -1.0f, sy = cs[i][1] < s * 0.5f ? 1.0f : -1.0f;
            ImDrawList_AddLine(dl, P(x + cs[i][0], y + cs[i][1]), P(x + cs[i][0] + sx * l, y + cs[i][1]), col, t);
            ImDrawList_AddLine(dl, P(x + cs[i][0], y + cs[i][1]), P(x + cs[i][0], y + cs[i][1] + sy * l), col, t);
        }
        for (int i = 0; i < 3; i++) ImDrawList_AddLine(dl, P(x + (5 + 2.2f * i) * u, y + 4.5f * u), P(x + (6.2f + 2.2f * i) * u, y + 4.5f * u), col, t * 0.7f);
        for (int i = 0; i < 3; i++) ImDrawList_AddLine(dl, P(x + (5 + 2.2f * i) * u, y + 11.5f * u), P(x + (6.2f + 2.2f * i) * u, y + 11.5f * u), col, t * 0.7f);
        break;
    }
    case ICON_SOUND_AUDIT: // a speaker beside a list being checked
        body_rect(dl, P(x + 1.5f * u, y + 6 * u), P(x + 4 * u, y + 10 * u), 0.4f * u, col, t, 0);
        body_tri(dl, P(x + 4 * u, y + 6 * u), P(x + 7 * u, y + 3.5f * u), P(x + 7 * u, y + 12.5f * u), col, t);
        for (int i = 0; i < 3; i++) {
            float ly = y + (4.5f + 3.2f * i) * u;
            ImDrawList_AddLine(dl, P(x + 9 * u, ly), P(x + 10 * u, ly + 1 * u), col, t);
            ImDrawList_AddLine(dl, P(x + 10 * u, ly + 1 * u), P(x + 11.2f * u, ly - 0.8f * u), col, t);
            ImDrawList_AddLine(dl, P(x + 12 * u, ly + 0.2f * u), P(x + 14.5f * u, ly + 0.2f * u), col, t);
        }
        break;
    // --- horror ---
    case ICON_ANIMATRONIC: // a robot's head: the jaw on its bolts, two glowing eyes
        body_rect(dl, P(x + 3 * u, y + 3 * u), P(x + 13 * u, y + 10 * u), 2.0f * u, col, t, 0);
        body_rect(dl, P(x + 4.5f * u, y + 10.5f * u), P(x + 11.5f * u, y + 13.5f * u), 0.8f * u, col, t, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 6 * u, y + 6.5f * u), 1.3f * u, col, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 10 * u, y + 6.5f * u), 1.3f * u, col, 0);
        for (int i = 0; i < 3; i++) ImDrawList_AddLine(dl, P(x + (6 + 2 * i) * u, y + 10.5f * u), P(x + (6 + 2 * i) * u, y + 13.5f * u), col, t * 0.7f);
        ImDrawList_AddLine(dl, P(cx, y + 3 * u), P(cx, y + 1 * u), col, t);
        break;
    case ICON_SERVO: { // a gear with a jerky arm: the servo's steps
        body_circle(dl, P(x + 6 * u, y + 10 * u), 3.6f * u, col, t);
        for (int i = 0; i < 8; i++) {
            float a = (float)i * 0.785f;
            ImDrawList_AddLine(dl, P(x + 6 * u + cosf(a) * 3.6f * u, y + 10 * u + sinf(a) * 3.6f * u), P(x + 6 * u + cosf(a) * 5.0f * u, y + 10 * u + sinf(a) * 5.0f * u), col, t * 1.3f);
        }
        ImDrawList_AddCircleFilled(dl, P(x + 6 * u, y + 10 * u), 1.1f * u, col, 0);
        ImVec2 arm[4] = { P(x + 6 * u, y + 10 * u), P(x + 9 * u, y + 6 * u), P(x + 11 * u, y + 6 * u), P(x + 14 * u, y + 2 * u) };
        stroke_path(dl, arm, 4, col, t);
        ImDrawList_AddCircleFilled(dl, P(x + 14 * u, y + 2 * u), 1.0f * u, col, 0);
        break;
    }
    case ICON_CHASE: { // a running figure with speed lines
        ImDrawList_AddCircleFilled(dl, P(x + 10 * u, y + 3 * u), 1.6f * u, col, 0);
        ImVec2 body[3] = { P(x + 9.5f * u, y + 5 * u), P(x + 8 * u, y + 9 * u), P(x + 10.5f * u, y + 11 * u) };
        stroke_path(dl, body, 3, col, t * 1.2f);
        ImVec2 leg[3] = { P(x + 8 * u, y + 9 * u), P(x + 6 * u, y + 11.5f * u), P(x + 4 * u, y + 12 * u) };
        stroke_path(dl, leg, 3, col, t * 1.2f);
        ImDrawList_AddLine(dl, P(x + 10.5f * u, y + 11 * u), P(x + 10 * u, y + 14 * u), col, t * 1.2f);
        ImVec2 arms[3] = { P(x + 6.5f * u, y + 6.5f * u), P(x + 9.3f * u, y + 6 * u), P(x + 12 * u, y + 8 * u) };
        stroke_path(dl, arms, 3, col, t);
        for (int i = 0; i < 3; i++) ImDrawList_AddLine(dl, P(x + 1 * u, y + (5 + 2.5f * i) * u), P(x + (4 - 0.6f * i) * u, y + (5 + 2.5f * i) * u), col, t * 0.8f);
        break;
    }
    case ICON_CRAWLER: { // a crooked many-legged body on a wall
        ImDrawList_AddLine(dl, P(x + 1 * u, y + 1 * u), P(x + 1 * u, y + 15 * u), col, t * 0.7f);
        body_circle(dl, P(x + 8 * u, y + 8 * u), 2.6f * u, col, t);
        ImDrawList_AddCircleFilled(dl, P(x + 10.5f * u, y + 6 * u), 1.4f * u, col, 0);
        float lg[4][4] = { { 6, 6.5f, 3, 3 }, { 6, 9.5f, 2.5f, 12.5f }, { 9.5f, 10, 12, 14 }, { 10, 8.5f, 14.5f, 9.5f } };
        for (int i = 0; i < 4; i++) {
            float mx = (lg[i][0] + lg[i][2]) * 0.5f + (i % 2 ? 1.2f : -1.2f), my = (lg[i][1] + lg[i][3]) * 0.5f + (i < 2 ? -1.0f : 1.0f);
            ImVec2 l[3] = { P(x + lg[i][0] * u, y + lg[i][1] * u), P(x + mx * u, y + my * u), P(x + lg[i][2] * u, y + lg[i][3] * u) };
            stroke_path(dl, l, 3, col, t);
        }
        break;
    }
    case ICON_DOOR: // a door ajar on its frame, the knob
        body_rect(dl, P(x + 3 * u, y + 1.5f * u), P(x + 13 * u, y + 14.5f * u), 0.5f * u, col, t, 0);
        { ImVec2 d[4] = { P(x + 3 * u, y + 1.5f * u), P(x + 9.5f * u, y + 3 * u), P(x + 9.5f * u, y + 13.5f * u), P(x + 3 * u, y + 14.5f * u) };
          body_poly(dl, d, 4, col, t); }
        ImDrawList_AddCircleFilled(dl, P(x + 8.2f * u, y + 8.5f * u), 0.8f * u, col, 0);
        break;
    case ICON_HEARTBEAT: { // a heart (two lobes and its point) with the pulse line across it
        float r = 3.2f * u, ly = y + 6 * u, lx = x + 5 * u, rx = x + 11 * u;
        ImDrawList_AddCircleFilled(dl, P(lx, ly), r, g_fill, 0);
        ImDrawList_AddCircleFilled(dl, P(rx, ly), r, g_fill, 0);
        ImDrawList_AddTriangleFilled(dl, P(x + 2 * u, y + 7.5f * u), P(x + 14 * u, y + 7.5f * u), P(cx, y + 14.5f * u), g_fill);
        arc(dl, lx, ly, r, 2.6f, 6.2f, col, t);
        arc(dl, rx, ly, r, 3.22f, 6.82f, col, t);
        ImDrawList_AddLine(dl, P(lx + r * cosf(2.6f), ly + r * sinf(2.6f)), P(cx, y + 14.5f * u), col, t);
        ImDrawList_AddLine(dl, P(rx + r * cosf(0.54f), ly + r * sinf(0.54f)), P(cx, y + 14.5f * u), col, t);
        ImVec2 p[6] = { P(x + 0.5f * u, y + 8.5f * u), P(x + 5 * u, y + 8.5f * u), P(x + 6.5f * u, y + 5.5f * u), P(x + 8.5f * u, y + 11.5f * u), P(x + 10 * u, y + 8.5f * u), P(x + 15.5f * u, y + 8.5f * u) };
        stroke_path(dl, p, 6, col, t);
        break;
    }
    case ICON_FLASHLIGHT: { // a torch lying aslant, its beam
        ImVec2 b[4] = { P(x + 1.5f * u, y + 12 * u), P(x + 6 * u, y + 7.5f * u), P(x + 8 * u, y + 9.5f * u), P(x + 3.5f * u, y + 14 * u) };
        body_poly(dl, b, 4, col, t);
        ImVec2 h[4] = { P(x + 6 * u, y + 7.5f * u), P(x + 8 * u, y + 4.5f * u), P(x + 11 * u, y + 7.5f * u), P(x + 8 * u, y + 9.5f * u) };
        body_poly(dl, h, 4, col, t);
        for (int i = 0; i < 3; i++) {
            float a = -0.9f + 0.45f * (float)i;
            ImDrawList_AddLine(dl, P(x + 10 * u + cosf(a) * 1.5f * u, y + 5.5f * u + sinf(a) * 1.5f * u), P(x + 10 * u + cosf(a) * 5.0f * u, y + 5.5f * u + sinf(a) * 5.0f * u), col, t);
        }
        break;
    }
    case ICON_HAND: { // (2026-11-26) a fist gripping a rope (the Grab Tool pulls): the forearm, the curled fingers, the thumb over them
        ImDrawList_AddLine(dl, P(x + 6.5f * u, y + 0.8f * u), P(x + 6.5f * u, y + 15.2f * u), col, t * 1.5f); // (the rope, behind)
        body_rect(dl, P(x + 10 * u, y + 7.2f * u), P(x + 15.5f * u, y + 12.2f * u), 0.8f * u, col, t, 0);   // (the forearm)
        body_rect(dl, P(x + 3 * u, y + 5 * u), P(x + 11 * u, y + 13.5f * u), 2.4f * u, col, t, 0);         // (the fist)
        for (int i = 0; i < 4; i++) { // (the fingers curled round the rope: their knuckles out on the left, their seams)
            body_circle(dl, P(x + 3.4f * u, y + (6.4f + 2.0f * i) * u), 1.15f * u, col, t * 0.9f);
            if (i) ImDrawList_AddLine(dl, P(x + 3.6f * u, y + (5.4f + 2.0f * i) * u), P(x + 7.4f * u, y + (5.4f + 2.0f * i) * u), col, t * 0.8f);
        }
        ImVec2 th[3] = { P(x + 10.6f * u, y + 6.6f * u), P(x + 8.6f * u, y + 7.4f * u), P(x + 6.4f * u, y + 9.6f * u) }; // (the thumb)
        stroke_path(dl, th, 3, col, t * 1.2f);
        break;
    }
    case ICON_LOCKER: // a tall locker, its vents, eyes in the dark between them
        body_rect(dl, P(x + 4 * u, y + 1 * u), P(x + 12 * u, y + 15 * u), 0.8f * u, col, t, 0);
        for (int i = 0; i < 3; i++) ImDrawList_AddLine(dl, P(x + 6 * u, y + (3 + 1.4f * i) * u), P(x + 10 * u, y + (3 + 1.4f * i) * u), col, t * 0.7f);
        ImDrawList_AddCircleFilled(dl, P(x + 6.8f * u, y + 9.5f * u), 0.7f * u, col, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 9.2f * u, y + 9.5f * u), 0.7f * u, col, 0);
        ImDrawList_AddLine(dl, P(x + 10.5f * u, y + 11.5f * u), P(x + 10.5f * u, y + 13 * u), col, t);
        break;
    case ICON_SCREAM: { // a face screaming: wide eyes, the open mouth
        body_circle(dl, P(cx, cy), 6.5f * u, col, t);
        ImDrawList_AddCircle(dl, P(x + 5.8f * u, y + 6.2f * u), 1.3f * u, col, 0, t);
        ImDrawList_AddCircle(dl, P(x + 10.2f * u, y + 6.2f * u), 1.3f * u, col, 0, t);
        ImDrawList_AddEllipseFilled(dl, P(cx, y + 11 * u), P(1.7f * u, 2.6f * u), col, 0.0f, 0);
        break;
    }
    case ICON_EMERGENCY: { // a beacon light on its base, its rays
        ImVec2 dome[4] = { P(x + 4.5f * u, y + 12 * u), P(x + 4.5f * u, y + 8 * u), P(x + 11.5f * u, y + 8 * u), P(x + 11.5f * u, y + 12 * u) };
        body_poly(dl, dome, 4, col, t);
        ImDrawList_PathArcTo(dl, P(cx, y + 8 * u), 3.5f * u, 3.14159f, 6.28318f, 12);
        ImDrawList_PathStroke(dl, col, t, 0);
        ImDrawList_AddRectFilled(dl, P(x + 3 * u, y + 12 * u), P(x + 13 * u, y + 14 * u), col, 0.4f * u, 0);
        ImDrawList_AddLine(dl, P(cx, y + 1 * u), P(cx, y + 2.5f * u), col, t);
        ImDrawList_AddLine(dl, P(x + 2 * u, y + 3.5f * u), P(x + 3.2f * u, y + 4.8f * u), col, t);
        ImDrawList_AddLine(dl, P(x + 14 * u, y + 3.5f * u), P(x + 12.8f * u, y + 4.8f * u), col, t);
        break;
    }
    case ICON_NOTE: // a torn page with written lines
    {   ImVec2 pg[6] = { P(x + 3 * u, y + 1.5f * u), P(x + 13 * u, y + 1.5f * u), P(x + 13 * u, y + 13 * u), P(x + 10 * u, y + 14.5f * u), P(x + 7 * u, y + 13.2f * u), P(x + 3 * u, y + 14.5f * u) };
        ImDrawList_AddConcavePolyFilled(dl, pg, 6, g_fill);
        ImDrawList_AddPolyline(dl, pg, 6, col, t, ImDrawFlags_Closed);
        for (int i = 0; i < 4; i++) ImDrawList_AddLine(dl, P(x + 5 * u, y + (4.5f + 2.2f * i) * u), P(x + (i == 3 ? 8.5f : 11) * u, y + (4.5f + 2.2f * i) * u), col, t * 0.8f);
        break;
    }
    case ICON_MASK: // a mask: its eye holes, the band
        { ImVec2 m[6] = { P(x + 2 * u, y + 5 * u), P(x + 14 * u, y + 5 * u), P(x + 13 * u, y + 10 * u), P(cx, y + 14 * u), P(x + 3 * u, y + 10 * u), P(x + 2 * u, y + 5 * u) };
          ImDrawList_AddConcavePolyFilled(dl, m, 5, g_fill);
          ImDrawList_AddPolyline(dl, m, 5, col, t, ImDrawFlags_Closed); }
        ImDrawList_AddEllipseFilled(dl, P(x + 5.5f * u, y + 7.5f * u), P(1.6f * u, 1.0f * u), col, 0.0f, 0);
        ImDrawList_AddEllipseFilled(dl, P(x + 10.5f * u, y + 7.5f * u), P(1.6f * u, 1.0f * u), col, 0.0f, 0);
        ImDrawList_AddLine(dl, P(x + 2 * u, y + 5.5f * u), P(x + 0.5f * u, y + 4 * u), col, t);
        ImDrawList_AddLine(dl, P(x + 14 * u, y + 5.5f * u), P(x + 15.5f * u, y + 4 * u), col, t);
        break;
    case ICON_CLOCK: // a clock face, its hands near midnight
        body_circle(dl, P(cx, cy), 6.5f * u, col, t);
        for (int i = 0; i < 12; i += 3) {
            float a = (float)i * 0.5236f;
            ImDrawList_AddLine(dl, P(cx + cosf(a) * 5.0f * u, cy + sinf(a) * 5.0f * u), P(cx + cosf(a) * 6.0f * u, cy + sinf(a) * 6.0f * u), col, t);
        }
        ImDrawList_AddLine(dl, P(cx, cy), P(cx, cy - 4.5f * u), col, t);
        ImDrawList_AddLine(dl, P(cx, cy), P(cx + 2.5f * u, cy + 1.2f * u), col, t);
        break;
    case ICON_FOOTSTEPS: // two footprints
        ImDrawList_AddEllipseFilled(dl, P(x + 5 * u, y + 10.5f * u), P(1.8f * u, 2.8f * u), g_fill, -0.2f, 0);
        ImDrawList_AddEllipse(dl, P(x + 5 * u, y + 10.5f * u), P(1.8f * u, 2.8f * u), col, -0.2f, 0, t);
        ImDrawList_AddCircleFilled(dl, P(x + 4.2f * u, y + 6.4f * u), 0.9f * u, col, 0);
        ImDrawList_AddEllipseFilled(dl, P(x + 11 * u, y + 7 * u), P(1.8f * u, 2.8f * u), g_fill, 0.2f, 0);
        ImDrawList_AddEllipse(dl, P(x + 11 * u, y + 7 * u), P(1.8f * u, 2.8f * u), col, 0.2f, 0, t);
        ImDrawList_AddCircleFilled(dl, P(x + 11.8f * u, y + 2.9f * u), 0.9f * u, col, 0);
        break;
    case ICON_PEEK: // a wall's edge with an eye looking out from behind it
        body_rect(dl, P(x + 1 * u, y + 1 * u), P(x + 7 * u, y + 15 * u), 0.3f * u, col, t, 0);
        ImDrawList_AddEllipse(dl, P(x + 10 * u, cy), P(4 * u, 2.4f * u), col, 0.0f, 0, t);
        ImDrawList_AddCircleFilled(dl, P(x + 10.5f * u, cy), 1.3f * u, col, 0);
        break;
    case ICON_BOLT: { // a lightning bolt
        ImVec2 b[6] = { P(x + 9.5f * u, y + 1 * u), P(x + 3.5f * u, y + 9 * u), P(x + 7.5f * u, y + 9 * u), P(x + 6 * u, y + 15 * u), P(x + 12.5f * u, y + 6.5f * u), P(x + 8.5f * u, y + 6.5f * u) };
        ImDrawList_AddConcavePolyFilled(dl, b, 6, g_fill);
        ImDrawList_AddPolyline(dl, b, 6, col, t, ImDrawFlags_Closed);
        break;
    }
    case ICON_KEYPAD: // a combination padlock: the shackle, the dials
        arc(dl, cx, y + 6.5f * u, 3.5f * u, 3.14159f, 6.28318f, col, t);
        ImDrawList_AddLine(dl, P(cx - 3.5f * u, y + 6.5f * u), P(cx - 3.5f * u, y + 7.5f * u), col, t);
        ImDrawList_AddLine(dl, P(cx + 3.5f * u, y + 6.5f * u), P(cx + 3.5f * u, y + 7.5f * u), col, t);
        body_rect(dl, P(x + 2.5f * u, y + 7.5f * u), P(x + 13.5f * u, y + 14.5f * u), 1.2f * u, col, t, 0);
        for (int i = 0; i < 3; i++) ImDrawList_AddRect(dl, P(x + (4 + 3 * i) * u, y + 9.5f * u), P(x + (6 + 3 * i) * u, y + 12.5f * u), col, 0.3f * u, t * 0.8f, 0);
        break;
    case ICON_SPIRAL: { // a spiral: the mind going
        ImVec2 sp[28];
        for (int i = 0; i < 28; i++) {
            float a = (float)i * 0.45f, r = 0.4f * u + (float)i * 0.23f * u;
            sp[i] = P(cx + cosf(a) * r, cy + sinf(a) * r);
        }
        ImDrawList_AddCircleFilled(dl, P(cx, cy), 6.5f * u, g_fill, 0);
        stroke_path(dl, sp, 28, col, t);
        break;
    }
    case ICON_SCARE: { // a burst with an exclamation mark
        ImVec2 st[16];
        for (int i = 0; i < 16; i++) {
            float a = (float)i * 0.3927f - 1.5708f, r = (i % 2 ? 4.0f : 7.0f) * u;
            st[i] = P(cx + cosf(a) * r, cy + sinf(a) * r);
        }
        ImDrawList_AddConcavePolyFilled(dl, st, 16, g_fill);
        ImDrawList_AddPolyline(dl, st, 16, col, t, ImDrawFlags_Closed);
        ImDrawList_AddLine(dl, P(cx, cy - 3 * u), P(cx, cy + 0.8f * u), col, t * 1.3f);
        ImDrawList_AddCircleFilled(dl, P(cx, cy + 2.6f * u), 0.8f * u, col, 0);
        break;
    }
    case ICON_CCTV: // a security camera on its wall bracket, its red light
        { ImVec2 b[4] = { P(x + 2 * u, y + 4 * u), P(x + 12 * u, y + 6.5f * u), P(x + 11 * u, y + 10 * u), P(x + 1 * u, y + 7.5f * u) };
          body_poly(dl, b, 4, col, t); }
        ImDrawList_AddLine(dl, P(x + 12 * u, y + 6.5f * u), P(x + 14 * u, y + 7.5f * u), col, t);
        ImDrawList_AddLine(dl, P(x + 7 * u, y + 9 * u), P(x + 8 * u, y + 13 * u), col, t);
        ImDrawList_AddLine(dl, P(x + 5 * u, y + 14 * u), P(x + 11 * u, y + 14 * u), col, t);
        ImDrawList_AddCircleFilled(dl, P(x + 4 * u, y + 5.8f * u), 0.8f * u, col, 0);
        break;
    case ICON_TWO_FACE: // a face split: one half another's
        body_circle(dl, P(cx, cy), 6.5f * u, col, t);
        ImDrawList_AddLine(dl, P(cx, y + 1.5f * u), P(cx, y + 14.5f * u), col, t);
        ImDrawList_AddCircleFilled(dl, P(x + 5.5f * u, y + 6.5f * u), 1.0f * u, col, 0);
        ImDrawList_AddLine(dl, P(x + 9.5f * u, y + 6.5f * u), P(x + 12 * u, y + 6.5f * u), col, t);
        arc(dl, x + 5.5f * u, y + 10 * u, 2.0f * u, 0.3f, 2.8f, col, t);
        ImDrawList_AddLine(dl, P(x + 9.5f * u, y + 11 * u), P(x + 12 * u, y + 10 * u), col, t);
        break;
    case ICON_TABLET: // a tablet showing a camera's view and a map dot
        body_rect(dl, P(x + 1.5f * u, y + 3 * u), P(x + 14.5f * u, y + 13 * u), 1.2f * u, col, t, 0);
        ImDrawList_AddRect(dl, P(x + 3 * u, y + 4.5f * u), P(x + 13 * u, y + 11.5f * u), col, 0.3f * u, t * 0.7f, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 10.5f * u, y + 7 * u), 0.9f * u, col, 0);
        ImDrawList_AddLine(dl, P(x + 4 * u, y + 10.5f * u), P(x + 7 * u, y + 7.5f * u), col, t * 0.8f);
        ImDrawList_AddLine(dl, P(x + 7 * u, y + 7.5f * u), P(x + 9 * u, y + 10.5f * u), col, t * 0.8f);
        break;
    // --- farm ---
    case ICON_BALE: // a round bale: its spiral face, the wrap
        body_rect(dl, P(x + 6 * u, y + 4 * u), P(x + 14 * u, y + 13 * u), 0.5f * u, col, t, 0);
        body_circle(dl, P(x + 6 * u, y + 8.5f * u), 4.5f * u, col, t);
        ImDrawList_AddCircle(dl, P(x + 6 * u, y + 8.5f * u), 2.6f * u, col, 0, t * 0.8f);
        ImDrawList_AddCircleFilled(dl, P(x + 6 * u, y + 8.5f * u), 0.8f * u, col, 0);
        break;
    case ICON_GRAIN: { // a heap of grain, a few kernels falling
        ImVec2 h[5] = { P(x + 1 * u, y + 14 * u), P(x + 5 * u, y + 8 * u), P(x + 8 * u, y + 6.5f * u), P(x + 11 * u, y + 8 * u), P(x + 15 * u, y + 14 * u) };
        ImDrawList_AddConcavePolyFilled(dl, h, 5, g_fill);
        ImDrawList_AddPolyline(dl, h, 5, col, t, ImDrawFlags_Closed);
        for (int i = 0; i < 3; i++) ImDrawList_AddEllipseFilled(dl, P(x + (7 + 1.2f * i) * u, y + (1.8f + 1.5f * i) * u), P(0.5f * u, 0.8f * u), col, 0.3f, 0);
        break;
    }
    case ICON_STEERING: // a steering wheel
        ImDrawList_AddCircle(dl, P(cx, cy), 6.3f * u, col, 0, t * 1.3f);
        ImDrawList_AddCircleFilled(dl, P(cx, cy), 2.0f * u, g_fill, 0);
        ImDrawList_AddCircle(dl, P(cx, cy), 2.0f * u, col, 0, t);
        ImDrawList_AddLine(dl, P(cx - 2 * u, cy), P(cx - 6.3f * u, cy), col, t * 1.2f);
        ImDrawList_AddLine(dl, P(cx + 2 * u, cy), P(cx + 6.3f * u, cy), col, t * 1.2f);
        ImDrawList_AddLine(dl, P(cx, cy + 2 * u), P(cx, cy + 6.3f * u), col, t * 1.2f);
        break;
    case ICON_CONTRACT: // a page with a seal and a signature line
        body_rect(dl, P(x + 3 * u, y + 1.5f * u), P(x + 13 * u, y + 14.5f * u), 0.6f * u, col, t, 0);
        for (int i = 0; i < 3; i++) ImDrawList_AddLine(dl, P(x + 5 * u, y + (4 + 2 * i) * u), P(x + 11 * u, y + (4 + 2 * i) * u), col, t * 0.8f);
        ImDrawList_AddCircleFilled(dl, P(x + 10 * u, y + 11.5f * u), 1.8f * u, col, 0);
        ImDrawList_AddLine(dl, P(x + 5 * u, y + 12.5f * u), P(x + 7.5f * u, y + 12.5f * u), col, t * 0.8f);
        break;
    case ICON_WHEAT: // an ear of wheat on its stalk
        ImDrawList_AddLine(dl, P(cx, y + 15 * u), P(cx, y + 4 * u), col, t);
        for (int i = 0; i < 4; i++) {
            float gy = y + (3.5f + 2.4f * i) * u;
            ImDrawList_AddEllipseFilled(dl, P(cx - 1.6f * u, gy), P(1.0f * u, 1.7f * u), g_fill, -0.6f, 0);
            ImDrawList_AddEllipse(dl, P(cx - 1.6f * u, gy), P(1.0f * u, 1.7f * u), col, -0.6f, 0, t * 0.8f);
            ImDrawList_AddEllipseFilled(dl, P(cx + 1.6f * u, gy), P(1.0f * u, 1.7f * u), g_fill, 0.6f, 0);
            ImDrawList_AddEllipse(dl, P(cx + 1.6f * u, gy), P(1.0f * u, 1.7f * u), col, 0.6f, 0, t * 0.8f);
        }
        ImDrawList_AddCircleFilled(dl, P(cx, y + 1.8f * u), 0.8f * u, col, 0);
        break;
    case ICON_COIN: // a stack of coins
        for (int i = 0; i < 3; i++) {
            float yy = y + (12 - 2.6f * i) * u;
            ImDrawList_AddEllipseFilled(dl, P(cx, yy), P(5.5f * u, 2.0f * u), g_fill, 0.0f, 0);
            ImDrawList_AddEllipse(dl, P(cx, yy), P(5.5f * u, 2.0f * u), col, 0.0f, 0, t);
        }
        ImDrawList_AddLine(dl, P(cx - 1.2f * u, y + 6.8f * u), P(cx + 1.2f * u, y + 6.8f * u), col, t);
        break;
    case ICON_FIELD: // a field in rows to the horizon
        { ImVec2 f[4] = { P(x + 1 * u, y + 14.5f * u), P(x + 5 * u, y + 5 * u), P(x + 11 * u, y + 5 * u), P(x + 15 * u, y + 14.5f * u) };
          body_poly(dl, f, 4, col, t); }
        for (int i = 1; i < 4; i++) ImDrawList_AddLine(dl, P(x + (5 + 1.5f * i) * u, y + 5 * u), P(x + (1 + 3.5f * i) * u, y + 14.5f * u), col, t * 0.8f);
        ImDrawList_AddCircle(dl, P(x + 13 * u, y + 2.5f * u), 1.5f * u, col, 0, t * 0.8f);
        break;
    case ICON_RAIN_CLOUD: // a cloud and its rain
        ImDrawList_AddCircleFilled(dl, P(x + 5.5f * u, y + 6.5f * u), 3.0f * u, g_fill, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 9.5f * u, y + 5.5f * u), 3.8f * u, g_fill, 0);
        arc(dl, x + 5.5f * u, y + 6.5f * u, 3.0f * u, 1.6f, 4.9f, col, t);
        arc(dl, x + 9.5f * u, y + 5.5f * u, 3.8f * u, 3.6f, 7.5f, col, t);
        ImDrawList_AddLine(dl, P(x + 5.5f * u, y + 9.5f * u), P(x + 12.6f * u, y + 9.5f * u), col, t);
        for (int i = 0; i < 3; i++) ImDrawList_AddLine(dl, P(x + (5 + 2.8f * i) * u, y + 11 * u), P(x + (4 + 2.8f * i) * u, y + 14 * u), col, t);
        break;
    case ICON_FUEL: { // a fuel drop
        ImVec2 d[12];
        for (int i = 0; i < 11; i++) {
            float a = 3.14159f * (float)i / 10.0f;
            d[i] = P(cx + cosf(a) * 4.5f * u, y + 10 * u + sinf(a) * 4.5f * u);
        }
        d[11] = P(cx, y + 1.5f * u);
        ImVec2 q[12];
        for (int i = 0; i < 12; i++) q[i] = d[i];
        ImDrawList_AddConcavePolyFilled(dl, q, 12, g_fill);
        ImDrawList_AddPolyline(dl, q, 12, col, t, ImDrawFlags_Closed);
        arc(dl, cx, y + 10 * u, 2.5f * u, 2.0f, 3.0f, col, t * 0.8f);
        break;
    }
    case ICON_HARVESTER: // a combine: its cab, its body, the header in front, a big wheel
        body_rect(dl, P(x + 4 * u, y + 5 * u), P(x + 13 * u, y + 11 * u), 0.6f * u, col, t, 0);
        body_rect(dl, P(x + 7 * u, y + 1.5f * u), P(x + 11 * u, y + 5 * u), 0.4f * u, col, t, 0);
        ImDrawList_AddLine(dl, P(x + 4 * u, y + 9 * u), P(x + 1 * u, y + 10 * u), col, t);
        ImDrawList_AddRectFilled(dl, P(x + 0.5f * u, y + 9.5f * u), P(x + 2.2f * u, y + 13 * u), col, 0.3f * u, 0);
        ImDrawList_AddCircle(dl, P(x + 7 * u, y + 12 * u), 2.4f * u, col, 0, t);
        ImDrawList_AddCircle(dl, P(x + 12.5f * u, y + 12.5f * u), 1.6f * u, col, 0, t);
        break;
    case ICON_FENCE: // a plot's fence and its flag
        for (int i = 0; i < 4; i++) ImDrawList_AddLine(dl, P(x + (2 + 3.5f * i) * u, y + 7 * u), P(x + (2 + 3.5f * i) * u, y + 14 * u), col, t);
        ImDrawList_AddLine(dl, P(x + 1 * u, y + 9 * u), P(x + 15 * u, y + 9 * u), col, t);
        ImDrawList_AddLine(dl, P(x + 1 * u, y + 12 * u), P(x + 15 * u, y + 12 * u), col, t);
        ImDrawList_AddLine(dl, P(x + 12.5f * u, y + 7 * u), P(x + 12.5f * u, y + 1 * u), col, t);
        body_tri(dl, P(x + 12.5f * u, y + 1 * u), P(x + 15.5f * u, y + 2.5f * u), P(x + 12.5f * u, y + 4 * u), col, t * 0.8f);
        break;
    case ICON_SHOP: // a shop: its awning and counter
        body_rect(dl, P(x + 2.5f * u, y + 7 * u), P(x + 13.5f * u, y + 14.5f * u), 0.4f * u, col, t, 0);
        { ImVec2 a[4] = { P(x + 2.5f * u, y + 7 * u), P(x + 1 * u, y + 3 * u), P(x + 15 * u, y + 3 * u), P(x + 13.5f * u, y + 7 * u) };
          body_poly(dl, a, 4, col, t); }
        for (int i = 1; i < 4; i++) ImDrawList_AddLine(dl, P(x + (1 + 3.5f * i) * u, y + 3 * u), P(x + (2.5f + 2.75f * i) * u, y + 7 * u), col, t * 0.7f);
        ImDrawList_AddRect(dl, P(x + 6.5f * u, y + 10 * u), P(x + 9.5f * u, y + 14.5f * u), col, 0.2f * u, t * 0.8f, 0);
        break;
    case ICON_BARN: // a barn with its silo
        { ImVec2 b[5] = { P(x + 1 * u, y + 14.5f * u), P(x + 1 * u, y + 7 * u), P(x + 5 * u, y + 3.5f * u), P(x + 9 * u, y + 7 * u), P(x + 9 * u, y + 14.5f * u) };
          body_poly(dl, b, 5, col, t); }
        ImDrawList_AddLine(dl, P(x + 3 * u, y + 14.5f * u), P(x + 7 * u, y + 10 * u), col, t * 0.8f);
        ImDrawList_AddLine(dl, P(x + 7 * u, y + 14.5f * u), P(x + 3 * u, y + 10 * u), col, t * 0.8f);
        body_rect(dl, P(x + 10.5f * u, y + 4 * u), P(x + 14.5f * u, y + 14.5f * u), 0.3f * u, col, t, 0);
        arc(dl, x + 12.5f * u, y + 4 * u, 2.0f * u, 3.14159f, 6.28318f, col, t);
        break;
    case ICON_HITCH: // a three-point hitch: two lower arms and the top link meeting the implement's frame
        ImDrawList_AddRect(dl, P(x + 1 * u, y + 2 * u), P(x + 4 * u, y + 14 * u), col, 0.4f * u, t, 0);
        ImDrawList_AddLine(dl, P(x + 4 * u, y + 4 * u), P(x + 11 * u, y + 5 * u), col, t);
        ImDrawList_AddLine(dl, P(x + 4 * u, y + 11 * u), P(x + 11 * u, y + 12.5f * u), col, t * 1.2f);
        body_rect(dl, P(x + 11 * u, y + 4 * u), P(x + 15 * u, y + 13.5f * u), 0.4f * u, col, t, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 11 * u, y + 5 * u), 0.9f * u, col, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 11 * u, y + 12.5f * u), 0.9f * u, col, 0);
        break;
    case ICON_PLOW: { // a plow: its frame and three shares cutting the soil
        ImDrawList_AddLine(dl, P(x + 1 * u, y + 4 * u), P(x + 15 * u, y + 4 * u), col, t * 1.2f);
        for (int i = 0; i < 3; i++) {
            float bx = x + (3 + 4.5f * i) * u;
            ImDrawList_AddLine(dl, P(bx, y + 4 * u), P(bx, y + 9 * u), col, t);
            ImVec2 sh[3] = { P(bx - 1 * u, y + 9 * u), P(bx + 2.5f * u, y + 9 * u), P(bx - 1 * u, y + 12.5f * u) };
            body_poly(dl, sh, 3, col, t);
        }
        ImDrawList_AddLine(dl, P(x + 0.5f * u, y + 14 * u), P(x + 15.5f * u, y + 14 * u), col, t * 0.7f);
        break;
    }
    case ICON_TRAILER: // a trailer: its bed, a wheel, the drawbar
        body_rect(dl, P(x + 4 * u, y + 5 * u), P(x + 15 * u, y + 10.5f * u), 0.5f * u, col, t, 0);
        ImDrawList_AddLine(dl, P(x + 4 * u, y + 9.5f * u), P(x + 0.5f * u, y + 11 * u), col, t);
        ImDrawList_AddCircleFilled(dl, P(x + 0.8f * u, y + 11 * u), 0.8f * u, col, 0);
        ImDrawList_AddCircle(dl, P(x + 10 * u, y + 12 * u), 2.4f * u, col, 0, t);
        ImDrawList_AddCircleFilled(dl, P(x + 10 * u, y + 12 * u), 0.7f * u, col, 0);
        break;
    case ICON_TIRE: // a worn tire: its treads, a crack
        body_circle(dl, P(cx, cy), 6.5f * u, col, t);
        ImDrawList_AddCircle(dl, P(cx, cy), 3.0f * u, col, 0, t);
        for (int i = 0; i < 8; i++) {
            float a = (float)i * 0.785f;
            ImDrawList_AddLine(dl, P(cx + cosf(a) * 4.8f * u, cy + sinf(a) * 4.8f * u), P(cx + cosf(a) * 6.5f * u, cy + sinf(a) * 6.5f * u), col, t);
        }
        ImDrawList_AddLine(dl, P(cx + 1 * u, cy - 3 * u), P(cx + 2.5f * u, cy - 5 * u), col, t);
        break;
    case ICON_WRENCH: { // an open-end wrench across
        ImDrawList_AddLine(dl, P(x + 4 * u, y + 12 * u), P(x + 10 * u, y + 6 * u), col, t * 2.4f);
        ImDrawList_AddCircleFilled(dl, P(x + 11.5f * u, y + 4.5f * u), 3.0f * u, g_fill, 0);
        arc(dl, x + 11.5f * u, y + 4.5f * u, 3.0f * u, 0.0f, 4.9f, col, t * 1.6f); // (the jaw: open toward the upper right)
        ImDrawList_AddCircle(dl, P(x + 3.5f * u, y + 12.5f * u), 1.8f * u, col, 0, t);
        break;
    }
    case ICON_BAG_GRID: // a case opened on its grid, a long item across two cells
        body_rect(dl, P(x + 1.5f * u, y + 4 * u), P(x + 14.5f * u, y + 14 * u), 1.0f * u, col, t, 0);
        ImDrawList_AddRect(dl, P(x + 6 * u, y + 2 * u), P(x + 10 * u, y + 4 * u), col, 0.6f * u, t, 0);
        for (int i = 1; i < 4; i++) ImDrawList_AddLine(dl, P(x + (1.5f + 3.25f * i) * u, y + 4 * u), P(x + (1.5f + 3.25f * i) * u, y + 14 * u), col, t * 0.6f);
        ImDrawList_AddLine(dl, P(x + 1.5f * u, y + 9 * u), P(x + 14.5f * u, y + 9 * u), col, t * 0.6f);
        ImDrawList_AddRectFilled(dl, P(x + 2.5f * u, y + 5 * u), P(x + 7.5f * u, y + 8 * u), col, 0.5f * u, 0);
        break;
    case ICON_TYPEWRITER: // a typewriter: its carriage and paper, the keys
        ImDrawList_AddRect(dl, P(x + 5 * u, y + 1.5f * u), P(x + 11 * u, y + 6 * u), col, 0.2f * u, t * 0.8f, 0);
        body_rect(dl, P(x + 2 * u, y + 5.5f * u), P(x + 14 * u, y + 8 * u), 1.0f * u, col, t, 0);
        { ImVec2 b[4] = { P(x + 3 * u, y + 8 * u), P(x + 13 * u, y + 8 * u), P(x + 15 * u, y + 14 * u), P(x + 1 * u, y + 14 * u) };
          body_poly(dl, b, 4, col, t); }
        for (int r = 0; r < 2; r++)
            for (int i = 0; i < 4; i++) ImDrawList_AddCircleFilled(dl, P(x + (4.5f + 2.3f * i + r * 0.8f) * u, y + (10 + 2.2f * r) * u), 0.6f * u, col, 0);
        break;
    case ICON_ARCADE: // an arcade cabinet: its screen, the stick and buttons
        { ImVec2 c[6] = { P(x + 3.5f * u, y + 15 * u), P(x + 3.5f * u, y + 1 * u), P(x + 12.5f * u, y + 1 * u), P(x + 12.5f * u, y + 9 * u), P(x + 14 * u, y + 10.5f * u), P(x + 14 * u, y + 15 * u) };
          ImDrawList_AddConcavePolyFilled(dl, c, 6, g_fill);
          ImDrawList_AddPolyline(dl, c, 6, col, t, ImDrawFlags_Closed); }
        ImDrawList_AddRect(dl, P(x + 5 * u, y + 2.5f * u), P(x + 11 * u, y + 7.5f * u), col, 0.3f * u, t * 0.8f, 0);
        ImDrawList_AddLine(dl, P(x + 6.5f * u, y + 11 * u), P(x + 6.5f * u, y + 9 * u), col, t);
        ImDrawList_AddCircleFilled(dl, P(x + 6.5f * u, y + 8.8f * u), 0.9f * u, col, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 10 * u, y + 10.5f * u), 0.7f * u, col, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 12 * u, y + 11.5f * u), 0.7f * u, col, 0);
        break;
    case ICON_COOP: // two figures, one reaching down to the other
        ImDrawList_AddCircleFilled(dl, P(x + 5 * u, y + 3 * u), 1.7f * u, col, 0);
        { ImVec2 a[3] = { P(x + 5 * u, y + 5 * u), P(x + 5 * u, y + 10 * u), P(x + 3.5f * u, y + 14.5f * u) };
          stroke_path(dl, a, 3, col, t * 1.2f); }
        ImDrawList_AddLine(dl, P(x + 5 * u, y + 10 * u), P(x + 6.5f * u, y + 14.5f * u), col, t * 1.2f);
        ImDrawList_AddLine(dl, P(x + 5 * u, y + 6.5f * u), P(x + 9 * u, y + 9.5f * u), col, t);
        ImDrawList_AddCircleFilled(dl, P(x + 13.5f * u, y + 10 * u), 1.6f * u, col, 0);
        body_rect(dl, P(x + 8.5f * u, y + 12 * u), P(x + 15 * u, y + 14.5f * u), 1.2f * u, col, t, 0);
        ImDrawList_AddLine(dl, P(x + 9 * u, y + 9.5f * u), P(x + 11 * u, y + 12 * u), col, t);
        break;
    case ICON_WEAK_SPOT: // a crosshair over a bone
        ImDrawList_AddLine(dl, P(x + 4 * u, y + 12 * u), P(x + 12 * u, y + 4 * u), col, t * 2.0f);
        ImDrawList_AddCircleFilled(dl, P(x + 3.3f * u, y + 11.3f * u), 1.4f * u, col, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 4.7f * u, y + 12.7f * u), 1.4f * u, col, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 11.3f * u, y + 3.3f * u), 1.4f * u, col, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 12.7f * u, y + 4.7f * u), 1.4f * u, col, 0);
        ImDrawList_AddCircleFilled(dl, P(cx, cy), 4.5f * u, g_fill, 0);
        ImDrawList_AddCircle(dl, P(cx, cy), 4.5f * u, col, 0, t);
        for (int i = 0; i < 4; i++) {
            float a = (float)i * 1.5708f;
            ImDrawList_AddLine(dl, P(cx + cosf(a) * 3.0f * u, cy + sinf(a) * 3.0f * u), P(cx + cosf(a) * 6.5f * u, cy + sinf(a) * 6.5f * u), col, t);
        }
        break;
    case ICON_VEHICLE_LIGHTS: // a headlight casting its beam, a beacon on top
        body_rect(dl, P(x + 1 * u, y + 7 * u), P(x + 6 * u, y + 12 * u), 1.5f * u, col, t, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 4.5f * u, y + 9.5f * u), 1.2f * u, col, 0);
        for (int i = 0; i < 3; i++) ImDrawList_AddLine(dl, P(x + 7.5f * u, y + (8 + 1.5f * i) * u), P(x + 14.5f * u, y + (6.5f + 3 * i) * u), col, t);
        { ImVec2 b[4] = { P(x + 2 * u, y + 7 * u), P(x + 2.5f * u, y + 4 * u), P(x + 4.5f * u, y + 4 * u), P(x + 5 * u, y + 7 * u) };
          body_poly(dl, b, 4, col, t * 0.8f); }
        ImDrawList_AddLine(dl, P(x + 3.5f * u, y + 3 * u), P(x + 3.5f * u, y + 1.5f * u), col, t);
        break;
    case ICON_SPRAYER: // a boom with its nozzles, the spray fanning down
        ImDrawList_AddLine(dl, P(x + 1 * u, y + 5 * u), P(x + 15 * u, y + 5 * u), col, t * 1.3f);
        body_rect(dl, P(x + 6 * u, y + 1.5f * u), P(x + 10 * u, y + 5 * u), 0.8f * u, col, t, 0);
        for (int i = 0; i < 4; i++) {
            float nx = x + (2.5f + 3.6f * i) * u;
            ImDrawList_AddLine(dl, P(nx, y + 5 * u), P(nx, y + 6.5f * u), col, t);
            ImDrawList_AddLine(dl, P(nx, y + 7 * u), P(nx - 1.2f * u, y + 13 * u), col, t * 0.6f);
            ImDrawList_AddLine(dl, P(nx, y + 7 * u), P(nx + 1.2f * u, y + 13 * u), col, t * 0.6f);
            ImDrawList_AddCircleFilled(dl, P(nx, y + 14 * u), 0.6f * u, col, 0);
        }
        break;
    case ICON_GPS: // parallel guidance lines, a satellite over them, the path following one
        for (int i = 0; i < 3; i++) ImDrawList_AddLine(dl, P(x + (2 + 4.5f * i) * u, y + 15 * u), P(x + (4.5f + 4.5f * i) * u, y + 7 * u), col, t * 0.6f);
        ImDrawList_AddCircleFilled(dl, P(x + 8.5f * u, y + 11.5f * u), 1.2f * u, col, 0);
        body_rect(dl, P(x + 10 * u, y + 2 * u), P(x + 12.5f * u, y + 4.5f * u), 0.4f * u, col, t, 0);
        ImDrawList_AddLine(dl, P(x + 8 * u, y + 1.5f * u), P(x + 10 * u, y + 3.2f * u), col, t);
        ImDrawList_AddLine(dl, P(x + 12.5f * u, y + 3.2f * u), P(x + 14.5f * u, y + 5 * u), col, t);
        arc(dl, x + 11.2f * u, y + 3.2f * u, 3.6f * u, 1.9f, 2.9f, col, t * 0.7f);
        break;
    case ICON_WINCH: // a drum with its cable running to a hook
        body_rect(dl, P(x + 1 * u, y + 4 * u), P(x + 7 * u, y + 11 * u), 1.0f * u, col, t, 0);
        for (int i = 0; i < 3; i++) ImDrawList_AddLine(dl, P(x + 2 * u, y + (5.8f + 1.8f * i) * u), P(x + 6 * u, y + (5.8f + 1.8f * i) * u), col, t * 0.7f);
        ImDrawList_AddLine(dl, P(x + 7 * u, y + 5.8f * u), P(x + 12.5f * u, y + 9 * u), col, t);
        arc(dl, x + 12.5f * u, y + 11 * u, 2.0f * u, -1.57f, 2.6f, col, t * 1.2f);
        ImDrawList_AddLine(dl, P(x + 1 * u, y + 13.5f * u), P(x + 7 * u, y + 13.5f * u), col, t);
        break;
    case ICON_TRUCK: // a truck: its cab, its box, the wheels
        body_rect(dl, P(x + 0.5f * u, y + 4 * u), P(x + 10 * u, y + 11.5f * u), 0.6f * u, col, t, 0);
        { ImVec2 c[5] = { P(x + 10.5f * u, y + 11.5f * u), P(x + 10.5f * u, y + 6 * u), P(x + 13.5f * u, y + 6 * u), P(x + 15.5f * u, y + 9 * u), P(x + 15.5f * u, y + 11.5f * u) };
          body_poly(dl, c, 5, col, t); }
        ImDrawList_AddCircle(dl, P(x + 3.5f * u, y + 12.5f * u), 1.6f * u, col, 0, t);
        ImDrawList_AddCircle(dl, P(x + 12.5f * u, y + 12.5f * u), 1.6f * u, col, 0, t);
        break;
    case ICON_TACHO: // a dial with its needle past a red sector
        arc(dl, cx, y + 10 * u, 6.5f * u, 3.14159f, 6.28318f, col, t);
        ImDrawList_PathLineTo(dl, P(cx, y + 10 * u));
        ImDrawList_PathArcTo(dl, P(cx, y + 10 * u), 6.5f * u, 5.5f, 6.28318f, 8);
        ImDrawList_PathFillConvex(dl, g_fill);
        ImDrawList_AddLine(dl, P(cx, y + 10 * u), P(cx + 4.8f * u, y + 6 * u), col, t * 1.2f);
        ImDrawList_AddCircleFilled(dl, P(cx, y + 10 * u), 1.1f * u, col, 0);
        ImDrawList_AddLine(dl, P(x + 1.5f * u, y + 13 * u), P(x + 14.5f * u, y + 13 * u), col, t);
        break;
    case ICON_TRAFFIC_LIGHT: // a signal head: three lamps, the top one lit
        body_rect(dl, P(x + 5 * u, y + 1 * u), P(x + 11 * u, y + 13 * u), 1.2f * u, col, t, 0);
        ImDrawList_AddCircleFilled(dl, P(cx, y + 3.5f * u), 1.5f * u, col, 0);
        ImDrawList_AddCircle(dl, P(cx, y + 7 * u), 1.5f * u, col, 0, t * 0.8f);
        ImDrawList_AddCircle(dl, P(cx, y + 10.5f * u), 1.5f * u, col, 0, t * 0.8f);
        ImDrawList_AddLine(dl, P(cx, y + 13 * u), P(cx, y + 15.5f * u), col, t);
        break;
    case ICON_FORESTRY: // a conifer and an axe
        { ImVec2 tr[3] = { P(x + 6 * u, y + 1 * u), P(x + 11 * u, y + 11 * u), P(x + 1 * u, y + 11 * u) };
          body_poly(dl, tr, 3, col, t); }
        ImDrawList_AddLine(dl, P(x + 6 * u, y + 11 * u), P(x + 6 * u, y + 14.5f * u), col, t * 1.4f);
        ImDrawList_AddLine(dl, P(x + 10 * u, y + 15 * u), P(x + 14.5f * u, y + 7.5f * u), col, t * 1.2f);
        { ImVec2 h[4] = { P(x + 13 * u, y + 7 * u), P(x + 15.5f * u, y + 6 * u), P(x + 15.5f * u, y + 9.5f * u), P(x + 14 * u, y + 9.5f * u) };
          body_poly(dl, h, 4, col, t * 0.8f); }
        break;
    case ICON_SOIL_MAP: // a field's grid, its cells shaded unevenly (the yield map)
        for (int yy = 0; yy < 4; yy++)
            for (int xx = 0; xx < 4; xx++) {
                static const uint8_t lvl[16] = { 1, 2, 3, 2, 2, 3, 3, 1, 3, 3, 2, 1, 2, 1, 1, 0 };
                float a0x = x + (1.5f + 3.3f * xx) * u, a0y = y + (1.5f + 3.3f * yy) * u;
                if (lvl[yy * 4 + xx] >= 2) ImDrawList_AddRectFilled(dl, P(a0x, a0y), P(a0x + 3.0f * u, a0y + 3.0f * u), lvl[yy * 4 + xx] == 3 ? col : g_fill, 0.3f * u, 0);
            }
        ImDrawList_AddRect(dl, P(x + 1.2f * u, y + 1.2f * u), P(x + 14.8f * u, y + 14.8f * u), col, 0.6f * u, t, 0);
        break;
    case ICON_FIELD_FOG: // a sun low over the horizon, bands of mist across the field
        arc(dl, cx, y + 8 * u, 3.2f * u, 3.14159f, 6.28318f, col, t);
        ImDrawList_AddLine(dl, P(cx, y + 1.5f * u), P(cx, y + 3 * u), col, t);
        ImDrawList_AddLine(dl, P(x + 3.5f * u, y + 3.8f * u), P(x + 4.6f * u, y + 4.9f * u), col, t);
        ImDrawList_AddLine(dl, P(x + 12.5f * u, y + 3.8f * u), P(x + 11.4f * u, y + 4.9f * u), col, t);
        ImDrawList_AddRectFilled(dl, P(x + 1.5f * u, y + 9.2f * u), P(x + 14.5f * u, y + 10.8f * u), g_fill, 0.8f * u, 0);
        ImDrawList_AddLine(dl, P(x + 1.5f * u, y + 10 * u), P(x + 14.5f * u, y + 10 * u), col, t);
        ImDrawList_AddLine(dl, P(x + 3 * u, y + 12.5f * u), P(x + 13 * u, y + 12.5f * u), col, t);
        ImDrawList_AddLine(dl, P(x + 5 * u, y + 15 * u), P(x + 11 * u, y + 15 * u), col, t);
        break;
    case ICON_DUST: // a wheel throwing a cloud of dust behind it
        ImDrawList_AddCircle(dl, P(x + 11.5f * u, y + 11 * u), 3.5f * u, col, 0, t);
        ImDrawList_AddCircleFilled(dl, P(x + 11.5f * u, y + 11 * u), 1.0f * u, col, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 5 * u, y + 10 * u), 3.0f * u, g_fill, 0);
        ImDrawList_AddCircle(dl, P(x + 5 * u, y + 10 * u), 3.0f * u, col, 0, t * 0.8f);
        ImDrawList_AddCircle(dl, P(x + 3 * u, y + 5 * u), 2.0f * u, col, 0, t * 0.8f);
        ImDrawList_AddCircle(dl, P(x + 7.5f * u, y + 4 * u), 1.3f * u, col, 0, t * 0.8f);
        ImDrawList_AddLine(dl, P(x + 1 * u, y + 14.5f * u), P(x + 15 * u, y + 14.5f * u), col, t);
        break;
    case ICON_CONVEYOR: // a belt seen from the side (two rollers, a loop) with a box riding it
        ImDrawList_AddRect(dl, P(x + 5.5f * u, y + 4 * u), P(x + 10 * u, y + 8 * u), col, 0.6f * u, t * 0.9f, 0);
        ImDrawList_AddRectFilled(dl, P(x + 5.5f * u, y + 4 * u), P(x + 10 * u, y + 8 * u), g_fill, 0.6f * u, 0);
        ImDrawList_AddLine(dl, P(x + 4.5f * u, y + 9.2f * u), P(x + 11.5f * u, y + 9.2f * u), col, t);
        ImDrawList_AddLine(dl, P(x + 4.5f * u, y + 13.8f * u), P(x + 11.5f * u, y + 13.8f * u), col, t);
        arc(dl, x + 4.5f * u, y + 11.5f * u, 2.3f * u, 1.5708f, 4.7124f, col, t);
        arc(dl, x + 11.5f * u, y + 11.5f * u, 2.3f * u, -1.5708f, 1.5708f, col, t);
        ImDrawList_AddCircleFilled(dl, P(x + 4.5f * u, y + 11.5f * u), 0.9f * u, col, 0);
        ImDrawList_AddCircleFilled(dl, P(x + 11.5f * u, y + 11.5f * u), 0.9f * u, col, 0);
        ImDrawList_AddLine(dl, P(x + 13.5f * u, y + 6 * u), P(x + 15.2f * u, y + 6 * u), col, t);
        ImDrawList_AddLine(dl, P(x + 14.3f * u, y + 5 * u), P(x + 15.2f * u, y + 6 * u), col, t);
        ImDrawList_AddLine(dl, P(x + 14.3f * u, y + 7 * u), P(x + 15.2f * u, y + 6 * u), col, t);
        break;
    default: return false;
    }
    return true;
}
