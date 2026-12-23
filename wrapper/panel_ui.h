/* panel_ui.h: the desktop plugin window's contents, with no window system in it. It draws a desktop.skin (tools/desktop_panel.py's
 * untabbed panel, or tools/desktop_skin.py's MPC pages) into a plain 32-bit image and turns mouse and keys into edits.
 * vst3_editor.c puts it in a DAW's window (X11, Win32); tools/panel_preview.c renders it to a PNG without a plugin.
 *
 * Everything is drawn in software (stb_image, stb_truetype), so every platform shows the same pixels and links nothing.
 * Coordinates: "u" is one screen pixel at 100 % zoom (the bar, menus and sheets use it); the panel's own pixels are scaled by
 * ui->s to fit the window's width.
 *
 * Desktop behaviour, where MPC had touch and Q-Links:
 *   - knobs and sliders drag up/down (Shift: ten times finer), the wheel steps, a double click goes back to the default
 *   - a selector with options, and any field that opened a drawn list on MPC, opens a menu; a right click does so on any list
 *   - the control under the mouse shows its name and value in a small tag, since panel art often has no value text
 *   - the bar: preset previous/next, a browser (type to filter, factory and user presets), save, pages if there are several,
 *     and the settings sheet (set-once parameters and the window's zoom) */
#pragma once
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_GIF
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include "vendor/stb_image.h"
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "vendor/stb_truetype.h"
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif

#define UI_BAR 40             /* the bar's height, in u */
#define UI_ITEMS 8192
#define UI_IMAGES 1024
#define UI_TABS 32
#define UI_SETTINGS 256
#define UI_DRAG 220.0         /* u of vertical drag for a knob's whole range */
#define UI_CACHE_MAX (96u << 20)

/* ---- what the panel asks its plugin ------------------------------------------------------------------------------------ */
enum { UI_BEGIN, UI_MOVE, UI_END, UI_CLICK };   /* set()'s phase: a drag's start, middle, end; or one whole edit */
typedef struct {
    void *ctx;
    int nparams;
    double (*get)(void *ctx, int p);                                /* 0..1 */
    void (*set)(void *ctx, int p, double v, int phase);
    void (*text)(void *ctx, int p, double v, char *buf, int len);   /* the value as text */
    void (*name)(void *ctx, int p, char *buf, int len);             /* the name now (it may change) */
    int (*options)(void *ctx, int p);                               /* option count, 0 for a number */
    const char *(*option)(void *ctx, int p, int i);
    int (*steps)(void *ctx, int p);                                 /* whole-number steps over the range, 0: continuous */
    int (*held)(void *ctx, int p);                                  /* a button that acts while pressed */
    double (*def)(void *ctx, int p);
    /* presets: factory first (0 .. factory-1), then the user's own */
    void (*preset_scan)(void *ctx);                                 /* the browser opens: read the list again */
    int (*presets)(void *ctx, int *factory);
    void (*preset_name)(void *ctx, int i, char *buf, int len);
    int (*preset_now)(void *ctx);                                   /* the one loaded last, -1: none */
    void (*preset_load)(void *ctx, int i);
    int (*preset_save)(void *ctx, const char *name);                /* 1: saved */
    void (*preset_delete)(void *ctx, int i);
    void (*zoom)(void *ctx, int percent);                           /* ask for a window of this size */
    void (*focus)(void *ctx, int on);                               /* keys wanted (typing a name) or not */
} ui_host_t;

enum { UI_IMG, UI_FILM, UI_BTN, UI_LABEL, UI_HIT, UI_PLATE, UI_WIDGET };
enum { UI_RADIO, UI_TOGGLE, UI_DRAGS, UI_MENU, UI_KNOB, UI_SWITCH, UI_LIST, UI_PUSH, UI_READOUT };
typedef struct {
    int kind, tab, x, y, w, h, param, img, img2, frames, id, n, mode, just, upper, style;
    double size;
    uint32_t colour;
    char *text;
    int named;                       /* a label that shows the parameter's name, not its value */
    int ncond;
    struct { int p, i; } cond[4];
} ui_item_t;

typedef struct { uint8_t *px; int w, h, tried; char *name; } ui_image_t;
typedef struct ui_scaled { struct ui_scaled *next; int img, frame, w, h; uint32_t *px; } ui_scaled_t;   /* premultiplied ARGB */
typedef struct ui_glyph { struct ui_glyph *next; int face, cp, size, w, h, ox, oy; float adv; uint8_t *px; } ui_glyph_t;

enum { OV_NONE, OV_OPTIONS, OV_PRESETS, OV_SETTINGS, OV_SAVE };
enum { UI_KEY_BACKSPACE = 8, UI_KEY_ENTER = 13, UI_KEY_ESC = 27, UI_KEY_LEFT = 0x110000, UI_KEY_RIGHT };

typedef struct {
    ui_host_t host;
    char dir[1024], title[64];
    int sw, sh, view, version, ntabs, tab;
    char tabname[UI_TABS][32];
    ui_item_t *items;
    int nitems;
    struct { int p; char head[48]; } setting[UI_SETTINGS];
    int nsettings, has_presets;
    uint32_t bg, panel, ink, dim, accent;
    ui_image_t img[UI_IMAGES];
    int nimg;
    ui_scaled_t *scaled[256];
    size_t scaled_bytes;
    ui_glyph_t *glyph[256];
    unsigned char *fontdata[3];
    stbtt_fontinfo font[3];
    int font_ok[3];
    /* the frame being drawn */
    uint32_t *px;
    int W, H, cx0, cy0, cx1, cy1;    /* the image and the clip */
    double u, s;                     /* screen pixels per u and per panel pixel */
    /* interaction */
    int over, ov_param, ov_x, ov_y, ov_w, scroll, dirty, hover, mx, my, zoom;
    char typed[64];
    int drag, drag_x, drag_y;
    double drag_v, drag_last;
    int press, sheet_drag;           /* a held button; a settings slider being dragged */
    int bubble;                      /* the item whose tag shows, -1: none */
    char note[96];                   /* a line in the save sheet */
} ui_t;

/* ---- canvas ------------------------------------------------------------------------------------------------------------- */
static inline uint32_t ui_mix(uint32_t d, uint32_t c, unsigned a) {   /* c over d with coverage a (0..255) */
    unsigned na = 255 - a;
    uint32_t rb = ((c & 0xff00ff) * a + (d & 0xff00ff) * na + 0x800080) >> 8 & 0xff00ff;
    uint32_t g = ((c & 0xff00) * a + (d & 0xff00) * na + 0x8000) >> 8 & 0xff00;
    return 0xff000000u | rb | g;
}
static inline uint32_t ui_shade(uint32_t a, uint32_t b, double t) { return ui_mix(a, b, (unsigned)lround(255 * (t < 0 ? 0 : t > 1 ? 1 : t))); }
static inline void ui_dot(ui_t *ui, int x, int y, uint32_t c, double a) {
    if (x < ui->cx0 || y < ui->cy0 || x >= ui->cx1 || y >= ui->cy1 || a <= 0) return;
    a *= (c >> 24) / 255.0;
    uint32_t *p = &ui->px[(size_t)y * ui->W + x];
    *p = ui_mix(*p, c, (unsigned)lround(255 * (a > 1 ? 1 : a)));
}
static void ui_clip(ui_t *ui, double x, double y, double w, double h) {
    ui->cx0 = (int)fmax(0, floor(x)); ui->cy0 = (int)fmax(0, floor(y));
    ui->cx1 = (int)fmin(ui->W, ceil(x + w)); ui->cy1 = (int)fmin(ui->H, ceil(y + h));
}
static void ui_unclip(ui_t *ui) { ui->cx0 = ui->cy0 = 0; ui->cx1 = ui->W; ui->cy1 = ui->H; }
/* a rounded box, anti-aliased; line > 0 draws only its outline, that wide */
static void ui_box(ui_t *ui, double x, double y, double w, double h, double r, uint32_t c, double line) {
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    double hx = w / 2, hy = h / 2, mx = x + hx, my = y + hy;
    int x0 = (int)fmax(ui->cx0, floor(x)), x1 = (int)fmin(ui->cx1, ceil(x + w));
    for (int j = (int)fmax(ui->cy0, floor(y)); j < fmin(ui->cy1, ceil(y + h)); j++)
        for (int i = x0; i < x1; i++) {
            double qx = fabs(i + 0.5 - mx) - hx + r, qy = fabs(j + 0.5 - my) - hy + r;
            double d = (qx > 0 && qy > 0 ? sqrt(qx * qx + qy * qy) : fmax(qx, qy)) - r;
            if (line > 0) {
                if (d < -line - 1) { int skip = (int)(mx + (mx - i) - 1); if (skip > i && skip < x1 && qy < -line - r - 1) i = skip; continue; }
                ui_dot(ui, i, j, c, fmin(1, fmax(0, 0.5 - d)) * fmin(1, fmax(0, d + line + 0.5)));
            } else ui_dot(ui, i, j, c, fmin(1, fmax(0, 0.5 - d)));
        }
}
/* an arc from angle a0 to a1 (turns clockwise from straight down, 0..1), thick wide, round ends; a1 - a0 >= 1: a ring */
static void ui_arc(ui_t *ui, double cx, double cy, double r, double thick, double a0, double a1, uint32_t c) {
    double R = r + thick, e0x = cx - sin(2 * M_PI * a0) * r, e0y = cy + cos(2 * M_PI * a0) * r, e1x = cx - sin(2 * M_PI * a1) * r, e1y = cy + cos(2 * M_PI * a1) * r;
    for (int j = (int)floor(cy - R); j <= cy + R; j++)
        for (int i = (int)floor(cx - R); i <= cx + R; i++) {
            double dx = i + 0.5 - cx, dy = j + 0.5 - cy, t = atan2(-dx, dy) / (2 * M_PI), d;
            if (t < 0) t += 1;
            if (a1 - a0 >= 1 || (t >= a0 && t <= a1)) d = fabs(sqrt(dx * dx + dy * dy) - r);
            else d = fmin(hypot(i + 0.5 - e0x, j + 0.5 - e0y), hypot(i + 0.5 - e1x, j + 0.5 - e1y));
            ui_dot(ui, i, j, c, fmin(1, fmax(0, thick / 2 - d + 0.5)));
        }
}
static void ui_line(ui_t *ui, double x0, double y0, double x1, double y1, double thick, uint32_t c) {
    double dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy;
    for (int j = (int)floor(fmin(y0, y1) - thick); j <= fmax(y0, y1) + thick; j++)
        for (int i = (int)floor(fmin(x0, x1) - thick); i <= fmax(x0, x1) + thick; i++) {
            double px = i + 0.5 - x0, py = j + 0.5 - y0, t = l2 > 0 ? fmin(1, fmax(0, (px * dx + py * dy) / l2)) : 0;
            ui_dot(ui, i, j, c, fmin(1, fmax(0, thick / 2 - hypot(px - t * dx, py - t * dy) + 0.5)));
        }
}
static void ui_chevron(ui_t *ui, double x, double y, double r, int dir, uint32_t c) {   /* dir 0 down, 1 left, 2 right */
    double t = 1.8 * ui->u;
    if (dir == 0) { ui_line(ui, x - r, y - r / 2, x, y + r / 2, t, c); ui_line(ui, x, y + r / 2, x + r, y - r / 2, t, c); }
    else { double k = dir == 1 ? 1 : -1; ui_line(ui, x + k * r / 2, y - r, x - k * r / 2, y, t, c); ui_line(ui, x - k * r / 2, y, x + k * r / 2, y + r, t, c); }
}

