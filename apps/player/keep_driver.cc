// Only in builds for Linux with the address sanitizer.

#include <dlfcn.h>

namespace {

// Vulkan unloads the driver along with the last instance. Memory that only the
// driver's globals point to would then look leaked to LeakSanitizer, and the
// game would end with an error. Nothing unloads what was loaded before main.
// This is Mesa's software driver, used in CI. Without it, nothing happens.
[[gnu::constructor]] void KeepDriverLoaded() {
  dlopen("libvulkan_lvp.so", RTLD_LAZY | RTLD_NODELETE);
}

}  // namespace
