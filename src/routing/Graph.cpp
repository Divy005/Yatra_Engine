#include "transitlock/routing/Graph.hpp"

#include <limits>
#include <stdexcept>

#include "transitlock/db/ConnectionPool.hpp"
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
    if (it == nodes_.end()) throw std::out_of_range("Graph::node: unknown stop " + std::to_string(id));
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

Graph Graph::loadFromDb(Weight weight) {
    Graph g;
    g.setMetric(weight);

    auto lease = db::ConnectionPool::instance().acquire();
    pqxx::work tx(lease.conn());

    for (auto const& row : tx.exec("SELECT id, name, lat, lng FROM stops")) {
        g.addNode(Node{row["id"].as<Id>(), row["name"].as<std::string>(),
                       row["lat"].as<double>(), row["lng"].as<double>()});
    }

    const char* col = (weight == Weight::Distance)
                          ? "distance_km"
                          : "avg_time_min * traffic_factor";
    std::string sql =
        "SELECT from_stop, to_stop, " + std::string(col) + " AS w FROM edges";

    // A* heuristic scale. For BOTH metrics the admissible heuristic is
    //   h(a,b) = straight_line_km(a,b) * factor
    // where factor is the minimum, over all edges, of (weight / straight-line
    // length of that edge). Deriving it from the data (rather than assuming
    // weight==km) keeps A* optimal even when the seed's distances/times do not
    // exactly match the coordinates. Proof: every edge's weight >= factor *
    // its straight-line length, and straight-line lengths obey the triangle
    // inequality, so any path's total weight >= factor * straight_line(a,b).
    double factor = std::numeric_limits<double>::infinity();
    for (auto const& row : tx.exec(sql)) {
        Id from = row["from_stop"].as<Id>();
        Id to   = row["to_stop"].as<Id>();
        double w = row["w"].as<double>();
        g.addEdge(from, to, w);

        const Node& a = g.node(from);
        const Node& b = g.node(to);
        double straight = util::haversineKm(a.lat, a.lng, b.lat, b.lng);
        if (straight > 1e-9) factor = std::min(factor, w / straight);
    }
    tx.commit();

    g.setHeuristicFactor(std::isfinite(factor) ? factor : 0.0);
    return g;
}

}  // namespace transitlock::routing