/* ---- images ---------------------------------------------------------------------------------------------------------------- */
static int ui_find_image(ui_t *ui, const char *name) {
    if (!name[0]) return -1;
    for (int i = 0; i < ui->nimg; i++) if (!strcmp(ui->img[i].name, name)) return i;
    if (ui->nimg == UI_IMAGES) return -1;
    ui->img[ui->nimg].name = strdup(name);
    return ui->nimg++;
}
static ui_image_t *ui_load(ui_t *ui, int i) {
    if (i < 0) return NULL;
    ui_image_t *im = &ui->img[i];
    if (!im->tried) {
        char path[1400];
        int n;
        im->tried = 1;
        snprintf(path, sizeof path, "%s/%s", ui->dir, im->name);
        im->px = stbi_load(path, &im->w, &im->h, &n, 4);
    }
    return im->px ? im : NULL;
}
static void ui_drop_scaled(ui_t *ui) {
    for (int b = 0; b < 256; b++) {
        for (ui_scaled_t *e = ui->scaled[b], *n; e; e = n) { n = e->next; free(e->px); free(e); }
        ui->scaled[b] = NULL;
    }
    ui->scaled_bytes = 0;
}
/* one axis of a resample: for each output pixel its first source pixel and weights (area average down, linear up) */
static int ui_weights(int src, int dst, double from, double span, int **first, float **w) {
    double r = span / dst, half = r > 1 ? r / 2 : 0.5;
    int n = (int)ceil(half * 2) + 2;
    *first = malloc(sizeof(int) * (size_t)dst);
    *w = calloc((size_t)dst * (size_t)n, sizeof(float));
    if (!*first || !*w) return 0;
    for (int i = 0; i < dst; i++) {
        double c = from + (i + 0.5) * r, sum = 0;
        int a = (int)floor(c - half);
        (*first)[i] = a;
        for (int k = 0; k < n; k++) {
            double v = r > 1 ? fmax(0, fmin(a + k + 1, c + half) - fmax(a + k, c - half)) : fmax(0, 1 - fabs(a + k + 0.5 - c));
            (*w)[i * n + k] = (float)v;
            sum += v;
        }
        for (int k = 0; k < n; k++) (*w)[i * n + k] /= (float)(sum > 0 ? sum : 1);
    }
    (void)src;
    return n;
}
/* rows y0 .. y0+span of an image at w x h: premultiplied, cached */
static ui_scaled_t *ui_scale(ui_t *ui, int img, int frame, double y0, double span, int w, int h) {
    ui_image_t *im = ui_load(ui, img);
    if (!im || w <= 0 || h <= 0 || w > 16384 || h > 16384) return NULL;
    unsigned b = ((unsigned)img * 131 + (unsigned)frame * 7 + (unsigned)w * 3 + (unsigned)h) & 255;
    for (ui_scaled_t *e = ui->scaled[b]; e; e = e->next) if (e->img == img && e->frame == frame && e->w == w && e->h == h) return e;
    size_t need = (size_t)w * (size_t)h * 4;
    if (ui->scaled_bytes + need > UI_CACHE_MAX) ui_drop_scaled(ui);
    int *fx = NULL, *fy = NULL;
    float *wx = NULL, *wy = NULL, *tmp = NULL;
    ui_scaled_t *e = calloc(1, sizeof *e);
    uint32_t *out = malloc(need);
    int nx = ui_weights(im->w, w, 0, im->w, &fx, &wx), ny = ui_weights(im->h, h, y0, span, &fy, &wy);
    int top = (int)floor(y0), bot = (int)ceil(y0 + span) - 1, a = nx && ny ? fy[0] : 0, z = nx && ny ? fy[h - 1] + ny : 0;
    if (nx && ny) tmp = malloc(sizeof(float) * 4 * (size_t)w * (size_t)(z - a));
    if (!e || !out || !tmp) { free(e); free(out); free(tmp); free(fx); free(fy); free(wx); free(wy); return NULL; }
    for (int y = a; y < z; y++) {
        const uint8_t *row = im->px + 4 * (size_t)im->w * (size_t)(y < top ? top : y > bot ? bot : y);
        for (int x = 0; x < w; x++) {
            float c[4] = { 0, 0, 0, 0 };
            for (int k = 0; k < nx; k++) {
                int sx = fx[x] + k;
                float q = wx[x * nx + k];
                if (q == 0) continue;
                const uint8_t *p = row + 4 * (sx < 0 ? 0 : sx >= im->w ? im->w - 1 : sx);
                float al = q * p[3] / 255.0f;
                c[0] += p[0] * al; c[1] += p[1] * al; c[2] += p[2] * al; c[3] += q * p[3];
            }
            memcpy(tmp + 4 * ((size_t)(y - a) * (size_t)w + (size_t)x), c, sizeof c);
        }
    }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float c[4] = { 0, 0, 0, 0 };
            for (int k = 0; k < ny; k++) {
                float q = wy[y * ny + k];
                int row = fy[y] + k - a;
                if (q == 0 || row < 0 || row >= z - a) continue;
                const float *p = tmp + 4 * ((size_t)row * (size_t)w + (size_t)x);
                for (int j = 0; j < 4; j++) c[j] += q * p[j];
            }
            unsigned v[4];
            for (int j = 0; j < 4; j++) v[j] = c[j] <= 0 ? 0 : c[j] >= 255 ? 255 : (unsigned)(c[j] + 0.5f);
            out[(size_t)y * (size_t)w + (size_t)x] = v[3] << 24 | v[0] << 16 | v[1] << 8 | v[2];
        }
    free(tmp); free(fx); free(fy); free(wx); free(wy);
    e->img = img; e->frame = frame; e->w = w; e->h = h; e->px = out;
    e->next = ui->scaled[b];
    ui->scaled[b] = e;
    ui->scaled_bytes += need;
    return e;
}
static void ui_blit(ui_t *ui, const ui_scaled_t *e, int x, int y) {
    if (!e) return;
    for (int j = y < ui->cy0 ? ui->cy0 - y : 0; j < e->h && y + j < ui->cy1; j++) {
        const uint32_t *s = e->px + (size_t)j * (size_t)e->w;
        uint32_t *d = ui->px + (size_t)(y + j) * (size_t)ui->W + x;
        for (int i = x < ui->cx0 ? ui->cx0 - x : 0; i < e->w && x + i < ui->cx1; i++) {
            uint32_t c = s[i], na = 255 - (c >> 24);
            if (!na) { d[i] = c; continue; }
            if (na == 255) continue;
            uint32_t rb = (((d[i] & 0xff00ff) * na + 0x800080) >> 8 & 0xff00ff) + (c & 0xff00ff), g = (((d[i] & 0xff00) * na + 0x8000) >> 8 & 0xff00) + (c & 0xff00);
            d[i] = 0xff000000u | (rb & 0xff00ff) | (g & 0xff00);
        }
    }
}

