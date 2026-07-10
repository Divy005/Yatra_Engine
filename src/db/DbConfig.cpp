#include "transitlock/db/DbConfig.hpp"

#include <cstdlib>

namespace transitlock::db {

namespace {
// Returns the first environment variable that is set and non-empty.
std::string env(const char* primary, const char* fallback, const std::string& def) {
    if (const char* v = std::getenv(primary); v && *v) return v;
    if (fallback) {
        if (const char* v = std::getenv(fallback); v && *v) return v;
    }
    return def;
}
}  // namespace

DbConfig DbConfig::fromEnv() {
    DbConfig c;
    c.host     = env("TRANSITLOCK_DB_HOST",     "PGHOST",     c.host);
    c.port     = env("TRANSITLOCK_DB_PORT",     "PGPORT",     c.port);
    c.dbname   = env("TRANSITLOCK_DB_NAME",     "PGDATABASE", c.dbname);
    c.user     = env("TRANSITLOCK_DB_USER",     "PGUSER",     c.user);
    c.password = env("TRANSITLOCK_DB_PASSWORD", "PGPASSWORD", c.password);
    return c;
}

std::string DbConfig::connString() const {
    return "host=" + host +
           " port=" + port +
           " dbname=" + dbname +
           " user=" + user +
           " password=" + password +
           " application_name=transitlock";
}

}  // namespace transitlock::db
