#include "transitlock/routing/PathStrategy.hpp"

#include <algorithm>
#include <limits>
#include <queue>
#include <unordered_map>

namespace transitlock::routing {

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

// Reconstruct the stop sequence by walking the predecessor map backwards.
Path reconstruct(const std::unordered_map<Id, Id>& prev, Id src, Id dst,
                 double cost, long expanded) {
    Path p;
    p.found = true;
    p.cost = cost;
    p.expanded = expanded;
    Id cur = dst;
    while (true) {
        p.stops.push_back(cur);
        if (cur == src) break;
        cur = prev.at(cur);
    }
    std::reverse(p.stops.begin(), p.stops.end());
    return p;
}

// Frontier entry: (priority, node). Priority is g for Dijkstra, g+h for A*.
struct PQItem {
    double priority;
    Id     node;
    bool operator>(const PQItem& o) const { return priority > o.priority; }
};

}  // namespace

Path DijkstraStrategy::find(const Graph& g, Id src, Id dst) const {
    if (!g.hasNode(src) || !g.hasNode(dst)) return {};

    std::unordered_map<Id, double> dist;
    std::unordered_map<Id, Id> prev;
    dist[src] = 0.0;

    std::priority_queue<PQItem, std::vector<PQItem>, std::greater<>> pq;
    pq.push({0.0, src});
    long expanded = 0;

    while (!pq.empty()) {
        auto [d, u] = pq.top();
        pq.pop();
        if (d > dist[u]) continue;  // stale entry
        ++expanded;
        if (u == dst) return reconstruct(prev, src, dst, d, expanded);

        for (const auto& e : g.neighbors(u)) {
            double nd = d + e.weight;
            auto it = dist.find(e.to);
            if (it == dist.end() || nd < it->second) {
                dist[e.to] = nd;
                prev[e.to] = u;
                pq.push({nd, e.to});
            }
        }
    }
    return {};  // unreachable
}

Path AStarStrategy::find(const Graph& g, Id src, Id dst) const {
    if (!g.hasNode(src) || !g.hasNode(dst)) return {};

    std::unordered_map<Id, double> gscore;  // best known cost from src
    std::unordered_map<Id, Id> prev;
    gscore[src] = 0.0;

    std::priority_queue<PQItem, std::vector<PQItem>, std::greater<>> pq;
    pq.push({g.heuristic(src, dst), src});
    long expanded = 0;

    while (!pq.empty()) {
        auto [f, u] = pq.top();
        pq.pop();
        double gu = gscore[u];
        // Skip stale frontier entries (a better path to u was found later).
        if (f > gu + g.heuristic(u, dst) + 1e-9) continue;
        ++expanded;
        if (u == dst) return reconstruct(prev, src, dst, gu, expanded);

        for (const auto& e : g.neighbors(u)) {
            double ng = gu + e.weight;
            auto it = gscore.find(e.to);
            if (it == gscore.end() || ng < it->second) {
                gscore[e.to] = ng;
                prev[e.to] = u;
                pq.push({ng + g.heuristic(e.to, dst), e.to});
            }
        }
    }
    return {};
}

std::unique_ptr<PathStrategy> makePathStrategy(const std::string& kind) {
    if (kind == "astar") return std::make_unique<AStarStrategy>();
    if (kind == "pgrouting") return std::make_unique<PgRoutingStrategy>();
    return std::make_unique<DijkstraStrategy>();
}

}  // namespace transitlock::routing
