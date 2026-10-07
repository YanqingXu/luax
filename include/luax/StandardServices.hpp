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

/** 在隔离实例所有者线程调用，每个执行片段至多调用一次。 */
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
/** 独立数据：输出端可将此记录移动到其他线程。 */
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
    /** 不得阻塞。返回 false 表示丢弃；只计数，不向脚本返回。 */
    [[nodiscard]] virtual bool tryEmit(LogRecord record) = 0;
};
struct StandardServices {
    std::shared_ptr<ClockProvider> clock;
    std::shared_ptr<LogSink> log;
};

} // 命名空间 luax
