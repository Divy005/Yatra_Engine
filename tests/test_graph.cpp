#include "test_framework.hpp"
#include "transitlock/routing/Graph.hpp"
#include "transitlock/util/Geo.hpp"

using namespace transitlock::routing;

namespace tltest {

void run_graph_tests() {
    std::cout << "-- graph tests\n";

    Graph g;
    g.setMetric(Graph::Weight::Distance);
    g.addNode({1, "A", 12.9716, 77.5946});
    g.addNode({2, "B", 13.0200, 77.5900});
    g.addNode({3, "C", 12.9200, 77.6000});
    g.addEdge(1, 2, 5.5);
    g.addEdge(1, 3, 6.2);

    CHECK_EQ(g.nodeCount(), static_cast<std::size_t>(3));
    CHECK_EQ(g.edgeCount(), static_cast<std::size_t>(2));
    CHECK(g.hasNode(1));
    CHECK(!g.hasNode(99));
    CHECK_EQ(g.neighbors(1).size(), static_cast<std::size_t>(2));
    CHECK_EQ(g.neighbors(2).size(), static_cast<std::size_t>(0));  // no out-edges

    // Haversine sanity: A and B are ~5.4 km apart on this grid.
    double d = transitlock::util::haversineKm(12.9716, 77.5946, 13.0200, 77.5900);
    CHECK(d > 4.0 && d < 7.0);

    // Distance-metric heuristic == straight-line km (factor 1.0) and must be an
    // admissible lower bound on the 5.5 km road edge A->B.
    CHECK_NEAR(g.heuristic(1, 2), d, 1e-9);
    CHECK(g.heuristic(1, 2) <= 5.5 + 1e-9);
}

}  // namespace tltest
