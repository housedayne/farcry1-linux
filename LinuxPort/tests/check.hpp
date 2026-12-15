#pragma once
// Minimal test helper. Unlike assert(), it is never compiled out (NDEBUG has
// no effect), and the test exits non-zero when any check fails.
#include <cstdio>
#include <cstdlib>

inline int& check_failures() { static int n = 0; return n; }

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++check_failures();                                                          \
        }                                                                                \
    } while (0)

#define CHECK_EQ(a, b)                                                                   \
    do {                                                                                 \
        auto check_a_ = (a);                                                             \
        auto check_b_ = (b);                                                             \
        if (!(check_a_ == check_b_)) {                                                   \
            std::fprintf(stderr, "%s:%d: CHECK_EQ failed: %s == %s\n", __FILE__, __LINE__, #a, #b); \
            ++check_failures();                                                          \
        }                                                                                \
    } while (0)

inline int check_report(const char* name) {
    if (check_failures()) {
        std::fprintf(stderr, "%s: %d check(s) failed\n", name, check_failures());
        return EXIT_FAILURE;
    }
    std::printf("%s: all checks passed\n", name);
    return EXIT_SUCCESS;
}
