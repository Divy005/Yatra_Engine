#pragma once
#include <cmath>
#include <iostream>

// A deliberately tiny assertion framework — no external deps, so `unit_tests`
// builds and runs anywhere the library does.
namespace tltest {

inline int& checks()   { static int c = 0; return c; }
inline int& failures() { static int f = 0; return f; }

void run_graph_tests();
void run_routing_tests();
void run_edge_case_tests();

}  // namespace tltest

#define CHECK(cond)                                                            \
    do {                                                                       \
        ++::tltest::checks();                                                  \
        if (!(cond)) {                                                         \
            ++::tltest::failures();                                            \
            std::cerr << "  FAIL " << __FILE__ << ":" << __LINE__ << "  "      \
                      << #cond << "\n";                                        \
        }                                                                      \
    } while (0)

#define CHECK_EQ(a, b)                                                         \
    do {                                                                       \
        ++::tltest::checks();                                                  \
        auto _a = (a);                                                         \
        auto _b = (b);                                                         \
        if (!(_a == _b)) {                                                     \
            ++::tltest::failures();                                            \
            std::cerr << "  FAIL " << __FILE__ << ":" << __LINE__ << "  "      \
                      << #a " == " #b " (" << _a << " vs " << _b << ")\n";     \
        }                                                                      \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                  \
    do {                                                                       \
        ++::tltest::checks();                                                  \
        double _a = (a), _b = (b);                                             \
        if (std::fabs(_a - _b) > (eps)) {                                      \
            ++::tltest::failures();                                            \
            std::cerr << "  FAIL " << __FILE__ << ":" << __LINE__ << "  "      \
                      << #a " ~= " #b " (" << _a << " vs " << _b << ")\n";     \
        }                                                                      \
    } while (0)
