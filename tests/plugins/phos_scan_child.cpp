// The scan child process for tests: `phos_scan_child --scan-plugin <path> --format <f> --out <file>`,
// the same arguments the app's child_runner passes to `phosphor`.
#include <string>

#include "plugins/plugin_host.h"

int main(int argc, char** argv) {
    std::string path, format = "VST3", out;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string a = argv[i];
        (a == "--scan-plugin" ? path : a == "--format" ? format : out) = argv[i + 1];
    }
    return phos::plugins::PluginHost::scan_child_main(format, path, out);
}
