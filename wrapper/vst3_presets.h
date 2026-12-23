/* vst3_presets.h: user presets as standard .vstpreset files, in the folder the VST3 convention gives them, so the plugin's own
 * browser and the DAW's preset menu show the same list. Included by vst3_editor.c (it uses vst3_wrap.c's save_state/load_state).
 *
 *   Linux    ~/.vst3/presets/<vendor>/<plugin>/<name>.vstpreset
 *   Windows  <Documents>\VST3 Presets\<vendor>\<plugin>\<name>.vstpreset
 *
 * The file: "VST3", int32 1, the class ID as 32 hex digits, int64 offset of the list; the component's state; then "List", int32
 * count, and per chunk its four-letter name, int64 offset and int64 size (little-endian). Only "Comp" is written and read. */
#pragma once
#include <errno.h>
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
typedef wchar_t pchar;
#define P(s) L##s
#define PFMT L"%ls"
#define pr_printf swprintf
#define pr_open _wfopen
#define PSEP L"\\"
#else
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
typedef char pchar;
#define P(s) s
#define PFMT "%s"
#define pr_printf snprintf
#define pr_open fopen
#define PSEP "/"
#endif

#define PRESET_NAME 48       /* longest name shown and saved, with its end */
#define PRESET_LIST 2000
#define PRESET_PATH 1024
typedef struct { char name[PRESET_NAME]; pchar *file; } upreset_t;

/* an IBStream over memory: writes append, reads advance */
typedef struct { const IBStreamVtbl *v; uint8_t *p; int64_t len, pos, cap; } pmem_t;
static tresult pm_q(void *s, const TUID i, void **o) { (void)s; (void)i; *o = NULL; return kNoInterface; }
static uint32_t pm_ref(void *s) { (void)s; return 1; }
static tresult pm_read(void *s, void *b, int32_t n, int32_t *got) {
    pmem_t *m = s;
    int32_t k = m->len - m->pos < n ? (int32_t)(m->len - m->pos) : n;
    memcpy(b, m->p + m->pos, (size_t)k);
    m->pos += k;
    if (got) *got = k;
    return kResultOk;
}
static tresult pm_write(void *s, void *b, int32_t n, int32_t *got) {
    pmem_t *m = s;
    if (m->len + n > m->cap) {
        int64_t cap = (m->len + n) * 2 + 1024;
        uint8_t *q = realloc(m->p, (size_t)cap);
        if (!q) return kResultFalse;
        m->p = q; m->cap = cap;
    }
    memcpy(m->p + m->len, b, (size_t)n);
    m->len += n;
    if (got) *got = n;
    return kResultOk;
}
static tresult pm_seek(void *s, int64_t pos, int32_t mode, int64_t *res) {
    pmem_t *m = s;
    int64_t to = mode == 0 ? pos : mode == 1 ? m->pos + pos : m->len + pos;
    m->pos = to < 0 ? 0 : to > m->len ? m->len : to;
    if (res) *res = m->pos;
    return kResultOk;
}
static tresult pm_tell(void *s, int64_t *pos) { *pos = ((pmem_t *)s)->pos; return kResultOk; }
static const IBStreamVtbl pm_vtbl = { pm_q, pm_ref, pm_ref, pm_read, pm_write, pm_seek, pm_tell };

static void pr_clean(char *dst, const char *src, size_t n) {   /* a name every file system takes */
    size_t k = 0;
    while (*src == ' ' || *src == '.') src++;
    for (; *src && k + 1 < n; src++) dst[k++] = (unsigned char)*src < 32 || strchr("\\/:*?\"<>|", *src) ? '_' : *src;
    while (k && (dst[k - 1] == ' ' || dst[k - 1] == '.')) k--;
    dst[k] = 0;
}

