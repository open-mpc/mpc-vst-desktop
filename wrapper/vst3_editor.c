/* vst3_editor.c: the desktop VST3 editor window. Included at the end of vst3_wrap.c when tools/build_vst3.sh builds with
 * -DVST3_EDITOR (it shares that file's statics). What is in the window, and what the mouse does there, is panel_ui.h; this file
 * is the window itself (X11, or Win32), the IPlugView around it, and what the panel asks the plugin: values, texts, presets.
 *
 * The panel comes from tools/desktop_panel.py: <bundle>/Contents/Resources/skin/desktop.skin, its images and fonts.
 *
 * Threads: on Linux, X11 events and the redraw timer come through the host's IRunLoop (the VST3 rule there), on the host's UI
 * thread; on Windows, through the window's own messages, on the same thread. Edits go to the host with performEdit like any
 * controller's. Without an IRunLoop a thread of our own runs both, and edits go through a queue process() drains instead
 * (performEdit is for the UI thread only). While the host is not running process() at all (some stop when idle), edits also go
 * straight to the engine, so the panel still answers. Values are read at most 30 times a second, and the window is redrawn only
 * when what it shows has changed.
 *
 * mpc_vst3_snapshot() renders a page to a PNG without any window (tools/vst3_host_test.c --shots). */
#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#define PLATFORM_TYPE "HWND"
#else
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <poll.h>
#include <unistd.h>
#define PLATFORM_TYPE "X11EmbedWindowID"
#endif
#include <time.h>
#include "plugin_dir.h"
#include "panel_ui.h"
#include "panel_png.h"
#include "vst3_presets.h"

#if defined(NPRESETS)
#define NFACTORY NPRESETS
#elif defined(PROG_PARAM)
#define NFACTORY NPROGRAMS
#else
#define NFACTORY 0
#endif

typedef struct {
    const PlugViewVtbl *vt;
#ifndef _WIN32
    const EventHandlerVtbl *ev;
    const TimerHandlerVtbl *tm;
#endif
    uint32_t refs;
    v3_t *w;
    ui_t *ui;
    void *frame;
    pthread_mutex_t lock;  /* the window and its size: our own thread's tick() against the host's onSize() */
    int width, height;     /* window pixels */
    uint32_t *px;          /* the window's image, width x height */
    size_t pxn;
    uint64_t last_hash;
    int on_ui_thread;      /* events come on the host's UI thread: edits may go to the host */
    int focused, in_draw;
    unsigned blocks;       /* w->blocks and when it last moved: is the host running us? */
    int64_t blocks_ms, click_ms;
    int click_x, click_y;
    upreset_t *user;       /* the presets, read when the window or the browser opens */
    int nuser;
    char (*factory)[PRESET_NAME];
#ifdef _WIN32
    HWND win;
#else
    void *loop;            /* IRunLoop, or NULL: our own thread */
    pthread_t thread;
    volatile int stop;
    int thread_on;
    Display *dpy;
    Window win, focus_was;
    int focus_revert;
    GC gc;
    XImage *im;
#endif
} view_t;

#define VIEW(ptr, member) ((view_t *)((char *)(ptr) - offsetof(view_t, member)))

static int64_t now_ms(void) {
#ifdef _WIN32
    return (int64_t)GetTickCount64();
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
#endif
}

/* ---- what the panel asks (ui_host_t; panel_ui.h) ----------------------------------------------------------------------- */
static double ed_get(void *c, int p) { v3_t *w = ((view_t *)c)->w; return popup_is(p) ? w->open[p] : clamp01(get_norm(w, p)); }
static void ed_text(void *c, int p, double v, char *buf, int len) {
    buf[0] = 0;
    if (popup_is(p)) return;
    value_text(((view_t *)c)->w, (uint32_t)p, v, buf, (size_t)len);
    const char *u = PARAMS[p].unit;
    size_t n = strlen(buf);
    char *end;
    if (u[0] && !PARAMS[p].nopts && !PARAMS[p].string_display && !PARAMS[p].dynamic_display && (strtod(buf, &end), end != buf && !*end))
        snprintf(buf + n, (size_t)len - n, "%s%s", strlen(u) > 1 ? " " : "", u);
}
static void ed_name(void *c, int p, char *buf, int len) {
    char k[96];
    if (PARAMS[p].dynamic_name && (snprintf(k, sizeof k, "%s_name", PARAMS[p].key), eng_get(((view_t *)c)->w, k, buf, len) > 0)) return;
    snprintf(buf, (size_t)len, "%s", PARAMS[p].name);
}
static int ed_options(void *c, int p) { (void)c; return PARAMS[p].nopts; }
static const char *ed_option(void *c, int p, int i) { (void)c; return i >= 0 && i < PARAMS[p].nopts ? PARAMS[p].opts[i] : ""; }
static int ed_held(void *c, int p) { (void)c; return PARAMS[p].momentary || PARAMS[p].step_target >= 0; }
static int ed_steps(void *c, int p) { (void)c; return PARAMS[p].string_display || popup_is(p) ? 1 : step_count(&PARAMS[p]); }
static double ed_def(void *c, int p) { (void)c; return clamp01(PARAMS[p].def); }

