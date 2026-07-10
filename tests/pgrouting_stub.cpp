// pgrouting_stub.cpp
// Stub for PgRoutingStrategy — no pqxx, throws at runtime.
// Only used in the standalone unit-test build where no DB is available.

#include "transitlock/routing/PathStrategy.hpp"
#include <stdexcept>

namespace transitlock::routing {

Path PgRoutingStrategy::find(const Graph& /*g*/, Id /*src*/, Id /*dst*/) const {
    throw std::logic_error("PgRoutingStrategy: not available in standalone test build (no DB)");
}

}  // namespace transitlock::routing
