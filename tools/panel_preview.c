/* panel_preview.c: draw a desktop panel (tools/desktop_panel.py build) to a PNG at the parameters' defaults, with the code the
 * plugin window uses (wrapper/panel_ui.h) and no plugin: seconds to see a change of desktop.json. `tools/desktop_panel.py preview` builds and runs it.
 *   panel_preview <skin folder> <out.png> [--zoom 100] [--page 0] [--show presets|settings|save|menu:<param key>] [--set key=0..1]
 * Built with -I<port>/build (params.h). Values and texts come from params.h only, so a readout the engine writes shows a dash. */
#include "params.h"
#include "panel_ui.h"
#include "panel_png.h"

static double val[NPARAMS];
static double pv_get(void *c, int p) { (void)c; return val[p]; }
static void pv_set(void *c, int p, double v, int ph) { (void)c; (void)ph; val[p] = v; }
static int pv_options(void *c, int p) { (void)c; return PARAMS[p].nopts; }
static const char *pv_option(void *c, int p, int i) { (void)c; return PARAMS[p].opts[i]; }
static int pv_steps(void *c, int p) { (void)c; return PARAMS[p].int_display ? (int)lroundf(PARAMS[p].max - PARAMS[p].min) : 0; }
static int pv_held(void *c, int p) { (void)c; return PARAMS[p].momentary || PARAMS[p].step_target >= 0; }
static double pv_def(void *c, int p) { (void)c; return PARAMS[p].def; }
static void pv_name(void *c, int p, char *b, int n) { (void)c; snprintf(b, (size_t)n, "%s", PARAMS[p].name); }
static void pv_text(void *c, int p, double v, char *b, int n) {
    const param_t *q = &PARAMS[p];
    double x = q->min + (q->max - q->min) * v;
    (void)c;
    if (q->nopts) snprintf(b, (size_t)n, "%s", q->opts[(int)lround(v * (q->nopts - 1))]);
    else if (q->string_display) snprintf(b, (size_t)n, "-");
    else snprintf(b, (size_t)n, "%.*f%s%s", q->int_display || q->max - q->min > 20 ? 0 : q->max - q->min > 2 ? 1 : 2, x, q->unit[0] ? " " : "", q->unit);
}
#ifdef NPRESETS
static int pv_presets(void *c, int *f) { (void)c; return *f = NPRESETS; }
static void pv_pname(void *c, int i, char *b, int n) { (void)c; snprintf(b, (size_t)n, "%s", PRESETS[i].name); }
#else
static int pv_presets(void *c, int *f) { (void)c; *f = 0; return 0; }
static void pv_pname(void *c, int i, char *b, int n) { (void)c; (void)i; snprintf(b, (size_t)n, "-"); }
#endif
static int pv_pnow(void *c) { (void)c; return -1; }

int main(int argc, char **argv) {
    int zoom = 100, page = 0, w, h;
    const char *show = "";
    if (argc < 3) { fprintf(stderr, "panel_preview <skin folder> <out.png> [--zoom N] [--page N] [--show ...] [--set key=v]\n"); return 2; }
    for (int i = 0; i < NPARAMS; i++) val[i] = PARAMS[i].def;
    for (int i = 3; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--zoom")) zoom = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--page")) page = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--show")) show = argv[i + 1];
        else if (!strcmp(argv[i], "--set")) for (int p = 0; p < NPARAMS; p++) {
            size_t k = strlen(PARAMS[p].key);
            if (!strncmp(argv[i + 1], PARAMS[p].key, k) && argv[i + 1][k] == '=') val[p] = atof(argv[i + 1] + k + 1);
        }
    }
    ui_host_t host = { .nparams = NPARAMS, .get = pv_get, .set = pv_set, .text = pv_text, .name = pv_name, .options = pv_options, .option = pv_option,
                       .steps = pv_steps, .held = pv_held, .def = pv_def, .presets = pv_presets, .preset_name = pv_pname, .preset_now = pv_pnow };
    ui_t *ui = ui_new(argv[1], &host, PLUG_NAME);
    if (!ui || page < 0 || page >= ui->ntabs) { fprintf(stderr, "no such panel or page: %s\n", argv[1]); return 1; }
    ui->tab = page;
    ui_size(ui, zoom, &w, &h);
    ui_fit(ui, w, h);
    ui->mx = ui->my = -1;
    if (!strcmp(show, "presets")) ui_open(ui, OV_PRESETS);
    else if (!strcmp(show, "settings")) ui_open(ui, OV_SETTINGS);
    else if (!strcmp(show, "save")) { ui_open(ui, OV_SAVE); strcpy(ui->typed, "My sound"); }
    else if (!strncmp(show, "menu:", 5)) for (int i = 0; i < ui->nitems; i++) {
        const ui_item_t *it = &ui->items[i];
        if ((it->kind != UI_HIT && it->kind != UI_WIDGET) || it->param < 0 || strcmp(PARAMS[it->param].key, show + 5)) continue;
        int bx, by, bw, bh;
        ui_item_box(ui, it, &bx, &by, &bw, &bh);
        ui_menu_for(ui, it->param, bx, by + bh, bw, 0);
        break;
    }
    uint32_t *px = malloc(4 * (size_t)w * (size_t)h);
    if (!px) return 1;
    ui_draw(ui, px, w, h);
    int ok = write_png(argv[2], px, w, h);
    printf("%s: %d x %d\n", argv[2], w, h);
    free(px);
    ui_free(ui);
    return !ok;
}