/* An edit from the window. Parameters the host automates go through the host (performEdit, then process()); readouts and list
 * tiles, which the host can't set, go through the queue process() drains, as does everything off the UI thread. */
static void ed_set(void *c, int p, double val, int phase) {
    view_t *v = c;
    v3_t *w = v->w;
    IComponentHandler *h = w->handler;
    if (popup_is(p)) {   /* a drawn list the plan kept: only the window knows whether it is open */
        for (int j = 0; j < NPARAMS; j++) if (popup_is(j) && j != p) w->open[j] = 0;
        if (phase == UI_CLICK || phase == UI_BEGIN) w->open[p] = val > 0.5;
        return;
    }
    if (phase == UI_CLICK) for (int j = 0; j < NPARAMS; j++) if (PARAMS[j].popup_of == p) w->open[j] = 0;
    int held = ed_held(c, p);   /* process() keeps their state itself: it acts on the change from 0 to 1 */
    if (h && v->on_ui_thread && is_param((uint32_t)p) && !PARAMS[p].string_display) {
        if (phase == UI_BEGIN || phase == UI_CLICK) h->v->beginEdit(h, (uint32_t)p);
        if (phase != UI_BEGIN || held) h->v->performEdit(h, (uint32_t)p, val);
        if (phase == UI_END || phase == UI_CLICK) h->v->endEdit(h, (uint32_t)p);
        if (phase == UI_BEGIN && !held) return;
    } else {
        if (phase == UI_BEGIN && !held) return;
        unsigned head = __atomic_load_n(&w->uiq_head, __ATOMIC_RELAXED);
        if (head - __atomic_load_n(&w->uiq_tail, __ATOMIC_ACQUIRE) < UIQ) {
            w->uiq[head % UIQ].p = p;
            w->uiq[head % UIQ].v = val;
            __atomic_store_n(&w->uiq_head, head + 1, __ATOMIC_RELEASE);
        }
    }
    if (now_ms() - v->blocks_ms > 300) { apply_param(w, p, val); w->changed[p] = 1; }   /* the host is not running us */
    else if (!held) w->hostval[p] = val;
}

