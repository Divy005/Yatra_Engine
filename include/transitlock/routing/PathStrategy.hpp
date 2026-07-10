#pragma once
#include <memory>
#include <string>
#include <vector>

#include "transitlock/routing/Graph.hpp"

namespace transitlock::routing {

// The computed route.
struct Path {
    bool             found = false;
    std::vector<Id>  stops;        // ordered stop ids from source to destination
    double           cost = 0.0;   // total weight in the graph's active metric
    long             expanded = 0; // nodes popped from the frontier (Dijkstra vs A* comparison)
};

// Strategy pattern: swap the shortest-path algorithm without touching callers.
// Mirrors the LockStrategy design on the booking side.
class PathStrategy {
public:
    virtual ~PathStrategy() = default;
    virtual std::string name() const = 0;
    virtual Path find(const Graph& g, Id src, Id dst) const = 0;
};

// Classic Dijkstra with a binary-heap frontier. Optimal for non-negative
// weights; explores outward uniformly (no goal awareness).
class DijkstraStrategy : public PathStrategy {
public:
    std::string name() const override { return "dijkstra"; }
    Path find(const Graph& g, Id src, Id dst) const override;
};

// A* — Dijkstra guided by the graph's admissible heuristic (straight-line
// lower bound). Same optimal answer, fewer nodes expanded.
class AStarStrategy : public PathStrategy {
public:
    std::string name() const override { return "astar"; }
    Path find(const Graph& g, Id src, Id dst) const override;
};

// In-database routing via the pgRouting extension (pgr_dijkstra). Reads the
// same edges table, so it shares one source of truth with the C++ strategies
// and can be benchmarked against them. Requires the pgrouting extension.
class PgRoutingStrategy : public PathStrategy {
public:
    std::string name() const override { return "pgrouting"; }
    Path find(const Graph& g, Id src, Id dst) const override;
};

std::unique_ptr<PathStrategy> makePathStrategy(const std::string& kind);

}  // namespace transitlock::routing
