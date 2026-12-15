#pragma once

#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace a3perf {

enum class LogLevel : uint8_t {
    Debug = 0,
    Info = 1,
    Warn = 2,
    Error = 3
};

class Logger {
public:
    static Logger& instance();

    void init(const std::filesystem::path& file_path, LogLevel min_level = LogLevel::Info);
    void shutdown();

    void log(LogLevel level, std::string_view tag, std::string_view message);
    void debug(std::string_view tag, std::string_view msg) { log(LogLevel::Debug, tag, msg); }
    void info(std::string_view tag, std::string_view msg) { log(LogLevel::Info, tag, msg); }
    void warn(std::string_view tag, std::string_view msg) { log(LogLevel::Warn, tag, msg); }
    void error(std::string_view tag, std::string_view msg) { log(LogLevel::Error, tag, msg); }

    std::vector<std::string> recent_lines(size_t max_count = 100) const;
    uint32_t warn_count() const noexcept { return warn_count_.load(std::memory_order_relaxed); }
    uint32_t error_count() const noexcept { return error_count_.load(std::memory_order_relaxed); }

private:
    Logger() = default;
    ~Logger();

    mutable std::mutex mutex_;
    std::ofstream file_;
    LogLevel min_level_ = LogLevel::Info;
    std::deque<std::string> ring_;
    std::atomic<uint32_t> warn_count_{0};
    std::atomic<uint32_t> error_count_{0};
    static constexpr size_t kMaxRingLines = 256;
};

} // namespace a3perf
