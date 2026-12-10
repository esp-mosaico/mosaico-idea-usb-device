// SPDX-License-Identifier: Apache-2.0
// Run builders and drawing helpers shared by the page files. Every helper
// draws only when u->g is set; hit() registers touch targets in the hit pass.
#pragma once

#include <stdio.h>
#include <string.h>

#include "usbd_app_priv.h"
#include "usbd_icons.h"

#define LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* ---- run builders ---------------------------------------------------------- */
static inline usbd_font_id_t fd(int size)
{
    switch (size) {
    case 20:
        return PF_D20;
    case 22:
        return PF_D22;
    case 24:
        return PF_D24;
    case 26:
        return PF_D26;
    case 28:
        return PF_D28;
    case 32:
        return PF_D32;
    case 40:
        return PF_D40;
    case 44:
        return PF_D44;
    case 64:
        return PF_D64;
    case 84:
        return PF_D84;
    default:
        return PF_D30;
    }
}

static inline void ui_icon(ui_t *u, const char *name, int x, int y, int size, uint32_t rgb)
{
    if (u->g)
        usbd_icon(u->g, name, x, y, size, rgb);
}

static inline const char *ui_tr(const usbd_app_t *a, const char *zh, const char *en)
{
    return a->lang == USBD_LANG_ZH ? zh : en;
}

static inline usbd_font_id_t fm(int size)
{
    switch (size) {
    case 22:
        return PF_M22;
    case 24:
        return PF_M24;
    case 26:
        return PF_M26;
    case 28:
        return PF_M28;
    case 32:
        return PF_M32;
    case 40:
        return PF_M40;
    default:
        return PF_M44;
    }
}

static inline prun_t rt(usbd_font_id_t f, uint32_t rgb, const char *s, int ml)
{
    return (prun_t){.kind = PR_TEXT, .font = (uint8_t)f, .ml = (int16_t)ml, .color = OPQ(rgb), .s = s};
}

static inline prun_t title(int size, uint32_t rgb, const char *s, int ml)
{
    return rt(fd(size), rgb, s, ml);
}

static inline prun_t dotf(int size, uint32_t rgb, const char *s, int ml)
{
    return rt(fm(size), rgb, s, ml);
}

static inline prun_t num(int size, uint32_t rgb, const char *s, int ml)
{
    prun_t r = rt(fm(size), rgb, s, ml);
    r.kind = PR_NUM;
    return r;
}

static inline prun_t body(uint32_t rgb, const char *s, int ml)
{
    return rt(PF_T20, rgb, s, ml);
}

/* Micro label: 20 px; English caps get 0.05 em tracking. */
static inline prun_t label(const ui_t *u, uint32_t rgb, const char *s, int ml)
{
    prun_t r = rt(PF_T20, rgb, s, ml);
    r.ls_milli = u->a->lang == USBD_LANG_ZH ? 0 : 50;
    return r;
}

static inline prun_t sq(uint32_t argb, int size, int ml)
{
    return (prun_t){.kind = PR_SQ, .size = (uint8_t)size, .ml = (int16_t)ml, .color = argb};
}

/* r with its text cut to fit w px, ending in "…" (names the user chose, such
 * as SSIDs, can be any length). buf holds the cut copy. */
static inline prun_t fit(prun_t r, int w, char *buf, int cap)
{
    if (pg_runs_width(&r, 1) <= w) {
        return r;
    }
    int n = snprintf(buf, (size_t)cap, "%s", r.s);
    n = n < cap - 4 ? n : cap - 4;
    r.s = buf;
    while (n > 0) {
        do {
            n--;
        } while (n > 0 && ((uint8_t)buf[n] & 0xC0) == 0x80);
        memcpy(buf + n, "\xe2\x80\xa6", 4);
        if (pg_runs_width(&r, 1) <= w) {
            break;
        }
    }
    return r;
}

/* ---- drawing helpers ------------------------------------------------------ */
static inline void rr(ui_t *u, int x, int y, int w, int h, float r, uint32_t fill, uint32_t stroke, float sw)
{
    if (u->g) {
        pg_rrect(u->g, x, y, w, h, r, fill, stroke, sw);
    }
}

