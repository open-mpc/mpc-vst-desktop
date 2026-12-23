/* What tools/sdk_vst.py needs to know about an SDK plugin, asked of the plugin itself: linked with its sources, prints JSON. */
#include "mpc_plugin.h"

extern "C" AEffect *VSTPluginMain(audioMasterCallback host);

static VstIntPtr host(AEffect *, VstInt32 op, VstInt32, VstIntPtr, void *, float) { return op == audioMasterVersion ? 2400 : 0; }

int main() {
    AEffect *fx = VSTPluginMain(host);
    if (!fx) return 1;
    mpc::Plugin *p = static_cast<mpc::Plugin *>(fx->object);
    char *json = nullptr;
    const VstIntPtr n = fx->dispatcher(fx, effVendorSpecific, mpc::Plugin::kSdkToolsMagic, 1, &json, 0);
    if (n <= 0 || !json) return 1;
    std::printf("{\"plugin\":%.*s,\"latency\":%d,\"sendsMidi\":%d,\"numPrograms\":%d,\"automatable\":[", (int)n, json, (int)fx->initialDelay, p->info().sendsMidi, (int)fx->numPrograms);
    for (int i = 0; i < p->numParams(); i++) std::printf(i ? ",%d" : "%d", p->param(i).automatable);
    std::printf("]}\n");
    std::fflush(stdout);
    fx->dispatcher(fx, effClose, 0, 0, nullptr, 0);
    return 0;
}
