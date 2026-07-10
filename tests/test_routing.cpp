#include "test_framework.hpp"
#include "transitlock/routing/PathStrategy.hpp"

using namespace transitlock::routing;

namespace {
// Two routes from 1 to 4:
//   1->2->4  costs 10 + 10 = 20
//   1->3->4  costs  4 +  4 =  8   (the shortest)
// Coordinates are placed so the straight-line heuristic stays admissible.
Graph buildGraph() {
    Graph g;
    g.setMetric(Graph::Weight::Distance);
    g.addNode({1, "start", 0.00, 0.00});
    g.addNode({2, "north", 0.05, 0.03});
    g.addNode({3, "mid",   0.00, 0.03});
    g.addNode({4, "goal",  0.00, 0.06});
    g.addNode({5, "island", 1.00, 1.00});  // disconnected
    g.addEdge(1, 2, 10);
    g.addEdge(2, 4, 10);
    g.addEdge(1, 3, 4);
    g.addEdge(3, 4, 4);
    return g;
}
}  // namespace

namespace tltest {

void run_routing_tests() {
    std::cout << "-- routing tests\n";
    Graph g = buildGraph();

    DijkstraStrategy dij;
    AStarStrategy astar;

    Path pd = dij.find(g, 1, 4);
    Path pa = astar.find(g, 1, 4);

    // Both find the route and agree on the optimal cost.
    CHECK(pd.found);
    CHECK(pa.found);
    CHECK_NEAR(pd.cost, 8.0, 1e-9);
    CHECK_NEAR(pa.cost, 8.0, 1e-9);

    // Optimal path is 1 -> 3 -> 4.
    CHECK_EQ(pd.stops.size(), static_cast<std::size_t>(3));
    CHECK_EQ(pd.stops.front(), static_cast<transitlock::domain::Id>(1));
    CHECK_EQ(pd.stops.back(), static_cast<transitlock::domain::Id>(4));
    CHECK_EQ(pd.stops[1], static_cast<transitlock::domain::Id>(3));
    CHECK(pa.stops == pd.stops);  // A* returns the same optimal path

    // A* is goal-directed: it never expands more nodes than Dijkstra.
    CHECK(pa.expanded <= pd.expanded);

    // Unreachable destination.
    Path none = dij.find(g, 1, 5);
    CHECK(!none.found);
    Path none2 = astar.find(g, 1, 5);
    CHECK(!none2.found);

    // Source == destination is a trivial zero-cost path.
    Path self = astar.find(g, 1, 1);
    CHECK(self.found);
    CHECK_NEAR(self.cost, 0.0, 1e-9);
    CHECK_EQ(self.stops.size(), static_cast<std::size_t>(1));

    std::cout << "   dijkstra expanded " << pd.expanded
              << ", astar expanded " << pa.expanded << "\n";
}

}  // namespace tltest