static inline void fill(ui_t *u, int x, int y, int w, int h, uint32_t argb)
{
    if (u->g) {
        pg_fill(u->g, x, y, w, h, argb);
    }
}

static inline void text(ui_t *u, int x, int y, int w, int h, palign_t al, const prun_t *runs, int n)
{
    if (u->g) {
        pg_text(u->g, x, y, w, h, runs, n, al);
    }
}
#define TX(u, x, y, w, h, al, ...)                                                                                     \
    text((u), (x), (y), (w), (h), (al), (const prun_t[]){__VA_ARGS__},                                                 \
         (int)(sizeof((prun_t[]){__VA_ARGS__}) / sizeof(prun_t)))

static inline void matrix(ui_t *u, usbd_glyph_id_t gl, int x, int y, int pitch, int cell, bool tile)
{
    if (u->g) {
        pg_matrix(u->g, gl, x, y, pitch, cell, OPQ(C_INK), OPQ(C_BRAND), OPQ(C_DOT_OFF), tile);
    }
}

/* ">" pointing right, x..x+7 wide, centred on cy. */
static inline void chevron(ui_t *u, int x, int cy, uint32_t rgb)
{
    if (u->g) {
        pg_capsule(u->g, x, cy - 7, x + 7, cy, 1.3f, OPQ(rgb));
        pg_capsule(u->g, x + 7, cy, x, cy + 7, 1.3f, OPQ(rgb));
    }
}

/* Touch target; while pressed it gets Vibe Mode's same-shape overlay. */
static inline void hit(ui_t *u, int x, int y, int w, int h, float r, hit_kind_t kind, action_t act)
{
    usbd_app_t *a = u->a;
    if (!u->g) {
        if (a->nhits < MAX_HITS) {
            a->hits[a->nhits++] = (hit_t){prect(x, y, w, h), r, (uint8_t)kind, (uint16_t)act};
        }
        return;
    }
    if (a->pressed == act && kind != K_SURFACE && kind != K_SCRIM && kind != K_KEY) {
        uint32_t ov = kind == K_PRIMARY ? ARGB(46, 0x000000) : ARGB(28, 0xFFFFFF);
        pg_rrect(u->g, x, y, w, h, r, ov, 0, 0);
    }
}

typedef enum { B_OUTLINE = 0, B_PRIMARY, B_DANGER } bstyle_t;

static inline void button(ui_t *u, int x, int y, int w, int h, const char *label_s, int size, bstyle_t st, action_t act)
{
    uint32_t color = st == B_PRIMARY ? C_BLACK : st == B_DANGER ? C_BRAND : C_INK;
    if (st == B_PRIMARY) {
        rr(u, x, y, w, h, 17, OPQ(C_BRAND), 0, 0);
    } else {
        rr(u, x, y, w, h, 17, 0, OPQ(st == B_DANGER ? C_BRAND : C_LANE_BORDER), 1);
    }
    TX(u, x, y, w, h, PA_CENTER, title(size, color, label_s, 0));
    hit(u, x, y, w, h, 17, st == B_PRIMARY ? K_PRIMARY : K_BUTTON, act);
}

static inline void back_button(ui_t *u)
{
    if (u->g) {
        pg_circle(u->g, 44, 40, 24, OPQ(C_BACK_BG));
    }
    ui_icon(u, "back", 31, 27, 26, C_INK);
    hit(u, 20, 16, 48, 48, 24, K_HEADER, A_BACK);
}

static inline void header(ui_t *u, const char *heading, action_t right)
{
    back_button(u);
    if (heading) {
        char cut[96];
        prun_t h = fit(title(26, C_INK, heading, 0), 320, cut, sizeof(cut));
        text(u, 80, 16, 320, 48, PA_CENTER, &h, 1);
    }
    if (right != A_NONE) {
        const char *name = right == A_GEAR     ? "settings"
                           : right == A_UNDO   ? "undo"
                           : right == A_RESCAN ? "refresh"
                                               : "help";
        ui_icon(u, name, 423, 27, 26, C_INK);
        hit(u, 412, 16, 48, 48, 24, K_HEADER, right);
    }
}
