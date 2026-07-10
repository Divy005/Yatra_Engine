#include "transitlock/routing/RouteFinder.hpp"

#include <iomanip>
#include <sstream>

namespace transitlock::routing {

std::string RouteFinder::describe(const Path& p) const {
    if (!p.found) return "no route found";
    std::ostringstream oss;
    for (std::size_t i = 0; i < p.stops.size(); ++i) {
        if (i) oss << " -> ";
        oss << graph_.node(p.stops[i]).name;
    }
    oss << "  |  cost " << std::fixed << std::setprecision(2) << p.cost
        << ' ' << graph_.metricName()
        << "  |  " << p.stops.size() << " stops, " << p.expanded << " expanded";
    return oss.str();
}

}  // namespace transitlock::routing
