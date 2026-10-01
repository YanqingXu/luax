#pragma once
#include "execution.hpp"
#include <compare>
#include <memory>

namespace reference {
inline constexpr luax::TypeTag instanceTag{103, 1}, invocationTag{104, 1}, ticketTag{105, 1};
struct ConcurrentConfig {
    std::size_t instances = 4, workers = 2, maxRequests = 64, requestBytes = 65536;
    std::size_t jobCapacity = 16, jobBytes = 65536, completionCapacity = 8, completionBytes = 65536;
    std::size_t dedupCapacity = 64, dedupBytes = 65536;
    std::size_t maxAwaitRounds = 64;
};
struct ScheduledRequest {
    Request request;
    std::int64_t delayMs = 0, timeoutMs = 5000;
    bool duplicateCompletion = false;
    std::string entrypoint = "grant";
};
struct CompletionRoute {
    std::uint64_t epoch = 0, instance = 0, invocation = 0, request = 0;
    std::uint64_t awaitSeq = 0;
    auto operator<=>(const CompletionRoute&) const = default;
};
struct ConcurrentCompletion {
    CompletionRoute route;
    std::vector<TV> values;
    bool repositoryFailure = false;
};
// All methods, snapshots and destruction belong to the creating owner thread.
// Foreign workers only receive immutable snapshots and detached completion routes/values.
class ConcurrentHost {
public:
    ConcurrentHost(std::filesystem::path assets, ConcurrentConfig config = {}, bool replay = false, bool echo = true,
                   bool recordEvents = true);
    ~ConcurrentHost();
    ConcurrentHost(const ConcurrentHost&) = delete;
    ConcurrentHost& operator=(const ConcurrentHost&) = delete;
    std::uint64_t submit(ScheduledRequest request);
    void cancel(std::uint64_t request);
    void advance(std::uint64_t nowMs);
    void poll();
    void complete(ConcurrentCompletion completion);
    void wait();
    bool idle() const;
    bool canPrepare(std::uint64_t epoch) const;
    bool prepare(std::uint64_t epoch);
    bool shadow(const Request& request = {}, std::string_view entrypoint = "grant");
    bool activate();
    bool commitReload();
    bool rollback();
    void collect();
    void shutdown(std::string reason = "eof");
    void printMetrics() const;
    const TV::Array& events() const;
    TV snapshot() const;
    TV record() const;
    void applyRecordedInput(const TV& event);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
luax::TransferValueLimits concurrentRecordLimits();
void saveConcurrentRecord(const std::filesystem::path& path, const TV& record);
TV loadConcurrentRecord(const std::filesystem::path& path);
int replayConcurrent(const std::filesystem::path& assets, const TV& record);
TV tamperConcurrentRecord(const TV& record);
int runConcurrent(int argc, char** argv);
} // namespace reference
