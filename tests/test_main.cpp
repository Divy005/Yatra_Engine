#include <iostream>

#include "test_framework.hpp"

int main() {
    std::cout << "== Yatra Engine — unit tests ==\n";
    tltest::run_graph_tests();
    tltest::run_routing_tests();
    tltest::run_edge_case_tests();   // comprehensive edge cases
    std::cout << "\nchecks run: " << tltest::checks()
              << "  failures: " << tltest::failures() << "\n";
    if (tltest::failures() == 0) {
        std::cout << "ALL TESTS PASSED\n";
        return 0;
    }
    std::cout << "TESTS FAILED\n";
    return 1;
}
