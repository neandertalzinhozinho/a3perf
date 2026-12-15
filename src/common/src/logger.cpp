#include "a3perf/logger.hpp"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace a3perf {

namespace {
const char* level_str(LogLevel lvl) noexcept {
    switch (lvl) {
        case LogLevel::Debug: return "DBG";
        case LogLevel::Info:  return "INF";
        case LogLevel::Warn:  return "WRN";
        case LogLevel::Error: return "ERR";
        default: return "INF";
    }
}
} // namespace

Logger& Logger::instance() {
    static Logger inst;
    return inst;
}

Logger::~Logger() {
    shutdown();
}

void Logger::init(const std::filesystem::path& file_path, LogLevel min_level) {
    std::lock_guard<std::mutex> lock(mutex_);
    min_level_ = min_level;
    warn_count_.store(0, std::memory_order_relaxed);
    error_count_.store(0, std::memory_order_relaxed);
    if (file_.is_open()) {
        file_.close();
    }
    std::error_code ec;
    if (file_path.has_parent_path()) {
        std::filesystem::create_directories(file_path.parent_path(), ec);
    }
    file_.open(file_path, std::ios::out | std::ios::trunc);
}

void Logger::shutdown() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_.is_open()) {
        file_.flush();
        file_.close();
    }
}

void Logger::log(LogLevel level, std::string_view tag, std::string_view message) {
    if (level == LogLevel::Warn) {
        warn_count_.fetch_add(1, std::memory_order_relaxed);
    } else if (level == LogLevel::Error) {
        error_count_.fetch_add(1, std::memory_order_relaxed);
    }
    if (static_cast<uint8_t>(level) < static_cast<uint8_t>(min_level_)) {
        return;
    }

    const auto now = std::chrono::system_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
    localtime_s(&tm_buf, &t);

    char ts[32];
    std::snprintf(ts, sizeof(ts), "%02d:%02d:%02d.%03d",
                  tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec, static_cast<int>(ms.count()));

    std::string line;
    line.reserve(tag.size() + message.size() + 32);
    line.push_back('[');
    line.append(ts);
    line.append("][");
    line.append(level_str(level));
    line.append("][");
    line.append(tag);
    line.append("] ");
    line.append(message);

    std::lock_guard<std::mutex> lock(mutex_);
    if (file_.is_open()) {
        file_ << line << '\n';
        file_.flush();
    }
    if (ring_.size() >= kMaxRingLines) {
        ring_.pop_front();
    }
    ring_.push_back(std::move(line));
}

std::vector<std::string> Logger::recent_lines(size_t max_count) const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::string> out;
    const size_t n = (max_count < ring_.size()) ? max_count : ring_.size();
    out.reserve(n);
    const size_t start = ring_.size() - n;
    for (size_t i = start; i < ring_.size(); ++i) {
        out.push_back(ring_[i]);
    }
    return out;
}

} // namespace a3perf
