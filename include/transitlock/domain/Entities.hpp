#pragma once
#include <cstdint>
#include <string>

// Plain data carriers for the rows the services read/write. Behaviour lives in
// the service classes; these stay simple structs on purpose.
namespace transitlock::domain {

using Id = std::int64_t;

struct User {
    Id          id{};
    std::string name;
    std::string email;
};

struct Bus {
    Id          id{};
    std::string name;
    std::string oper;      // operator (keyword-safe name)
    int         total_seats{};
};

struct Stop {
    Id     id{};
    std::string name;
    double lat{};
    double lng{};
};

struct Edge {
    Id     id{};
    Id     from_stop{};
    Id     to_stop{};
    double distance_km{};
    double avg_time_min{};
    double traffic_factor{1.0};

    // Weight used for the "fastest" objective.
    double effective_time_min() const { return avg_time_min * traffic_factor; }
};

struct Trip {
    Id          id{};
    Id          bus_id{};
    Id          route_id{};
    std::string status;
};

struct Seat {
    Id          id{};
    Id          trip_id{};
    std::string seat_no;
    std::string status;   // available | held | booked
    std::int64_t version{};
};

struct Booking {
    Id          id{};
    Id          user_id{};
    Id          trip_id{};
    Id          seat_id{};
    std::string status;   // confirmed | cancelled
};

struct BusPosition {
    Id     trip_id{};
    double lat{};
    double lng{};
    double speed_kmph{};
    std::string updated_at;
};

}  // namespace transitlock::domain
