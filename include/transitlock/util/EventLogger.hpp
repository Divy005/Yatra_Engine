#pragma once
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace transitlock::util {

// ---------------------------------------------------------------------------
// Observer pattern.
//
//   EventObserver  – interface for anything that reacts to domain events.
//   Observable     – mixin held by subjects (BookingService, TrackingService)
//                    that publishes events to its subscribers.
//   EventLogger    – a concrete observer that logs events and tallies them by
//                    type (used by the demos to prove what happened).
// ---------------------------------------------------------------------------

enum class EventType {
    BookingConfirmed,
    BookingRejected,   // seat already taken / trip full
    BookingConflict,   // optimistic-lock version clash -> will retry
    BookingRetried,
    IdempotentHit,     // retried request served from cache, no re-booking
    SeatHeld,
    WaitlistAdded,
    WaitlistFulfilled,
    AdvisoryLockWait,
    Deadlock,
    PositionUpdated,
};

struct Event {
    EventType   type;
    std::string message;
};

const char* toString(EventType t);

class EventObserver {
public:
    virtual ~EventObserver() = default;
    virtual void onEvent(const Event& e) = 0;
};

class Observable {
public:
    void subscribe(std::shared_ptr<EventObserver> obs) {
        std::lock_guard<std::mutex> lk(mu_);
        observers_.push_back(std::move(obs));
    }

    void notify(const Event& e) {
        std::vector<std::shared_ptr<EventObserver>> snapshot;
        {
            std::lock_guard<std::mutex> lk(mu_);
            snapshot = observers_;
        }
        for (auto& o : snapshot) o->onEvent(e);
    }

    void notify(EventType type, std::string message) {
        notify(Event{type, std::move(message)});
    }

private:
    std::mutex mu_;
    std::vector<std::shared_ptr<EventObserver>> observers_;
};

// Concrete observer: thread-safe, prints (optionally) and counts by type.
class EventLogger : public EventObserver {
public:
    explicit EventLogger(bool verbose = true) : verbose_(verbose) {}

    void onEvent(const Event& e) override;

    int count(EventType t) const {
        std::lock_guard<std::mutex> lk(mu_);
        auto it = counts_.find(t);
        return it == counts_.end() ? 0 : it->second;
    }

private:
    bool verbose_;
    mutable std::mutex mu_;
    std::map<EventType, int> counts_;
};

}  // namespace transitlock::util
