#pragma once
#include <string>
#include <unordered_map>
#include <vector>

#include "transitlock/domain/Entities.hpp"

namespace transitlock::routing {

using domain::Id;

// A stop plus its geographic position (needed for the A* heuristic).
struct Node {
    Id          id{};
    std::string name;
    double      lat{};
    double      lng{};
};

// A directed, weighted adjacency-list graph of stops.
//
// The weight metric is chosen at load time (Distance vs Time). The graph also
// stores heuristicFactor_: a scalar that converts a straight-line kilometre
// distance into a guaranteed *lower bound* on the edge-weight cost, so the
// same A* implementation stays admissible for either metric.
class Graph {
public:
    enum class Weight { Distance, Time };

    struct OutEdge {
        Id     to{};
        double weight{};
    };

    void addNode(const Node& n);
    void addEdge(Id from, Id to, double weight);

    bool  hasNode(Id id) const { return nodes_.count(id) > 0; }
    const Node& node(Id id) const;
    const std::vector<OutEdge>& neighbors(Id id) const;

    std::size_t nodeCount() const { return nodes_.size(); }
    std::size_t edgeCount() const { return edgeCount_; }

    // An admissible lower bound on the cost from `a` to `b`:
    // straight-line km scaled into the active weight metric.
    double heuristic(Id a, Id b) const;

    void setHeuristicFactor(double f) { heuristicFactor_ = f; }
    Weight metric() const { return metric_; }
    void   setMetric(Weight w) { metric_ = w; }
    const char* metricName() const { return metric_ == Weight::Distance ? "distance_km" : "time_min"; }

    // Build the graph from the `stops` and `edges` tables, choosing which
    // column is the edge weight. Uses a borrowed pooled connection.
    static Graph loadFromDb(Weight weight);

private:
    std::unordered_map<Id, Node> nodes_;
    std::unordered_map<Id, std::vector<OutEdge>> adj_;
    std::size_t edgeCount_ = 0;
    double heuristicFactor_ = 1.0;
    Weight metric_ = Weight::Distance;

    static const std::vector<OutEdge> kEmpty;
};

}  // namespace transitlock::routing
