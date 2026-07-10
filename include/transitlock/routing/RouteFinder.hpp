#pragma once
#include <memory>
#include <string>

#include "transitlock/routing/Graph.hpp"
#include "transitlock/routing/PathStrategy.hpp"

namespace transitlock::routing {

// Ties a loaded Graph to a pluggable PathStrategy and adds human-readable
// output (resolving stop ids to names). The graph is owned; the strategy is
// swappable at runtime.
class RouteFinder {
public:
    RouteFinder(Graph graph, std::shared_ptr<PathStrategy> strategy)
        : graph_(std::move(graph)), strategy_(std::move(strategy)) {}

    void setStrategy(std::shared_ptr<PathStrategy> s) { strategy_ = std::move(s); }
    const Graph& graph() const { return graph_; }
    std::string strategyName() const { return strategy_->name(); }

    Path find(Id src, Id dst) const { return strategy_->find(graph_, src, dst); }

    // "Central -> Lakeside -> Westend  |  cost 9.10 distance_km  |  3 stops, 5 expanded"
    std::string describe(const Path& p) const;

private:
    Graph graph_;
    std::shared_ptr<PathStrategy> strategy_;
};

}  // namespace transitlock::routing
