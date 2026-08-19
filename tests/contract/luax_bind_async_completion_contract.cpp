#include <luax/Runtime.hpp>
#include <luax/bind/Bind.hpp>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>

struct ForgedCompletionHandle {
    luax::ObjectHandle value;
};

template <> struct luax::bind::ValueCodec<ForgedCompletionHandle> {
    static constexpr luax::HostValueShape descriptor_shape{luax::HostValueShapeKind::integer, {}, false};

    [[nodiscard]] static luax::Status encode(luax::bind::ReturnSink& sink,
                                             ForgedCompletionHandle completion,
                                             luax::bind::EncodeContext& context) noexcept {
        return sink.push(luax::OwnedValue::objectHandle(completion.value), context);
    }
};

namespace {

using Completion = std::expected<std::tuple<std::int64_t, std::string>, luax::Error>;
using AsyncOperation = luax::bind::AsyncReturn<Completion>;
using Encoder = luax::bind::AsyncCompletionEncoder<AsyncOperation>;

static_assert(luax::bind::CompletionPacketEncodable<Completion>);
static_assert(luax::bind::CompletionPacketEncodable<std::int64_t>);
static_assert(!luax::bind::CompletionPacketEncodable<std::string_view>);
static_assert(!luax::bind::CompletionPacketEncodable<luax::OwnedValue>);
static_assert(!std::is_copy_constructible_v<luax::bind::AsyncCompletionPacket>);
static_assert(std::is_nothrow_move_constructible_v<luax::bind::AsyncCompletionPacket>);
static_assert(!std::is_copy_constructible_v<Encoder>);

[[noreturn]] void fail(std::string_view message) {
    std::cerr << "Luax Bind detached async completion contract failed: " << message << '\n';
    std::exit(1);
}

void require(bool condition, std::string_view message) {
    if (!condition) {
        fail(message);
    }
}

template <typename T>
void requireCode(const luax::Result<T>& result, luax::ErrorCode code, std::string_view message) {
    require(!result && result.error().code() == code, message);
}

class BoundedOwnerQueue {
public:
    [[nodiscard]] bool tryPush(luax::bind::AsyncCompletionPacket packet) noexcept {
        std::scoped_lock lock(mutex_);
        if (size_ == slots_.size()) {
            return false;
        }
        slots_[(head_ + size_) % slots_.size()].emplace(std::move(packet));
        ++size_;
        return true;
    }

    [[nodiscard]] std::optional<luax::bind::AsyncCompletionPacket> tryPop() noexcept {
        std::scoped_lock lock(mutex_);
        if (size_ == 0) {
            return std::nullopt;
        }
        auto packet = std::move(slots_[head_]);
        slots_[head_].reset();
        head_ = (head_ + 1) % slots_.size();
        --size_;
        return packet;
    }

private:
    std::mutex mutex_;
    std::array<std::optional<luax::bind::AsyncCompletionPacket>, 2> slots_;
    std::size_t head_ = 0;
    std::size_t size_ = 0;
};

// This is the complete foreign-thread surface: typed completion, detached encoder, and queue only.
void produceCompletion(Encoder encoder, Completion completion, BoundedOwnerQueue& queue,
                       std::atomic<bool>& pushed) noexcept {
    pushed.store(queue.tryPush(encoder.encode(std::move(completion))), std::memory_order_release);
}

void enqueueOnForeignThread(const luax::bind::AsyncCompletionLimits& limits, Completion completion,
                            BoundedOwnerQueue& queue) {
    std::atomic<bool> pushed = false;
    std::jthread producer(produceCompletion, Encoder(limits), std::move(completion), std::ref(queue),
                          std::ref(pushed));
    producer.join();
    require(pushed.load(std::memory_order_acquire), "bounded owner queue accepts completion");
}

[[nodiscard]] luax::ExecutionSuspended suspend(luax::Isolate& isolate, luax::FunctionHandle function) {
    auto step = isolate.dispatch(function);
    require(step.has_value(), "dispatch async completion probe");
    auto* pending = std::get_if<luax::ExecutionSuspended>(&*step);
    require(pending != nullptr && pending->continuation.valid(), "probe publishes continuation");
    return std::move(*pending);
}

[[nodiscard]] luax::bind::AsyncCompletionPacket pop(BoundedOwnerQueue& queue) {
    auto packet = queue.tryPop();
    require(packet.has_value(), "owner dequeues completion packet");
    return std::move(*packet);
}

} // namespace

