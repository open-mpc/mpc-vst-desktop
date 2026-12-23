/* A plugin made with the MPC Plugin Builder SDK (framework/mpc_plugin.h) -> mpc_engine_t, for the desktop VST3 build
 * (tools/sdk_vst.py writes the port, tools/build_vst3.sh builds it; docs/DESKTOP_PANEL.md). Not for a device: MPC loads the SDK's own
 * build. The plugin's sources are linked in unchanged and driven through their VST2 entry, as MPC drives them, so an entry that wraps
 * the dispatcher works too.
 * - Keys are the SDK's parameter ids, in the plugin's order (create() checks it). Values are in the units of params.json: the
 *   parameter's own when it is linear, 0..1 when it has a skew or a logarithmic scale (its text still shows the real value).
 * - "state" is the plugin's chunk in base64, the same bytes MPC saves. "program" picks a built-in program.
 * - Audio is float (ENGINE_FLOAT), 44.1 kHz, up to 128 frames: the rate the plugin runs at on an MPC. */
#include "mpc_plugin.h"

extern "C" {
#include "engine.h"
}
#include "params.h"

#if !defined(ENGINE_FLOAT) || !defined(ENGINE_TEXT)
#error "the SDK adapter needs the defines tools/sdk_vst.py writes into vst.json"
#endif

extern "C" AEffect *VSTPluginMain(audioMasterCallback host);   /* build_vst3.sh renames it, so no host takes the bundle for a VST2 */

namespace {

const int kBlock = 128, kMidi = 512;
const double kRate = 44100.0;
const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

struct Engine {
    AEffect *fx = nullptr;
    std::atomic<unsigned char> changed[NPARAMS > 0 ? NPARAMS : 1] = {};
    VstTimeInfo time = {};
    int nev = 0;
    VstMidiEvent ev[kMidi];
    struct { VstInt32 n; VstIntPtr reserved; VstEvent *p[kMidi]; } events;   /* VstEvents with room */
    std::vector<std::vector<float>> in, out;
    std::vector<float *> inp, outp;

