// sdk/plugin: runs the drop-in plugins (sdk/plugin.h) from modules::Init, on the init thread.
#include "plugin.h"
#include "../core/log.h"

namespace v2::sdk::plugin {

void InitAll() {
    Registry& r = Plugins();
    const int ran = r.InitAll([](const char* name) { LOGI("[Plugin] %s\n", name); });
    if (ran || r.Refused()) LOGI("[Plugin] %d plugin(s) started, %d refused (the registry holds %d)\n", ran, r.Refused(), Registry::kMax);
}

}  // namespace v2::sdk::plugin
