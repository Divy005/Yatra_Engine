// graph_stub.cpp
// A DB-free reimplementation of Graph's in-memory methods.
// Used ONLY for standalone unit-test compilation (no cmake, no libpqxx).
// The real Graph.cpp (with loadFromDb) is used in the full build.

#include "transitlock/routing/Graph.hpp"

#include <limits>
#include <stdexcept>

#include "transitlock/util/Geo.hpp"

namespace transitlock::routing {

const std::vector<Graph::OutEdge> Graph::kEmpty{};

void Graph::addNode(const Node& n) { nodes_[n.id] = n; }

void Graph::addEdge(Id from, Id to, double weight) {
    adj_[from].push_back({to, weight});
    ++edgeCount_;
}

const Node& Graph::node(Id id) const {
    auto it = nodes_.find(id);
    if (it == nodes_.end())
        throw std::out_of_range("Graph::node: unknown stop " + std::to_string(id));
    return it->second;
}

const std::vector<Graph::OutEdge>& Graph::neighbors(Id id) const {
    auto it = adj_.find(id);
    return it == adj_.end() ? kEmpty : it->second;
}

double Graph::heuristic(Id a, Id b) const {
    const Node& na = node(a);
    const Node& nb = node(b);
    return util::haversineKm(na.lat, na.lng, nb.lat, nb.lng) * heuristicFactor_;
}

// Stub: loadFromDb is not available in standalone test build.
Graph Graph::loadFromDb(Weight /*weight*/) {
    throw std::logic_error("loadFromDb: not available in standalone test build");
}

}  // namespace transitlock::routing
