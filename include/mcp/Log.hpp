#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>

namespace mcp {

enum class LogLevel : int {
    Off = 0,
    Error = 1,
    Warning = 2,
    Info = 3,
    Debug = 4,
    Trace = 5
};

struct LogContext {
    std::string request_id;
    std::string method;
    std::string session_id;
    std::string peer;
};

struct LogRecord {
    LogLevel level;
    std::string_view tag;
    std::string_view message;
    const char* file;
    int line;
    const LogContext* context;
};

using LogHandler = std::function<void(const LogRecord&)>;

namespace detail {

struct LogState {
    std::mutex mtx;
    std::function<void(const LogRecord&)> handler;
    std::atomic<bool> has_handler{false};
    std::atomic<LogLevel> level{LogLevel::Off};
};

inline constexpr std::size_t kMaxLogMessageBytes = 4096;

inline std::string_view TruncateUtf8(
    std::string_view value, std::size_t limit = kMaxLogMessageBytes)
{
    if (value.size() <= limit) return value;
    std::size_t end = limit;
    while (end > 0 && (static_cast<unsigned char>(value[end]) & 0xC0) == 0x80)
        --end;
    return value.substr(0, end);
}

inline LogState& GetLogState() {
    static LogState s;
    static std::once_flag flag;
    std::call_once(flag, [] {
        auto* env = std::getenv("MCP_LOG_LEVEL");
        LogLevel lvl = LogLevel::Off;
        if (env) {
            int v = std::atoi(env);
            if (v > 0) lvl = v >= 5 ? LogLevel::Trace : static_cast<LogLevel>(v);
        }
        s.level.store(lvl);
    });
    return s;
}

inline std::string FormatLogTimestamp() {
    auto now = std::chrono::system_clock::now();
    auto tt = std::chrono::system_clock::to_time_t(now);
    std::array<char, 32> time_buf{};
    std::tm tm;
#ifdef _WIN32
    gmtime_s(&tm, &tt);
#else
    gmtime_r(&tt, &tm);
#endif
    std::strftime(time_buf.data(), time_buf.size(), "%H:%M:%S", &tm);
    return time_buf.data();
}

} // namespace detail

inline LogLevel GetLogLevel() {
    return detail::GetLogState().level.load();
}

inline void SetLogHandler(LogHandler handler) {
    auto& s = detail::GetLogState();
    std::lock_guard<std::mutex> g(s.mtx);
    s.handler = std::move(handler);
    s.has_handler.store(static_cast<bool>(s.handler));
}

inline LogHandler GetLogHandler() {
    auto& s = detail::GetLogState();
    std::lock_guard<std::mutex> g(s.mtx);
    return s.handler;
}

inline void SetLogLevel(LogLevel level) {
    detail::GetLogState().level.store(level);
}

inline void LogWrite(LogLevel level, std::string_view tag, std::string_view message) {
    if (static_cast<int>(level) > static_cast<int>(GetLogLevel())) return;

    message = detail::TruncateUtf8(message);
    LogRecord rec{level, tag, message, nullptr, 0, nullptr};

    if (detail::GetLogState().has_handler.load(std::memory_order_acquire)) {
        std::function<void(const LogRecord&)> local;
        {
            auto& s = detail::GetLogState();
            std::lock_guard<std::mutex> g(s.mtx);
            local = s.handler;
        }
        if (local) {
            try {
                local(rec);
            } catch (...) {
            }
        }
        return;
    }

    auto ts = detail::FormatLogTimestamp();

    if (!tag.empty())
        std::fprintf(stderr, "[MCP][%s][%s] %.*s\n", ts.c_str(), tag.data(),
            static_cast<int>(message.size()), message.data());
    else
        std::fprintf(stderr, "[MCP][%s] %.*s\n", ts.c_str(),
            static_cast<int>(message.size()), message.data());
}

inline void LogMessage(LogLevel level, const char* file, int line, const LogContext& ctx, const std::string& msg) {
    if (static_cast<int>(level) > static_cast<int>(GetLogLevel())) return;

    const std::string bounded_msg(detail::TruncateUtf8(msg));
    LogRecord rec{level, {}, bounded_msg, file, line, &ctx};

    if (detail::GetLogState().has_handler.load(std::memory_order_acquire)) {
        std::function<void(const LogRecord&)> local;
        {
            auto& s = detail::GetLogState();
            std::lock_guard<std::mutex> g(s.mtx);
            local = s.handler;
        }
        if (local) {
            try {
                local(rec);
            } catch (...) {
            }
        }
        return;
    }

    std::string ctx_str;
    if (!ctx.request_id.empty())
        ctx_str += " [req=" + ctx.request_id + "]";
    if (!ctx.method.empty())
        ctx_str += " [method=" + ctx.method + "]";
    if (!ctx.session_id.empty())
        ctx_str += " [session=" + ctx.session_id + "]";
    if (!ctx.peer.empty())
        ctx_str += " [peer=" + ctx.peer + "]";

    auto ts = detail::FormatLogTimestamp();
    const auto bounded_ctx = detail::TruncateUtf8(ctx_str);
    std::fprintf(stderr, "[MCP][%s]%.*s %s:%d %s\n", ts.c_str(),
        static_cast<int>(bounded_ctx.size()), bounded_ctx.data(),
        file, line, bounded_msg.c_str());
}

} // namespace mcp

#define MCP_LOG(LEVEL, msg) \
    do { \
        constexpr auto _mcp_lvl_ = ::mcp::LogLevel::LEVEL; \
        if (static_cast<int>(_mcp_lvl_) <= static_cast<int>(::mcp::GetLogLevel())) \
            ::mcp::LogWrite(_mcp_lvl_, {}, msg); \
    } while(0)

#define MCP_LOG_CTX(LEVEL, ctx, ...) \
    do { \
        if (::mcp::LogLevel::LEVEL <= ::mcp::GetLogLevel()) { \
            ::mcp::LogMessage(::mcp::LogLevel::LEVEL, __FILE__, __LINE__, ctx, __VA_ARGS__); \
        } \
    } while(0)