/* presets */
static void ed_scan(void *c) {
    view_t *v = c;
    pr_free(v->user, v->nuser);
    v->nuser = pr_scan(&v->user);
#if NFACTORY > 0
    if (!v->factory && !(v->factory = calloc(NFACTORY, sizeof *v->factory))) return;
    for (int i = 0; i < NFACTORY; i++) {
#ifdef NPRESETS
        snprintf(v->factory[i], PRESET_NAME, "%s", PRESETS[i].name);
#else
        const param_t *p = &PARAMS[PROG_PARAM];
        char k[96], b[96];
        int n = (int)lroundf(p->min) + i;
        snprintf(k, sizeof k, "%s:%d", p->key, n);   /* the engine names it without loading it (engine.h) */
        if (p->nopts > 1) snprintf(v->factory[i], PRESET_NAME, "%s", i < p->nopts ? p->opts[i] : "");
        else if (eng_get(v->w, k, b, sizeof b) > 0) snprintf(v->factory[i], PRESET_NAME, "%.*s", PRESET_NAME - 1, b);
        else snprintf(v->factory[i], PRESET_NAME, "%.30s %d", p->name, n);
#endif
    }
#endif
}
static int ed_presets(void *c, int *factory) { view_t *v = c; *factory = v->factory ? NFACTORY : 0; return *factory + v->nuser; }
static void ed_preset_name(void *c, int i, char *buf, int len) {
    view_t *v = c;
    int f, n = ed_presets(c, &f);
    snprintf(buf, (size_t)len, "%s", i < 0 || i >= n ? "" : i < f ? v->factory[i] : v->user[i - f].name);
}
static int ed_preset_now(void *c) {
    view_t *v = c;
    int f;
    ed_presets(c, &f);
    if (v->w->preset[0]) {
        for (int i = 0; i < v->nuser; i++) if (!strcmp(v->user[i].name, v->w->preset)) return f + i;
        return -1;
    }
#if defined(NPRESETS)
    return v->w->prog;
#elif defined(PROG_PARAM)
    return (int)lround(clamp01(get_norm(v->w, PROG_PARAM)) * (NPROGRAMS > 1 ? NPROGRAMS - 1 : 1));
#else
    return -1;
#endif
}
static void ed_all_changed(view_t *v) {   /* a preset moved everything: the host reads the values again */
    v3_t *w = v->w;
    for (int i = 0; i < NPARAMS; i++) {
        if (!is_param((uint32_t)i) || ed_held(v, i)) continue;
        w->hostval[i] = clamp01(get_norm(w, i));
        w->changed[i] = 1;
    }
    if (w->handler && v->on_ui_thread) w->handler->v->restartComponent(w->handler, 4);   /* kParamValuesChanged */
}
static void ed_preset_load(void *c, int i) {
    view_t *v = c;
    int f, n = ed_presets(c, &f);
    if (i < 0 || i >= n) return;
    if (i >= f) { if (pr_load(v->w, &v->user[i - f])) ed_all_changed(v); return; }
    v->w->preset[0] = 0;
#if defined(NPRESETS)
    set_program(v->w, i);
    if (v->w->handler && v->on_ui_thread) {   /* process() sees the program it already has */
        IComponentHandler *h = v->w->handler;
        h->v->beginEdit(h, PROG_ID);
        h->v->performEdit(h, PROG_ID, NPRESETS > 1 ? (double)i / (NPRESETS - 1) : 0);
        h->v->endEdit(h, PROG_ID);
    }
    ed_all_changed(v);
#elif defined(PROG_PARAM)
    ed_set(c, PROG_PARAM, NPROGRAMS > 1 ? (double)i / (NPROGRAMS - 1) : 0, UI_CLICK);
#endif
}
static int ed_preset_save(void *c, const char *name) { int ok = pr_save(((view_t *)c)->w, name); if (ok) ed_scan(c); return ok; }
static void ed_preset_delete(void *c, int i) {
    view_t *v = c;
    int f, n = ed_presets(c, &f);
    if (i < f || i >= n) return;
    pr_delete(&v->user[i - f]);
    if (!strcmp(v->w->preset, v->user[i - f].name)) v->w->preset[0] = 0;
    ed_scan(c);
}

static void win_resize(view_t *v);
static void win_focus(view_t *v, int on);
static void ed_zoom(void *c, int percent) {
    view_t *v = c;
    int w, h;
    ui_size(v->ui, percent, &w, &h);
    pr_zoom(percent);
    if (v->frame && v->on_ui_thread) {
        ViewRect r = { 0, 0, w, h };
        (*(const PlugFrameVtbl **)v->frame)->resizeView(v->frame, &v->vt, &r);   /* the host calls onSize() back */
    }
}
static void ed_focus(void *c, int on) { win_focus(c, on); }

/* ---- drawing, whatever the window system ---------------------------------------------------------------------------------- */
static int view_image(view_t *v) {   /* v->px holds width x height */
    size_t n = (size_t)v->width * (size_t)v->height;
    if (n > v->pxn) {
        uint32_t *q = realloc(v->px, n * 4);
        if (!q) return 0;
        v->px = q; v->pxn = n;
    }
    return n > 0;
}
static int view_draw(view_t *v) { if (!view_image(v)) return 0; ui_draw(v->ui, v->px, v->width, v->height); return 1; }
static int view_stale(view_t *v) {   /* once a tick: reads every value on the page */
    unsigned b = __atomic_load_n(&v->w->blocks, __ATOMIC_RELAXED);
    if (b != v->blocks) { v->blocks = b; v->blocks_ms = now_ms(); }
    uint64_t h = ui_hash(v->ui);
    int s = v->ui->dirty || h != v->last_hash;
    v->last_hash = h;
    return s;
}
static int view_clicks(view_t *v, int x, int y) {   /* 2: this press ends a double click */
    int64_t t = now_ms();
    int two = t - v->click_ms < 350 && abs(x - v->click_x) < 5 && abs(y - v->click_y) < 5;
    v->click_ms = two ? 0 : t; v->click_x = x; v->click_y = y;
    return two ? 2 : 1;
}

