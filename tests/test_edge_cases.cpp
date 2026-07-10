// test_edge_cases.cpp
// Comprehensive edge-case coverage for the Yatra Engine.
// All tests are dependency-free (no DB, no libpqxx) — just the in-memory
// Graph + PathStrategy + Geo utility layer.
//
// Compatible with C++14 / GCC 6+ for standalone MinGW builds.
//
// Categories covered:
//   [G]  Graph construction & integrity
//   [R]  Routing correctness (Dijkstra + A*)
//   [P]  Path reconstruction
//   [H]  A* heuristic admissibility
//   [GEO] Haversine geometry

#include "test_framework.hpp"
#include "transitlock/routing/Graph.hpp"
#include "transitlock/routing/PathStrategy.hpp"
#include "transitlock/util/Geo.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>

using namespace transitlock::routing;
using namespace transitlock::util;

// Id = int64_t, brought in via transitlock::routing via Graph.hpp
using Id = transitlock::domain::Id;

namespace {

// ── helpers ──────────────────────────────────────────────────────────────────

Node makeNode(Id id, const std::string& name, double lat, double lng) {
    Node n;
    n.id   = id;
    n.name = name;
    n.lat  = lat;
    n.lng  = lng;
    return n;
}

// 1 ─> 2 ─> 3 ─> … ─> n   (each edge weight 1.0)
Graph makeLinear(int n) {
    Graph g;
    g.setMetric(Graph::Weight::Distance);
    for (int i = 1; i <= n; ++i)
        g.addNode(makeNode(static_cast<Id>(i),
                           "stop" + std::to_string(i),
                           0.0, static_cast<double>(i) * 0.01));
    for (int i = 1; i < n; ++i)
        g.addEdge(static_cast<Id>(i), static_cast<Id>(i + 1), 1.0);
    return g;
}

// Every node connects to every other node (weight w).
Graph makeComplete(int n, double w = 1.0) {
    Graph g;
    g.setMetric(Graph::Weight::Distance);
    for (int i = 1; i <= n; ++i)
        g.addNode(makeNode(static_cast<Id>(i),
                           "n" + std::to_string(i),
                           0.0, static_cast<double>(i) * 0.01));
    for (int i = 1; i <= n; ++i)
        for (int j = 1; j <= n; ++j)
            if (i != j) g.addEdge(static_cast<Id>(i), static_cast<Id>(j), w);
    return g;
}

// 1->(0)->2->(5)->3  AND  1->(100)->3  — zero-weight edge is faster
Graph makeZeroWeightEdge() {
    Graph g;
    g.setMetric(Graph::Weight::Distance);
    g.addNode(makeNode(1, "A", 0.0, 0.00));
    g.addNode(makeNode(2, "B", 0.0, 0.01));
    g.addNode(makeNode(3, "C", 0.0, 0.02));
    g.addEdge(1, 2, 0.0);
    g.addEdge(2, 3, 5.0);
    g.addEdge(1, 3, 100.0);
    return g;
}

// Diamond:
//   1 ─(10)─> 2 ─(10)─> 4
//   1 ─( 4)─> 3 ─( 4)─> 4   ← optimal (cost 8)
Graph makeDiamond() {
    Graph g;
    g.setMetric(Graph::Weight::Distance);
    g.addNode(makeNode(1, "src",   0.00, 0.00));
    g.addNode(makeNode(2, "north", 0.05, 0.03));
    g.addNode(makeNode(3, "mid",   0.00, 0.03));
    g.addNode(makeNode(4, "dst",   0.00, 0.06));
    g.addEdge(1, 2, 10);
    g.addEdge(2, 4, 10);
    g.addEdge(1, 3,  4);
    g.addEdge(3, 4,  4);
    return g;
}

// One-way: 1→2 exists, 2→1 does not.
Graph makeOneWay() {
    Graph g;
    g.setMetric(Graph::Weight::Distance);
    g.addNode(makeNode(1, "X", 0.0, 0.00));
    g.addNode(makeNode(2, "Y", 0.0, 0.01));
    g.addEdge(1, 2, 3.0);
    return g;
}

}  // anonymous namespace

