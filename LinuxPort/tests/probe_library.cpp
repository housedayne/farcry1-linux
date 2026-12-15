// Tiny shared library loaded by the platform and WinBase tests.
extern "C" __attribute__((visibility("default"))) int fc_probe_value() { return 42; }