static uint32_t view_unref(view_t *v);

#ifdef _WIN32
/* ---- Win32 ---------------------------------------------------------------------------------------------------------------------- */
static HMODULE win_module(void) {
    HMODULE m = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&win_module, &m);
    return m;
}
static void win_focus(view_t *v, int on) { if (v->win) SetFocus(on ? v->win : GetParent(v->win)); }
static void win_resize(view_t *v) { if (v->win) SetWindowPos(v->win, NULL, 0, 0, v->width, v->height, SWP_NOZORDER | SWP_NOMOVE | SWP_NOACTIVATE); }

static LRESULT CALLBACK win_proc(HWND win, UINT msg, WPARAM wp, LPARAM lp) {
    view_t *v = (view_t *)GetWindowLongPtrA(win, GWLP_USERDATA);
    int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp), fine = GetKeyState(VK_SHIFT) < 0;
    if (!v) return DefWindowProcA(win, msg, wp, lp);
    __atomic_add_fetch(&v->refs, 1, __ATOMIC_ACQ_REL);   /* the host may close the view from inside an edit */
    LRESULT r = 0;
    switch (msg) {
    case WM_TIMER: if (view_stale(v)) InvalidateRect(win, NULL, FALSE); break;
    case WM_ERASEBKGND: r = 1; break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(win, &ps);
        BITMAPINFO bi;
        memset(&bi, 0, sizeof bi);
        if (view_draw(v)) {
            bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = v->width; bi.bmiHeader.biHeight = -v->height;
            bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
            SetDIBitsToDevice(dc, 0, 0, (DWORD)v->width, (DWORD)v->height, 0, 0, 0, (UINT)v->height, v->px, &bi, DIB_RGB_COLORS);
        }
        EndPaint(win, &ps);
        break;
    }
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: SetCapture(win); ui_press(v->ui, x, y, 1, view_clicks(v, x, y)); break;
    case WM_LBUTTONUP: ui_release(v->ui); if (GetCapture() == win) ReleaseCapture(); break;
    case WM_CAPTURECHANGED: ui_release(v->ui); break;
    case WM_RBUTTONDOWN: ui_press(v->ui, x, y, 3, 1); break;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, win, 0 };
        TrackMouseEvent(&t);
        ui_move(v->ui, x, y, fine);
        break;
    }
    case WM_MOUSELEAVE: if (v->ui->drag < 0) ui_move(v->ui, -1, -1, 0); break;
    case WM_MOUSEWHEEL: {
        POINT p = { x, y };
        ScreenToClient(win, &p);
        ui_wheel(v->ui, p.x, p.y, GET_WHEEL_DELTA_WPARAM(wp) / (double)WHEEL_DELTA, fine);
        break;
    }
    case WM_SETFOCUS: v->focused = 1; break;
    case WM_KILLFOCUS: v->focused = 0; break;
    case WM_GETDLGCODE: r = v->ui->over != OV_NONE ? DLGC_WANTALLKEYS | DLGC_WANTCHARS : 0; break;
    case WM_KEYDOWN:
        if ((wp == VK_LEFT || wp == VK_RIGHT) && ui_key(v->ui, wp == VK_LEFT ? UI_KEY_LEFT : UI_KEY_RIGHT)) break;
        r = DefWindowProcA(win, msg, wp, lp);
        break;
    case WM_CHAR: if (!ui_key(v->ui, (int)wp)) r = DefWindowProcA(win, msg, wp, lp); break;
    default: r = DefWindowProcA(win, msg, wp, lp);
    }
    if (v->ui->dirty && v->win) InvalidateRect(win, NULL, FALSE);
    view_unref(v);
    return r;
}

