#pragma once
#include <string>

namespace transitlock::db {

// Connection parameters. Defaults match the local dev cluster; every field
// can be overridden from the environment so the same binary runs unchanged
// across nodes / CI.
struct DbConfig {
    std::string host     = "localhost";
    std::string port     = "5432";
    std::string dbname   = "transitlock";
    std::string user     = "postgres";
    std::string password = "postgres";

    // Reads TRANSITLOCK_DB_HOST / _PORT / _NAME / _USER / _PASSWORD, falling
    // back to the standard libpq PGHOST/PGPORT/... vars, then the defaults.
    static DbConfig fromEnv();

    std::string connString() const;
};

}  // namespace transitlock::db
