#include "transitlock/util/EventLogger.hpp"

#include "transitlock/util/Logger.hpp"

namespace transitlock::util {

const char* toString(EventType t) {
    switch (t) {
        case EventType::BookingConfirmed:  return "BookingConfirmed";
        case EventType::BookingRejected:   return "BookingRejected";
        case EventType::BookingConflict:   return "BookingConflict";
        case EventType::BookingRetried:    return "BookingRetried";
        case EventType::IdempotentHit:     return "IdempotentHit";
        case EventType::SeatHeld:          return "SeatHeld";
        case EventType::WaitlistAdded:     return "WaitlistAdded";
        case EventType::WaitlistFulfilled: return "WaitlistFulfilled";
        case EventType::AdvisoryLockWait:  return "AdvisoryLockWait";
        case EventType::Deadlock:          return "Deadlock";
        case EventType::PositionUpdated:   return "PositionUpdated";
    }
    return "Unknown";
}

void EventLogger::onEvent(const Event& e) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        ++counts_[e.type];
    }
    if (verbose_) {
        TL_LOG_INFO("event ", toString(e.type), ": ", e.message);
    }
}

}  // namespace transitlock::util