int main() {
    luax::RuntimeConfig config;
    config.maxResults = 2;
    config.maxResultStringBytes = 16;
    config.maxResultBufferBytes = 16;
    config.maxDiagnosticBytes = 12;
    config.awaitRequests.transferValue.maxTotalBytes = 128;
    config.awaitRequests.transferValue.maxNodes = 8;
    config.awaitRequests.transferValue.maxStringBytes = 16;
    config.awaitRequests.transferValue.maxBufferBytes = 16;

    auto limits = luax::bind::AsyncCompletionLimits::fromRuntimeConfig(config);
    require(limits.has_value() && limits->maxResults == config.maxResults &&
                limits->transferValues.maxTotalBytes == config.awaitRequests.transferValue.maxTotalBytes,
            "producer limits snapshot Runtime configuration");

    auto runtime = luax::Runtime::create(config);
    require(runtime.has_value(), "runtime creation");
    auto isolate = (*runtime)->createIsolate();
    require(isolate.has_value(), "isolate creation");

    constexpr std::string_view source = R"lua(
        function completion_probe()
            local value, text = async_completion()
            return value + 1, text .. "!"
        end
        return true
    )lua";
    auto module = isolate->compile(source, "=(bind-detached-completion)");
    require(module.has_value(), "module compilation");
    auto bound = luax::bind::function([]() -> AsyncOperation {
        return AsyncOperation(luax::AwaitRequest{luax::RepositoryAwait{
            "players", "load", luax::TransferValue::integer(7)}}, 9);
    });
    require(isolate->registerHostFunction(*module, "async_completion", std::move(bound)).has_value(),
            "async completion registration");
    require(isolate->call(*module).has_value(), "module initialization");
    auto function = isolate->findFunction(*module, "completion_probe");
    require(function.has_value(), "find completion probe");

    BoundedOwnerQueue queue;

    const luax::ExecutionSuspended successPending = suspend(*isolate, *function);
    enqueueOnForeignThread(*limits, Completion(std::in_place, std::int64_t{41}, std::string("ready")), queue);
    auto successPacket = pop(queue);
    require(successPacket.kind() == luax::bind::AsyncCompletionPacketKind::values &&
                successPacket.values().size() == 2 && successPacket.stats().resultCount == 2 &&
                successPacket.stats().logicalBytes <= limits->transferValues.maxTotalBytes,
            "typed tuple becomes a bounded TransferValue packet");
    auto success = isolate->resume(successPending.continuation, successPacket.values());
    require(success.has_value() && std::holds_alternative<luax::ExecutionCompleted>(*success),
            "owner resumes successful detached completion");
    const auto& successValues = std::get<luax::ExecutionCompleted>(*success).result.values;
    require(successValues.size() == 2 && successValues[0].integerIf() != nullptr &&
                *successValues[0].integerIf() == 42 && successValues[1].stringIf() != nullptr &&
                *successValues[1].stringIf() == "ready!",
            "strict completion values reach the existing Luax frame");

    const luax::ExecutionSuspended duplicatePending = suspend(*isolate, *function);
    enqueueOnForeignThread(*limits, Completion(std::in_place, std::int64_t{6}, std::string("first")), queue);
    enqueueOnForeignThread(*limits, Completion(std::in_place, std::int64_t{7}, std::string("second")), queue);
    auto firstPacket = pop(queue);
    auto duplicatePacket = pop(queue);
    require(isolate->resume(duplicatePending.continuation, firstPacket.values()).has_value(),
            "first queued completion wins");
    requireCode(isolate->resume(duplicatePending.continuation, duplicatePacket.values()),
                luax::ErrorCode::stale_handle, "duplicate packet loses M6 arbitration");

    const luax::ExecutionSuspended latePending = suspend(*isolate, *function);
    enqueueOnForeignThread(*limits, Completion(std::in_place, std::int64_t{8}, std::string("late")), queue);
    require(isolate->cancel(latePending.continuation).has_value(), "owner cancellation wins before dequeue");
    auto latePacket = pop(queue);
    requireCode(isolate->resume(latePending.continuation, latePacket.values()), luax::ErrorCode::stale_handle,
                "late completion loses M6 arbitration");

    const luax::ExecutionSuspended failedPending = suspend(*isolate, *function);
    auto cause = std::make_shared<const luax::Error>(luax::ErrorCode::invalid_state,
                                                     luax::ErrorPhase::execution, "nested cause");
    Completion failed = std::unexpected(luax::Error(
        luax::ErrorCode::runtime_error, luax::ErrorPhase::execution, "repository unavailable",
        luax::StopReason::runtime_fault, "repository", luax::SourceLocation{"service.cpp", 7, 3}, cause));
    enqueueOnForeignThread(*limits, std::move(failed), queue);
    auto failurePacket = pop(queue);
    const auto* failure = failurePacket.failureIf();
    require(failure != nullptr && failure->code() == luax::ErrorCode::runtime_error &&
                failure->message() == "repository u" && failure->logicalBytes() == failurePacket.stats().errorBytes,
            "terminal error fields are detached and byte bounded");
    luax::Error ownerError = failure->toError();
    require(!ownerError.cause(), "shared Error cause does not cross the owner queue");
    require(isolate->cancel(failedPending.continuation, std::move(ownerError)).has_value(),
            "owner applies detached failure through existing cancellation");
    requireCode(isolate->cancel(failedPending.continuation, failure->toError()),
                luax::ErrorCode::stale_handle, "duplicate failure loses M6 arbitration");

    const luax::ExecutionSuspended limitedPending = suspend(*isolate, *function);
    enqueueOnForeignThread(
        *limits,
        Completion(std::in_place, std::int64_t{1}, std::string("completion string exceeds the frozen limit")), queue);
    auto limitedPacket = pop(queue);
    require(limitedPacket.failureIf() != nullptr &&
                limitedPacket.failureIf()->code() == luax::ErrorCode::resource_limit &&
                limitedPacket.failureIf()->stopReason() == luax::StopReason::memory_limit,
            "producer-side result limits become a bounded failure packet");
    require(isolate->cancel(limitedPending.continuation, limitedPacket.failureIf()->toError()).has_value(),
            "owner releases a completion rejected before enqueue materialization");

    const luax::ExecutionSuspended malformedPending = suspend(*isolate, *function);
    Completion malformed = std::unexpected(luax::Error(
        luax::ErrorCode::invalid_state, luax::ErrorPhase::execution, "invalid completed terminal",
        luax::StopReason::completed));
    enqueueOnForeignThread(*limits, std::move(malformed), queue);
    auto malformedPacket = pop(queue);
    require(malformedPacket.failureIf() != nullptr &&
                malformedPacket.failureIf()->code() == luax::ErrorCode::invalid_argument &&
                malformedPacket.failureIf()->stopReason() == luax::StopReason::runtime_fault,
            "non-terminal Task error is normalized to an applicable failure");
    require(isolate->cancel(malformedPending.continuation, malformedPacket.failureIf()->toError()).has_value(),
            "normalized failure terminates through existing M6 arbitration");

    luax::bind::AsyncCompletionEncoder<luax::bind::AsyncReturn<void>> voidEncoder(*limits);
    auto emptyPacket = voidEncoder.encode();
    require(emptyPacket.succeeded() && emptyPacket.values().empty(),
            "void completion becomes an empty values packet");
    require(queue.tryPush(voidEncoder.encode()) && queue.tryPush(voidEncoder.encode()) &&
                !queue.tryPush(voidEncoder.encode()),
            "bounded queue rejects overload without caller-thread fallback");
    (void)pop(queue);
    (void)pop(queue);

    auto transferBounded = *limits;
    transferBounded.maxResultStringBytes = 64;
    transferBounded.transferValues.maxStringBytes = 64;
    transferBounded.transferValues.maxTotalBytes = 16;
    Encoder transferEncoder(std::move(transferBounded));
    auto transferRejected = transferEncoder.encode(
        Completion(std::in_place, std::int64_t{1}, std::string("total")));
    require(transferRejected.failureIf() != nullptr &&
                transferRejected.failureIf()->code() == luax::ErrorCode::resource_limit,
            "TransferValue total bytes are checked before detached payload copies");

    auto bufferBounded = *limits;
    bufferBounded.maxResultBufferBytes = 2;
    luax::bind::AsyncCompletionEncoder<luax::bind::AsyncReturn<luax::Buffer>> bufferEncoder(
        std::move(bufferBounded));
    auto bufferRejected = bufferEncoder.encode(
        luax::Buffer{std::byte{1}, std::byte{2}, std::byte{3}});
    require(bufferRejected.failureIf() != nullptr &&
                bufferRejected.failureIf()->code() == luax::ErrorCode::resource_limit,
            "result buffer bytes are bounded before packet construction");

    luax::bind::AsyncCompletionEncoder<luax::bind::AsyncReturn<ForgedCompletionHandle>> forgedEncoder(*limits);
    auto forgedRejected = forgedEncoder.encode(
        ForgedCompletionHandle{{{0x464f'5247U, 1}, 0, 1, 1, 1, 1}});
    require(forgedRejected.failureIf() != nullptr &&
                forgedRejected.failureIf()->code() == luax::ErrorCode::unsupported_value,
            "misdeclared custom codec cannot leak an object handle into a packet");

    auto metrics = isolate->metricsSnapshot();
    require(metrics.has_value() && metrics->continuation.activeContinuations == 0 &&
                metrics->continuation.pendingTurns == 0 && metrics->continuation.retainedBytes == 0 &&
                metrics->continuation.suspendedTurns == 6 && metrics->continuation.completedWins == 2 &&
                metrics->continuation.cancelledWins == 1 && metrics->continuation.failedWins == 3 &&
                metrics->continuation.terminalLosses == 3 &&
                metrics->continuation.continuationReleases == 6,
            "detached packets reuse M6 winner/loser and exactly-once release metrics");

    require(isolate->close().has_value(), "isolate close");
    require((*runtime)->shutdown().has_value(), "runtime shutdown");
    std::cout << "Luax Bind detached async completion contract passed\n";
    return 0;
}