namespace tltest {

void run_edge_case_tests() {
    std::cout << "\n\u2500\u2500 Edge-case test suite \u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\n";

    DijkstraStrategy dij;
    AStarStrategy    astar;

    // =========================================================================
    // [G] Graph construction
    // =========================================================================
    std::cout << "\n[G] Graph construction\n";

    {
        // G-01: Empty graph
        Graph g;
        g.setMetric(Graph::Weight::Distance);
        CHECK_EQ(g.nodeCount(), static_cast<std::size_t>(0));
        CHECK_EQ(g.edgeCount(), static_cast<std::size_t>(0));
        CHECK(!g.hasNode(1));
        CHECK_EQ(g.neighbors(99).size(), static_cast<std::size_t>(0));
        std::cout << "  [G-01] empty graph ok\n";
    }

    {
        // G-02: Single node, no edges
        Graph g;
        g.setMetric(Graph::Weight::Distance);
        g.addNode(makeNode(1, "solo", 12.97, 77.59));
        CHECK_EQ(g.nodeCount(), static_cast<std::size_t>(1));
        CHECK_EQ(g.edgeCount(), static_cast<std::size_t>(0));
        CHECK(g.hasNode(1));
        CHECK_EQ(g.neighbors(1).size(), static_cast<std::size_t>(0));
        std::cout << "  [G-02] single node, no edges ok\n";
    }

    {
        // G-03: Parallel (duplicate) edges between same pair
        Graph g;
        g.setMetric(Graph::Weight::Distance);
        g.addNode(makeNode(1, "A", 0.0, 0.00));
        g.addNode(makeNode(2, "B", 0.0, 0.01));
        g.addEdge(1, 2, 5.0);
        g.addEdge(1, 2, 3.0);
        CHECK_EQ(g.edgeCount(), static_cast<std::size_t>(2));
        CHECK_EQ(g.neighbors(1).size(), static_cast<std::size_t>(2));
        std::cout << "  [G-03] parallel edges stored ok\n";
    }

    {
        // G-04: Self-loop edge
        Graph g;
        g.setMetric(Graph::Weight::Distance);
        g.addNode(makeNode(1, "loop", 0.0, 0.0));
        g.addEdge(1, 1, 0.0);
        CHECK_EQ(g.edgeCount(), static_cast<std::size_t>(1));
        std::cout << "  [G-04] self-loop stored ok\n";
    }

    {
        // G-05: Large node ID — no hash collision or overflow
        Graph g;
        g.setMetric(Graph::Weight::Distance);
        Id big = static_cast<Id>(1000000000LL);
        g.addNode(makeNode(big, "big", 0.0, 0.0));
        CHECK(g.hasNode(big));
        std::cout << "  [G-05] large node id ok\n";
    }

    {
        // G-06: Re-add same node id — last write wins, count stays 1
        Graph g;
        g.setMetric(Graph::Weight::Distance);
        g.addNode(makeNode(7, "first",  1.0, 2.0));
        g.addNode(makeNode(7, "second", 3.0, 4.0));
        CHECK_EQ(g.nodeCount(), static_cast<std::size_t>(1));
        CHECK_EQ(g.node(7).name, std::string("second"));
        std::cout << "  [G-06] node re-add overwrites ok\n";
    }

    // =========================================================================
    // [R] Routing correctness
    // =========================================================================
    std::cout << "\n[R] Routing correctness\n";

    {
        // R-01: src == dst — trivial zero-cost path
        Graph g = makeDiamond();
        Path pd = dij.find(g, 1, 1);
        Path pa = astar.find(g, 1, 1);
        CHECK(pd.found);
        CHECK(pa.found);
        CHECK_NEAR(pd.cost, 0.0, 1e-9);
        CHECK_NEAR(pa.cost, 0.0, 1e-9);
        CHECK_EQ(pd.stops.size(), static_cast<std::size_t>(1));
        CHECK_EQ(pa.stops.size(), static_cast<std::size_t>(1));
        std::cout << "  [R-01] src==dst trivial path ok\n";
    }

    {
        // R-02: Unreachable destination (disconnected node)
        Graph g = makeDiamond();
        g.addNode(makeNode(99, "island", 50.0, 50.0));
        Path pd = dij.find(g, 1, 99);
        Path pa = astar.find(g, 1, 99);
        CHECK(!pd.found);
        CHECK(!pa.found);
        std::cout << "  [R-02] unreachable node returns not-found ok\n";
    }

    {
        // R-03: Unknown src node
        Graph g = makeDiamond();
        Path pd = dij.find(g, 999, 4);
        Path pa = astar.find(g, 999, 4);
        CHECK(!pd.found);
        CHECK(!pa.found);
        std::cout << "  [R-03] unknown src node returns not-found ok\n";
    }

    {
        // R-04: Unknown dst node
        Graph g = makeDiamond();
        Path pd = dij.find(g, 1, 999);
        Path pa = astar.find(g, 1, 999);
        CHECK(!pd.found);
        CHECK(!pa.found);
        std::cout << "  [R-04] unknown dst node returns not-found ok\n";
    }

    {
        // R-05: One-way edge — 1→2 ok, 2→1 not found
        Graph g = makeOneWay();
        Path fwd  = dij.find(g, 1, 2);
        Path bwd  = dij.find(g, 2, 1);
        Path fwd2 = astar.find(g, 1, 2);
        Path bwd2 = astar.find(g, 2, 1);
        CHECK(fwd.found);
        CHECK(!bwd.found);
        CHECK_NEAR(fwd.cost, 3.0, 1e-9);
        CHECK(fwd2.found);
        CHECK(!bwd2.found);
        std::cout << "  [R-05] one-way edge directional check ok\n";
    }

    {
        // R-06: Zero-weight edge — should still route correctly
        Graph g = makeZeroWeightEdge();
        Path pd = dij.find(g, 1, 3);
        CHECK(pd.found);
        CHECK_NEAR(pd.cost, 5.0, 1e-9);  // 1→2(0)+2→3(5)=5, beats direct(100)
        CHECK_EQ(pd.stops.size(), static_cast<std::size_t>(3));
        std::cout << "  [R-06] zero-weight edge handled ok\n";
    }

    {
        // R-07: Both strategies agree on diamond (cost + path)
        Graph g = makeDiamond();
        Path pd = dij.find(g, 1, 4);
        Path pa = astar.find(g, 1, 4);
        CHECK(pd.found);
        CHECK(pa.found);
        CHECK_NEAR(pd.cost, 8.0, 1e-9);
        CHECK_NEAR(pa.cost, 8.0, 1e-9);
        CHECK(pa.stops == pd.stops);
        std::cout << "  [R-07] dijkstra and astar agree on diamond ok\n";
    }

    {
        // R-08: Long linear chain (10 nodes) — cost=9, path size=10
        Graph g = makeLinear(10);
        Path pd = dij.find(g, 1, 10);
        Path pa = astar.find(g, 1, 10);
        CHECK(pd.found);
        CHECK(pa.found);
        CHECK_NEAR(pd.cost, 9.0, 1e-9);
        CHECK_NEAR(pa.cost, 9.0, 1e-9);
        CHECK_EQ(pd.stops.size(), static_cast<std::size_t>(10));
        std::cout << "  [R-08] long linear chain ok\n";
    }

    {
        // R-09: Complete graph — direct 1-hop always cheapest
        Graph g = makeComplete(5, 1.0);
        for (int dst = 2; dst <= 5; ++dst) {
            Path pd = dij.find(g, 1, static_cast<Id>(dst));
            Path pa = astar.find(g, 1, static_cast<Id>(dst));
            CHECK(pd.found);
            CHECK_NEAR(pd.cost, 1.0, 1e-9);
            CHECK_EQ(pd.stops.size(), static_cast<std::size_t>(2));
            CHECK(pa.found);
            CHECK_NEAR(pa.cost, 1.0, 1e-9);
        }
        std::cout << "  [R-09] complete graph direct-edge wins ok\n";
    }

    {
        // R-10: Cycle in graph — must not loop forever
        Graph g;
        g.setMetric(Graph::Weight::Distance);
        g.addNode(makeNode(1, "A", 0.0, 0.00));
        g.addNode(makeNode(2, "B", 0.0, 0.01));
        g.addNode(makeNode(3, "C", 0.0, 0.02));
        g.addEdge(1, 2, 1.0);
        g.addEdge(2, 3, 1.0);
        g.addEdge(3, 2, 0.5);  // cycle 2↔3
        g.addEdge(2, 1, 1.0);  // back to start
        Path pd = dij.find(g, 1, 3);
        Path pa = astar.find(g, 1, 3);
        CHECK(pd.found);
        CHECK(pa.found);
        CHECK_NEAR(pd.cost, 2.0, 1e-9);
        CHECK_NEAR(pa.cost, 2.0, 1e-9);
        std::cout << "  [R-10] cycle in graph doesn't loop forever ok\n";
    }

    {
        // R-11: Avoids expensive direct edge, prefers multi-hop cheaper path
        // 1→2→3→4 total 3.0  vs  1→4 direct 50.0
        Graph g;
        g.setMetric(Graph::Weight::Distance);
        g.addNode(makeNode(1, "s",  0.0, 0.00));
        g.addNode(makeNode(2, "m1", 0.0, 0.01));
        g.addNode(makeNode(3, "m2", 0.0, 0.02));
        g.addNode(makeNode(4, "d",  0.0, 0.03));
        g.addEdge(1, 2, 1.0);
        g.addEdge(2, 3, 1.0);
        g.addEdge(3, 4, 1.0);
        g.addEdge(1, 4, 50.0);
        Path pd = dij.find(g, 1, 4);
        Path pa = astar.find(g, 1, 4);
        CHECK(pd.found);
        CHECK_NEAR(pd.cost, 3.0, 1e-9);
        CHECK_NEAR(pa.cost, 3.0, 1e-9);
        CHECK_EQ(pd.stops.size(), static_cast<std::size_t>(4));
        std::cout << "  [R-11] avoids expensive direct edge ok\n";
    }

    // =========================================================================
    // [P] Path reconstruction integrity
    // =========================================================================
    std::cout << "\n[P] Path reconstruction\n";

    {
        // P-01: Path front = src, back = dst
        Graph g = makeDiamond();
        Path p = dij.find(g, 1, 4);
        CHECK(p.found);
        CHECK_EQ(p.stops.front(), static_cast<Id>(1));
        CHECK_EQ(p.stops.back(),  static_cast<Id>(4));
        std::cout << "  [P-01] path endpoints correct ok\n";
    }

    {
        // P-02: Every consecutive pair of stops has a real edge between them
        Graph g = makeLinear(6);
        Path p = dij.find(g, 1, 6);
        CHECK(p.found);
        CHECK_EQ(p.stops.size(), static_cast<std::size_t>(6));
        for (std::size_t i = 0; i + 1 < p.stops.size(); ++i) {
            bool has_edge = false;
            for (const auto& e : g.neighbors(p.stops[i]))
                if (e.to == p.stops[i + 1]) { has_edge = true; break; }
            CHECK(has_edge);
        }
        std::cout << "  [P-02] all consecutive stops have real edges ok\n";
    }

    {
        // P-03: A* and Dijkstra return same stop sequence
        Graph g = makeLinear(8);
        g.setHeuristicFactor(1.0);
        Path pd = dij.find(g, 1, 8);
        Path pa = astar.find(g, 1, 8);
        CHECK(pd.found);
        CHECK(pa.found);
        CHECK(pd.stops == pa.stops);
        std::cout << "  [P-03] astar stop sequence matches dijkstra ok\n";
    }

    // =========================================================================
    // [H] A* heuristic admissibility
    // =========================================================================
    std::cout << "\n[H] A* heuristic admissibility\n";

    {
        // H-01: A* expands <= nodes as Dijkstra
        Graph g = makeDiamond();
        Path pd = dij.find(g, 1, 4);
        Path pa = astar.find(g, 1, 4);
        CHECK(pa.expanded <= pd.expanded);
        std::cout << "  [H-01] astar expands <= dijkstra ("
                  << pa.expanded << " vs " << pd.expanded << ") ok\n";
    }

    {
        // H-02: Same on linear-20
        Graph g = makeLinear(20);
        g.setHeuristicFactor(1.0);
        Path pd = dij.find(g, 1, 20);
        Path pa = astar.find(g, 1, 20);
        CHECK(pd.found && pa.found);
        CHECK(pa.expanded <= pd.expanded);
        std::cout << "  [H-02] astar <= dijkstra on linear-20 ("
                  << pa.expanded << " vs " << pd.expanded << ") ok\n";
    }

    {
        // H-03: h(src,dst) <= actual path cost (admissibility)
        Graph g = makeDiamond();
        double h = g.heuristic(1, 4);
        Path pd = dij.find(g, 1, 4);
        CHECK(pd.found);
        CHECK(h <= pd.cost + 1e-9);
        std::cout << "  [H-03] heuristic(" << h << ") <= actual cost("
                  << pd.cost << ") ok\n";
    }

    {
        // H-04: h(x,x) == 0
        Graph g = makeDiamond();
        CHECK_NEAR(g.heuristic(1, 1), 0.0, 1e-9);
        CHECK_NEAR(g.heuristic(4, 4), 0.0, 1e-9);
        std::cout << "  [H-04] heuristic(x,x)==0 ok\n";
    }

    // =========================================================================
    // [GEO] Haversine geometry
    // =========================================================================
    std::cout << "\n[GEO] Haversine geometry\n";

    {
        // GEO-01: Same point -> 0 km
        double d = haversineKm(12.97, 77.59, 12.97, 77.59);
        CHECK_NEAR(d, 0.0, 1e-9);
        std::cout << "  [GEO-01] same point = 0 km ok\n";
    }

    {
        // GEO-02: Symmetry d(A,B) == d(B,A)
        double d1 = haversineKm(12.9716, 77.5946, 13.0200, 77.5900);
        double d2 = haversineKm(13.0200, 77.5900, 12.9716, 77.5946);
        CHECK_NEAR(d1, d2, 1e-9);
        std::cout << "  [GEO-02] haversine symmetry ok\n";
    }

    {
        // GEO-03: Known value — Central->Northgate ~5.4 km
        double d = haversineKm(12.9716, 77.5946, 13.0200, 77.5900);
        CHECK(d > 4.0 && d < 7.0);
        std::cout << "  [GEO-03] Central->Northgate ~" << d << " km ok\n";
    }

    {
        // GEO-04: Triangle inequality d(A,C) <= d(A,B) + d(B,C)
        double ab = haversineKm(12.9716, 77.5946, 13.0200, 77.5900);
        double bc = haversineKm(13.0200, 77.5900, 13.1000, 77.6500);
        double ac = haversineKm(12.9716, 77.5946, 13.1000, 77.6500);
        CHECK(ac <= ab + bc + 1e-9);
        std::cout << "  [GEO-04] triangle inequality holds ok\n";
    }

    {
        // GEO-05: Antipodal points ~20,015 km
        double d = haversineKm(0.0, 0.0, 0.0, 180.0);
        CHECK(d > 19000.0 && d < 21000.0);
        std::cout << "  [GEO-05] antipodal ~" << d << " km ok\n";
    }

    {
        // GEO-06: Pole-to-pole ~20,015 km
        double d = haversineKm(90.0, 0.0, -90.0, 0.0);
        CHECK(d > 19000.0 && d < 21000.0);
        std::cout << "  [GEO-06] pole-to-pole ~" << d << " km ok\n";
    }

    {
        // GEO-07: Very close points (metres apart) > 0 and < 10 m
        double d = haversineKm(12.97160, 77.59460, 12.97161, 77.59461);
        CHECK(d > 0.0);
        CHECK(d < 0.01);
        std::cout << "  [GEO-07] very close points " << (d * 1000.0)
                  << " m > 0 ok\n";
    }

    std::cout << "\n\u2500\u2500 Edge-case suite done \u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\n";
}

}  // namespace tltest
