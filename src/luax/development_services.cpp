#include <luax/DevelopmentServices.hpp>
#include <array>
#include <chrono>
#include <condition_variable>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <optional>
#include <thread>
#include <type_traits>

namespace luax {
namespace {
class SystemClock final : public ClockProvider {
public:
    Result<std::int64_t> nowMilliseconds() override {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::system_clock::now().time_since_epoch())
            .count();
    }
};
class StderrLogSink final : public LogSink {
public:
    StderrLogSink() : worker_([this] { drain(); }) {}
    ~StderrLogSink() override {
        {
            std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        ready_.notify_one();
        worker_.join();
    }
    bool tryEmit(LogRecord record) override {
        const auto bytes = recordBytes(record);
        if (bytes > maxQueuedBytes)
            return false;
        std::unique_lock lock(mutex_, std::try_to_lock);
        if (!lock || stopping_ || size_ == queue_.size() || bytes > maxQueuedBytes - queuedBytes_)
            return false;
        queue_[(head_ + size_) % queue_.size()].emplace(std::move(record));
        ++size_;
        queuedBytes_ += bytes;
        lock.unlock();
        ready_.notify_one();
        return true;
    }

private:
    static constexpr std::size_t maxQueuedBytes = 1024 * 1024;
    static std::size_t recordBytes(const LogRecord& record) noexcept {
        std::size_t bytes = sizeof(LogRecord);
        auto add = [&](std::size_t count) {
            bytes = count > maxQueuedBytes - bytes ? maxQueuedBytes + 1 : bytes + count;
        };
        if (record.event.capacity() > maxQueuedBytes - bytes)
            return maxQueuedBytes + 1;
        add(record.event.capacity());
        if (record.fields.capacity() > (maxQueuedBytes - bytes) / sizeof(LogField))
            return maxQueuedBytes + 1;
        add(record.fields.capacity() * sizeof(LogField));
        for (const auto& field : record.fields) {
            if (bytes > maxQueuedBytes)
                return bytes;
            add(field.key.capacity());
            if (bytes > maxQueuedBytes)
                return bytes;
            if (const auto* value = std::get_if<std::string>(&field.value))
                add(value->capacity());
        }
        return bytes;
    }
    static void quoted(std::string_view value) {
        constexpr char hex[] = "0123456789abcdef";
        std::cerr.put('"');
        for (unsigned char c : value) {
            if (c == '"' || c == '\\') {
                std::cerr.put('\\');
                std::cerr.put(static_cast<char>(c));
            } else if (c < 32 || c == 127) {
                std::cerr << "\\u00" << hex[c >> 4] << hex[c & 15];
            } else
                std::cerr.put(static_cast<char>(c));
        }
        std::cerr.put('"');
    }
    static void print(const LogRecord& record) {
        constexpr std::array<const char*, 4> levels{"debug", "info", "warn", "error"};
        const auto index = static_cast<std::size_t>(record.level);
        std::cerr << '[' << (index < levels.size() ? levels[index] : "unknown") << "] ";
        quoted(record.event);
        for (const auto& field : record.fields) {
            std::cerr << ' ';
            quoted(field.key);
            std::cerr << '=';
            std::visit(
                [](const auto& value) {
                    using T = std::decay_t<decltype(value)>;
                    if constexpr (std::is_same_v<T, std::string>)
                        quoted(value);
                    else if constexpr (std::is_same_v<T, bool>)
                        std::cerr << (value ? "true" : "false");
                    else
                        std::cerr << std::setprecision(17) << value;
                },
                field.value);
        }
        std::cerr << '\n';
    }
    void drain() noexcept {
        for (;;) {
            std::optional<LogRecord> record;
            {
                std::unique_lock lock(mutex_);
                ready_.wait(lock, [&] { return stopping_ || size_ != 0; });
                if (size_ == 0)
                    return;
                record = std::move(queue_[head_]);
                queue_[head_].reset();
                queuedBytes_ -= recordBytes(*record);
                head_ = (head_ + 1) % queue_.size();
                --size_;
            }
            try {
                print(*record);
            } catch (...) { /* Diagnostic output never terminates the tool. */
            }
        }
    }
    std::mutex mutex_;
    std::condition_variable ready_;
    std::array<std::optional<LogRecord>, 256> queue_{};
    std::size_t head_ = 0, size_ = 0;
    std::size_t queuedBytes_ = 0;
    bool stopping_ = false;
    std::thread worker_;
};
} // namespace
StandardServices makeDevelopmentStandardServices() {
    return {std::make_shared<SystemClock>(), std::make_shared<StderrLogSink>()};
}
} // namespace luax