static int win_open(view_t *v, void *parent) {
    char cls[64];
    WNDCLASSA wc;
    snprintf(cls, sizeof cls, "MpcPanel%p", (void *)&win_module);   /* one class per plugin DLL */
    memset(&wc, 0, sizeof wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = win_proc;
    wc.hInstance = win_module();
    wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
    wc.lpszClassName = cls;
    RegisterClassA(&wc);   /* already there from another instance: fine */
    v->on_ui_thread = 1;
    v->win = CreateWindowExA(0, cls, "", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0, v->width, v->height, (HWND)parent, NULL, wc.hInstance, NULL);
    if (!v->win) return 0;
    SetWindowLongPtrA(v->win, GWLP_USERDATA, (LONG_PTR)v);
    SetTimer(v->win, 1, 33, NULL);
    return 1;
}
static void win_close(view_t *v) {
    HWND win = v->win;
    if (!win) return;
    v->win = NULL;
    KillTimer(win, 1);
    SetWindowLongPtrA(win, GWLP_USERDATA, 0);
    DestroyWindow(win);
}
static int win_zoom(void) {   /* the display's scale, when the host lets us see it */
    HDC dc = GetDC(NULL);
    int d = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(NULL, dc);
    return d < 96 ? 100 : d > 192 ? 200 : d * 100 / 96;
}
#else
/* ---- X11 ------------------------------------------------------------------------------------------------------------------------ */
static void win_focus(view_t *v, int on) {
    XWindowAttributes a;
    if (!v->dpy || (!on && !v->focus_was)) return;
    if (on) {
        if (!XGetWindowAttributes(v->dpy, v->win, &a) || a.map_state != IsViewable) return;   /* else an X error */
        XGetInputFocus(v->dpy, &v->focus_was, &v->focus_revert);
        XSetInputFocus(v->dpy, v->win, RevertToParent, CurrentTime);
    } else {   /* back to the window that had it, if it is still there: the pointer root is always valid */
        Window was = v->focus_was;
        v->focus_was = 0;
        if (v->focused) XSetInputFocus(v->dpy, was == PointerRoot ? was : PointerRoot, RevertToPointerRoot, CurrentTime);
    }
    XFlush(v->dpy);
}
static void win_resize(view_t *v) { if (v->dpy) { XResizeWindow(v->dpy, v->win, (unsigned)v->width, (unsigned)v->height); XFlush(v->dpy); } }

static void win_paint(view_t *v) {
    if (!view_draw(v)) return;
    if (v->im->width != v->width || v->im->height != v->height) { v->im->width = v->width; v->im->height = v->height; v->im->bytes_per_line = 4 * v->width; }
    v->im->data = (char *)v->px;
    XPutImage(v->dpy, v->win, v->gc, v->im, 0, 0, 0, 0, (unsigned)v->width, (unsigned)v->height);
    v->im->data = NULL;
    XFlush(v->dpy);
}

static void win_events(view_t *v) {
    while (v->dpy && XPending(v->dpy)) {
        XEvent e;
        XNextEvent(v->dpy, &e);
        switch (e.type) {
        case Expose: if (!e.xexpose.count) v->ui->dirty = 1; break;
        case ConfigureNotify:
            if (e.xconfigure.width != v->width || e.xconfigure.height != v->height) {
                v->width = e.xconfigure.width; v->height = e.xconfigure.height;
                ui_fit(v->ui, v->width, v->height);
                v->ui->dirty = 1;
            }
            break;
        case ButtonPress: {
            int b = (int)e.xbutton.button, x = e.xbutton.x, y = e.xbutton.y;
            if (b == 1 || b == 3) ui_press(v->ui, x, y, b, b == 1 ? view_clicks(v, x, y) : 1);
            else if (b == 4 || b == 5) ui_wheel(v->ui, x, y, b == 4 ? 1 : -1, (e.xbutton.state & ShiftMask) != 0);
            break;
        }
        case ButtonRelease: if (e.xbutton.button == 1) ui_release(v->ui); break;
        case MotionNotify: ui_move(v->ui, e.xmotion.x, e.xmotion.y, (e.xmotion.state & ShiftMask) != 0); break;
        case LeaveNotify: if (v->ui->drag < 0 && e.xcrossing.mode == NotifyNormal) ui_move(v->ui, -1, -1, 0); break;
        case FocusIn: v->focused = 1; break;
        case FocusOut: v->focused = 0; break;
        case KeyPress: {
            char b[16];
            KeySym k;
            int n = XLookupString(&e.xkey, b, sizeof b, &k, NULL);
            if (k == XK_Left || k == XK_Right) ui_key(v->ui, k == XK_Left ? UI_KEY_LEFT : UI_KEY_RIGHT);
            else if (n == 1) ui_key(v->ui, (unsigned char)b[0]);
            break;
        }
        default: break;
        }
    }
}

static void tick(view_t *v) {
    __atomic_add_fetch(&v->refs, 1, __ATOMIC_ACQ_REL);   /* the host may close the view from inside an edit */
    pthread_mutex_lock(&v->lock);
    win_events(v);
    if (v->dpy && view_stale(v)) win_paint(v);
    pthread_mutex_unlock(&v->lock);
    view_unref(v);
}

static void *own_loop(void *arg) {   /* no host run loop: events and the redraw timer on this thread */
    view_t *v = arg;
    struct pollfd pf = { ConnectionNumber(v->dpy), POLLIN, 0 };
    while (!v->stop) { poll(&pf, 1, 33); tick(v); }
    return NULL;
}

static int win_open(view_t *v, void *parent) {
    /* Our connection is only ever used under v->lock, so it needs no Xlib locking of its own. XInitThreads() is for Xlib's
     * shared state; libX11 1.8 and later call it when it loads, which makes this a no-op there. */
    XWindowAttributes a;
    XInitThreads();
    v->dpy = XOpenDisplay(NULL);
    if (!v->dpy) return 0;
    v->win = XCreateSimpleWindow(v->dpy, (Window)(uintptr_t)parent, 0, 0, (unsigned)v->width, (unsigned)v->height, 0, 0, 0);   /* the parent's visual */
    XSelectInput(v->dpy, v->win, ExposureMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | LeaveWindowMask | StructureNotifyMask | KeyPressMask | FocusChangeMask);
    if (XGetWindowAttributes(v->dpy, v->win, &a) && a.depth >= 24) v->im = XCreateImage(v->dpy, a.visual, (unsigned)a.depth, ZPixmap, 0, NULL, (unsigned)v->width, (unsigned)v->height, 32, 0);
    if (!v->im || v->im->bits_per_pixel != 32) {
        if (v->im) XDestroyImage(v->im);
        v->im = NULL;
        XCloseDisplay(v->dpy);
        v->dpy = NULL;
        return 0;
    }
    int one = 1;
    v->im->byte_order = *(char *)&one ? LSBFirst : MSBFirst;
    v->gc = XCreateGC(v->dpy, v->win, 0, NULL);
    XMapWindow(v->dpy, v->win);
    XFlush(v->dpy);
    FUnknown *fr = v->frame;
    void *loop = NULL;
    if (fr && fr->v->queryInterface(fr, iid_IRunLoop, &loop) == kResultOk && loop) {
        v->loop = loop;
        v->on_ui_thread = 1;
        const RunLoopVtbl *rl = *(const RunLoopVtbl **)loop;
        rl->registerEventHandler(loop, &v->ev, ConnectionNumber(v->dpy));
        rl->registerTimer(loop, &v->tm, 33);
    } else {
        v->stop = 0;
        v->on_ui_thread = 0;
        if (pthread_create(&v->thread, NULL, own_loop, v)) v->stop = 1;
        else v->thread_on = 1;
    }
    return 1;
}
static void win_close(view_t *v) {
    if (v->loop) {
        const RunLoopVtbl *rl = *(const RunLoopVtbl **)v->loop;
        rl->unregisterTimer(v->loop, &v->tm);
        rl->unregisterEventHandler(v->loop, &v->ev);
        ((FUnknown *)v->loop)->v->release(v->loop);
        v->loop = NULL;
    }
    if (v->thread_on) { v->stop = 1; pthread_join(v->thread, NULL); v->thread_on = 0; }
    if (v->im) { v->im->data = NULL; XDestroyImage(v->im); v->im = NULL; }
    if (v->dpy) {
        XFreeGC(v->dpy, v->gc);
        XDestroyWindow(v->dpy, v->win);
        XCloseDisplay(v->dpy);
        v->dpy = NULL;
    }
}
static int win_zoom(void) { return 100; }
#endif

/* ---- COM plumbing ---------------------------------------------------------------------------------------------------- */
static void view_detach(view_t *v) {
    if (v->ui->over != OV_NONE) ui_open(v->ui, OV_NONE);
    ui_release(v->ui);
    win_close(v);
    for (int j = 0; j < NPARAMS; j++) v->w->open[j] = 0;
    v->focused = 0;
}
static uint32_t view_unref(view_t *v) {
    uint32_t r = __atomic_sub_fetch(&v->refs, 1, __ATOMIC_ACQ_REL);
    if (!r) {
        view_detach(v);
        ui_free(v->ui);
        pr_free(v->user, v->nuser);
        free(v->factory);
        free(v->px);
        release(v->w);
        pthread_mutex_destroy(&v->lock);
        free(v);
    }
    return r;
}
static tresult view_query(view_t *v, const TUID iid, void **obj) {
    void *p = NULL;
    if (iid_eq(iid, iid_FUnknown) || iid_eq(iid, iid_IPlugView)) p = &v->vt;
#ifndef _WIN32
    else if (iid_eq(iid, iid_IEventHandler)) p = &v->ev;
    else if (iid_eq(iid, iid_ITimerHandler)) p = &v->tm;
#endif
    if (!p) { *obj = NULL; return kNoInterface; }
    __atomic_add_fetch(&v->refs, 1, __ATOMIC_ACQ_REL);
    *obj = p;
    return kResultOk;
}
#define VIEW_UNKNOWN(pre, member) \
    static tresult pre##_q(void *s, const TUID iid, void **o) { return view_query(VIEW(s, member), iid, o); } \
    static uint32_t pre##_ref(void *s) { return __atomic_add_fetch(&VIEW(s, member)->refs, 1, __ATOMIC_ACQ_REL); } \
    static uint32_t pre##_rel(void *s) { return view_unref(VIEW(s, member)); }
VIEW_UNKNOWN(pv, vt)
#ifndef _WIN32
VIEW_UNKNOWN(pe, ev)
VIEW_UNKNOWN(pt, tm)
static void ev_fd(void *s, int fd) { (void)fd; tick(VIEW(s, ev)); }
static void tm_timer(void *s) { tick(VIEW(s, tm)); }
static const EventHandlerVtbl ev_vtbl = { pe_q, pe_ref, pe_rel, ev_fd };
static const TimerHandlerVtbl tm_vtbl = { pt_q, pt_ref, pt_rel, tm_timer };
#endif

static tresult pv_platform(void *s, const char *type) { (void)s; return type && !strcmp(type, PLATFORM_TYPE) ? kResultOk : kResultFalse; }
static tresult pv_attached(void *s, void *parent, const char *type) {
    view_t *v = VIEW(s, vt);
    if (pv_platform(s, type) != kResultOk || v->win) return kResultFalse;
    v->ui->dirty = 1;
    v->blocks = v->w->blocks;
    v->blocks_ms = now_ms();
    if (!win_open(v, parent)) { v->win = 0; return kResultFalse; }
    return kResultOk;
}
static tresult pv_removed(void *s) { view_detach(VIEW(s, vt)); VIEW(s, vt)->win = 0; return kResultOk; }
static tresult pv_wheel(void *s, float d) { (void)s; (void)d; return kResultFalse; }   /* the window's own events carry it */
static tresult pv_key(void *s, char16 k, int16_t code, int16_t m) {   /* keys the host kept from our window */
    view_t *v = VIEW(s, vt);
    int c = code == 1 ? UI_KEY_BACKSPACE : code == 4 || code == 19 ? UI_KEY_ENTER : code == 6 ? UI_KEY_ESC : code == 7 ? ' '
            : code == 11 ? UI_KEY_LEFT : code == 13 ? UI_KEY_RIGHT : k;      /* keycodes.h VirtualKeyCodes */
    if (v->focused || !c || (m & ~1)) return kResultFalse;   /* only Shift may be held */
    pthread_mutex_lock(&v->lock);
    int used = ui_key(v->ui, c);
    pthread_mutex_unlock(&v->lock);
    return used ? kResultOk : kResultFalse;
}
static tresult pv_key_up(void *s, char16 k, int16_t c, int16_t m) { (void)s; (void)k; (void)c; (void)m; return kResultFalse; }
static tresult pv_get_size(void *s, ViewRect *r) {
    view_t *v = VIEW(s, vt);
    r->left = r->top = 0; r->right = v->width; r->bottom = v->height;
    return kResultOk;
}
static tresult pv_on_size(void *s, ViewRect *r) {
    view_t *v = VIEW(s, vt);
    int w = r->right - r->left, h = r->bottom - r->top;
    if (w < 1 || h < 1 || w > 16384 || h > 16384) return kInvalidArgument;
    pthread_mutex_lock(&v->lock);
    v->width = w;
    v->height = h;
    ui_fit(v->ui, w, h);
    v->ui->zoom = (int)lround(100.0 * w / v->ui->view);
    v->ui->dirty = 1;
    win_resize(v);
    pthread_mutex_unlock(&v->lock);
    return kResultOk;
}
static tresult pv_focus(void *s, uint8_t f) { (void)s; (void)f; return kResultOk; }
static tresult pv_set_frame(void *s, void *frame) { VIEW(s, vt)->frame = frame; return kResultOk; }
static tresult pv_can_resize(void *s) { (void)s; return kResultOk; }
static tresult pv_constraint(void *s, ViewRect *r) {   /* keep the panel's shape, at least half its size */
    view_t *v = VIEW(s, vt);
    int w = r->right - r->left, fw, fh;
    ui_size(v->ui, 100, &fw, &fh);
    if (w < fw / 2) w = fw / 2;
    r->right = r->left + w;
    r->bottom = r->top + (int)lround((double)w * fh / fw);
    return kResultOk;
}
static const PlugViewVtbl pv_vtbl = {
    pv_q, pv_ref, pv_rel, pv_platform, pv_attached, pv_removed, pv_wheel, pv_key, pv_key_up,
    pv_get_size, pv_on_size, pv_focus, pv_set_frame, pv_can_resize, pv_constraint,
};

static view_t *view_new(v3_t *w) {
    char dir[900], skin[1024];
    if (!mpc_plugin_dir(dir, sizeof dir)) return NULL;
    snprintf(skin, sizeof skin, "%s/../Resources/skin", dir);
    view_t *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    const ui_host_t host = {
        .ctx = v, .nparams = NPARAMS, .get = ed_get, .set = ed_set, .text = ed_text, .name = ed_name, .options = ed_options, .option = ed_option,
        .steps = ed_steps, .held = ed_held, .def = ed_def, .preset_scan = ed_scan, .presets = ed_presets, .preset_name = ed_preset_name,
        .preset_now = ed_preset_now, .preset_load = ed_preset_load, .preset_save = ed_preset_save, .preset_delete = ed_preset_delete,
        .zoom = ed_zoom, .focus = ed_focus,
    };
    v->w = w;
    v->ui = ui_new(skin, &host, PLUG_NAME);
    if (!v->ui) { free(v); return NULL; }
    pthread_mutexattr_t ma;   /* recursive: a host may call onSize() back from inside an edit made in tick() */
    pthread_mutexattr_init(&ma);
    pthread_mutexattr_settype(&ma, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&v->lock, &ma);
    pthread_mutexattr_destroy(&ma);
    v->vt = &pv_vtbl;
#ifndef _WIN32
    v->ev = &ev_vtbl; v->tm = &tm_vtbl;
#endif
    v->refs = 1;
    add_ref(w);
    ed_scan(v);
    v->ui->mx = v->ui->my = -1;
    int z = pr_zoom(0);
    v->ui->zoom = z ? z : win_zoom();
    ui_size(v->ui, v->ui->zoom, &v->width, &v->height);
    ui_fit(v->ui, v->width, v->height);
    return v;
}
static void *editor_create(v3_t *w, const char *name) {
    if (name && strcmp(name, "editor")) return NULL;
    view_t *v = view_new(w);
    return v ? &v->vt : NULL;
}

/* Test hook (tools/vst3_host_test.c): render page `tab` of the instance whose IComponent is `component` into a PNG, as the
 * window would show it now. Returns 1 on success, 0 without a panel. */
VST3_EXPORT int mpc_vst3_snapshot(void *component, int tab, const char *png) {
    view_t *v = view_new(FROM(component, comp));
    int ok = 0;
    if (!v) return 0;
    if (tab >= 0 && tab < v->ui->ntabs) {
        v->ui->tab = tab;
        ok = view_draw(v) && write_png(png, v->px, v->width, v->height);
    }
    view_unref(v);
    return ok;
}
