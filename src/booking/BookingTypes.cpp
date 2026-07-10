#include "transitlock/booking/BookingTypes.hpp"

#include <sstream>

namespace transitlock::booking {

const char* BookingResult::outcomeName() const {
    switch (outcome) {
        case BookingOutcome::Confirmed:        return "Confirmed";
        case BookingOutcome::IdempotentReplay: return "IdempotentReplay";
        case BookingOutcome::SeatTaken:        return "SeatTaken";
        case BookingOutcome::SeatNotFound:     return "SeatNotFound";
        case BookingOutcome::TripFull:         return "TripFull";
        case BookingOutcome::Conflict:         return "Conflict";
    }
    return "?";
}

// Format: "<outcomeInt>|<booking_id>|<seat_id>|<seat_no>"
std::string BookingResult::serialize() const {
    std::ostringstream oss;
    oss << static_cast<int>(outcome) << '|'
        << booking_id << '|'
        << seat_id << '|'
        << seat_no;
    return oss.str();
}

BookingResult BookingResult::deserialize(const std::string& s) {
    BookingResult r;
    std::istringstream iss(s);
    std::string tok;
    int field = 0;
    while (std::getline(iss, tok, '|')) {
        switch (field++) {
            case 0: r.outcome = static_cast<BookingOutcome>(std::stoi(tok)); break;
            case 1: r.booking_id = std::stoll(tok); break;
            case 2: r.seat_id = std::stoll(tok); break;
            case 3: r.seat_no = tok; break;
        }
    }
    return r;
}

}  // namespace transitlock::booking
