/* The editor in a real window, as a DAW embeds it, but hidden (the parent is never shown): X11 with a host run loop like Reaper's,
 * or Win32 (natively, or under Wine). Included by vst3_host_test.c. It reads the bundle's desktop.skin to find controls, then
 * clicks, drags and types as a person would, with a fake DAW that passes every edit back through process(). Checked: a list
 * button, a knob's drag and its double click, a button held down, an edit while the host is not running process(), saving a preset
 * and calling it back, the size picked in the settings sheet, and that nothing is left behind once the window has closed. */
#ifdef _WIN32
#include <shlobj.h>
#else
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <poll.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#endif

/* ---- the fake DAW ------------------------------------------------------------------------------------------------------- */
typedef struct {
    const IComponentHandlerVtbl *v;
    int begins, ends, edits, restarts;
    uint32_t id;
    double value;
    changes_t todo;        /* what performEdit asked for: goes into the next process() */
} daw_t;
static tresult fh_q(void *s, const TUID iid, void **o) { (void)s; (void)iid; *o = NULL; return kNoInterface; }
static uint32_t fh_ref(void *s) { (void)s; return 1; }
static tresult fh_begin(void *s, uint32_t id) { daw_t *h = s; h->begins++; h->id = id; return kResultOk; }
static tresult fh_perform(void *s, uint32_t id, double v) { daw_t *h = s; h->edits += h->id == id; h->value = v; changes_set(&h->todo, id, v); return kResultOk; }
static tresult fh_end(void *s, uint32_t id) { daw_t *h = s; h->ends += h->id == id; return kResultOk; }
static tresult fh_restart(void *s, int32_t f) { if (f & 4) ((daw_t *)s)->restarts++; return kResultOk; }
static const IComponentHandlerVtbl fh_vtbl = { fh_q, fh_ref, fh_ref, fh_begin, fh_perform, fh_end, fh_restart };

typedef struct {
    const PlugFrameVtbl *frame;
    const RunLoopVtbl *loop;
    void *fd_handler, *timer;
    int fd, refs, w, h;
    plug_t *pl;
    daw_t *daw;            /* NULL: the host does not call process() */
#ifdef _WIN32
    HWND parent, win;
#else
    Display *dpy;
    Window parent, win;
#endif
} frame_t;
#define FF(ptr, m) ((frame_t *)((char *)(ptr) - offsetof(frame_t, m)))
static tresult ff_query(frame_t *f, const TUID iid, void **o) {
#ifndef _WIN32
    if (!memcmp(iid, iid_IRunLoop, 16)) { *o = &f->loop; f->refs++; return kResultOk; }
#endif
    if (!memcmp(iid, iid_IPlugFrame, 16) || !memcmp(iid, iid_FUnknown, 16)) { *o = &f->frame; f->refs++; return kResultOk; }
    *o = NULL;
    return kNoInterface;
}
static tresult fr_q(void *s, const TUID iid, void **o) { return ff_query(FF(s, frame), iid, o); }
static uint32_t fr_ref(void *s) { return (uint32_t)++FF(s, frame)->refs; }
static uint32_t fr_rel(void *s) { return (uint32_t)--FF(s, frame)->refs; }
static tresult fr_resize(void *s, void *view, ViewRect *r) {
    FF(s, frame)->w = r->right - r->left; FF(s, frame)->h = r->bottom - r->top;
    return VT(PlugViewVtbl, view)->onSize(view, r);
}
static tresult rl_q(void *s, const TUID iid, void **o) { return ff_query(FF(s, loop), iid, o); }
static uint32_t rl_ref(void *s) { return (uint32_t)++FF(s, loop)->refs; }
static uint32_t rl_rel(void *s) { return (uint32_t)--FF(s, loop)->refs; }
static tresult rl_reg_ev(void *s, void *h, int fd) { FF(s, loop)->fd_handler = h; FF(s, loop)->fd = fd; return kResultOk; }
static tresult rl_unreg_ev(void *s, void *h) { if (FF(s, loop)->fd_handler == h) FF(s, loop)->fd_handler = NULL; return kResultOk; }
static tresult rl_reg_tm(void *s, void *h, uint64_t ms) { (void)ms; FF(s, loop)->timer = h; return kResultOk; }
static tresult rl_unreg_tm(void *s, void *h) { if (FF(s, loop)->timer == h) FF(s, loop)->timer = NULL; return kResultOk; }
static const PlugFrameVtbl fr_vtbl = { fr_q, fr_ref, fr_rel, fr_resize };
static const RunLoopVtbl rl_vtbl = { rl_q, rl_ref, rl_rel, rl_reg_ev, rl_unreg_ev, rl_reg_tm, rl_unreg_tm };

