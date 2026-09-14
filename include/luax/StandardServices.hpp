#pragma once

#include <luax/Error.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace luax {

struct StandardLibraryLimits {
    std::size_t jsonInputBytes = 1024 * 1024;
    std::size_t jsonOutputBytes = 1024 * 1024;
    std::size_t jsonDepth = 32;
    std::size_t jsonNodes = 4096;
};

/** Called on the isolate owner thread, at most once per execution segment. */
class ClockProvider {
public:
    virtual ~ClockProvider() = default;
    [[nodiscard]] virtual Result<std::int64_t> nowMilliseconds() = 0;
};

enum class LogLevel : std::uint8_t { debug, info, warn, error };
using LogFieldValue = std::variant<bool, std::int64_t, double, std::string>;
struct LogField {
    std::string key;
    LogFieldValue value;
};
/** Detached data: a sink may move this record to another thread. */
struct LogRecord {
    LogLevel level = LogLevel::info;
    std::uint32_t moduleSlot = 0;
    std::uint32_t moduleGeneration = 0;
    std::string event;
    std::vector<LogField> fields;
};
class LogSink {
public:
    virtual ~LogSink() = default;
    /** Must not block. False means dropped; it is counted but not returned to scripts. */
    [[nodiscard]] virtual bool tryEmit(LogRecord record) = 0;
};
struct StandardServices {
    std::shared_ptr<ClockProvider> clock;
    std::shared_ptr<LogSink> log;
};

} // namespace luax