/* ---- text ------------------------------------------------------------------------------------------------------------------ */
static uint32_t ui_bright(ui_t *ui) {   /* the accent as text on the bar's colour: a dark one is mixed with the ink until it reads */
    for (double t = 0; ; t += 0.15) {
        uint32_t c = ui_shade(ui->accent, ui->ink, t);
        int a = (int)((c >> 16 & 255) * 3 + (c >> 8 & 255) * 6 + (c & 255)) / 10, b = (int)((ui->bg >> 16 & 255) * 3 + (ui->bg >> 8 & 255) * 6 + (ui->bg & 255)) / 10;
        if (abs(a - b) > 85 || t > 0.7) return c;
    }
}
static int ui_utf8(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    int c = *p, n = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : (c & 0xf8) == 0xf0 ? 3 : -1;
    if (n < 0) { (*s)++; return '?'; }
    c = n == 0 ? c : c & (0x3f >> n);
    p++;
    for (; n > 0; n--, p++) { if ((*p & 0xc0) != 0x80) { *s = (const char *)p; return '?'; } c = c << 6 | (*p & 0x3f); }
    *s = (const char *)p;
    return c;
}
static ui_glyph_t *ui_get_glyph(ui_t *ui, int face, int cp, int size) {   /* size: the em in quarter pixels */
    if (!ui->font_ok[face]) return NULL;
    unsigned b = ((unsigned)cp * 31 + (unsigned)size * 5 + (unsigned)face) & 255;
    for (ui_glyph_t *g = ui->glyph[b]; g; g = g->next) if (g->cp == cp && g->size == size && g->face == face) return g;
    ui_glyph_t *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    float k = stbtt_ScaleForMappingEmToPixels(&ui->font[face], size / 4.0f);
    int adv, lsb;
    stbtt_GetCodepointHMetrics(&ui->font[face], cp, &adv, &lsb);
    g->face = face; g->cp = cp; g->size = size; g->adv = adv * k;
    g->px = stbtt_GetCodepointBitmap(&ui->font[face], k, k, cp, &g->w, &g->h, &g->ox, &g->oy);
    g->next = ui->glyph[b];
    ui->glyph[b] = g;
    return g;
}
static double ui_text_w(ui_t *ui, int face, double em, const char *t) {
    double w = 0;
    int size = (int)lround(em * 4);
    while (*t) { ui_glyph_t *g = ui_get_glyph(ui, face, ui_utf8(&t), size); if (g) w += g->adv; }
    return w;
}
/* text in the box x,y,w,h, vertically centred, cut at the box; just 0 left, 1 centre, 2 right */
static void ui_text(ui_t *ui, int face, double em, const char *t, double x, double y, double w, double h, int just, uint32_t c) {
    if (!ui->font_ok[face] || !t[0] || em < 2) return;
    int size = (int)lround(em * 4), asc, desc, gap;
    stbtt_GetFontVMetrics(&ui->font[face], &asc, &desc, &gap);
    double k = stbtt_ScaleForMappingEmToPixels(&ui->font[face], size / 4.0f), tw = ui_text_w(ui, face, em, t);
    double px = just == 1 ? x + (w - tw) / 2 : just == 2 ? x + w - tw : x, py = floor(y + h / 2 + (asc + desc) * k / 2 + 0.5);
    if (tw > w + 1 && just) px = x;
    int c0 = ui->cx0, c1 = ui->cx1;
    if (ui->cx0 < x) ui->cx0 = (int)floor(x);
    if (ui->cx1 > x + w + 1) ui->cx1 = (int)ceil(x + w + 1);
    while (*t) {
        ui_glyph_t *g = ui_get_glyph(ui, face, ui_utf8(&t), size);
        if (!g) continue;
        int gx = (int)lround(px) + g->ox, gy = (int)py + g->oy;
        for (int j = 0; g->px && j < g->h; j++) for (int i = 0; i < g->w; i++) if (g->px[j * g->w + i]) ui_dot(ui, gx + i, gy + j, c, g->px[j * g->w + i] / 255.0);
        px += g->adv;
    }
    ui->cx0 = c0; ui->cx1 = c1;
}

/* ---- the skin file -------------------------------------------------------------------------------------------------------- */
static const char *ui_field(char **f, int nf, const char *key) {
    size_t k = strlen(key);
    for (int i = 1; i < nf; i++) if (!strncmp(f[i], key, k) && f[i][k] == '=') return f[i] + k + 1;
    return "";
}
static uint32_t ui_colour(const char *s, uint32_t other) { return *s ? (uint32_t)strtoul(s, NULL, 16) : other; }

static void ui_free(ui_t *ui) {
    if (!ui) return;
    for (int i = 0; i < ui->nitems; i++) free(ui->items[i].text);
    free(ui->items);
    for (int i = 0; i < ui->nimg; i++) { free(ui->img[i].name); if (ui->img[i].px) stbi_image_free(ui->img[i].px); }
    ui_drop_scaled(ui);
    for (int b = 0; b < 256; b++) for (ui_glyph_t *g = ui->glyph[b], *n; g; g = n) { n = g->next; if (g->px) stbtt_FreeBitmap(g->px, NULL); free(g); }
    for (int k = 0; k < 3; k++) free(ui->fontdata[k]);
    free(ui);
}

static ui_t *ui_new(const char *dir, const ui_host_t *host, const char *title) {
    char path[1200], line[4096];
    snprintf(path, sizeof path, "%s/desktop.skin", dir);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    ui_t *ui = calloc(1, sizeof *ui);
    if (!ui || !(ui->items = calloc(UI_ITEMS, sizeof *ui->items))) { free(ui); fclose(f); return NULL; }
    ui->host = *host;
    snprintf(ui->dir, sizeof ui->dir, "%s", dir);
    snprintf(ui->title, sizeof ui->title, "%s", title);
    ui->sw = 1280; ui->sh = 628; ui->version = 1; ui->has_presets = 1; ui->zoom = 100; ui->dirty = 1;
    ui->bg = 0xff101014; ui->panel = 0xff1c1c20; ui->ink = 0xffececE6; ui->dim = 0xff8c8c94; ui->accent = 0xffe8862b;
    ui->drag = ui->press = ui->hover = ui->bubble = ui->sheet_drag = -1;
    while (fgets(line, sizeof line, f)) {
        char *fl[40];
        int nf = 0;
        line[strcspn(line, "\r\n")] = 0;
        for (char *t = line; t && nf < 40; ) { fl[nf++] = t; t = strchr(t, '\t'); if (t) *t++ = 0; }
        const char *k = fl[0];
        if (!strcmp(k, "mpcskin") && nf > 1) ui->version = atoi(fl[1]);
        else if (!strcmp(k, "size")) { ui->sw = atoi(ui_field(fl, nf, "w")); ui->sh = atoi(ui_field(fl, nf, "h")); ui->view = atoi(ui_field(fl, nf, "view")); }
        else if (!strcmp(k, "theme")) {
            ui->bg = ui_colour(ui_field(fl, nf, "bg"), ui->bg); ui->panel = ui_colour(ui_field(fl, nf, "panel"), ui->panel);
            ui->ink = ui_colour(ui_field(fl, nf, "ink"), ui->ink); ui->dim = ui_colour(ui_field(fl, nf, "dim"), ui->dim);
            ui->accent = ui_colour(ui_field(fl, nf, "accent"), ui->accent);
        } else if (!strcmp(k, "bar")) ui->has_presets = atoi(ui_field(fl, nf, "presets"));
        else if (!strcmp(k, "setting") || !strcmp(k, "heading")) {
            if (ui->nsettings == UI_SETTINGS) continue;
            ui->setting[ui->nsettings].p = k[0] == 's' ? atoi(ui_field(fl, nf, "param")) : -1;
            snprintf(ui->setting[ui->nsettings++].head, 48, "%s", ui_field(fl, nf, "text"));
        } else if (!strcmp(k, "tab")) { if (ui->ntabs < UI_TABS) snprintf(ui->tabname[ui->ntabs++], 32, "%s", ui_field(fl, nf, "name")); }
        else {
            static const char *kinds[] = { "img", "film", "btn", "label", "hit", "plate", "widget" };
            static const char *modes[] = { "radio", "toggle", "drag", "menu", "knob", "switch", "list", "push", "readout" };
            int kind = -1;
            for (int j = 0; j < 7; j++) if (!strcmp(k, kinds[j])) kind = j;
            if (kind < 0 || !ui->ntabs || ui->nitems == UI_ITEMS) continue;
            ui_item_t *it = &ui->items[ui->nitems++];
            it->kind = kind; it->tab = ui->ntabs - 1;
            it->x = atoi(ui_field(fl, nf, "x")); it->y = atoi(ui_field(fl, nf, "y"));
            it->w = atoi(ui_field(fl, nf, "w")); it->h = atoi(ui_field(fl, nf, "h"));
            it->param = *ui_field(fl, nf, "param") ? atoi(ui_field(fl, nf, "param")) : -1;
            if (it->param >= host->nparams) it->param = -1;
            it->img = it->img2 = -1;
            if (kind == UI_IMG || kind == UI_FILM) it->img = ui_find_image(ui, ui_field(fl, nf, "src"));
            if (kind == UI_BTN) { it->img = ui_find_image(ui, ui_field(fl, nf, "on")); it->img2 = ui_find_image(ui, ui_field(fl, nf, "off")); }
            it->frames = atoi(ui_field(fl, nf, "frames"));
            it->id = atoi(ui_field(fl, nf, "id")); it->n = atoi(ui_field(fl, nf, "n"));
            const char *m = ui_field(fl, nf, "mode");
            it->mode = UI_TOGGLE;
            for (int j = 0; j < 9; j++) if (!strcmp(m, modes[j])) it->mode = j;
            const char *j = ui_field(fl, nf, "just"), *st = ui_field(fl, nf, "style");
            it->just = *j == 'c' ? 1 : *j == 'r' ? 2 : 0;
            it->upper = atoi(ui_field(fl, nf, "upper"));
            it->colour = ui_colour(ui_field(fl, nf, "colour"), 0xffffffff);
            it->size = atof(ui_field(fl, nf, "size"));
            it->style = strstr(st, "Bold") && !strstr(st, "Semi") ? 2 : strstr(st, "Semi") ? 1 : 0;
            it->named = !strcmp(ui_field(fl, nf, "kind"), "name");
            if (it->named || kind == UI_PLATE || kind == UI_WIDGET) it->text = strdup(ui_field(fl, nf, "text"));
            for (const char *c = ui_field(fl, nf, "if"); *c && it->ncond < 4; ) {
                const char *colon = strchr(c, ':');
                if (!colon) break;
                it->cond[it->ncond].p = atoi(c);
                it->cond[it->ncond++].i = atoi(colon + 1);
                c = strchr(colon, ',');
                if (!c) break;
                c++;
            }
        }
    }
    fclose(f);
    if (!ui->view) ui->view = ui->sw;
    static const char *files[3] = { "TitilliumWeb-Regular.ttf", "TitilliumWeb-SemiBold.ttf", "TitilliumWeb-Bold.ttf" };
    for (int k = 0; k < 3; k++) {
        snprintf(path, sizeof path, "%s/%s", dir, files[k]);
        FILE *t = fopen(path, "rb");
        if (!t) continue;
        fseek(t, 0, SEEK_END);
        long n = ftell(t);
        rewind(t);
        ui->fontdata[k] = n > 0 ? malloc((size_t)n) : NULL;
        ui->font_ok[k] = ui->fontdata[k] && fread(ui->fontdata[k], 1, (size_t)n, t) == (size_t)n && stbtt_InitFont(&ui->font[k], ui->fontdata[k], 0);
        fclose(t);
    }
    if (!ui->ntabs) { ui_free(ui); return NULL; }
    return ui;
}

