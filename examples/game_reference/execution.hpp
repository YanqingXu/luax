#pragma once
#include "driver.hpp"
#include <chrono>
#include <iostream>
#include <limits>
#include <optional>

namespace reference {
struct Packet {
    std::uint64_t epoch;
    std::uint64_t request;
    std::vector<luax::TransferValue> values;
};
class FixedClock final : public luax::ClockProvider {
public:
    std::int64_t value = 0;
    luax::Result<std::int64_t> nowMilliseconds() override {
        return value;
    }
};
class Generation {
public:
    Generation(const std::filesystem::path& assets, std::uint64_t epoch,
               std::shared_ptr<luax::MemoryBudgetGroup> budget = {})
        : epoch_(epoch) {
        luax::RuntimeConfig config;
        config.maxIsolates = 1;
        config.maxModulesPerIsolate = 1;
        config.memory.generation.hardLimitBytes = 64 * 1024 * 1024;
        config.memory.module.hardLimitBytes = 16 * 1024 * 1024;
        config.memory.invocation.hardLimitBytes = 4 * 1024 * 1024;
        config.memoryBudget = std::move(budget);
        config.taggedScalarTypes = {{playerTag, "PlayerId", 64}, {requestTag, "RequestId", 64}};
        config.bundlePolicy = luax::ProductionBundlePolicy{publicKey(assets), compatibility(), epoch};
        runtime_ = take(luax::Runtime::create(config));
        isolate_ = take(runtime_->createIsolate());
        driver_ = std::make_unique<ExecutionDriver>(isolate_);
        bundle_ = read(assets / ("reward_v" + std::to_string(epoch) + ".luxb"));
        module_ = take(isolate_.loadBundle(bundle_, "=reference-reward"));
        const auto manifest = luax::decodeBundleManifest(std::span(bundle_).first(luax::bundleManifestEncodedBytes));
        if (!manifest || manifest->epoch != epoch_)
            throw std::runtime_error("Bundle generation epoch mismatch");
        luax::HostNamespace profile("profile");
        auto load = profileLoad();
        requireCapability(load.descriptor().capability);
        profile.add(luax::HostNamespaceEntry::function("load", std::move(load)));
        check(isolate_.registerHostNamespace(module_, std::move(profile)));
        luax::HostNamespace reward("reward");
        auto stage = rewardStage([this](PlayerId player, std::int64_t expectedVersion,
                                        std::int64_t balance) -> luax::Status {
            if (!request_ || player.bits != request_->player.bits || expectedVersion != initial_.version)
                return std::unexpected(error("reward identity or state version mismatch"));
            if (effects_.size() >= 8 || (effects_.size() + 1) * 48 > effectLimit_)
                return std::unexpected(luax::Error(luax::ErrorCode::resource_limit, luax::ErrorPhase::execution,
                                                   "Effect staging budget exhausted", luax::StopReason::memory_limit));
            effects_.push_back({player, request_->id, expectedVersion, balance});
            return {};
        });
        requireCapability(stage.descriptor().capability);
        reward.add(luax::HostNamespaceEntry::function("stage", std::move(stage)));
        check(isolate_.registerHostNamespace(module_, std::move(reward)));
        luax::HostNamespace timer("timer");
        auto wait = timerWait();
        requireCapability(wait.descriptor().capability);
        timer.add(luax::HostNamespaceEntry::function("wait_ms", std::move(wait)));
        check(isolate_.registerHostNamespace(module_, std::move(timer)));
        clock_ = std::make_shared<FixedClock>();
        check(isolate_.configureStandardServices(module_, {clock_, {}}));
        const auto initialized = take(isolate_.call(module_));
        for (const auto& value : initialized.values)
            initialization_.push_back(detached(value));
    }
    ~Generation() {
        (void)isolate_.close();
        if (runtime_)
            (void)runtime_->shutdown();
    }
    Generation(const Generation&) = delete;
    Generation& operator=(const Generation&) = delete;
    std::uint64_t epoch() const {
        return epoch_;
    }
    const luax::Buffer& bundle() const {
        return bundle_;
    }
    bool pending() const {
        return driver_->pending();
    }
    TV identityValue() const {
        const auto hash = luax::bundleDigest(bundle_);
        return object(
            {{"epoch", TV::integer(static_cast<std::int64_t>(epoch_))},
             {"bundle", TV::buffer({hash.begin(), hash.end()})},
             {"initialization", object({{"clock", TV::integer(0)}, {"response", TV::array(initialization_)}})}});
    }
    const luax::AwaitRequest& awaiting() const {
        return driver_->awaiting();
    }
    TV awaitValue() const {
        if (!lastAwait_)
            throw std::runtime_error("no recorded Await");
        return awaitRequestValue(*lastAwait_);
    }
    Progress begin(const Request& request, State state,
                   std::optional<std::chrono::milliseconds> deadline = std::chrono::milliseconds(5000),
                   std::string_view entrypoint = "grant", std::uint64_t instructionBudget = 100000,
                   std::uint64_t nativeBudget = 100000) {
        if (request_)
            throw std::runtime_error("generation already executing");
        request_ = request;
        initial_ = state;
        effects_.clear();
        lastAwait_.reset();
        clock_->value = request.clock;
        auto function = isolate_.findFunction(module_, entrypoint);
        if (!function) {
            Outcome result;
            result.failure = function.error().message();
            result.stop = luax::StopReason::runtime_fault;
            result.execution = take(isolate_.executionSnapshot());
            result.metrics = take(isolate_.metricsSnapshot());
            request_.reset();
            return result;
        }
        const std::array values{luax::OwnedValue::taggedScalar(playerTag, request.player.bits),
                                luax::OwnedValue::taggedScalar(requestTag, request.id.bits),
                                luax::OwnedValue::integer(request.amount),
                                luax::OwnedValue::boolean(request.failAfterStage),
                                luax::OwnedValue::integer(request.seed),
                                luax::OwnedValue::integer(state.balance),
                                luax::OwnedValue::integer(state.version)};
        const std::array args{values[0].view(), values[1].view(), values[2].view(), values[3].view(),
                              values[4].view(), values[5].view(), values[6].view()};
        luax::ExecutionOptions options;
        options.limits.instructionBudget = instructionBudget;
        options.limits.nativeWorkBudget = nativeBudget;
        if (deadline)
            options.limits.deadline = std::chrono::steady_clock::now() + *deadline;
        return adapt(driver_->begin(*function, args, std::move(options)));
    }
    Packet completionMetadata() const {
        if (!pending() || !request_)
            throw std::runtime_error("no pending request");
        return {epoch_, request_->id.bits, {}};
    }
    Progress resume(Packet packet) {
        if (!pending() || !request_ || packet.epoch != epoch_ || packet.request != request_->id.bits)
            throw std::runtime_error("stale completion");
        return adapt(driver_->resume(packet.values));
    }
    Outcome cancel(luax::StopReason reason = luax::StopReason::cancelled) {
        return std::get<Outcome>(adapt(driver_->cancel(reason)));
    }

private:
    void requireCapability(std::uint64_t required) const {
        if ((required & grantedCapabilities_) != required)
            throw std::runtime_error("capability not granted");
    }
    Progress adapt(DriverProgress progress) {
        if (auto* awaiting = std::get_if<Awaiting>(&progress)) {
            lastAwait_ = awaiting->request;
            return std::move(*awaiting);
        }
        auto raw = std::get<InvocationResult>(std::move(progress));
        Outcome outcome;
        outcome.response = std::move(raw.values);
        outcome.failure = std::move(raw.failure);
        outcome.stop = raw.stop;
        outcome.execution = raw.execution;
        outcome.metrics = raw.metrics;
        if (outcome.failure.empty()) {
            // Reward adapter policy; the execution driver accepts arbitrary detached returns.
            if (outcome.response.size() != 5 ||
                outcome.response[0] != TV::taggedScalar(playerTag, request_->player.bits) ||
                outcome.response[1] != TV::taggedScalar(requestTag, request_->id.bits) ||
                !outcome.response[2].integerIf() || !outcome.response[3].integerIf() ||
                !outcome.response[4].integerIf()) {
                outcome.failure = "reward response schema mismatch";
                outcome.response.clear();
                outcome.stop = luax::StopReason::runtime_fault;
            } else
                outcome.effects = std::move(effects_);
        }
        effects_.clear();
        request_.reset();
        return outcome;
    }
    std::uint64_t epoch_;
    const std::uint64_t grantedCapabilities_ = readCapability | effectCapability | timerCapability;
    const std::size_t effectLimit_ = 4096;
    std::unique_ptr<luax::Runtime> runtime_;
    luax::Isolate isolate_;
    luax::ModuleHandle module_;
    std::unique_ptr<ExecutionDriver> driver_;
    std::shared_ptr<FixedClock> clock_;
    std::optional<Request> request_;
    State initial_;
    std::vector<Effect> effects_;
    std::optional<luax::AwaitRequest> lastAwait_;
    luax::Buffer bundle_;
    std::vector<TV> initialization_;
};
inline void commit(State& state, Outcome& outcome) {
    if (!outcome.failure.empty())
        return;
    State next = state;
    for (const auto& effect : outcome.effects) {
        if (effect.expectedVersion != next.version || next.version == std::numeric_limits<std::int64_t>::max()) {
            outcome.failure = "state commit conflict";
            outcome.stop = luax::StopReason::runtime_fault;
            outcome.effects.clear();
            outcome.response.clear();
            return;
        }
        next.balance = effect.balance;
        ++next.version;
    }
    state = next;
}
inline void print(const Request& request, const State& state, const Outcome& outcome, std::uint64_t epoch) {
    std::cout << "request=" << request.id.bits << " player=" << request.player.bits << " epoch=" << epoch
              << " trace=" << request.id.bits << " causation=0"
              << " balance=" << state.balance << " state_version=" << state.version
              << " effects=" << outcome.effects.size() << " stop=" << static_cast<unsigned>(outcome.stop)
              << " instructions=" << outcome.execution.consumedInstructions
              << " native_work=" << outcome.execution.consumedNativeWork
              << " instruction_remaining=" << outcome.execution.remainingInstructionBudget
              << " native_remaining=" << outcome.execution.remainingNativeWorkBudget
              << " heap_live=" << outcome.metrics.memory.generation.liveBytes
              << " heap_peak=" << outcome.metrics.memory.generation.peakBytes
              << " gc_work=" << outcome.metrics.gc.totalWorkUnits
              << " awaits=" << outcome.metrics.continuation.suspendedTurns
              << " await_releases=" << outcome.metrics.continuation.continuationReleases
              << " host_rejections=" << outcome.metrics.host.rejectedCharges
              << " effect_bytes=" << outcome.effects.size() * 48
              << " pending=" << outcome.metrics.continuation.activeContinuations;
    if (!outcome.failure.empty())
        std::cout << " error=" << outcome.failure;
    if (!outcome.response.empty())
        std::cout << " response_player_bits=" << outcome.response[0].taggedScalarIf()->bits
                  << " response_player_tag=" << playerTag.id << ':' << playerTag.version
                  << " response_request_bits=" << outcome.response[1].taggedScalarIf()->bits
                  << " response_request_tag=" << requestTag.id << ':' << requestTag.version;
    std::cout << '\n';
}
} // namespace reference
