// Sanitizer reports to ignore in GPU tests, because they come from graphics
// drivers. The sanitizers look for such functions by name. Keep each entry as
// narrow as possible and give the reason.

extern "C" {

// NOLINTBEGIN(bugprone-reserved-identifier)
const char* __tsan_default_suppressions();

// Mesa's software Vulkan driver, used in CI, is not built for ThreadSanitizer,
// which therefore misreads the synchronization between the driver's threads.
const char* __tsan_default_suppressions() { return "race:libvulkan_lvp.so\n"; }
// NOLINTEND(bugprone-reserved-identifier)

}  // extern "C"