/* ---- values ------------------------------------------------------------------------------------------------------------------ */
static double ui_get(ui_t *ui, int p) {
    if (ui->drag >= 0 && ui->items[ui->drag].param == p) return ui->drag_last;   /* what the hand set, before the host passes it on */
    double v = p >= 0 && p < ui->host.nparams ? ui->host.get(ui->host.ctx, p) : 0;
    return v < 0 ? 0 : v > 1 ? 1 : v;
}
static int ui_picked(ui_t *ui, int p, int n) { double v = ui_get(ui, p); return n > 1 ? (int)lround(v * (n - 1)) : v > 0.5; }
static int ui_shown(ui_t *ui, const ui_item_t *it) {
    for (int k = 0; k < it->ncond; k++) {
        int p = it->cond[k].p, n;
        if (p < 0 || p >= ui->host.nparams) return 0;
        n = ui->host.options(ui->host.ctx, p);
        if (ui_picked(ui, p, n > 1 ? n : 2) != it->cond[k].i) return 0;
    }
    return 1;
}
static void ui_value(ui_t *ui, int p, char *buf, int len) { buf[0] = 0; if (p >= 0) ui->host.text(ui->host.ctx, p, ui_get(ui, p), buf, len); }
static void ui_label(ui_t *ui, const ui_item_t *it, char *buf, int len) {
    buf[0] = 0;
    if (it->named && it->param < 0) snprintf(buf, (size_t)len, "%s", it->text);
    else if (it->named) { snprintf(buf, (size_t)len, "%s", it->text); if (ui->host.name) ui->host.name(ui->host.ctx, it->param, buf, len); }
    else ui_value(ui, it->param, buf, len);
    if (it->upper) for (char *c = buf; *c; c++) *c = (char)toupper((unsigned char)*c);
}

/* ---- the drawn controls: a redrawn section's cells and the settings sheet --------------------------------------------------- */
static void ui_knob(ui_t *ui, double cx, double cy, double r, double v, int bipolar) {
    const double a0 = 0.125, a1 = 0.875;
    double a = a0 + (a1 - a0) * v, t = r * 0.16;
    ui_arc(ui, cx, cy, r, t, a0, a1, ui_shade(ui->panel, ui->ink, 0.18));
    if (bipolar && fabs(v - 0.5) > 0.004) ui_arc(ui, cx, cy, r, t, fmin(0.5, a), fmax(0.5, a), ui->accent);
    else if (!bipolar && v > 0.004) ui_arc(ui, cx, cy, r, t, a0, a, ui->accent);
    double b = r - t * 1.35;
    ui_box(ui, cx - b, cy - b, 2 * b, 2 * b, b, ui_shade(ui->panel, 0xff000000, 0.35), 0);
    ui_box(ui, cx - b + ui->u, cy - b + ui->u, 2 * b - 2 * ui->u, 2 * b - 2 * ui->u, b, ui_shade(ui->panel, ui->ink, 0.13), 0);
    double dx = -sin(2 * M_PI * a), dy = cos(2 * M_PI * a);
    ui_line(ui, cx + dx * b * 0.42, cy + dy * b * 0.42, cx + dx * b * 0.86, cy + dy * b * 0.86, fmax(1.5, r * 0.11), ui->ink);
}
static void ui_switch(ui_t *ui, double cx, double cy, double w, int on) {
    double h = w * 0.54;
    ui_box(ui, cx - w / 2, cy - h / 2, w, h, h / 2, on ? ui->accent : ui_shade(ui->panel, ui->ink, 0.2), 0);
    double k = h - 4 * ui->u;
    ui_box(ui, on ? cx + w / 2 - k - 2 * ui->u : cx - w / 2 + 2 * ui->u, cy - k / 2, k, k, k / 2, on ? 0xffffffff : ui_shade(ui->panel, ui->ink, 0.75), 0);
}
static void ui_dropdown(ui_t *ui, double x, double y, double w, double h, const char *text, int lit) {
    double u = ui->u;
    ui_box(ui, x, y, w, h, 4 * u, ui_shade(ui->panel, 0xff000000, lit ? 0.2 : 0.38), 0);
    ui_box(ui, x, y, w, h, 4 * u, ui_shade(ui->panel, ui->ink, lit ? 0.5 : 0.24), u);
    ui_text(ui, 1, 12.5 * u, text, x + 8 * u, y, w - 26 * u, h, 0, ui->ink);
    ui_chevron(ui, x + w - 12 * u, y + h / 2, 3.5 * u, 0, ui->dim);
}
static void ui_widget(ui_t *ui, const ui_item_t *it, double x, double y, double w, double h, int lit) {
    char name[96], val[128];
    double u = ui->u, cx = x + w / 2, mid = y + 20 * u + (h - 40 * u) / 2, r = fmin(24 * u, fmin(w / 2 - 8 * u, (h - 44 * u) / 2));
    snprintf(name, sizeof name, "%s", it->text);
    if (ui->host.name) ui->host.name(ui->host.ctx, it->param, name, sizeof name);
    ui_value(ui, it->param, val, sizeof val);
    ui_text(ui, 1, 12.5 * u, name, x + 3 * u, y + 3 * u, w - 6 * u, 18 * u, 1, lit ? ui->ink : ui_shade(ui->dim, ui->ink, 0.35));
    if (it->mode == UI_KNOB) { ui_knob(ui, cx, mid, r, ui_get(ui, it->param), it->id); ui_text(ui, 0, 12.5 * u, val, x + 3 * u, y + h - 20 * u, w - 6 * u, 18 * u, 1, ui->ink); }
    else if (it->mode == UI_SWITCH) ui_switch(ui, cx, mid, 36 * u, ui_get(ui, it->param) > 0.5);
    else if (it->mode == UI_LIST) ui_dropdown(ui, x + 5 * u, mid - 13 * u, w - 10 * u, 26 * u, val, lit);
    else if (it->mode == UI_PUSH) {
        int on = ui->press == it->param;
        ui_box(ui, cx - 24 * u, mid - 12 * u, 48 * u, 24 * u, 5 * u, on ? ui->accent : ui_shade(ui->panel, ui->ink, lit ? 0.3 : 0.2), 0);
        ui_box(ui, cx - 4 * u, mid - 4 * u, 8 * u, 8 * u, 4 * u, on ? 0xffffffff : ui->accent, 0);
    } else ui_text(ui, 1, 13 * u, val, x + 3 * u, mid - 12 * u, w - 6 * u, 24 * u, 1, ui_bright(ui));
}

