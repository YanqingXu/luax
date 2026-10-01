#pragma once
#include "concurrent.hpp"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace reference {
inline constexpr std::uint64_t repositoryJobBytes = 96, completionHeaderBytes = 64;
class OwnerWake {
public:
    void notify() {
        cv_.notify_one();
    }
    void wait() {
        std::unique_lock lock(mutex_);
        cv_.wait_for(lock, std::chrono::milliseconds(2));
    }

private:
    std::mutex mutex_;
    std::condition_variable cv_;
};
struct CompletionQueueStats {
    std::size_t count = 0, peakCount = 0;
    std::uint64_t bytes = 0, peakBytes = 0, backpressure = 0;
};
class ConcurrentOutbox {
public:
    ConcurrentOutbox(const ConcurrentConfig& config, OwnerWake& wake)
        : capacity_(config.completionCapacity), byteLimit_(config.completionBytes), wake_(wake) {}
    bool post(ConcurrentCompletion completion) {
        auto measured = luax::validateTransferValues(completion.values);
        if (!measured)
            return false;
        const auto bytes = measured->logicalBytes + completionHeaderBytes;
        std::unique_lock lock(mutex_);
        if (bytes > byteLimit_)
            return false;
        if (!closed_ && (entries_.size() == capacity_ || bytes > byteLimit_ - stats_.bytes))
            ++stats_.backpressure;
        space_.wait(lock,
                    [&] { return closed_ || (entries_.size() < capacity_ && bytes <= byteLimit_ - stats_.bytes); });
        if (closed_)
            return false;
        entries_.emplace_back(std::move(completion), bytes);
        stats_.bytes += bytes;
        stats_.count = entries_.size();
        stats_.peakBytes = std::max(stats_.peakBytes, stats_.bytes);
        stats_.peakCount = std::max(stats_.peakCount, stats_.count);
        wake_.notify();
        return true;
    }
    std::optional<ConcurrentCompletion> take() {
        std::lock_guard lock(mutex_);
        if (entries_.empty())
            return {};
        auto entry = std::move(entries_.front());
        entries_.pop_front();
        stats_.bytes -= entry.second;
        stats_.count = entries_.size();
        space_.notify_one();
        return std::move(entry.first);
    }
    CompletionQueueStats stats() const {
        std::lock_guard lock(mutex_);
        return stats_;
    }
    void close() {
        std::lock_guard lock(mutex_);
        closed_ = true;
        entries_.clear();
        stats_.count = 0;
        stats_.bytes = 0;
        space_.notify_all();
        wake_.notify();
    }

private:
    mutable std::mutex mutex_;
    std::condition_variable space_;
    std::deque<std::pair<ConcurrentCompletion, std::uint64_t>> entries_;
    std::size_t capacity_;
    std::uint64_t byteLimit_;
    OwnerWake& wake_;
    CompletionQueueStats stats_;
    bool closed_ = false;
};
struct RepositoryJob {
    CompletionRoute route;
    State snapshot;
    std::int64_t delayMs;
    bool duplicateCompletion;
};
struct WorkerStats {
    std::size_t queued = 0, running = 0, outstanding = 0, peakQueued = 0;
    std::uint64_t queueBytes = 0, peakQueueBytes = 0;
};
class CompletionWorkers {
public:
    CompletionWorkers(const ConcurrentConfig& config, ConcurrentOutbox& outbox, OwnerWake& wake)
        : config_(config), outbox_(outbox), wake_(wake), failures_(config.workers) {
        try {
            for (std::size_t index = 0; index < config.workers; ++index)
                threads_.emplace_back([this, index] { work(index); });
        } catch (...) {
            stop();
            throw;
        }
    }
    ~CompletionWorkers() {
        stop();
    }
    bool submit(RepositoryJob job) {
        std::lock_guard lock(mutex_);
        if (closed_ || jobs_.size() >= config_.jobCapacity || repositoryJobBytes > config_.jobBytes - stats_.queueBytes)
            return false;
        jobs_.push_back(std::move(job));
        ++stats_.outstanding;
        stats_.queued = jobs_.size();
        stats_.queueBytes += repositoryJobBytes;
        stats_.peakQueued = std::max(stats_.peakQueued, stats_.queued);
        stats_.peakQueueBytes = std::max(stats_.peakQueueBytes, stats_.queueBytes);
        ready_.notify_one();
        return true;
    }
    std::optional<CompletionRoute> takeFailure() {
        std::lock_guard lock(mutex_);
        for (auto& failure : failures_)
            if (failure) {
                auto result = failure;
                failure.reset();
                ready_.notify_all();
                return result;
            }
        return {};
    }
    WorkerStats stats() const {
        std::lock_guard lock(mutex_);
        return stats_;
    }
    void stop() {
        {
            std::lock_guard lock(mutex_);
            closed_ = true;
            stats_.outstanding -= jobs_.size();
            jobs_.clear();
            stats_.queued = 0;
            stats_.queueBytes = 0;
            for (auto& failure : failures_)
                failure.reset();
        }
        outbox_.close();
        ready_.notify_all();
        wake_.notify();
        for (auto& thread : threads_)
            if (thread.joinable())
                thread.join();
    }

private:
    void work(std::size_t index) {
        for (;;) {
            RepositoryJob job;
            {
                std::unique_lock lock(mutex_);
                ready_.wait(lock, [&] { return closed_ || !jobs_.empty(); });
                if (closed_)
                    return;
                job = std::move(jobs_.front());
                jobs_.pop_front();
                stats_.queued = jobs_.size();
                stats_.queueBytes -= repositoryJobBytes;
                ++stats_.running;
                // Simulated repository latency is interruptible at shutdown.
                if (ready_.wait_for(lock, std::chrono::milliseconds(job.delayMs), [&] { return closed_; })) {
                    --stats_.running;
                    --stats_.outstanding;
                    return;
                }
            }
            try {
                ConcurrentCompletion completion{job.route,
                                                {TV::integer(job.snapshot.balance), TV::integer(job.snapshot.version)}};
                bool posted = outbox_.post(completion);
                if (posted && job.duplicateCompletion)
                    posted = outbox_.post(std::move(completion));
                if (!posted)
                    throw std::runtime_error("completion outbox rejected data");
            } catch (...) {
                std::unique_lock lock(mutex_);
                if (!closed_) {
                    failures_[index] = job.route;
                    wake_.notify();
                    ready_.wait(lock, [&] { return closed_ || !failures_[index]; });
                }
            }
            {
                std::lock_guard lock(mutex_);
                --stats_.running;
                --stats_.outstanding;
            }
            wake_.notify();
        }
    }
    ConcurrentConfig config_;
    ConcurrentOutbox& outbox_;
    OwnerWake& wake_;
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<RepositoryJob> jobs_;
    std::vector<std::optional<CompletionRoute>> failures_;
    std::vector<std::thread> threads_;
    WorkerStats stats_;
    bool closed_ = false;
};
} // namespace reference