    mpc::Plugin *plugin() { return static_cast<mpc::Plugin *>(fx->object); }
    VstIntPtr call(VstInt32 op, VstInt32 i = 0, VstIntPtr v = 0, void *p = nullptr, float f = 0) { return fx->dispatcher(fx, op, i, v, p, f); }
    void render(const float *src, float *dst, int frames);
};

VstIntPtr host(AEffect *fx, VstInt32 op, VstInt32 index, VstIntPtr, void *, float) {
    if (op == audioMasterVersion) return 2400;
    Engine *e = fx ? static_cast<Engine *>(fx->user) : nullptr;
    if (!e) return 0;
    switch (op) {
        case audioMasterAutomate: if (index >= 0 && index < NPARAMS) e->changed[index].store(1); return 1;
        case audioMasterUpdateDisplay: for (auto &c : e->changed) c.store(1); return 1;
        case audioMasterGetTime: return reinterpret_cast<VstIntPtr>(&e->time);
        case audioMasterGetSampleRate: return (VstIntPtr)kRate;
        case audioMasterGetBlockSize: return kBlock;
        default: return 0;
    }
}

int find(const char *key, size_t len) {
    for (int i = 0; i < NPARAMS; i++)
        if (!std::strncmp(PARAMS[i].key, key, len) && !PARAMS[i].key[len]) return i;
    return -1;
}

double span(int i) { return PARAMS[i].nopts ? PARAMS[i].nopts - 1 : (double)PARAMS[i].max - PARAMS[i].min; }
double low(int i) { return PARAMS[i].nopts ? 0 : PARAMS[i].min; }

void destroy(void *inst) {
    Engine *e = static_cast<Engine *>(inst);
    if (e->fx) { e->call(effMainsChanged, 0, 0); e->call(effClose); }
    delete e;
}

void *create(const char *) {
    Engine *e = new Engine();
    e->fx = VSTPluginMain(host);
    if (!e->fx) { delete e; return nullptr; }
    e->fx->user = e;
    mpc::Plugin *p = e->plugin();
    bool same = p->numParams() <= NPARAMS;
    for (int i = 0; same && i < p->numParams(); i++) same = p->param(i).id == PARAMS[i].key;
    if (!same) {
        std::fprintf(stderr, "%s: params.json is not this plugin's parameter list; run tools/sdk_vst.py again\n", PLUG_NAME);
        destroy(e);
        return nullptr;
    }
    e->in.assign((size_t)std::max(0, (int)e->fx->numInputs), std::vector<float>(kBlock));
    e->out.assign((size_t)std::max(0, (int)e->fx->numOutputs), std::vector<float>(kBlock));
    for (auto &c : e->in) e->inp.push_back(c.data());
    for (auto &c : e->out) e->outp.push_back(c.data());
    e->time.sampleRate = kRate;
    e->call(effOpen);
    e->call(effSetSampleRate, 0, 0, nullptr, (float)kRate);
    e->call(effSetBlockSize, 0, kBlock);
    e->call(effMainsChanged, 0, 1);
    return e;
}

void midi(void *inst, const uint8_t *m, int len) {
    Engine *e = static_cast<Engine *>(inst);
    if (e->nev == kMidi) return;
    VstMidiEvent &v = e->ev[e->nev];
    std::memset(&v, 0, sizeof v);
    v.type = kVstMidiType;
    v.byteSize = sizeof v;
    for (int i = 0; i < len && i < 3; i++) v.midiData[i] = (char)m[i];
    e->events.p[e->nev++] = reinterpret_cast<VstEvent *>(&v);
}

void Engine::render(const float *src, float *dst, int frames) {
    if (nev) {
        events.n = nev;
        events.reserved = 0;
        call(effProcessEvents, 0, 0, &events);
        nev = 0;
    }
    for (size_t c = 0; c < in.size(); c++)   /* a mono input hears both sides */
        for (int j = 0; j < frames; j++)
            in[c][(size_t)j] = !src || c > 1 ? 0.0f : in.size() == 1 ? 0.5f * (src[2 * j] + src[2 * j + 1]) : src[2 * j + (int)c];
    for (auto &c : out) std::fill(c.begin(), c.end(), 0.0f);
    fx->processReplacing(fx, inp.data(), outp.data(), frames);
    for (int j = 0; j < frames; j++) {
        dst[2 * j] = out.empty() ? 0 : out[0][(size_t)j];
        dst[2 * j + 1] = out.empty() ? 0 : out[out.size() > 1][(size_t)j];
    }
    time.samplePos += frames;
    if (time.flags & kVstTransportPlaying) time.ppqPos += frames * time.tempo / (60.0 * kRate);
}

void song_pos(void *inst, double ppq, double bpm, int playing, int) {
    VstTimeInfo &t = static_cast<Engine *>(inst)->time;
    t.flags = playing ? kVstTransportPlaying : 0;
    if (bpm > 0) { t.tempo = bpm; t.flags |= kVstTempoValid; } else if (t.tempo <= 0) t.tempo = 120;
    if (bpm > 0) { t.ppqPos = ppq; t.flags |= kVstPpqPosValid; }   /* (a position before the start is negative) */
}

void set_param(void *inst, const char *key, const char *val) {
    Engine *e = static_cast<Engine *>(inst);
    if (!std::strcmp(key, "state")) {
        std::vector<uint8_t> data;
        unsigned bits = 0;
        int have = 0;
        for (const char *c = val; *c; c++) {
            const char *at = std::strchr(kB64, *c);
            if (!at) continue;
            bits = bits << 6 | (unsigned)(at - kB64);
            if ((have += 6) >= 8) data.push_back((uint8_t)(bits >> (have -= 8)));
        }
        if (!data.empty()) e->call(effSetChunk, 0, (VstIntPtr)data.size(), data.data());
        return;
    }
    if (!std::strcmp(key, "program")) { e->call(effSetProgram, 0, std::atoi(val)); return; }
    const int i = find(key, std::strlen(key));
    if (i >= 0 && i < e->fx->numParams) e->fx->setParameter(e->fx, i, span(i) > 0 ? (float)((std::atof(val) - low(i)) / span(i)) : 0.0f);
}

/* "<id>_display": the value's text with its unit; "<id>_display=<0..1>": the text another value would have;
 * "<id>_norm=<text>": the 0..1 value of a typed number. */
int text_of(mpc::Plugin *p, int i, float norm, char *buf, int n) {
    const mpc::Param &q = p->param(i);
    const float plain = q.toPlain(norm);
    std::string s;
    if (!p->formatValue(i, plain, s)) s = q.display(plain);
    if (!s.empty() && !q.unit.empty() && (std::isdigit((unsigned char)s.back()) || s.back() == '.')) s += (q.unit == "%" ? "" : " ") + q.unit;
    return std::snprintf(buf, (size_t)n, "%s", s.empty() ? " " : s.c_str());
}

/* A typed number, or the text the plugin itself writes for a value ("C2", "1.20 kHz"): that one is looked for among its values. */
float norm_of(mpc::Plugin *p, int i, const char *text) {
    const mpc::Param &q = p->param(i);
    const float typed = q.toNormalised((float)std::atof(text));
    char t[128];
    text_of(p, i, typed, t, sizeof t);
    if (!std::strcmp(t, text)) return typed;
    const int steps = PARAMS[i].int_display ? (int)std::lround(std::fabs(span(i))) : 1000;
    for (int k = 0; k <= steps && steps > 0 && steps <= 4096; k++) {
        text_of(p, i, (float)k / (float)steps, t, sizeof t);
        if (!std::strcmp(t, text)) return (float)k / (float)steps;
    }
    return typed;
}

int get_param(void *inst, const char *key, char *buf, int n) {
    Engine *e = static_cast<Engine *>(inst);
    if (!std::strcmp(key, "state")) {
        uint8_t *d = nullptr;
        const size_t len = (size_t)e->call(effGetChunk, 0, 0, &d);
        if (!d || !len) return 0;
        if ((len + 2) / 3 * 4 + 1 > (size_t)n) {
            std::fprintf(stderr, "%s: its state is %zu bytes: raise STATE_MAX (vst.json \"defines\") above %zu\n", PLUG_NAME, len, len * 4 / 3 + 8);
            return 0;
        }
        char *o = buf;
        for (size_t k = 0; k < len; k += 3) {
            const unsigned v = (unsigned)d[k] << 16 | (k + 1 < len ? d[k + 1] << 8 : 0) | (k + 2 < len ? d[k + 2] : 0);
            *o++ = kB64[v >> 18]; *o++ = kB64[v >> 12 & 63];
            *o++ = k + 1 < len ? kB64[v >> 6 & 63] : '='; *o++ = k + 2 < len ? kB64[v & 63] : '=';
        }
        *o = 0;
        return (int)(o - buf);
    }
    int i = find(key, std::strlen(key));
    if (i >= 0) {
        if (i >= e->fx->numParams) return 0;
        const double v = low(i) + span(i) * e->fx->getParameter(e->fx, i);
        return PARAMS[i].nopts || PARAMS[i].int_display ? std::snprintf(buf, (size_t)n, "%ld", std::lround(v)) : std::snprintf(buf, (size_t)n, "%.9g", v);
    }
    const char *eq = std::strchr(key, '='), *us = nullptr;
    for (const char *c = key; *c && c != eq; c++) if (*c == '_') us = c;
    if (!us || (i = find(key, (size_t)(us - key))) < 0 || i >= e->fx->numParams) return 0;
    if (!std::strcmp(us, "_display")) return text_of(e->plugin(), i, e->fx->getParameter(e->fx, i), buf, n);
    if (eq && !std::strncmp(us, "_display=", 9)) return text_of(e->plugin(), i, (float)std::atof(eq + 1), buf, n);
    if (eq && !std::strncmp(us, "_norm=", 6)) return std::snprintf(buf, (size_t)n, "%.9g", norm_of(e->plugin(), i, eq + 1));
    return 0;
}

const mpc_engine_t kEngine = { create, destroy, midi, set_param, get_param, nullptr, nullptr, song_pos };

} // namespace

extern "C" const mpc_engine_t *mpc_engine(void) { return &kEngine; }

extern "C" void mpc_engine_float(void *inst, const float *in_lr, float *out_lr, int frames) { static_cast<Engine *>(inst)->render(in_lr, out_lr, frames); }

extern "C" int mpc_engine_changed(void *inst, char *key, int len) {
    Engine *e = static_cast<Engine *>(inst);
    for (int i = 0; i < NPARAMS; i++)
        if (e->changed[i].load(std::memory_order_relaxed) && e->changed[i].exchange(0)) { std::snprintf(key, (size_t)len, "%s", PARAMS[i].key); return 1; }
    return 0;
}