/* ---- the bar and the sheets --------------------------------------------------------------------------------------------------- */
typedef struct { double x, y, w, h; } ui_rect_t;
static int ui_in(ui_rect_t r, double x, double y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
#define UI_R(X, Y, WW, HH) ((ui_rect_t){ (X), (Y), (WW), (HH) })

enum { BAR_PREV, BAR_NAME, BAR_NEXT, BAR_SAVE, BAR_GEAR, BAR_PARTS };
static ui_rect_t ui_bar_part(ui_t *ui, int k) {   /* the preset group is centred; the gear is at the right */
    double u = ui->u, w = fmin(260 * u, ui->W * 0.3), x = (ui->W - w) / 2, y = 7 * u, h = 26 * u;
    if (k == BAR_GEAR) return UI_R(ui->W - 42 * u, y, 32 * u, h);
    if (!ui->has_presets) return UI_R(0, 0, 0, 0);
    return k == BAR_PREV ? UI_R(x - 30 * u, y, 26 * u, h) : k == BAR_NAME ? UI_R(x, y, w, h) : k == BAR_NEXT ? UI_R(x + w + 4 * u, y, 26 * u, h) : UI_R(x + w + 38 * u, y, 52 * u, h);
}
static double ui_title_w(ui_t *ui) { return ui_text_w(ui, 2, 17 * ui->u, ui->title) + 28 * ui->u; }
static ui_rect_t ui_tab_part(ui_t *ui, int t) {   /* pages: after the title, before the presets */
    double u = ui->u, x = 14 * u;
    if (ui->ntabs < 2) return UI_R(0, 0, 0, 0);
    x += ui_title_w(ui);
    double room = (ui->has_presets ? ui_bar_part(ui, BAR_PREV).x : ui_bar_part(ui, BAR_GEAR).x) - x - 8 * u, all = 0, mine = 0, at = 0;
    for (int k = 0; k < ui->ntabs; k++) {
        double w = ui_text_w(ui, 1, 12.5 * u, ui->tabname[k]) + 18 * u;
        if (k == t) { mine = w; at = all; }
        all += w;
    }
    double f = all > room && room > 0 ? room / all : 1;
    return UI_R(x + at * f, 7 * u, mine * f, 26 * u);
}
static int ui_preset_count(ui_t *ui, int *factory) { *factory = 0; return ui->has_presets && ui->host.presets ? ui->host.presets(ui->host.ctx, factory) : 0; }

static void ui_draw_bar(ui_t *ui) {
    double u = ui->u;
    char buf[128];
    ui_box(ui, 0, 0, ui->W, UI_BAR * u, 0, ui->bg, 0);
    ui_box(ui, 0, (UI_BAR - 1) * u, ui->W, u, 0, ui_shade(ui->bg, ui->ink, 0.16), 0);
    ui_text(ui, 2, 17 * u, ui->title, 14 * u, 0, ui_title_w(ui), UI_BAR * u, 0, ui->ink);
    for (int t = 0; t < ui->ntabs && ui->ntabs > 1; t++) {
        ui_rect_t r = ui_tab_part(ui, t);
        if (t == ui->tab) ui_box(ui, r.x + 2 * u, UI_BAR * u - 4 * u, r.w - 4 * u, 3 * u, 0, ui->accent, 0);
        ui_text(ui, 1, 12.5 * u, ui->tabname[t], r.x + 3 * u, r.y, r.w - 6 * u, r.h, 1, t == ui->tab || ui_in(r, ui->mx, ui->my) ? ui->ink : ui->dim);
    }
    if (ui->has_presets) {
        int factory, n = ui_preset_count(ui, &factory), now = n ? ui->host.preset_now(ui->host.ctx) : -1;
        ui_rect_t p = ui_bar_part(ui, BAR_PREV), m = ui_bar_part(ui, BAR_NAME), x = ui_bar_part(ui, BAR_NEXT), s = ui_bar_part(ui, BAR_SAVE);
        ui_chevron(ui, p.x + p.w / 2, p.y + p.h / 2, 5 * u, 1, n && ui_in(p, ui->mx, ui->my) ? ui->ink : ui->dim);
        ui_chevron(ui, x.x + x.w / 2, x.y + x.h / 2, 5 * u, 2, n && ui_in(x, ui->mx, ui->my) ? ui->ink : ui->dim);
        snprintf(buf, sizeof buf, "%s", n ? "Choose a preset" : "No presets yet");
        if (now >= 0 && now < n) ui->host.preset_name(ui->host.ctx, now, buf, sizeof buf);
        ui_dropdown(ui, m.x, m.y, m.w, m.h, buf, ui->over == OV_PRESETS || ui_in(m, ui->mx, ui->my));
        ui_box(ui, s.x, s.y, s.w, s.h, 4 * u, ui_shade(ui->bg, ui->ink, ui->over == OV_SAVE || ui_in(s, ui->mx, ui->my) ? 0.28 : 0.14), 0);
        ui_text(ui, 1, 12.5 * u, "Save", s.x, s.y, s.w, s.h, 1, ui->ink);
    }
    ui_rect_t g = ui_bar_part(ui, BAR_GEAR);   /* three sliders: settings */
    uint32_t c = ui->over == OV_SETTINGS || ui_in(g, ui->mx, ui->my) ? ui->ink : ui->dim;
    for (int k = 0; k < 3; k++) {
        double y = g.y + (7 + 6 * k) * u, x = g.x + 7 * u;
        ui_line(ui, x, y, x + 18 * u, y, 1.4 * u, c);
        ui_box(ui, x + (k == 1 ? 3 : 11) * u, y - 2.6 * u, 5.2 * u, 5.2 * u, 2.6 * u, c, 0);
    }
}

static ui_rect_t ui_sheet(ui_t *ui, double x, double y, double w, double h) {   /* a floating sheet, kept inside the window */
    double u = ui->u;
    if (x + w > ui->W - 6 * u) x = ui->W - 6 * u - w;
    if (x < 6 * u) x = 6 * u;
    if (y + h > ui->H - 6 * u) y = ui->H - 6 * u - h;
    if (y < 2 * u) y = 2 * u;
    return UI_R(x, y, w, h);
}
static void ui_draw_sheet(ui_t *ui, ui_rect_t r) {
    double u = ui->u;
    for (int k = 5; k > 0; k--) ui_box(ui, r.x - k * u, r.y - k * u + 3 * u, r.w + 2 * k * u, r.h + 2 * k * u, (6 + k) * u, 0x16000000, 0);
    ui_box(ui, r.x, r.y, r.w, r.h, 6 * u, ui_shade(ui->bg, ui->ink, 0.07), 0);
    ui_box(ui, r.x, r.y, r.w, r.h, 6 * u, ui_shade(ui->bg, ui->ink, 0.3), u);
}

/* an options menu: a column under the control, more columns when it would not fit */
static ui_rect_t ui_options_rect(ui_t *ui, int *cols, int *rows, double *cw) {
    double u = ui->u;
    int n = ui->host.options(ui->host.ctx, ui->ov_param), fit = (int)((ui->H - 24 * u) / (24 * u));
    if (fit < 4) fit = 4;
    *cols = (n + fit - 1) / fit;
    if (*cols < 1) *cols = 1;
    *rows = (n + *cols - 1) / *cols;
    *cw = 90 * u;
    for (int i = 0; i < n; i++) *cw = fmax(*cw, ui_text_w(ui, 1, 13 * u, ui->host.option(ui->host.ctx, ui->ov_param, i)) + 34 * u);
    *cw = fmin(fmax(*cw, *cols == 1 ? ui->ov_w : 0), (ui->W - 24 * u) / *cols);
    return ui_sheet(ui, ui->ov_x, ui->ov_y, *cw * *cols + 8 * u, *rows * 24 * u + 8 * u);
}
static int ui_options_at(ui_t *ui, double x, double y) {
    int cols, rows;
    double cw, u = ui->u;
    ui_rect_t r = ui_options_rect(ui, &cols, &rows, &cw);
    if (!ui_in(UI_R(r.x + 4 * u, r.y + 4 * u, cw * cols, rows * 24 * u), x, y)) return -1;
    int i = (int)((x - r.x - 4 * u) / cw) * rows + (int)((y - r.y - 4 * u) / (24 * u));
    return i < ui->host.options(ui->host.ctx, ui->ov_param) ? i : -1;
}

/* the preset browser: filtered entries in columns, a heading before each group; walks them all, calling back for each */
typedef struct { int hit; double hx, hy; int draw; int del; double height; } ui_walk_t;
static ui_rect_t ui_presets_rect(ui_t *ui) {
    double u = ui->u, w = fmin(ui->W - 12 * u, 660 * u);
    return ui_sheet(ui, (ui->W - w) / 2, UI_BAR * u, w, fmin(ui->H - (UI_BAR + 8) * u, 420 * u));
}
static int ui_like(const char *name, const char *part) {
    if (!part[0]) return 1;
    for (; *name; name++) { int k = 0; while (part[k] && name[k] && tolower((unsigned char)name[k]) == tolower((unsigned char)part[k])) k++; if (!part[k]) return 1; }
    return 0;
}
static void ui_walk_presets(ui_t *ui, ui_walk_t *q) {
    double u = ui->u;
    ui_rect_t r = ui_presets_rect(ui);
    int factory, n = ui_preset_count(ui, &factory), now = n ? ui->host.preset_now(ui->host.ctx) : -1, cols = r.w > 480 * u ? 3 : 2;
    double x0 = r.x + 10 * u, top = r.y + 40 * u, y = top - ui->scroll * u, cw = (r.w - 20 * u) / cols, h = r.h - 48 * u;
    q->hit = -1; q->del = 0;
    if (q->draw) ui_clip(ui, r.x, top, r.w, h);
    for (int g = 0; g < 2; g++) {
        int a = g ? factory : 0, b = g ? n : factory, k = 0;
        for (int i = a; i < b; i++) {
            char name[128];
            ui->host.preset_name(ui->host.ctx, i, name, sizeof name);
            if (!name[0] || !ui_like(name, ui->typed)) continue;
            if (!k && q->draw) ui_text(ui, 1, 11.5 * u, g ? "YOUR PRESETS" : "FACTORY", x0 + 6 * u, y, 200 * u, 22 * u, 0, ui_bright(ui));
            if (!k) y += 22 * u;
            ui_rect_t c = UI_R(x0 + (k % cols) * cw, y + (k / cols) * 24 * u, cw, 24 * u);
            k++;
            if (q->draw && c.y + c.h > top && c.y < top + h) {
                int over = ui_in(c, ui->mx, ui->my) && ui->my >= top && ui->my < top + h;
                if (i == now) ui_box(ui, c.x + 1 * u, c.y + u, c.w - 2 * u, c.h - 2 * u, 3 * u, ui->accent, 0);
                else if (over) ui_box(ui, c.x + 1 * u, c.y + u, c.w - 2 * u, c.h - 2 * u, 3 * u, ui_shade(ui->bg, ui->ink, 0.2), 0);
                uint32_t dark = ((ui->accent >> 16 & 255) * 3 + (ui->accent >> 8 & 255) * 6 + (ui->accent & 255)) / 10 > 140 ? 0xff101010 : 0xffffffff;
                ui_text(ui, 0, 13 * u, name, c.x + 8 * u, c.y, c.w - (g ? 30 : 14) * u, c.h, 0, i == now ? dark : ui->ink);
                if (g && over) {   /* a user preset's delete cross */
                    double cx = c.x + c.w - 14 * u, cy = c.y + c.h / 2;
                    ui_line(ui, cx - 3.5 * u, cy - 3.5 * u, cx + 3.5 * u, cy + 3.5 * u, 1.5 * u, ui->dim); ui_line(ui, cx - 3.5 * u, cy + 3.5 * u, cx + 3.5 * u, cy - 3.5 * u, 1.5 * u, ui->dim);
                }
            }
            if (!q->draw && q->hy >= top && q->hy < top + h && ui_in(c, q->hx, q->hy)) { q->hit = i; q->del = g && q->hx > c.x + c.w - 26 * u; }
        }
        if (k) y += ((k + cols - 1) / cols) * 24 * u + 6 * u;
    }
    q->height = (y - top) / u + ui->scroll;
    if (q->draw) ui_unclip(ui);
}

/* the settings sheet: rows of a name and a control, then the window's zoom */
static const int UI_ZOOMS[] = { 75, 100, 125, 150, 200 };
static ui_rect_t ui_settings_rect(ui_t *ui) {
    double u = ui->u, h = 0;
    for (int i = 0; i < ui->nsettings; i++) h += ui->setting[i].p < 0 ? 26 : 32;
    return ui_sheet(ui, ui->W - 400 * u, UI_BAR * u, 392 * u, fmin(h + 82, ui->H / u - UI_BAR - 8) * u);
}
static ui_rect_t ui_setting_row(ui_t *ui, int k) {   /* k == nsettings: the zoom row */
    double u = ui->u, y = 0;
    ui_rect_t r = ui_settings_rect(ui);
    if (k == ui->nsettings) return UI_R(r.x + 14 * u, r.y + r.h - 42 * u, r.w - 28 * u, 32 * u);
    for (int i = 0; i < k; i++) y += ui->setting[i].p < 0 ? 26 : 32;
    return UI_R(r.x + 14 * u, r.y + 8 * u + (y - ui->scroll) * u, r.w - 28 * u, (ui->setting[k].p < 0 ? 26 : 32) * u);
}
static ui_rect_t ui_setting_ctl(ui_rect_t r, double u) { return UI_R(r.x + r.w - 170 * u, r.y + 3 * u, 170 * u, r.h - 6 * u); }
static int ui_onoff(ui_t *ui, int p) {
    if (ui->host.options(ui->host.ctx, p) != 2) return 0;
    const char *a = ui->host.option(ui->host.ctx, p, 0), *b = ui->host.option(ui->host.ctx, p, 1);
    return tolower((unsigned char)a[0]) == 'o' && tolower((unsigned char)a[1]) == 'f' && tolower((unsigned char)b[0]) == 'o' && tolower((unsigned char)b[1]) == 'n';
}
static void ui_draw_settings(ui_t *ui) {
    double u = ui->u;
    char buf[128];
    ui_rect_t s = ui_settings_rect(ui);
    ui_draw_sheet(ui, s);
    ui_clip(ui, s.x, s.y + 4 * u, s.w, s.h - 54 * u);
    for (int i = 0; i < ui->nsettings; i++) {
        ui_rect_t r = ui_setting_row(ui, i), c = ui_setting_ctl(r, u);
        int p = ui->setting[i].p;
        if (p < 0) { ui_text(ui, 1, 11.5 * u, ui->setting[i].head, r.x, r.y + 4 * u, r.w, r.h - 4 * u, 0, ui_bright(ui)); continue; }
        ui->host.name(ui->host.ctx, p, buf, sizeof buf);
        ui_text(ui, 1, 13 * u, buf, r.x, r.y, r.w - 180 * u, r.h, 0, ui->ink);
        ui_value(ui, p, buf, sizeof buf);
        if (ui_onoff(ui, p)) ui_switch(ui, c.x + c.w - 18 * u, c.y + c.h / 2, 36 * u, ui_get(ui, p) > 0.5);
        else if (ui->host.options(ui->host.ctx, p) > 1) ui_dropdown(ui, c.x, c.y, c.w, c.h, buf, ui_in(c, ui->mx, ui->my));
        else {
            double v = ui_get(ui, p), w = c.w - 56 * u, y = c.y + c.h / 2;
            ui_box(ui, c.x, y - 2 * u, w, 4 * u, 2 * u, ui_shade(ui->bg, ui->ink, 0.25), 0);
            ui_box(ui, c.x, y - 2 * u, w * v, 4 * u, 2 * u, ui->accent, 0);
            ui_box(ui, c.x + w * v - 6 * u, y - 6 * u, 12 * u, 12 * u, 6 * u, ui->ink, 0);
            ui_text(ui, 0, 12.5 * u, buf, c.x + w + 8 * u, c.y, 48 * u, c.h, 2, ui->ink);
        }
    }
    ui_unclip(ui);
    ui_rect_t z = ui_setting_row(ui, ui->nsettings);
    ui_box(ui, s.x + 14 * u, z.y - 7 * u, s.w - 28 * u, u, 0, ui_shade(ui->bg, ui->ink, 0.2), 0);
    ui_text(ui, 1, 13 * u, "Window size", z.x, z.y, 110 * u, z.h, 0, ui->ink);
    for (int k = 0; k < 5; k++) {
        ui_rect_t c = UI_R(z.x + z.w - (5 - k) * 48 * u, z.y + 3 * u, 46 * u, z.h - 6 * u);
        int on = ui->zoom == UI_ZOOMS[k];
        ui_box(ui, c.x, c.y, c.w, c.h, 4 * u, on ? ui->accent : ui_shade(ui->bg, ui->ink, ui_in(c, ui->mx, ui->my) ? 0.28 : 0.14), 0);
        snprintf(buf, sizeof buf, "%d%%", UI_ZOOMS[k]);
        ui_text(ui, 1, 12 * u, buf, c.x, c.y, c.w, c.h, 1, on ? 0xffffffff : ui->ink);
    }
}

static ui_rect_t ui_save_rect(ui_t *ui) { double u = ui->u; ui_rect_t s = ui_bar_part(ui, BAR_SAVE); return ui_sheet(ui, s.x + s.w - 330 * u, UI_BAR * u, 330 * u, 104 * u); }
static void ui_draw_save(ui_t *ui) {
    double u = ui->u;
    ui_rect_t s = ui_save_rect(ui);
    ui_draw_sheet(ui, s);
    ui_text(ui, 1, 11.5 * u, ui->note[0] ? ui->note : "SAVE PRESET AS", s.x + 14 * u, s.y + 8 * u, s.w - 28 * u, 18 * u, 0, ui_bright(ui));
    ui_box(ui, s.x + 14 * u, s.y + 30 * u, s.w - 28 * u, 28 * u, 4 * u, ui_shade(ui->bg, 0xff000000, 0.45), 0);
    ui_box(ui, s.x + 14 * u, s.y + 30 * u, s.w - 28 * u, 28 * u, 4 * u, ui->accent, u);
    ui_text(ui, 1, 14 * u, ui->typed, s.x + 22 * u, s.y + 30 * u, s.w - 44 * u, 28 * u, 0, ui->ink);
    double cx = s.x + 23 * u + ui_text_w(ui, 1, 14 * u, ui->typed);
    if (cx < s.x + s.w - 20 * u) ui_box(ui, cx, s.y + 36 * u, 1.5 * u, 16 * u, 0, ui->ink, 0);
    ui_rect_t ok = UI_R(s.x + s.w - 78 * u, s.y + 68 * u, 64 * u, 26 * u), no = UI_R(ok.x - 72 * u, ok.y, 64 * u, 26 * u);
    ui_box(ui, no.x, no.y, no.w, no.h, 4 * u, ui_shade(ui->bg, ui->ink, 0.16), 0);
    ui_text(ui, 1, 12.5 * u, "Cancel", no.x, no.y, no.w, no.h, 1, ui->ink);
    ui_box(ui, ok.x, ok.y, ok.w, ok.h, 4 * u, ui->typed[0] ? ui->accent : ui_shade(ui->bg, ui->ink, 0.16), 0);
    ui_text(ui, 1, 12.5 * u, "Save", ok.x, ok.y, ok.w, ok.h, 1, ui->typed[0] ? 0xffffffff : ui->dim);
}

/* ---- drawing it all ------------------------------------------------------------------------------------------------------------ */
static double ui_bar_u(void) { return UI_BAR; }
static void ui_size(ui_t *ui, int zoom, int *w, int *h) { *w = ui->view * zoom / 100; *h = (int)lround((double)*w * ui->sh / ui->sw + ui_bar_u() * *w / ui->view); }
static void ui_fit(ui_t *ui, int W, int H) { ui->W = W; ui->H = H; ui->u = (double)W / ui->view; ui->s = (double)W / ui->sw; }

static void ui_item_box(ui_t *ui, const ui_item_t *it, int *x, int *y, int *w, int *h) {
    double top = UI_BAR * ui->u;
    *x = (int)lround(it->x * ui->s); *y = (int)lround(top + it->y * ui->s);
    *w = (int)lround((it->x + it->w) * ui->s) - *x; *h = (int)lround(top + (it->y + it->h) * ui->s) - *y;
}

static void ui_bubble(ui_t *ui, const ui_item_t *it) {   /* the name and value of the control under the mouse */
    char name[96] = "", val[128], both[240];
    int x, y, w, h;
    double u = ui->u;
    if (it->param < 0) return;
    ui->host.name(ui->host.ctx, it->param, name, sizeof name);
    ui_value(ui, it->param, val, sizeof val);
    snprintf(both, sizeof both, "%s  %s", name, val);
    ui_item_box(ui, it, &x, &y, &w, &h);
    double tw = ui_text_w(ui, 1, 12.5 * u, name) + ui_text_w(ui, 2, 12.5 * u, val) + 24 * u, bx = x + w / 2.0 - tw / 2, by = y - 26 * u;
    if (by < (UI_BAR + 2) * u) by = y + h + 3 * u;
    if (bx + tw > ui->W - 4 * u) bx = ui->W - 4 * u - tw;
    if (bx < 4 * u) bx = 4 * u;
    ui_box(ui, bx, by, tw, 22 * u, 4 * u, 0xf0101012, 0);
    ui_box(ui, bx, by, tw, 22 * u, 4 * u, ui->accent, u);
    ui_text(ui, 1, 12.5 * u, name, bx + 8 * u, by, tw, 22 * u, 0, 0xffb8b8b8);
    ui_text(ui, 2, 12.5 * u, val, bx, by, tw - 8 * u, 22 * u, 2, 0xffffffff);
}

/* the whole window into px (W x H, 0xAARRGGBB rows of W) */
static void ui_draw(ui_t *ui, uint32_t *px, int W, int H) {
    char text[256];
    ui->px = px;
    ui_fit(ui, W, H);
    ui_unclip(ui);
    double u = ui->u, s = ui->s;
    for (size_t i = 0; i < (size_t)W * (size_t)H; i++) px[i] = ui->bg | 0xff000000u;
    for (int i = 0; i < ui->nitems; i++) {
        const ui_item_t *it = &ui->items[i];
        int x, y, w, h;
        if (it->tab != ui->tab || it->kind == UI_HIT || !ui_shown(ui, it)) continue;
        ui_item_box(ui, it, &x, &y, &w, &h);
        if (it->kind == UI_IMG) {
            ui_image_t *im = ui_load(ui, it->img);
            if (im) ui_blit(ui, ui_scale(ui, it->img, 0, 0, im->h, w, h), x, y);
        } else if (it->kind == UI_FILM) {   /* frames are image height / count tall; knobs carry one more square frame than numFrames says (studio.py) */
            ui_image_t *im = ui_load(ui, it->img);
            if (!im) continue;
            int n = it->frames > 0 ? it->frames : 127;
            if (im->h == (n + 1) * im->w) n++;
            int k = (int)lround(ui_get(ui, it->param) * (n - 1));
            ui_blit(ui, ui_scale(ui, it->img, k, k * (double)im->h / n, (double)im->h / n, w, h), x, y);
        } else if (it->kind == UI_BTN) {
            int k = it->param >= 0 && ui_picked(ui, it->param, it->n) == (it->n > 1 ? it->id : 1) ? it->img : it->img2;
            ui_image_t *im = ui_load(ui, k);
            if (im) ui_blit(ui, ui_scale(ui, k, 0, 0, im->h, w, h), x, y);
        } else if (it->kind == UI_LABEL) {
            ui_label(ui, it, text, sizeof text);
            ui_text(ui, it->style, it->size * 0.657 * s, text, x, y, w, h, it->just, it->colour);   /* MPC's font height is ascent + descent: 0.657 em in Titillium Web */
        } else if (it->kind == UI_PLATE) {
            ui_box(ui, x, y, w, h, 5 * u, ui_shade(ui->panel, ui->ink, 0.045), 0);
            ui_box(ui, x, y, w, h, 5 * u, ui_shade(ui->panel, ui->ink, 0.26), u);
            if (it->text && it->text[0]) ui_text(ui, 2, it->size * s, it->text, x + 12 * u, y + 6 * u, w - 24 * u, 24 * u, 0, ui->ink);
        } else if (it->kind == UI_WIDGET) ui_widget(ui, it, x, y, w, h, ui->hover == i || ui->drag == i);
    }
    if (ui->bubble >= 0 && ui->over == OV_NONE && ui->items[ui->bubble].tab == ui->tab) ui_bubble(ui, &ui->items[ui->bubble]);
    ui_draw_bar(ui);
    if (ui->over == OV_SETTINGS || (ui->over == OV_OPTIONS && ui->sheet_drag == -2)) ui_draw_settings(ui);
    if (ui->over == OV_OPTIONS) {
        int cols, rows, n = ui->host.options(ui->host.ctx, ui->ov_param), now = ui_picked(ui, ui->ov_param, n), at = ui_options_at(ui, ui->mx, ui->my);
        double cw;
        ui_rect_t r = ui_options_rect(ui, &cols, &rows, &cw);
        ui_draw_sheet(ui, r);
        for (int i = 0; i < n; i++) {
            double x = r.x + 4 * u + (i / rows) * cw, y = r.y + 4 * u + (i % rows) * 24 * u;
            if (i == at) ui_box(ui, x, y, cw, 24 * u, 3 * u, ui_shade(ui->bg, ui->ink, 0.22), 0);
            if (i == now) ui_box(ui, x + 8 * u, y + 9 * u, 6 * u, 6 * u, 3 * u, ui->accent, 0);
            ui_text(ui, i == now ? 2 : 1, 13 * u, ui->host.option(ui->host.ctx, ui->ov_param, i), x + 22 * u, y, cw - 26 * u, 24 * u, 0, ui->ink);
        }
    } else if (ui->over == OV_PRESETS) {
        ui_rect_t r = ui_presets_rect(ui);
        ui_draw_sheet(ui, r);
        ui_box(ui, r.x + 10 * u, r.y + 8 * u, r.w - 20 * u, 26 * u, 4 * u, ui_shade(ui->bg, 0xff000000, 0.45), 0);
        ui_text(ui, 0, 13 * u, ui->typed[0] ? ui->typed : "Type to search", r.x + 20 * u, r.y + 8 * u, r.w - 40 * u, 26 * u, 0, ui->typed[0] ? ui->ink : ui->dim);
        ui_walk_t q = { .draw = 1 };
        ui_walk_presets(ui, &q);
    } else if (ui->over == OV_SAVE) ui_draw_save(ui);
    ui->dirty = 0;
}

/* a fingerprint of what is on screen: redraw only when it changes */
static uint64_t ui_hash(ui_t *ui) {
    uint64_t h = 1469598103934665603ull;
    char text[256];
#define UI_H(v) (h = (h ^ (uint64_t)(v)) * 1099511628211ull)
    for (int i = 0; i < ui->nitems; i++) {
        const ui_item_t *it = &ui->items[i];
        if (it->tab != ui->tab || it->kind == UI_HIT) continue;
        if (it->ncond) { int on = ui_shown(ui, it); UI_H(on + 3); if (!on) continue; }
        if (it->kind == UI_FILM || it->kind == UI_BTN || it->kind == UI_WIDGET) UI_H(llround(ui_get(ui, it->param) * 1e6));
        if (it->kind == UI_LABEL || (it->kind == UI_WIDGET && it->mode == UI_READOUT)) {
            if (it->kind == UI_LABEL) ui_label(ui, it, text, sizeof text); else ui_value(ui, it->param, text, sizeof text);
            for (const char *c = text; *c; c++) UI_H((unsigned char)*c);
        }
    }
    if (ui->over == OV_SETTINGS) for (int i = 0; i < ui->nsettings; i++) UI_H(llround(ui_get(ui, ui->setting[i].p) * 1e6));
    if (ui->has_presets && ui->host.preset_now) UI_H(ui->host.preset_now(ui->host.ctx) + 2);
#undef UI_H
    return h;
}

/* ---- mouse and keys ---------------------------------------------------------------------------------------------------------------- */
static void ui_open(ui_t *ui, int what) {
    int keys = what == OV_PRESETS || what == OV_SAVE, had = ui->over == OV_PRESETS || ui->over == OV_SAVE;
    ui->over = what;
    ui->scroll = 0;
    ui->typed[0] = ui->note[0] = 0;
    ui->sheet_drag = -1;
    ui->bubble = -1;
    if (what == OV_PRESETS && ui->host.preset_scan) ui->host.preset_scan(ui->host.ctx);
    if (keys != had && ui->host.focus) ui->host.focus(ui->host.ctx, keys);
    ui->dirty = 1;
}
static int ui_item_at(ui_t *ui, double x, double y) {
    double px = x / ui->s, py = (y - UI_BAR * ui->u) / ui->s;
    if (y < UI_BAR * ui->u) return -1;
    for (int i = ui->nitems - 1; i >= 0; i--) {
        const ui_item_t *it = &ui->items[i];
        if (it->tab != ui->tab || (it->kind != UI_HIT && it->kind != UI_WIDGET) || it->param < 0) continue;
        if (px >= it->x && py >= it->y && px < it->x + it->w && py < it->y + it->h && ui_shown(ui, it)) return i;
    }
    return -1;
}
static void ui_menu_for(ui_t *ui, int p, double x, double y, double w, int from_sheet) {
    if (ui->host.options(ui->host.ctx, p) < 2) return;
    int scroll = ui->scroll;
    ui_open(ui, OV_OPTIONS);
    ui->ov_param = p; ui->ov_x = (int)x; ui->ov_y = (int)y; ui->ov_w = (int)w;
    if (from_sheet) { ui->sheet_drag = -2; ui->scroll = scroll; }   /* the settings stay open under it */
}
static void ui_step_preset(ui_t *ui, int by) {
    int factory, n = ui_preset_count(ui, &factory);
    if (n < 1) return;
    int now = ui->host.preset_now(ui->host.ctx), i = now < 0 ? (by > 0 ? 0 : n - 1) : now;
    char name[128];
    for (int k = 0; k < n; k++) {   /* empty slots are passed over */
        if (now >= 0 || k) i = ((i + by) % n + n) % n;
        ui->host.preset_name(ui->host.ctx, i, name, sizeof name);
        if (name[0]) break;
    }
    ui->host.preset_load(ui->host.ctx, i);
    ui->dirty = 1;
}
static void ui_do_save(ui_t *ui) {
    char name[64];
    int a = 0, b;
    while (ui->typed[a] == ' ') a++;
    snprintf(name, sizeof name, "%s", ui->typed + a);
    for (b = (int)strlen(name); b > 0 && name[b - 1] == ' '; b--) name[b - 1] = 0;
    if (!name[0]) return;
    if (ui->host.preset_save(ui->host.ctx, name)) ui_open(ui, OV_NONE);
    else snprintf(ui->note, sizeof ui->note, "COULD NOT SAVE THIS PRESET");
    ui->dirty = 1;
}
static double ui_stepped(ui_t *ui, int p, double v) {
    int n = ui->host.options(ui->host.ctx, p), st = n > 1 ? n - 1 : ui->host.steps(ui->host.ctx, p);
    v = v < 0 ? 0 : v > 1 ? 1 : v;
    return st > 0 ? round(v * st) / st : v;
}
static void ui_sheet_slide(ui_t *ui, double x, int phase) {
    ui_rect_t c = ui_setting_ctl(ui_setting_row(ui, ui->sheet_drag), ui->u);
    int p = ui->setting[ui->sheet_drag].p;
    ui->host.set(ui->host.ctx, p, ui_stepped(ui, p, (x - c.x) / (c.w - 56 * ui->u)), phase);
    ui->dirty = 1;
}

/* a press inside an open sheet; 0 when it was outside (the sheet closes) */
static int ui_press_over(ui_t *ui, double x, double y) {
    double u = ui->u;
    if (ui->over == OV_OPTIONS) {
        int i = ui_options_at(ui, x, y), n = ui->host.options(ui->host.ctx, ui->ov_param), back = ui->sheet_drag == -2, scroll = ui->scroll;
        if (i >= 0) ui->host.set(ui->host.ctx, ui->ov_param, n > 1 ? (double)i / (n - 1) : 0, UI_CLICK);
        ui_open(ui, back ? OV_SETTINGS : OV_NONE);
        if (back) ui->scroll = scroll;
        return 1;
    }
    if (ui->over == OV_PRESETS) {
        if (!ui_in(ui_presets_rect(ui), x, y)) return 0;
        ui_walk_t q = { .hx = x, .hy = y };
        ui_walk_presets(ui, &q);
        if (q.hit >= 0 && q.del) ui->host.preset_delete(ui->host.ctx, q.hit);
        else if (q.hit >= 0) ui->host.preset_load(ui->host.ctx, q.hit);   /* the browser stays open, to audition the next one */
        ui->dirty = 1;
        return 1;
    }
    if (ui->over == OV_SAVE) {
        ui_rect_t s = ui_save_rect(ui), ok = UI_R(s.x + s.w - 78 * u, s.y + 68 * u, 64 * u, 26 * u);
        if (!ui_in(s, x, y)) return 0;
        if (ui_in(ok, x, y)) ui_do_save(ui);
        else if (ui_in(UI_R(ok.x - 72 * u, ok.y, 64 * u, 26 * u), x, y)) ui_open(ui, OV_NONE);
        return 1;
    }
    if (ui->over == OV_SETTINGS) {
        ui_rect_t s = ui_settings_rect(ui), z = ui_setting_row(ui, ui->nsettings);
        if (!ui_in(s, x, y)) return 0;
        if (y >= z.y) {
            int k = 4 - (int)floor((z.x + z.w - x) / (48 * u));
            if (k >= 0 && k < 5 && x < z.x + z.w && ui->host.zoom) { ui->zoom = UI_ZOOMS[k]; ui->host.zoom(ui->host.ctx, ui->zoom); }
            ui->dirty = 1;
            return 1;
        }
        if (y > s.y + s.h - 50 * u) return 1;
        for (int i = 0; i < ui->nsettings; i++) {
            ui_rect_t r = ui_setting_row(ui, i), c = ui_setting_ctl(r, u);
            int p = ui->setting[i].p;
            if (p < 0 || !ui_in(r, x, y)) continue;
            if (ui_onoff(ui, p)) ui->host.set(ui->host.ctx, p, ui_get(ui, p) > 0.5 ? 0 : 1, UI_CLICK);
            else if (ui->host.options(ui->host.ctx, p) > 1) ui_menu_for(ui, p, c.x, c.y + c.h + 2 * u, c.w, 1);
            else if (ui_in(c, x, y)) { ui->sheet_drag = i; ui_sheet_slide(ui, x, UI_BEGIN); }
        }
        ui->dirty = 1;
        return 1;
    }
    return 0;
}

/* button 1 left, 3 right; clicks 2: the second of a double click */
static void ui_press(ui_t *ui, double x, double y, int button, int clicks) {
    double u = ui->u;
    ui->mx = (int)x; ui->my = (int)y;
    if (y < UI_BAR * u) {   /* the bar works whatever is open */
        if (button != 1) return;
        for (int k = 0; k < BAR_PARTS; k++) {
            if (!ui_in(ui_bar_part(ui, k), x, y)) continue;
            int factory, open = k == BAR_NAME ? OV_PRESETS : k == BAR_SAVE ? OV_SAVE : k == BAR_GEAR ? OV_SETTINGS : OV_NONE;
            if (k == BAR_PREV || k == BAR_NEXT) ui_step_preset(ui, k == BAR_PREV ? -1 : 1);
            else if (k == BAR_NAME && !ui_preset_count(ui, &factory)) ui_open(ui, OV_NONE);
            else ui_open(ui, ui->over == open ? OV_NONE : open);
            return;
        }
        for (int t = 0; t < ui->ntabs && ui->ntabs > 1; t++) if (ui_in(ui_tab_part(ui, t), x, y)) { ui->tab = t; ui->hover = -1; }
        ui_open(ui, OV_NONE);
        return;
    }
    if (ui->over != OV_NONE) { if (!ui_press_over(ui, x, y)) ui_open(ui, OV_NONE); return; }
    int i = ui_item_at(ui, x, y);
    if (i < 0) return;
    const ui_item_t *it = &ui->items[i];
    int p = it->param, bx, by, bw, bh, n = ui->host.options(ui->host.ctx, p);
    ui_item_box(ui, it, &bx, &by, &bw, &bh);
    if (button == 3) { ui_menu_for(ui, p, bx, by + bh + 2 * u, bw, 0); return; }
    if (button != 1 || it->mode == UI_READOUT) return;
    if (it->mode == UI_MENU || it->mode == UI_LIST) { ui_menu_for(ui, p, bx, by + bh + 2 * u, bw, 0); return; }
    if (it->mode == UI_DRAGS || it->mode == UI_KNOB) {
        if (clicks == 2) { ui->host.set(ui->host.ctx, p, ui->host.def(ui->host.ctx, p), UI_CLICK); ui->dirty = 1; return; }
        ui->drag_v = ui->drag_last = ui_get(ui, p);
        ui->drag = ui->bubble = i;
        ui->drag_x = (int)x; ui->drag_y = (int)y;
        ui->host.set(ui->host.ctx, p, ui->drag_v, UI_BEGIN);
    } else if (it->mode == UI_RADIO) ui->host.set(ui->host.ctx, p, it->n > 1 ? (double)it->id / (it->n - 1) : 0, UI_CLICK);
    else if (it->mode == UI_PUSH || ui->host.held(ui->host.ctx, p)) { ui->press = p; ui->host.set(ui->host.ctx, p, 1, UI_BEGIN); }
    else ui->host.set(ui->host.ctx, p, n > 2 ? fmod(ui_picked(ui, p, n) + 1, n) / (n - 1) : ui_get(ui, p) > 0.5 ? 0 : 1, UI_CLICK);
    ui->dirty = 1;
}
static void ui_move(ui_t *ui, double x, double y, int fine) {
    ui->mx = (int)x; ui->my = (int)y;
    if (ui->over == OV_SETTINGS && ui->sheet_drag >= 0) { ui_sheet_slide(ui, x, UI_MOVE); return; }
    if (ui->drag >= 0) {
        int p = ui->items[ui->drag].param;
        ui->drag_v += (ui->drag_y - y) / (UI_DRAG * ui->u) * (fine ? 0.1 : 1);
        ui->drag_v = ui->drag_v < 0 ? 0 : ui->drag_v > 1 ? 1 : ui->drag_v;
        ui->drag_y = (int)y;
        double v = ui_stepped(ui, p, ui->drag_v);
        if (v != ui->drag_last) { ui->drag_last = v; ui->host.set(ui->host.ctx, p, v, UI_MOVE); ui->dirty = 1; }
        return;
    }
    int was = ui->hover;
    ui->hover = ui->over == OV_NONE ? ui_item_at(ui, x, y) : -1;
    if (ui->hover != was) {
        int m = ui->hover >= 0 ? ui->items[ui->hover].mode : -1;
        ui->bubble = m == UI_DRAGS || m == UI_MENU || m == UI_RADIO || m == UI_TOGGLE ? ui->hover : -1;   /* drawn widgets show theirs already */
        ui->dirty = 1;
    }
    if (ui->over != OV_NONE || y < (UI_BAR + 2) * ui->u) ui->dirty = 1;
}
static void ui_release(ui_t *ui) {
    if (ui->sheet_drag >= 0) { ui_sheet_slide(ui, ui->mx, UI_END); ui->sheet_drag = -1; }
    if (ui->drag >= 0) { ui->host.set(ui->host.ctx, ui->items[ui->drag].param, ui->drag_last, UI_END); ui->drag = -1; }
    if (ui->press >= 0) { ui->host.set(ui->host.ctx, ui->press, 0, UI_END); ui->press = -1; }
    ui->dirty = 1;
}
static void ui_wheel(ui_t *ui, double x, double y, double turns, int fine) {
    if (ui->over == OV_PRESETS || ui->over == OV_SETTINGS) {
        double h, max = 0;
        if (ui->over == OV_PRESETS) { ui_walk_t q = { 0 }; ui_walk_presets(ui, &q); h = ui_presets_rect(ui).h / ui->u - 48; max = q.height - h; }
        else { for (int i = 0; i < ui->nsettings; i++) max += ui->setting[i].p < 0 ? 26 : 32; max -= ui_settings_rect(ui).h / ui->u - 62; }
        ui->scroll -= (int)lround(turns * 48);
        if (ui->scroll > max) ui->scroll = (int)max;
        if (ui->scroll < 0) ui->scroll = 0;
        ui->dirty = 1;
        return;
    }
    int i = ui->over == OV_NONE ? ui_item_at(ui, x, y) : -1;
    if (i < 0) return;
    int p = ui->items[i].param, n = ui->host.options(ui->host.ctx, p), st = n > 1 ? n - 1 : ui->host.steps(ui->host.ctx, p);
    if (ui->items[i].mode == UI_READOUT || ui->items[i].mode == UI_PUSH || ui->host.held(ui->host.ctx, p)) return;
    double by = st > 0 ? (turns > 0 ? 1.0 : -1.0) / st : turns * (fine ? 0.002 : 0.02);
    ui->host.set(ui->host.ctx, p, ui_stepped(ui, p, ui_get(ui, p) + by), UI_CLICK);
    ui->dirty = 1;
}
/* a character typed (ASCII; others are dropped, preset names are file names) or a UI_KEY_*; 1 when it was used */
static int ui_key(ui_t *ui, int c) {
    if (c == UI_KEY_ESC && ui->over != OV_NONE) { ui_open(ui, OV_NONE); return 1; }
    if (ui->over != OV_PRESETS && ui->over != OV_SAVE) return 0;
    size_t n = strlen(ui->typed);
    if (c == UI_KEY_BACKSPACE) { if (n) ui->typed[n - 1] = 0; }
    else if (c == UI_KEY_ENTER) { if (ui->over == OV_SAVE) ui_do_save(ui); else ui_open(ui, OV_NONE); }
    else if (c == UI_KEY_LEFT || c == UI_KEY_RIGHT) { if (ui->over == OV_PRESETS) ui_step_preset(ui, c == UI_KEY_LEFT ? -1 : 1); }
    else if (c >= 32 && c < 127 && n + 1 < 48) { ui->typed[n] = (char)c; ui->typed[n + 1] = 0; ui->scroll = 0; }
    else return 0;
    ui->note[0] = 0;
    ui->dirty = 1;
    return 1;
}
