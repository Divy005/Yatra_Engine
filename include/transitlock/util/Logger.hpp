#pragma once
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>

namespace transitlock::util {

// Minimal thread-safe logger. All booking threads log through one mutex so
// interleaved concurrency output stays readable.
class Logger {
public:
    enum class Level { Debug, Info, Warn, Error };

    static Logger& instance() {
        static Logger inst;
        return inst;
    }

    void setLevel(Level l) { level_ = l; }

    template <typename... Args>
    void log(Level l, Args&&... args) {
        if (l < level_) return;
        std::ostringstream oss;
        (oss << ... << args);
        std::lock_guard<std::mutex> lk(mu_);
        std::cout << prefix(l) << oss.str() << "\n";
    }

    template <typename... Args> void debug(Args&&... a) { log(Level::Debug, std::forward<Args>(a)...); }
    template <typename... Args> void info(Args&&... a)  { log(Level::Info,  std::forward<Args>(a)...); }
    template <typename... Args> void warn(Args&&... a)  { log(Level::Warn,  std::forward<Args>(a)...); }
    template <typename... Args> void error(Args&&... a) { log(Level::Error, std::forward<Args>(a)...); }

private:
    Logger() = default;
    static const char* prefix(Level l) {
        switch (l) {
            case Level::Debug: return "[DEBUG] ";
            case Level::Info:  return "[INFO ] ";
            case Level::Warn:  return "[WARN ] ";
            case Level::Error: return "[ERROR] ";
        }
        return "";
    }
    Level level_ = Level::Info;
    std::mutex mu_;
};

#define TL_LOG_INFO(...)  ::transitlock::util::Logger::instance().info(__VA_ARGS__)
#define TL_LOG_WARN(...)  ::transitlock::util::Logger::instance().warn(__VA_ARGS__)
#define TL_LOG_ERROR(...) ::transitlock::util::Logger::instance().error(__VA_ARGS__)
#define TL_LOG_DEBUG(...) ::transitlock::util::Logger::instance().debug(__VA_ARGS__)

}  // namespace transitlock::util