static void host_block(frame_t *f) {   /* the DAW's audio callback */
    static float b[4][128];
    if (!f->daw) return;
    run(f->pl, b[0], b[1], b[2], b[3], 128, &f->daw->todo, NULL, NULL);
    f->daw->todo.n = 0;
}
static void pump(frame_t *f, int ms) {   /* the DAW's UI loop */
    for (int t = 0; t < ms; t += 10) {
#ifdef _WIN32
        MSG m;
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); }
        Sleep(10);
#else
        struct pollfd pf = { f->fd, POLLIN, 0 };
        if (f->fd_handler && poll(&pf, 1, 10) > 0) VT(EventHandlerVtbl, f->fd_handler)->onFDIsSet(f->fd_handler, f->fd);
        else if (!f->fd_handler) { struct timespec ts = { 0, 10000000 }; nanosleep(&ts, NULL); }
        if (f->timer) VT(TimerHandlerVtbl, f->timer)->onTimer(f->timer);
#endif
        host_block(f);
    }
}

/* ---- a person's hands: what 0 press, 1 release, 2 move ------------------------------------------------------------------- */
static void mouse(frame_t *f, int what, double x, double y) {
#ifdef _WIN32
    SendMessageA(f->win, what == 0 ? WM_LBUTTONDOWN : what == 1 ? WM_LBUTTONUP : WM_MOUSEMOVE, what == 1 ? 0 : MK_LBUTTON, MAKELPARAM((int)x, (int)y));
#else
    XEvent e;
    memset(&e, 0, sizeof e);
    e.xbutton.type = what == 0 ? ButtonPress : what == 1 ? ButtonRelease : MotionNotify;
    e.xbutton.display = f->dpy; e.xbutton.window = f->win; e.xbutton.root = DefaultRootWindow(f->dpy);
    e.xbutton.x = (int)x; e.xbutton.y = (int)y; e.xbutton.same_screen = True;
    if (what < 2) e.xbutton.button = Button1;
    XSendEvent(f->dpy, f->win, False, what == 0 ? ButtonPressMask : what == 1 ? ButtonReleaseMask : PointerMotionMask, &e);
    XFlush(f->dpy);
#endif
    pump(f, 20);
}
static void click(frame_t *f, double x, double y) { mouse(f, 2, x, y); mouse(f, 0, x, y); mouse(f, 1, x, y); }
static void type_text(frame_t *f, const char *s) {   /* lower-case letters, digits; \r is Enter */
    for (; *s; s++) {
#ifdef _WIN32
        SendMessageA(f->win, WM_CHAR, (WPARAM)(unsigned char)*s, 0);
#else
        XEvent e;
        memset(&e, 0, sizeof e);
        e.xkey.type = KeyPress; e.xkey.display = f->dpy; e.xkey.window = f->win; e.xkey.root = DefaultRootWindow(f->dpy); e.xkey.same_screen = True;
        e.xkey.keycode = XKeysymToKeycode(f->dpy, *s == '\r' ? XK_Return : (KeySym)(unsigned char)*s);
        XSendEvent(f->dpy, f->win, False, KeyPressMask, &e);
        XFlush(f->dpy);
#endif
        pump(f, 20);
    }
}

