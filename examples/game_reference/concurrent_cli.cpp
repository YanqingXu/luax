#include "concurrent.hpp"
#include <algorithm>
#include <atomic>
#include <charconv>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <sstream>
#include <thread>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>
#include <poll.h>
#include <unistd.h>
#endif

namespace reference {
namespace {
template <typename T> T decimalField(std::string_view value) {
    T result{};
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
        throw std::runtime_error("invalid decimal field");
    return result;
}
struct Options {
    ConcurrentConfig config;
    std::int64_t delayMs = 0, timeoutMs = 5000;
    std::optional<std::filesystem::path> record;
    std::string entrypoint = "grant";
};
Options options(int argc, char** argv, int first, bool overload) {
    Options result;
    if (overload) {
        result.config.instances = result.config.workers = 2;
        result.config.maxRequests = 4;
        result.config.jobCapacity = 2;
        result.config.completionCapacity = 1;
        result.config.completionBytes = 128;
        result.config.dedupCapacity = 8;
    }
    for (int i = first; i < argc; i += 2) {
        if (i + 1 >= argc)
            throw std::runtime_error("option requires a value");
        const std::string name = argv[i];
        if (name == "--entrypoint") {
            result.entrypoint = argv[i + 1];
            continue;
        }
        if (name == "--record") {
            result.record = argv[i + 1];
            continue;
        }
        if (name == "--delay-ms") {
            result.delayMs = decimalField<std::int64_t>(argv[i + 1]);
            continue;
        }
        if (name == "--timeout-ms") {
            result.timeoutMs = decimalField<std::int64_t>(argv[i + 1]);
            continue;
        }
        std::size_t* destination = nullptr;
        if (name == "--max-await-rounds")
            destination = &result.config.maxAwaitRounds;
        else if (name == "--instances")
            destination = &result.config.instances;
        else if (name == "--workers")
            destination = &result.config.workers;
        else if (name == "--max-requests")
            destination = &result.config.maxRequests;
        else if (name == "--request-bytes")
            destination = &result.config.requestBytes;
        else if (name == "--job-capacity")
            destination = &result.config.jobCapacity;
        else if (name == "--job-bytes")
            destination = &result.config.jobBytes;
        else if (name == "--completion-capacity")
            destination = &result.config.completionCapacity;
        else if (name == "--completion-bytes")
            destination = &result.config.completionBytes;
        else if (name == "--dedup-capacity")
            destination = &result.config.dedupCapacity;
        else if (name == "--dedup-bytes")
            destination = &result.config.dedupBytes;
        if (!destination)
            throw std::runtime_error("unknown concurrent option: " + name);
        *destination = decimalField<std::size_t>(argv[i + 1]);
    }
    if (result.delayMs < 0 || result.delayMs > 2000 || result.timeoutMs < 1 || result.timeoutMs > 60000)
        throw std::runtime_error("invalid delay or timeout option");
    return result;
}
// The input thread owns only bounded strings. No runtime, isolate, request state or completion is shared with it.
class InputReader {
public:
    InputReader() : reader_([this] { read(); }) {}
    ~InputReader() {
        stop();
    }
    void stop() {
        {
            std::lock_guard lock(mutex_);
            stop_.store(true);
        }
        space_.notify_all();
        if (reader_.joinable())
            reader_.join();
    }
    std::optional<std::string> take() {
        std::lock_guard lock(mutex_);
        if (lines_.empty())
            return {};
        auto result = std::move(lines_.front());
        lines_.pop_front();
        space_.notify_one();
        return result;
    }
    bool done() const {
        std::lock_guard lock(mutex_);
        return eof_ && lines_.empty();
    }

private:
    void push(std::string line) {
        std::unique_lock lock(mutex_);
        space_.wait(lock, [&] { return stop_.load() || lines_.size() < 64; });
        if (!stop_.load())
            lines_.push_back(std::move(line));
    }
    void character(char c) {
        if (c == '\n') {
            if (!partial_.empty() && partial_.back() == '\r')
                partial_.pop_back();
            push(tooLong_ ? "!input_line_too_long" : std::move(partial_));
            partial_.clear();
            tooLong_ = false;
        } else if (!tooLong_) {
            if (partial_.size() == 511) {
                partial_.clear();
                tooLong_ = true;
            } else
                partial_.push_back(c);
        }
    }
    void read() noexcept {
        try {
            char bytes[512];
#ifdef _WIN32
            const auto handle = GetStdHandle(STD_INPUT_HANDLE);
            const auto type = GetFileType(handle);
            if (handle == INVALID_HANDLE_VALUE || handle == nullptr)
                throw std::runtime_error("stdin unavailable");
            while (!stop_.load()) {
                DWORD available = 0, count = 0;
                if (type == FILE_TYPE_CHAR) {
                    const auto ready = WaitForSingleObject(handle, 50);
                    if (ready == WAIT_TIMEOUT)
                        continue;
                    if (ready != WAIT_OBJECT_0)
                        throw std::runtime_error("stdin wait failed");
                    INPUT_RECORD entry;
                    if (!ReadConsoleInputW(handle, &entry, 1, &count))
                        throw std::runtime_error("stdin console read failed");
                    if (count == 0 || entry.EventType != KEY_EVENT || !entry.Event.KeyEvent.bKeyDown)
                        continue;
                    const auto c = entry.Event.KeyEvent.uChar.UnicodeChar;
                    if (c == 4 || c == 26)
                        break;
                    if (c == 8) {
                        if (!partial_.empty())
                            partial_.pop_back();
                        continue;
                    }
                    if (c == '\r')
                        character('\n');
                    else if (c > 0 && c < 128)
                        character(static_cast<char>(c));
                    continue;
                }
                if (type == FILE_TYPE_PIPE) {
                    if (!PeekNamedPipe(handle, nullptr, 0, nullptr, &available, nullptr)) {
                        if (GetLastError() == ERROR_BROKEN_PIPE)
                            break;
                        throw std::runtime_error("stdin pipe read failed");
                    }
                    if (available == 0) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(10));
                        continue;
                    }
                } else
                    available = sizeof(bytes);
                if (!ReadFile(handle, bytes, std::min<DWORD>(available, sizeof(bytes)), &count, nullptr)) {
                    if (GetLastError() == ERROR_BROKEN_PIPE || GetLastError() == ERROR_HANDLE_EOF)
                        break;
                    throw std::runtime_error("stdin read failed");
                }
                if (count == 0)
                    break;
                for (DWORD i = 0; i < count; ++i)
                    character(bytes[i]);
            }
#else
            while (!stop_.load()) {
                pollfd input{STDIN_FILENO, POLLIN, 0};
                const auto ready = ::poll(&input, 1, 50);
                if (ready < 0) {
                    if (errno == EINTR)
                        continue;
                    throw std::runtime_error("stdin poll failed");
                }
                if (ready == 0)
                    continue;
                if ((input.revents & (POLLERR | POLLNVAL)) != 0)
                    throw std::runtime_error("stdin poll error");
                const auto count = ::read(STDIN_FILENO, bytes, sizeof(bytes));
                if (count < 0) {
                    if (errno == EINTR || errno == EAGAIN)
                        continue;
                    throw std::runtime_error("stdin read failed");
                }
                if (count == 0)
                    break;
                for (ssize_t i = 0; i < count; ++i)
                    character(bytes[i]);
            }
#endif
            if (!partial_.empty() || tooLong_)
                character('\n');
        } catch (...) {
            push("!stdin_read_failed");
        }
        std::lock_guard lock(mutex_);
        eof_ = true;
    }
    std::atomic<bool> stop_{false};
    mutable std::mutex mutex_;
    std::condition_variable space_;
    std::deque<std::string> lines_;
    std::string partial_;
    bool tooLong_ = false, eof_ = false;
    std::thread reader_;
};
bool command(ConcurrentHost& host, const std::string& line, const Options& opts) {
    if (line == "!stdin_read_failed")
        throw std::runtime_error("stdin read failed");
    if (line == "!input_line_too_long") {
        std::cerr << "input rejected: line exceeds 511 bytes\n";
        return true;
    }
    std::istringstream input(line);
    std::vector<std::string> words;
    std::string word;
    while (input >> word)
        words.push_back(std::move(word));
    if (words.empty())
        return true;
    const auto& name = words[0];
    if (name == "quit" && words.size() == 1)
        return false;
    if (name == "metrics" && words.size() == 1) {
        host.printMetrics();
        return true;
    }
    if (name == "prepare" && words.size() == 2) {
        (void)host.prepare(decimalField<std::uint64_t>(words[1]));
        return true;
    }
    if (name == "cancel" && words.size() == 2) {
        host.cancel(decimalField<std::uint64_t>(words[1]));
        return true;
    }
    if (words.size() == 1) {
        if (name == "shadow") {
            (void)host.shadow({}, opts.entrypoint);
            return true;
        }
        if (name == "activate") {
            (void)host.activate();
            return true;
        }
        if (name == "commit") {
            (void)host.commitReload();
            return true;
        }
        if (name == "rollback") {
            (void)host.rollback();
            return true;
        }
        if (name == "collect") {
            host.collect();
            return true;
        }
    }
    const std::size_t first = name == "request" || name == "request-error" ? 1 : 0;
    const auto count = words.size() - first;
    if (count != 3 && count != 5 && count != 7)
        throw std::runtime_error(
            "expected PLAYER REQUEST AMOUNT [SEED CLOCK [DELAY_MS TIMEOUT_MS]], or a control command");
    ScheduledRequest spec;
    spec.entrypoint = opts.entrypoint;
    spec.request.player.bits = decimalField<std::uint64_t>(words[first]);
    spec.request.id.bits = decimalField<std::uint64_t>(words[first + 1]);
    spec.request.amount = decimalField<std::int64_t>(words[first + 2]);
    spec.request.failAfterStage = name == "request-error";
    spec.delayMs = opts.delayMs;
    spec.timeoutMs = opts.timeoutMs;
    if (count >= 5) {
        spec.request.seed = decimalField<std::int64_t>(words[first + 3]);
        spec.request.clock = decimalField<std::int64_t>(words[first + 4]);
    }
    if (count == 7) {
        spec.delayMs = decimalField<std::int64_t>(words[first + 5]);
        spec.timeoutMs = decimalField<std::int64_t>(words[first + 6]);
    }
    (void)host.submit(spec);
    return true;
}
std::uint64_t elapsed(std::chrono::steady_clock::time_point start) {
    return static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
}
void save(const Options& opts, const ConcurrentHost& host) {
    if (opts.record) {
        saveConcurrentRecord(*opts.record, host.record());
        std::cout << "concurrent record=" << opts.record->string() << " events=" << host.events().size() << '\n';
    }
}
void serve(const std::filesystem::path& assets, const Options& opts) {
    ConcurrentHost host(assets, opts.config, false, true, opts.record.has_value());
    InputReader reader;
    const auto start = std::chrono::steady_clock::now();
    bool quit = false;
    while (!quit) {
        host.advance(elapsed(start));
        for (int i = 0; i < 32; ++i) {
            auto line = reader.take();
            if (!line)
                break;
            // Syntax errors are recoverable; owner/runtime/journal failures terminate with RAII cleanup.
            try {
                if (!command(host, *line, opts)) {
                    quit = true;
                    break;
                }
            } catch (const std::runtime_error& error) {
                const std::string message = error.what();
                if (message.starts_with("invalid decimal") || message.starts_with("expected ") ||
                    message.starts_with("delay_ms"))
                    std::cerr << "input rejected: " << message << '\n';
                else
                    throw;
            }
        }
        host.advance(elapsed(start));
        host.poll();
        std::cout.flush();
        if (reader.done() && host.idle())
            break;
        if (!quit)
            host.wait();
    }
    reader.stop();
    host.shutdown(quit ? "quit" : "eof");
    host.printMetrics();
    save(opts, host);
}
ScheduledRequest sample(unsigned player, unsigned request, std::int64_t delay = 0, std::int64_t timeout = 1500) {
    ScheduledRequest spec;
    spec.request.player.bits += player;
    spec.request.id.bits += request;
    spec.request.seed += request;
    spec.request.clock += request;
    spec.delayMs = delay;
    spec.timeoutMs = timeout;
    return spec;
}
void require(bool condition, std::string_view message) {
    if (!condition)
        throw std::runtime_error(std::string(message));
}
std::uint64_t counter(const TV& snapshot, std::string_view name) {
    return static_cast<std::uint64_t>(integer(field(field(snapshot, "counters"), name)));
}
void assertScenario(const ConcurrentHost& host) {
    const Request base;
    std::size_t fast = SIZE_MAX, slow = SIZE_MAX, samePlayer = SIZE_MAX;
    bool staleDuringRetry = false, rollbackPending = false, commitPending = false, oldCollected = false,
         scriptFailed = false;
    unsigned slowEffects = 0;
    for (std::size_t i = 0; i < host.events().size(); ++i) {
        const auto& event = host.events()[i];
        const auto kind = text(field(event, "kind"));
        const auto& data = field(event, "data");
        if (kind == "terminal") {
            const auto id = tagBits(field(data, "request"), requestTag);
            const auto& outcome = field(data, "outcome");
            const auto& effects = array(field(outcome, "effects"));
            if (id == base.id.bits) {
                slow = i;
                slowEffects += static_cast<unsigned>(effects.size());
            }
            if (id == base.id.bits + 2)
                fast = i;
            if (id == base.id.bits + 3 || (id == base.id.bits + 4 && text(field(outcome, "failure")) == "cancelled"))
                require(effects.empty() && stateFrom(field(data, "after")) == State{}, "cancel/timeout modified state");
            if (id == base.id.bits + 8) {
                scriptFailed = !text(field(outcome, "failure")).empty() && effects.empty() &&
                               stateFrom(field(data, "after")) == State{};
            }
        } else if (kind == "dispatch" &&
                   tagBits(field(field(data, "route"), "request"), requestTag) == base.id.bits + 1)
            samePlayer = i;
        else if (kind == "completion_dropped" &&
                 tagBits(field(field(data, "route"), "request"), requestTag) == base.id.bits + 4)
            staleDuringRetry |= boolean(field(data, "current_pending"));
        else if (kind == "roles") {
            std::uint64_t pending = 0;
            for (const auto& pool : array(field(field(data, "roles"), "resident")))
                pending += static_cast<std::uint64_t>(integer(field(pool, "pending")));
            if (text(field(data, "action")) == "rollback")
                rollbackPending |= pending != 0;
            if (text(field(data, "action")) == "commit")
                commitPending |= pending != 0;
        } else if (kind == "collected" && integer(data) == 1)
            oldCollected = true;
    }
    const auto snapshot = host.snapshot();
    require(fast < slow && slow < samePlayer, "fast request or same-player ordering incorrect");
    require(slowEffects == 1 && counter(snapshot, "cache_hits") == 1 && counter(snapshot, "coalesced") == 1,
            "idempotency did not commit once");
    require(staleDuringRetry && counter(snapshot, "stale_completions") >= 2 &&
                counter(snapshot, "duplicate_completions") >= 1,
            "completion route did not isolate late/duplicate results");
    require(rollbackPending && commitPending && oldCollected && scriptFailed,
            "generation lifetime or error discard incorrect");
    require(counter(snapshot, "peak_inflight") >= 2 && integer(field(snapshot, "pending")) == 0 &&
                array(field(field(snapshot, "roles"), "resident")).empty(),
            "concurrency or shutdown release incorrect");
}
void scenario(const std::filesystem::path& assets, const Options& opts, bool overload) {
    if (!overload)
        require(opts.config.instances >= 4 && opts.config.workers >= 2 && opts.config.maxRequests >= 8 &&
                    opts.config.jobCapacity >= 8 && opts.config.jobBytes >= 8 * 256 &&
                    opts.config.requestBytes >= 8192 && opts.config.dedupCapacity >= 8 &&
                    opts.config.dedupBytes >= 8192,
                "concurrent demo needs >=4 instances, >=2 workers, >=8 requests/jobs/cache entries and adequate byte "
                "budgets; serve accepts smaller limits");
    ConcurrentHost host(assets, opts.config);
    const auto start = std::chrono::steady_clock::now();
    if (overload) {
        for (unsigned i = 0; i < 6; ++i)
            (void)host.submit(sample(i, i, 100));
        while (!host.idle()) {
            host.advance(elapsed(start));
            host.poll();
            host.wait();
        }
        host.shutdown("overload-demo");
        host.printMetrics();
        const auto snapshot = host.snapshot();
        require(counter(snapshot, "rejected") >= 2 && counter(snapshot, "effects") == counter(snapshot, "success"),
                "bounded admission failed");
        std::cout << "overload demo bounded=1 rejected=" << counter(snapshot, "rejected") << '\n';
        save(opts, host);
        return;
    }
    auto slow = sample(0, 0, 220);
    slow.duplicateCompletion = true;
    (void)host.submit(slow);
    (void)host.submit(sample(0, 1));
    (void)host.submit(slow);
    (void)host.submit(sample(1, 2));
    (void)host.submit(sample(2, 3, 250, 80));
    (void)host.submit(sample(3, 4, 200));
    bool cancelled = false, activated = false, rolledBack = false, committed = false;
    while (!committed || !host.idle()) {
        const auto time = elapsed(start);
        host.advance(time);
        if (!cancelled && time >= 10) {
            host.cancel(sample(3, 4).request.id.bits);
            (void)host.submit(sample(3, 4, 350));
            cancelled = true;
        }
        if (!activated && time >= 25) {
            require(host.prepare(2) && host.shadow() && host.activate(), "first activation failed");
            (void)host.submit(sample(4, 5));
            activated = true;
        }
        if (!rolledBack && time >= 45 && activated) {
            require(host.rollback(), "rollback failed");
            rolledBack = true;
        }
        if (!committed && time >= 450 && rolledBack && host.canPrepare(2)) {
            (void)host.submit(sample(5, 6, 400));
            require(host.prepare(2) && host.shadow() && host.activate() && host.commitReload(),
                    "second activation/commit failed");
            (void)host.submit(sample(0, 7));
            (void)host.submit(slow);
            auto error = sample(6, 8);
            error.request.failAfterStage = true;
            (void)host.submit(error);
            committed = true;
        }
        host.advance(elapsed(start));
        host.poll();
        host.wait();
        require(elapsed(start) < 5000, "concurrent demo did not drain");
    }
    host.shutdown("concurrent-demo");
    host.printMetrics();
    assertScenario(host);
    save(opts, host);
    std::cout
        << "concurrent demo nonblocking=1 same_player_serial=1 idempotent=1 late_ignored=1 generations_released=1\n";
}
void multiScenario(const std::filesystem::path& assets, const Options& opts) {
    require(opts.config.instances >= 2 && opts.config.maxAwaitRounds >= 3,
            "multiawait demo needs two instances and three Await rounds");
    ConcurrentHost host(assets, opts.config);
    const auto start = std::chrono::steady_clock::now();
    auto old = sample(0, 0, 80);
    old.entrypoint = "grant_multi";
    old.duplicateCompletion = true;
    auto sync = sample(1, 1);
    sync.entrypoint = "probe_sync";
    (void)host.submit(old);
    (void)host.submit(sync);
    bool switched = false;
    while (!switched || !host.idle()) {
        host.advance(elapsed(start));
        if (!switched) {
            bool second = false;
            for (const auto& event : host.events())
                if (text(field(event, "kind")) == "await") {
                    const auto& route = field(field(event, "data"), "route");
                    second |= tagBits(field(route, "request"), requestTag) == old.request.id.bits &&
                              integer(field(route, "await_seq")) == 2;
                }
            if (second) {
                require(host.prepare(2) && host.shadow(old.request, "grant_multi") && host.activate() &&
                            host.commitReload(),
                        "multi-round generation transition failed");
                auto same = sample(0, 2);
                (void)host.submit(same);
                auto next = sample(2, 3, 10);
                next.entrypoint = "grant_multi";
                (void)host.submit(next);
                switched = true;
            }
        }
        host.advance(elapsed(start));
        host.poll();
        host.wait();
        require(elapsed(start) < 5000, "multiawait demo did not drain");
    }
    host.shutdown("multiawait-demo");
    host.printMetrics();
    const auto snapshot = host.snapshot();
    require(counter(snapshot, "success") == 4 && counter(snapshot, "effects") == 3 &&
                counter(snapshot, "multi_await_invocations") == 2 && counter(snapshot, "timer_waits") == 2,
            "multi-round result/commit counts differ");
    save(opts, host);
    std::cout << "multiawait demo zero_await=1 three_awaits=1 old_round_ignored=1 old_generation_completed=1\n";
}
} // namespace
int runConcurrent(int argc, char** argv) {
    const std::string mode = argv[2];
    if (mode == "concurrent-replay" && argc == 4)
        return replayConcurrent(argv[1], loadConcurrentRecord(argv[3]));
    if (mode == "concurrent-tamper" && argc == 5) {
        saveConcurrentRecord(argv[4], tamperConcurrentRecord(loadConcurrentRecord(argv[3])));
        return 0;
    }
    if (mode != "serve" && mode != "concurrent" && mode != "concurrent-record" && mode != "overload" &&
        mode != "multiawait" && mode != "multiawait-record")
        throw std::runtime_error("invalid concurrent mode or argument count");
    const bool recording = mode == "concurrent-record" || mode == "multiawait-record";
    if (recording && argc < 4)
        throw std::runtime_error("record mode requires FILE");
    auto opts = options(argc, argv, recording ? 4 : 3, mode == "overload");
    if (recording)
        opts.record = argv[3];
    if (mode == "serve")
        serve(argv[1], opts);
    else if (mode == "multiawait" || mode == "multiawait-record")
        multiScenario(argv[1], opts);
    else
        scenario(argv[1], opts, mode == "overload");
    return 0;
}
} // namespace reference
