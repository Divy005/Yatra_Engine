#include <stdexcept>
#include <string>

#include "transitlock/db/ConnectionPool.hpp"
#include "transitlock/routing/PathStrategy.hpp"

namespace transitlock::routing {

// Pushes the shortest-path computation into PostgreSQL via pgr_dijkstra. The
// inner query selects the same edges table the C++ strategies load, choosing
// the cost column to match the graph's active metric — so all three strategies
// answer the identical question and can be compared directly.
Path PgRoutingStrategy::find(const Graph& g, Id src, Id dst) const {
    if (!g.hasNode(src) || !g.hasNode(dst)) return {};

    const char* costCol = (g.metric() == Graph::Weight::Distance)
                              ? "distance_km"
                              : "avg_time_min * traffic_factor";
    // pgr_dijkstra wants an edges-SQL string producing (id, source, target, cost).
    std::string edgesSql =
        "SELECT id, from_stop AS source, to_stop AS target, " +
        std::string(costCol) + " AS cost FROM edges";

    auto lease = db::ConnectionPool::instance().acquire();
    pqxx::work tx(lease.conn());

    pqxx::result rows;
    try {
        // Explicit casts disambiguate pgr_dijkstra's overloaded signatures.
        rows = tx.exec_params(
            "SELECT node, agg_cost FROM "
            "pgr_dijkstra($1::text, $2::bigint, $3::bigint, true) ORDER BY seq",
            edgesSql, src, dst);
    } catch (const pqxx::sql_error& e) {
        throw std::runtime_error(
            std::string("pgRouting query failed (is the extension installed? "
                        "CREATE EXTENSION pgrouting;): ") + e.what());
    }
    tx.commit();

    if (rows.empty()) return {};  // no path

    Path p;
    p.found = true;
    for (const auto& r : rows) {
        p.stops.push_back(r["node"].as<Id>());
        p.cost = r["agg_cost"].as<double>();  // last row holds the total
    }
    p.expanded = static_cast<long>(rows.size());  // reported by pgRouting, not comparable to heap pops
    return p;
}

}  // namespace transitlock::routing