/* the preset folder; with make, created if need be. 0: there is none */
static int pr_dir(pchar *out, int make) {
    char vendor[64], plug[64];
    pchar base[PRESET_PATH / 2];
    pr_clean(vendor, PLUG_VENDOR, sizeof vendor);
    pr_clean(plug, PLUG_NAME, sizeof plug);
#ifdef _WIN32
    wchar_t docs[MAX_PATH], part[4][80];
    if (SHGetFolderPathW(NULL, CSIDL_PERSONAL, NULL, 0, docs) != S_OK) return 0;
    wcscpy(part[0], L"VST3 Presets");
    MultiByteToWideChar(CP_UTF8, 0, vendor, -1, part[1], 80);
    MultiByteToWideChar(CP_UTF8, 0, plug, -1, part[2], 80);
    swprintf(base, PRESET_PATH / 2, L"%ls", docs);
    int parts = 3;
#else
    const char *home = getenv("HOME");
    char part[4][80] = { ".vst3", "presets", "", "" };
    if (!home || !home[0]) return 0;
    if (snprintf(base, sizeof base, "%s", home) >= (int)sizeof base) return 0;
    snprintf(part[2], 80, "%s", vendor);
    snprintf(part[3], 80, "%s", plug);
    int parts = 4;
#endif
    size_t at = 0;
    for (const pchar *c = base; *c && at + 1 < PRESET_PATH; ) out[at++] = *c++;
    for (int k = 0; k < parts; k++) {
        out[at++] = PSEP[0];
        for (const pchar *c = part[k]; *c; ) out[at++] = *c++;      /* base is under half of PRESET_PATH, the parts under 80 each */
        out[at] = 0;
#ifdef _WIN32
        if (make && !CreateDirectoryW(out, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return 0;
#else
        if (make && mkdir(out, 0755) && errno != EEXIST) return 0;
#endif
    }
    return 1;
}

static int pr_order(const void *a, const void *b) { return strcasecmp(((const upreset_t *)a)->name, ((const upreset_t *)b)->name); }
static void pr_free(upreset_t *l, int n) { for (int i = 0; i < n; i++) free(l[i].file); free(l); }
static int pr_add(upreset_t **l, int n, const pchar *dir, const pchar *file) {
    pchar path[PRESET_PATH + 280];
    char name[512];
    if (n >= PRESET_LIST) return n;
#ifdef _WIN32
    if (!WideCharToMultiByte(CP_UTF8, 0, file, -1, name, sizeof name, NULL, NULL)) return n;
#else
    snprintf(name, sizeof name, "%s", file);
#endif
    size_t len = strlen(name);
    if (len < 11 || strcasecmp(name + len - 10, ".vstpreset") || name[0] == '.') return n;
    name[len - 10] = 0;
    pr_printf(path, PRESET_PATH + 280, PFMT PSEP PFMT, dir, file);
    if (n % 32 == 0) { upreset_t *q = realloc(*l, sizeof *q * (size_t)(n + 32)); if (!q) return n; *l = q; }
    snprintf((*l)[n].name, PRESET_NAME, "%.*s", PRESET_NAME - 1, name);
#ifdef _WIN32
    (*l)[n].file = _wcsdup(path);
#else
    (*l)[n].file = strdup(path);
#endif
    return (*l)[n].file ? n + 1 : n;
}
static int pr_scan(upreset_t **list) {
    pchar dir[PRESET_PATH];
    int n = 0;
    *list = NULL;
    if (!pr_dir(dir, 0)) return 0;
#ifdef _WIN32
    wchar_t pat[PRESET_PATH + 16];
    WIN32_FIND_DATAW fd;
    swprintf(pat, PRESET_PATH + 16, L"%ls\\*.vstpreset", dir);
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do n = pr_add(list, n, dir, fd.cFileName); while (FindNextFileW(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(dir);
    if (!d) return 0;
    for (struct dirent *e; (e = readdir(d)); ) n = pr_add(list, n, dir, e->d_name);
    closedir(d);
#endif
    if (n) qsort(*list, (size_t)n, sizeof **list, pr_order);
    return n;
}

static void pr_cid_text(char *out) {   /* the class ID as FUID::toString writes it; the same on every system (vst3_wrap.c make_cid) */
#ifdef _WIN32
    const uint8_t c[16] = { g_cid[3], g_cid[2], g_cid[1], g_cid[0], g_cid[5], g_cid[4], g_cid[7], g_cid[6],
                            g_cid[8], g_cid[9], g_cid[10], g_cid[11], g_cid[12], g_cid[13], g_cid[14], g_cid[15] };
#else
    const uint8_t *c = g_cid;
#endif
    for (int i = 0; i < 16; i++) snprintf(out + 2 * i, 3, "%02X", c[i]);
}

static int pr_save(v3_t *w, const char *name) {
    pchar dir[PRESET_PATH], path[PRESET_PATH + 80], tmp[PRESET_PATH + 90];
    char file[PRESET_NAME], cid[33], was[sizeof w->preset];
    pmem_t m = { &pm_vtbl, NULL, 0, 0, 0 };
    pr_clean(file, name, sizeof file);
    if (!file[0] || !pr_dir(dir, 1)) return 0;
#ifdef _WIN32
    wchar_t wfile[PRESET_NAME];
    MultiByteToWideChar(CP_UTF8, 0, file, -1, wfile, PRESET_NAME);
    const wchar_t *pf = wfile;
#else
    const char *pf = file;
#endif
    pr_printf(path, PRESET_PATH + 80, PFMT PSEP PFMT P(".vstpreset"), dir, pf);
    pr_printf(tmp, PRESET_PATH + 90, PFMT P(".new"), path);
    snprintf(was, sizeof was, "%s", w->preset);
    snprintf(w->preset, sizeof w->preset, "%s", file);
    int ok = save_state(w, (IBStream *)&m) == kResultOk && m.len > 0;
    FILE *f = ok ? pr_open(tmp, P("wb")) : NULL;
    if (f) {
        int32_t one = 1;
        int64_t at = 48, end = at + m.len;
        pr_cid_text(cid);
        ok = fwrite("VST3", 4, 1, f) && fwrite(&one, 4, 1, f) && fwrite(cid, 32, 1, f) && fwrite(&end, 8, 1, f) && fwrite(m.p, (size_t)m.len, 1, f)
             && fwrite("List", 4, 1, f) && fwrite(&one, 4, 1, f) && fwrite("Comp", 4, 1, f) && fwrite(&at, 8, 1, f) && fwrite(&m.len, 8, 1, f);
        ok = !fclose(f) && ok;
#ifdef _WIN32
        ok = ok && MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING);
        if (!ok) DeleteFileW(tmp);
#else
        ok = ok && !rename(tmp, path);
        if (!ok) unlink(tmp);
#endif
    } else ok = 0;
    if (!ok) snprintf(w->preset, sizeof w->preset, "%s", was);
    free(m.p);
    return ok;
}

static int pr_load(v3_t *w, const upreset_t *u) {
    FILE *f = pr_open(u->file, P("rb"));
    char head[48], cid[33];
    int64_t list, size = 0;
    int32_t count = 0;
    int ok = 0;
    if (!f) return 0;
    pr_cid_text(cid);
    fseek(f, 0, SEEK_END);
    long all = ftell(f);
    rewind(f);
    if (fread(head, 48, 1, f) && !memcmp(head, "VST3", 4) && !strncasecmp(head + 8, cid, 32)) {   /* another plugin's preset is refused */
        memcpy(&list, head + 40, 8);
        char tag[4];
        if (list >= 48 && list < all && !fseek(f, (long)list, SEEK_SET) && fread(tag, 4, 1, f) && !memcmp(tag, "List", 4) && fread(&count, 4, 1, f)) {
            for (int i = 0; i < count && i < 128 && !ok; i++) {
                int64_t at;
                if (!fread(tag, 4, 1, f) || !fread(&at, 8, 1, f) || !fread(&size, 8, 1, f)) break;
                if (memcmp(tag, "Comp", 4) || at < 48 || size <= 0 || size > all - at || size >= (int64_t)sizeof w->state) continue;
                pmem_t m = { &pm_vtbl, malloc((size_t)size), size, 0, size };
                int bypass = w->bypass;      /* a preset is a sound: it leaves the bypass alone */
                if (m.p && !fseek(f, (long)at, SEEK_SET) && fread(m.p, (size_t)size, 1, f)) ok = load_state(w, (IBStream *)&m) == kResultOk;
                w->bypass = bypass;
                free(m.p);
                break;
            }
        }
    }
    fclose(f);
    if (ok) { w->prog = -1; snprintf(w->preset, sizeof w->preset, "%s", u->name); }
    return ok;
}
static void pr_delete(const upreset_t *u) {
#ifdef _WIN32
    DeleteFileW(u->file);
#else
    unlink(u->file);
#endif
}

/* the window size the user picked, for every instance of this plugin: a small text file beside the presets */
static int pr_zoom(int set) {
    pchar dir[PRESET_PATH], path[PRESET_PATH + 20];
    int z = 0;
    if (!pr_dir(dir, set > 0)) return 0;
    pr_printf(path, PRESET_PATH + 20, PFMT PSEP P("window.txt"), dir);
    FILE *f = pr_open(path, set > 0 ? P("w") : P("r"));
    if (!f) return 0;
    if (set > 0) fprintf(f, "zoom=%d\n", set);
    else if (fscanf(f, "zoom=%d", &z) != 1 || z < 50 || z > 300) z = 0;
    fclose(f);
    return z;
}