/* ---- the panel's controls, from desktop.skin ---------------------------------------------------------------------------------- */
typedef struct { double x, y; int p; double want; } spot_t;
typedef struct { int w, h, view, tabs, presets; spot_t radio, knob, held; } panel_t;
static void find_controls(plug_t *pl, const char *so, panel_t *p) {
    char path[1200], line[4096];
    memset(p, 0, sizeof *p);
    p->radio.p = p->knob.p = p->held.p = -1;
    snprintf(path, sizeof path - 40, "%s", so);
    for (char *c = path; *c; c++) if (*c == '\\') *c = '/';
    char *slash = strrchr(path, '/');
    if (slash) *slash = 0; else strcpy(path, ".");
    strcat(path, "/../Resources/skin/desktop.skin");
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        int x, y, w, h, q, id, n;
        char mode[16];
        if (!strncmp(line, "tab\t", 4)) p->tabs++;
        sscanf(line, "size\tw=%d\th=%d\tview=%d", &p->w, &p->h, &p->view);
        sscanf(line, "bar\tpresets=%d", &p->presets);
        if (p->tabs != 1 || strstr(line, "\tif=")) continue;   /* the page it opens on, always shown */
        if (sscanf(line, "hit\tx=%d\ty=%d\tw=%d\th=%d\tparam=%d\tmode=%15[a-z]\tid=%d\tn=%d", &x, &y, &w, &h, &q, mode, &id, &n) != 8) {
            if (sscanf(line, "widget\tx=%d\ty=%d\tw=%d\th=%d\tparam=%d\tmode=%15[a-z]", &x, &y, &w, &h, &q, mode) != 6) continue;
            id = n = 0;
        }
        spot_t s = { x + w / 2.0, y + h / 2.0, q, 0 };
        ParameterInfo pi;
        int found = 0;
        for (int i = 0; i < pl->e->getParameterCount(pl->ctrl) && !found; i++) found = pl->e->getParameterInfo(pl->ctrl, i, &pi) == kResultOk && pi.id == (uint32_t)q;
        if (!found || (pi.flags & kIsReadOnly)) continue;
        double now = pl->e->getParamNormalized(pl->ctrl, (uint32_t)q);
        if (!strcmp(mode, "radio") && n > 1 && fabs(now - (double)id / (n - 1)) > 1e-6 && p->radio.p < 0) { s.want = (double)id / (n - 1); p->radio = s; }
        if ((!strcmp(mode, "drag") || !strcmp(mode, "knob")) && pi.stepCount == 0 && p->knob.p < 0) { s.want = pi.defaultNormalizedValue; p->knob = s; }
        if (!strcmp(mode, "push") && p->held.p < 0) p->held = s;
    }
    if (f) fclose(f);
}

static void preset_file(char *out, size_t n, const char *vendor, const char *plug, const char *name) {
#ifdef _WIN32
    char docs[MAX_PATH];
    SHGetFolderPathA(NULL, CSIDL_PERSONAL, NULL, 0, docs);
    snprintf(out, n, "%s\\VST3 Presets\\%s\\%s\\%s", docs, vendor, plug, name);
#else
    snprintf(out, n, "%s/.vst3/presets/%s/%s/%s", getenv("HOME"), vendor, plug, name);
#endif
}

static void test_window(plug_t *pl, const char *so, const char *vendor, const char *plug) {
    panel_t p;
    frame_t f;
    daw_t daw;
    memset(&f, 0, sizeof f);
    memset(&daw, 0, sizeof daw);
    f.frame = &fr_vtbl; f.loop = &rl_vtbl; f.fd = -1; f.refs = 1; f.pl = pl; f.daw = &daw;
    daw.v = &fh_vtbl;
    changes_init(&daw.todo);
    char was[1100], cfg[1100];
#ifdef _WIN32
    f.parent = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 1600, 1200, NULL, NULL, NULL, NULL);   /* never shown */
    CHECK(f.parent != NULL, "editor window: no parent");
#else
    /* never the user's own presets: HOME is a folder of the test's */
    static char home[] = "/tmp/vst3-host-test-XXXXXX";
    f.dpy = getenv("DISPLAY") ? XOpenDisplay(NULL) : NULL;
    if (!f.dpy) { printf("editor window: not tried (no X display)\n"); return; }
    if (mkdtemp(home)) setenv("HOME", home, 1);
    f.parent = XCreateSimpleWindow(f.dpy, DefaultRootWindow(f.dpy), 0, 0, 1600, 1200, 0, 0, 0);   /* never mapped */
    XFlush(f.dpy);
#endif
    preset_file(was, sizeof was, vendor, plug, "zz host test 7.vstpreset");
    preset_file(cfg, sizeof cfg, vendor, plug, "window.txt");
    remove(was);
    find_controls(pl, so, &p);
    if (!setup(pl, 44100)) CHECK(0, "editor window: setup");
    pl->e->setComponentHandler(pl->ctrl, (IComponentHandler *)&daw);
    void *view = pl->e->createView(pl->ctrl, "editor");
    const PlugViewVtbl *v = VT(PlugViewVtbl, view);
    ViewRect r;
    CHECK(v->setFrame(view, &f.frame) == kResultOk, "editor: setFrame");
    v->getSize(view, &r);
