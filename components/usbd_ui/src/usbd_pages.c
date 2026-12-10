// SPDX-License-Identifier: Apache-2.0
// USB picture and sign surfaces shared with the camera producer.
#include <math.h>
#include "usbd_ui_draw.h"

void ui_pc_picture(ui_t *u)
{
    /* Host-preview stand-in for the PC picture: a desktop-like test card with
     * a moving cursor, so frame pacing is visible. */
    usbd_app_t *a = u->a;
    if (!u->g) {
        return;
    }
    for (int y = 0; y < 480; y++) {
        float t = y / 479.f;
        int r = (int)(0x2E + (0x0B - 0x2E) * t), g = (int)(0x45 + (0x0E - 0x45) * t),
            b = (int)(0x60 + (0x12 - 0x60) * t);
        pg_fill(u->g, 0, y, 480, 1, OPQ((uint32_t)(r << 16 | g << 8 | b)));
    }
    pg_fill(u->g, 0, 0, 480, 24, ARGB(230, 0x0E1218));
    pg_rrect(u->g, 40, 48, 400, 320, 10, OPQ(0x1B1E23), OPQ(0x343841), 1);
    pg_rrect(u->g, 40, 48, 400, 32, 10, OPQ(0x262A31), 0, 0);
    pg_fill(u->g, 40, 70, 400, 10, OPQ(0x262A31));
    for (int i = 0; i < 3; i++) {
        pg_circle(u->g, 60 + i * 16, 64, 5, OPQ(0x4A505B));
    }
    static const int16_t lines[10][3] = {{64, 120, 0}, {64, 196, 1}, {84, 150, 2}, {84, 230, 1}, {84, 96, 3},
                                         {64, 60, 0},  {64, 210, 1}, {84, 170, 1}, {84, 120, 2}, {64, 40, 0}};
    static const uint32_t cols[4] = {0x7FA6D9, 0xC8CDD6, 0xE6A86B, 0x9AD1A0};
    for (int i = 0; i < 10; i++) {
        pg_rrect(u->g, lines[i][0], 100 + i * 22, lines[i][1], 8, 4, ARGB(217, cols[lines[i][2]]), 0, 0);
    }
    float t = (a->pattern_t % 4000) / 4000.f;
    float cx = 120 + 240 * (0.5f - 0.5f * cosf(t * 6.2831853f));
    pg_fill(u->g, (int)cx, 250, 14, 20, OPQ(0xFFFFFF));
    pg_rrect(u->g, 114, 408, 252, 48, 14, ARGB(235, 0x151A20), OPQ(0x2C323B), 1);
    static const uint32_t dock[6] = {0x3E5C7E, 0x6B4E3D, 0x3F6B4D, 0x5B4F7A, 0x7A6A3A, 0x3A6670};
    for (int i = 0; i < 6; i++) {
        pg_rrect(u->g, 126 + i * 40, 416, 32, 32, 9, OPQ(dock[i]), 0, 0);
    }
}

static void no_module(usbd_app_t *a, pg_t *g, int ox, int oy)
{
    pg_rrect(g, ox, oy, 206, 146, 8, OPQ(C_BLACK), 0, 0);
    pg_matrix(g, PG_CAMERA, ox + 67, oy + 12, 6, 5, OPQ(C_FAINT), OPQ(C_BRAND), OPQ(C_DOT_OFF), true);
    prun_t r = rt(PF_T20, C_DIM, S(a, PS_NOMODULE), 0);
    pg_text(g, ox, oy + 96, 206, 30, &r, 1, PA_CENTER);
}

void ui_no_camera(usbd_app_t *a, pg_t *g, prect_t r)
{
    pg_fill(g, r.x, r.y, r.w, r.h, OPQ(C_BLACK));
    no_module(a, g, r.x + (r.w - 206) / 2, r.y + (r.h - 146) / 2);
}

void ui_draw_strokes(usbd_app_t *a, pg_t *g, prect_t r)
{
    float sc = r.w / 640.f, hw = 6.3f * sc;
    hw = hw < 1.2f ? 1.2f : hw;
    uint32_t col = OPQ(C_INK);
    for (int i = 0; i < a->npts; i++) {
        const spoint_t *p = &a->pts[i];
        if (p->x < 0) {
            col = OPQ(p->y ? C_BRAND : C_INK);
            continue;
        }
        float x1 = r.x + p->x * sc, y1 = r.y + p->y * sc;
        if (i > 0 && a->pts[i - 1].x >= 0) {
            pg_capsule(g, r.x + a->pts[i - 1].x * sc, r.y + a->pts[i - 1].y * sc, x1, y1, hw, col);
        } else {
            pg_circle(g, x1, y1, hw, col);
        }
    }
}

void ui_sign(usbd_app_t *a, pg_t *g, prect_t r, bool preview)
{
    pg_rrect(g, r.x, r.y, r.w, r.h, preview ? 8 : 0, OPQ(0x0C100C), 0, 0);
    int cy = r.y + r.h / 2;
    switch (a->snap.sign) {
    case PSIGN_ONAIR: {
        prun_t value = title(40, C_INK, "ON AIR", 0);
        int width = (int)ceilf(pg_runs_width(&value, 1));
        int start = r.x + (r.w - width - 24) / 2;
        pg_circle(g, start + 6, cy, 6, OPQ(C_BRAND));
        pg_text(g, start + 24, cy - 32, width, 64, &value, 1, PA_LEFT);
        break;
    }
    case PSIGN_CLOCK: {
        prun_t value = title(64, C_INK, a->snap.clock[0] ? a->snap.clock : "--:--", 0);
        pg_text(g, r.x, cy - 44, r.w, 88, &value, 1, PA_CENTER);
        break;
    }
    case PSIGN_BRB: {
        const char *message = ui_tr(a, "马上回来", "Be right back");
        prun_t value = title(40, C_INK, message, 0);
        if (pg_runs_width(&value, 1) > r.w - 16)
            value = title(32, C_INK, message, 0);
        if (pg_runs_width(&value, 1) > r.w - 16)
            value = title(28, C_INK, message, 0);
        pg_text(g, r.x, cy - 32, r.w, 64, &value, 1, PA_CENTER);
        break;
    }
    default:
        ui_draw_strokes(a, g, r);
        break;
    }
}