#ifdef _WIN32
    CHECK(v->attached(view, (void *)f.parent, "HWND") == kResultOk, "editor: attached");
    f.win = GetWindow(f.parent, GW_CHILD);
    CHECK(f.win != NULL, "editor: no child window");
    SendMessageA(f.win, WM_PAINT, 0, 0);
#else
    CHECK(v->attached(view, (void *)(uintptr_t)f.parent, "X11EmbedWindowID") == kResultOk, "editor: attached");
    CHECK(f.fd_handler && f.timer, "editor: did not register with the host run loop");
    Window root, par, *kids = NULL;
    unsigned nk = 0;
    pump(&f, 50);
    XQueryTree(f.dpy, f.parent, &root, &par, &kids, &nk);
    CHECK(nk == 1, "editor: %u child windows (want 1)", nk);
    f.win = nk ? kids[0] : 0;
    if (kids) XFree(kids);
#endif
    pump(&f, 200);
    if (!f.win) return;
    double W = r.right, u = W / p.view, s = W / p.w, bar = 40 * u;
#define VAL(q) pl->e->getParamNormalized(pl->ctrl, (uint32_t)(q))
#define NEW() (daw.begins = daw.ends = daw.edits = 0)
    if (p.radio.p >= 0) {
        NEW();
        click(&f, p.radio.x * s, bar + p.radio.y * s);
        CHECK(daw.begins == 1 && daw.edits == 1 && daw.ends == 1 && daw.id == (uint32_t)p.radio.p, "editor: a click on an option gave %d begin / %d perform / %d end on %u (want 1/1/1 on %d)", daw.begins, daw.edits, daw.ends, daw.id, p.radio.p);
        CHECK(fabs(VAL(p.radio.p) - p.radio.want) < 1e-6, "editor: a click on parameter %d's option left it at %g, not %g", p.radio.p, VAL(p.radio.p), p.radio.want);
        printf("editor window: a click set parameter %d to %g\n", p.radio.p, VAL(p.radio.p));
    }
    double moved = -1;
    if (p.knob.p >= 0) {
        double x = p.knob.x * s, y = bar + p.knob.y * s, a = VAL(p.knob.p), up = a < 0.5 ? -1 : 1;
        NEW();
        mouse(&f, 2, x, y); mouse(&f, 0, x, y); mouse(&f, 2, x, y + up * 30 * u); mouse(&f, 2, x, y + up * 55 * u); mouse(&f, 1, x, y + up * 55 * u);
        moved = VAL(p.knob.p);
        CHECK(daw.begins == 1 && daw.ends == 1 && daw.edits >= 2 && daw.id == (uint32_t)p.knob.p, "editor: a drag gave %d begin / %d perform / %d end on %u (want 1/2+/1 on %d)", daw.begins, daw.edits, daw.ends, daw.id, p.knob.p);
        CHECK(fabs(moved - (a - up * 0.25)) < 0.03, "editor: a quarter-range drag moved parameter %d from %g to %g", p.knob.p, a, moved);
        printf("editor window: a drag moved parameter %d from %.3f to %.3f\n", p.knob.p, a, moved);
    }
    if (p.held.p >= 0) {
        NEW();
        mouse(&f, 0, p.held.x * s, bar + p.held.y * s);
        CHECK(daw.value == 1, "editor: pressing button %d sent %g", p.held.p, daw.value);
        mouse(&f, 1, p.held.x * s, bar + p.held.y * s);
        CHECK(daw.begins == 1 && daw.edits == 2 && daw.ends == 1 && daw.value == 0, "editor: a button's press and release gave %d begin / %d perform / %d end", daw.begins, daw.edits, daw.ends);
        printf("editor window: button %d pressed and released\n", p.held.p);
    }
    double name_w = 260 * u < W * 0.3 ? 260 * u : W * 0.3, mid = 20 * u;
    if (p.presets) {   /* save the sound, spoil it, call it back */
        click(&f, (W + name_w) / 2 + 64 * u, mid);
        type_text(&f, "zz host test 7\r");
        FILE *k = fopen(was, "rb");
        CHECK(k != NULL, "editor: Save wrote no %s", was);
        char head[48] = "";
        if (k) { CHECK(fread(head, 48, 1, k) && !memcmp(head, "VST3\1\0\0\0MPC3", 8), "editor: not a .vstpreset"); fclose(k); }
        if (k && p.knob.p >= 0) {
            int restarts = daw.restarts;
            click(&f, p.knob.x * s, bar + p.knob.y * s);
            mouse(&f, 0, p.knob.x * s, bar + p.knob.y * s); mouse(&f, 1, p.knob.x * s, bar + p.knob.y * s);
            CHECK(fabs(VAL(p.knob.p) - p.knob.want) < 0.02, "editor: a double click left parameter %d at %g, not its default %g", p.knob.p, VAL(p.knob.p), p.knob.want);
            click(&f, (W - name_w) / 2 - 17 * u, mid);      /* previous, then next: back on the one saved */
            click(&f, (W + name_w) / 2 + 17 * u, mid);
            pump(&f, 60);
            CHECK(fabs(VAL(p.knob.p) - moved) < 0.02, "editor: the preset brought parameter %d back to %g, not %g", p.knob.p, VAL(p.knob.p), moved);
            CHECK(daw.restarts > restarts, "editor: the host was not told a preset changed the values");
            printf("editor window: a preset saved and called back (parameter %d: %.3f)\n", p.knob.p, VAL(p.knob.p));
        }
    }
    if (p.knob.p >= 0) {   /* a host that stops calling process() when idle: the panel still answers */
        f.daw = NULL;
        pump(&f, 400);
        double x = p.knob.x * s, y = bar + p.knob.y * s, a = VAL(p.knob.p), up = a < 0.5 ? -1 : 1;
        mouse(&f, 0, x, y); mouse(&f, 2, x, y + up * 55 * u); mouse(&f, 1, x, y + up * 55 * u);
        CHECK(fabs(VAL(p.knob.p) - a) > 0.1, "editor: with the host idle, a drag left parameter %d at %g", p.knob.p, a);
        f.daw = &daw;
        pump(&f, 60);
        CHECK(fabs(VAL(p.knob.p) - a) > 0.1, "editor: parameter %d went back once the host ran again", p.knob.p);
    }
    click(&f, W - 26 * u, mid);      /* the settings sheet; its last row is the window size, 150 % the fourth of five */
    int rows = 0;
    {   /* the sheet's height, as panel_ui.h ui_settings_rect has it */
        char path[1200], line[4096];
        snprintf(path, sizeof path - 40, "%s", so);
        for (char *c = path; *c; c++) if (*c == '\\') *c = '/';
        *strrchr(path, '/') = 0;
        strcat(path, "/../Resources/skin/desktop.skin");
        FILE *k = fopen(path, "r");
        while (k && fgets(line, sizeof line, k)) rows += !strncmp(line, "setting\t", 8) ? 32 : !strncmp(line, "heading\t", 8) ? 26 : 0;
        if (k) fclose(k);
    }
    double H = r.bottom / u, high = rows + 82 < H - 48 ? rows + 82 : H - 48;
    click(&f, W - (8 + 14 + 48 + 23) * u, (40 + high - 26) * u);
    CHECK(f.w == p.view * 3 / 2, "editor: 150 %% asked the host for %d wide, not %d", f.w, p.view * 3 / 2);
    v->getSize(view, &r);
    CHECK(r.right == f.w && r.bottom == f.h, "editor: its size is %dx%d after the host made it %dx%d", r.right, r.bottom, f.w, f.h);
    printf("editor window: resized to %dx%d\n", r.right, r.bottom);
    pump(&f, 60);
    remove(was);
    remove(cfg);
    CHECK(v->removed(view) == kResultOk, "editor: removed");
    CHECK(!f.fd_handler && !f.timer, "editor: still registered with the run loop after removed()");
    CHECK(v->release(view) == 0, "editor: view still referenced after release");
    CHECK(f.refs == 1, "editor: the host's frame is still referenced (%d)", f.refs);
    pl->e->setComponentHandler(pl->ctrl, NULL);
    teardown(pl);
#ifdef _WIN32
    CHECK(!GetWindow(f.parent, GW_CHILD), "editor: its window outlived removed()");
    DestroyWindow(f.parent);
#else
    XQueryTree(f.dpy, f.parent, &root, &par, &kids, &nk);
    CHECK(nk == 0, "editor: its window outlived removed()");
    if (kids) XFree(kids);
    XDestroyWindow(f.dpy, f.parent);
    XCloseDisplay(f.dpy);
#endif
}
