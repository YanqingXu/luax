#include "concurrent.hpp"
#include "await_router.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <sstream>
#include <thread>

namespace {
using namespace reference;
void require(bool condition, std::string_view message) {
    if (!condition)
        throw std::runtime_error(std::string(message));
}
ScheduledRequest request(unsigned index, std::string entrypoint = "grant_multi") {
    ScheduledRequest value;
    value.request.player.bits = UINT64_MAX - 100 + index;
    value.request.id.bits += index;
    value.entrypoint = std::move(entrypoint);
    return value;
}
CompletionRoute route(const TV& value) {
    return {static_cast<std::uint64_t>(integer(field(value, "epoch"))), tagBits(field(value, "instance"), instanceTag),
            tagBits(field(value, "invocation"), invocationTag), tagBits(field(value, "request"), requestTag),
            static_cast<std::uint64_t>(integer(field(value, "await_seq")))};
}
CompletionRoute waiting(const ConcurrentHost& host, std::uint64_t id) {
    for (auto it = host.events().rbegin(); it != host.events().rend(); ++it) {
        if (text(field(*it, "kind")) == "await") {
            const auto result = route(field(field(*it, "data"), "route"));
            if (result.request == id)
                return result;
        }
    }
    throw std::runtime_error("request has no Await event");
}
TV terminal(const ConcurrentHost& host, std::uint64_t id) {
    for (auto it = host.events().rbegin(); it != host.events().rend(); ++it)
        if (text(field(*it, "kind")) == "terminal" && tagBits(field(field(*it, "data"), "request"), requestTag) == id)
            return field(*it, "data");
    throw std::runtime_error("request has no terminal");
}
std::int64_t count(const ConcurrentHost& host, std::string_view key) {
    const auto counters = field(host.snapshot(), "counters");
    const auto keys = counters.objectKeys();
    for (std::size_t i = 0; i < keys.size(); ++i)
        if (keys[i] == key)
            return integer(counters.objectValues()[i]);
    return 0;
}
void profile(ConcurrentHost& host, std::uint64_t id, State state = {}) {
    host.complete({waiting(host, id), {TV::integer(state.balance), TV::integer(state.version)}, false});
}
void successful(const ConcurrentHost& host, std::uint64_t id, std::size_t effects) {
    const auto outcome = field(terminal(host, id), "outcome");
    require(text(field(outcome, "failure")).empty(), "expected successful request");
    require(array(field(outcome, "effects")).size() == effects, "incorrect committed Effect count");
    require(array(field(outcome, "response")).size() == 5, "reward adapter response");
}
void discarded(const ConcurrentHost& host, std::uint64_t id, std::string_view message) {
    const auto data = terminal(host, id);
    const auto& outcome = field(data, "outcome");
    require(text(field(outcome, "failure")).find(message) != std::string::npos, "unexpected failure message");
    require(array(field(outcome, "effects")).empty() && stateFrom(field(data, "after")) == State{},
            "failed request committed state");
}
void closed(ConcurrentHost& host) {
    host.shutdown("contract");
    const auto snapshot = host.snapshot();
    require(host.idle() && integer(field(snapshot, "pending")) == 0 && integer(field(snapshot, "await_queued")) == 0 &&
                integer(field(snapshot, "await_queued_bytes")) == 0 && integer(field(snapshot, "timers")) == 0 &&
                integer(field(snapshot, "reservations")) == 0 && integer(field(snapshot, "reservation_bytes")) == 0 &&
                array(field(field(snapshot, "roles"), "resident")).empty(),
            "shutdown retained execution");
    // shutdown itself checks that process VM live bytes are zero.
}
void finishMulti(ConcurrentHost& host, std::uint64_t id) {
    profile(host, id);
    require(waiting(host, id).awaitSeq == 2, "missing second Await");
    profile(host, id);
    require(waiting(host, id).awaitSeq == 3, "missing timer Await");
    host.complete({waiting(host, id), {}, false});
    successful(host, id, 1);
}
void executionCases(const std::filesystem::path& assets) {
    ConcurrentHost host(assets, {}, true, false);
    auto sync = request(1, "probe_sync");
    (void)host.submit(sync);
    successful(host, sync.request.id.bits, 0);
    require(host.idle(), "zero Await must not reserve work");
    (void)host.submit(sync);
    require(count(host, "cache_hits") == 1, "sync success was not cached");
    auto conflict = sync;
    conflict.entrypoint = "grant";
    (void)host.submit(conflict);
    require(count(host, "rejected") == 1, "entrypoint absent from fingerprint");
    auto refused = request(2, "probe_sync");
    refused.request.amount = -1;
    (void)host.submit(refused);
    discarded(host, refused.request.id.bits, "business rejection");
    auto error = request(3, "probe_sync");
    error.request.failAfterStage = true;
    (void)host.submit(error);
    discarded(host, error.request.id.bits, "synchronous requested failure");
    auto missing = request(4, "no_such_entrypoint");
    (void)host.submit(missing);
    require(!text(field(field(terminal(host, missing.request.id.bits), "outcome"), "failure")).empty(),
            "missing function must fail per request");
    auto malformed = request(7, "probe_bad_response");
    (void)host.submit(malformed);
    discarded(host, malformed.request.id.bits, "reward response schema mismatch");
    auto single = request(5, "grant");
    (void)host.submit(single);
    profile(host, single.request.id.bits);
    successful(host, single.request.id.bits, 1);
    auto multi = request(6);
    (void)host.submit(multi);
    const auto first = waiting(host, multi.request.id.bits);
    profile(host, multi.request.id.bits);
    const auto second = waiting(host, multi.request.id.bits);
    const auto bytes = integer(field(host.snapshot(), "reservation_bytes"));
    host.complete({first, {TV::integer(100), TV::integer(1)}, false});
    auto wrong = second;
    ++wrong.instance;
    host.complete({wrong, {TV::integer(100), TV::integer(1)}, false});
    require(waiting(host, multi.request.id.bits) == second &&
                integer(field(host.snapshot(), "reservation_bytes")) == bytes,
            "old or wrong completion released second reservation");
    profile(host, multi.request.id.bits);
    host.complete({waiting(host, multi.request.id.bits), {}, false});
    successful(host, multi.request.id.bits, 1);
    require(count(host, "duplicate_completions") == 1 && count(host, "stale_completions") == 1 &&
                count(host, "old_round_completions") == 1,
            "per-round completion classification");
    closed(host);
}
void admissionCases(const std::filesystem::path& assets) {
    ConcurrentConfig config;
    config.instances = 3;
    config.jobCapacity = 1;
    ConcurrentHost host(assets, config, true, false);
    auto first = request(10), queued = request(11), sync = request(12, "probe_sync");
    (void)host.submit(first);
    (void)host.submit(queued);
    const auto early = waiting(host, queued.request.id.bits);
    require(integer(field(host.snapshot(), "await_queued")) == 1 &&
                integer(field(host.snapshot(), "await_queued_bytes")) > 0,
            "external queue must retain and charge pending invocation");
    host.complete({early, {TV::integer(100), TV::integer(1)}, false});
    (void)host.submit(sync);
    successful(host, sync.request.id.bits, 0);
    profile(host, first.request.id.bits);
    require(waiting(host, first.request.id.bits).awaitSeq == 2 && integer(field(host.snapshot(), "await_queued")) == 1,
            "queued Await did not receive reservation before next round");
    profile(host, queued.request.id.bits);
    require(waiting(host, queued.request.id.bits).awaitSeq == 2,
            "unsolicited completion poisoned genuine queued delivery");
    host.cancel(queued.request.id.bits);
    const auto late = waiting(host, queued.request.id.bits);
    profile(host, first.request.id.bits);
    host.complete({waiting(host, first.request.id.bits), {}, false});
    successful(host, first.request.id.bits, 1);
    host.complete({late, {TV::integer(100), TV::integer(1)}, false});
    require(host.idle(), "cancelled queued request retained reservation");
    closed(host);
    ConcurrentConfig tiny;
    tiny.jobBytes = awaitJobHeaderBytes;
    ConcurrentHost oversized(assets, tiny, true, false);
    auto value = request(13);
    (void)oversized.submit(value);
    discarded(oversized, value.request.id.bits, "await_payload_limit");
    closed(oversized);
}
void failures(const std::filesystem::path& assets) {
    for (int kind = 0; kind < 6; ++kind) {
        ConcurrentHost host(assets, {}, true, false);
        auto value = request(20 + static_cast<unsigned>(kind));
        value.timeoutMs = 20;
        (void)host.submit(value);
        profile(host, value.request.id.bits);
        const auto second = waiting(host, value.request.id.bits);
        if (kind == 0) {
            host.cancel(value.request.id.bits);
            discarded(host, value.request.id.bits, "cancelled");
        }
        if (kind == 1) {
            host.advance(20);
            discarded(host, value.request.id.bits, "deadline");
        }
        if (kind == 2) {
            host.complete({second, {}, true});
            discarded(host, value.request.id.bits, "repository_failure");
        }
        if (kind == 3) {
            host.complete({second, {TV::string("bad completion")}, false});
            require(!text(field(field(terminal(host, value.request.id.bits), "outcome"), "failure")).empty(),
                    "malformed completion accepted");
            require(stateFrom(field(terminal(host, value.request.id.bits), "after")) == State{},
                    "malformed completion committed");
        }
        if (kind == 4) {
            host.complete({second, {TV::integer(101), TV::integer(1)}, false});
            discarded(host, value.request.id.bits, "second Await profile divergence");
        }
        if (kind == 5) {
            profile(host, value.request.id.bits);
            host.cancel(value.request.id.bits);
            discarded(host, value.request.id.bits, "cancelled");
            require(integer(field(host.snapshot(), "timers")) == 0 &&
                        integer(field(host.snapshot(), "reservations")) == 0,
                    "cancelled timer retained work");
        }
        host.complete({second, {TV::integer(100), TV::integer(1)}, false});
        require(host.idle(), "failure did not release continuation");
        (void)host.submit(value);
        require(waiting(host, value.request.id.bits).invocation != second.invocation, "retry reused invocation");
        closed(host);
    }
    ConcurrentConfig config;
    config.maxAwaitRounds = 1;
    ConcurrentHost host(assets, config, true, false);
    auto value = request(27);
    (void)host.submit(value);
    profile(host, value.request.id.bits);
    discarded(host, value.request.id.bits, "await_round_limit");
    closed(host);
    ConcurrentHost shutdown(assets, config, true, false);
    (void)shutdown.submit(request(28));
    closed(shutdown);
    ConcurrentConfig queuedConfig;
    queuedConfig.jobCapacity = 1;
    ConcurrentHost queued(assets, queuedConfig, true, false);
    auto timer = request(29);
    (void)queued.submit(timer);
    profile(queued, timer.request.id.bits);
    profile(queued, timer.request.id.bits);
    (void)queued.submit(request(30));
    require(integer(field(queued.snapshot(), "await_queued")) == 1, "shutdown fixture missing queued Await");
    closed(queued);
    discarded(queued, timer.request.id.bits, "cancelled");
}
void generations(const std::filesystem::path& assets) {
    ConcurrentHost host(assets, {}, true, false);
    auto old = request(40);
    (void)host.submit(old);
    profile(host, old.request.id.bits);
    const auto original = waiting(host, old.request.id.bits);
    require(host.prepare(2) && host.shadow(old.request, "grant_multi") && host.activate(),
            "multi-round shadow/activate failed");
    auto same = request(41, "grant");
    same.request.player = old.request.player;
    (void)host.submit(same);
    auto candidate = request(42, "grant");
    (void)host.submit(candidate);
    require(waiting(host, candidate.request.id.bits).epoch == 2, "new request used old code");
    require(host.rollback(), "rollback failed");
    profile(host, candidate.request.id.bits);
    successful(host, candidate.request.id.bits, 1);
    require(host.canPrepare(2), "retiring candidate was not collected after rollback");
    require(host.prepare(2) && host.shadow(old.request, "grant_multi") && host.activate() && host.commitReload(),
            "multi-round commit failed");
    require(waiting(host, old.request.id.bits) == original, "hot update changed pending context");
    profile(host, old.request.id.bits);
    require(waiting(host, old.request.id.bits).epoch == 1 && waiting(host, old.request.id.bits).awaitSeq == 3,
            "old request did not stay in original generation");
    host.complete({waiting(host, old.request.id.bits), {}, false});
    successful(host, old.request.id.bits, 1);
    require(waiting(host, same.request.id.bits).epoch == 2, "same-player queued request used wrong active generation");
    const auto after = stateFrom(field(terminal(host, old.request.id.bits), "after"));
    profile(host, same.request.id.bits, after);
    successful(host, same.request.id.bits, 1);
    require(array(field(field(host.snapshot(), "roles"), "resident")).size() == 1, "old pool was not collected");
    closed(host);
    require(replayConcurrent(assets, host.record()) == 0, "generation control replay diverged");
}
void replay(const std::filesystem::path& assets) {
    ConcurrentHost host(assets, {}, true, false);
    auto value = request(50);
    (void)host.submit(value);
    finishMulti(host, value.request.id.bits);
    closed(host);
    const auto record = host.record();
    require(integer(field(record, "version")) == 2 && replayConcurrent(assets, record) == 0, "v2 replay failed");
    const auto decoded = take(luax::decodeTransferValue(
        take(luax::encodeTransferValue(record, concurrentRecordLimits())), concurrentRecordLimits()));
    require(!difference(record, decoded), "concurrent codec changed record");
    std::ostringstream output;
    auto* prior = std::cout.rdbuf(output.rdbuf());
    int result;
    try {
        result = replayConcurrent(assets, tamperConcurrentRecord(record));
    } catch (...) {
        std::cout.rdbuf(prior);
        throw;
    }
    std::cout.rdbuf(prior);
    require(result == 2 && output.str().find("await_seq=2") != std::string::npos &&
                output.str().find("path=$.events[") != std::string::npos &&
                output.str().find("].kind") != std::string::npos,
            "tampered second completion did not identify round and field");
    bool rejected = false;
    try {
        (void)replayConcurrent(assets, replace(record, "version", TV::integer(1)));
    } catch (const std::runtime_error& error) {
        rejected = std::string(error.what()).find("only v2") != std::string::npos;
    }
    require(rejected, "v1 concurrent record was not explicitly rejected");
}
void budgets(const std::filesystem::path& assets) {
    Generation generation(assets, 1);
    const Request value;
    const State state;
    auto progress = generation.begin(value, state, std::nullopt, "grant_multi");
    const auto first = std::get<Awaiting>(progress).execution;
    progress = generation.resume({1, value.id.bits, {TV::integer(100), TV::integer(1)}});
    const auto second = std::get<Awaiting>(progress).execution;
    require(second.consumedInstructions > first.consumedInstructions &&
                second.consumedNativeWork > first.consumedNativeWork,
            "budgets not cumulative across Await");
    (void)generation.cancel();
    for (bool native : {false, true}) {
        const auto instructions = native ? 100000 : second.consumedInstructions + 1;
        const auto nativeWork = native ? second.consumedNativeWork : 100000;
        progress = generation.begin(value, state, std::nullopt, "grant_multi", instructions, nativeWork);
        for (int i = 0; i < 4 && std::holds_alternative<Awaiting>(progress); ++i) {
            auto values = immediateCompletion(generation.awaiting(), state, value.player);
            progress = generation.resume({1, value.id.bits, std::move(values)});
        }
        const auto outcome = std::get<Outcome>(progress);
        require(outcome.stop == (native ? luax::StopReason::native_work_limit : luax::StopReason::instruction_limit) &&
                    outcome.effects.empty(),
                "resume reset finite budget or committed Effect");
        require(outcome.execution.initialInstructionBudget == instructions &&
                    outcome.execution.initialNativeWorkBudget == nativeWork,
                "initial budget changed during resume");
    }
    auto runtime = take(luax::Runtime::create());
    auto isolate = take(runtime->createIsolate());
    auto module = take(
        isolate.compile("function direct() return true, 7 end function twice() wait() wait() return 9 end return true",
                        "=driver-contract"));
    (void)take(isolate.registerHostFunction(
        module, "wait",
        luax::HostFunction(
            [](luax::HostCallContext&, std::span<const luax::ValueView>) -> luax::Result<luax::HostStep> {
                return luax::HostStep::suspended({luax::TimerAwait{1}, 0});
            })));
    (void)take(isolate.call(module));
    ExecutionDriver driver(isolate);
    auto options = [] {
        luax::ExecutionOptions result;
        result.limits.instructionBudget = result.limits.nativeWorkBudget = 1000;
        return result;
    };
    auto direct = driver.begin(take(isolate.findFunction(module, "direct")), {}, options());
    require(std::get<InvocationResult>(direct).values.size() == 2, "generic driver enforced reward response schema");
    auto twice = driver.begin(take(isolate.findFunction(module, "twice")), {}, options());
    require(std::holds_alternative<Awaiting>(twice), "generic driver failed first suspension");
    twice = driver.resume({});
    require(std::holds_alternative<Awaiting>(twice), "generic driver failed second suspension");
    twice = driver.resume({});
    require(std::get<InvocationResult>(twice).values == std::vector<TV>{TV::integer(9)},
            "generic driver failed arbitrary terminal result");
    check(isolate.close());
    check(runtime->shutdown());
    AwaitRouter router;
    require(!router.prepare(luax::RepositoryAwait{"unknown", "load", TV::nil()}, {}, value.player),
            "unknown repository accepted");
    require(!router.prepare(luax::RpcAwait{"service", "method", TV::nil()}, {}, value.player), "RPC accepted");
    require(!router.prepare(luax::ActorMessageAwait{{playerTag, value.player.bits}, "message", TV::nil()}, {},
                            value.player),
            "ActorMessage accepted");
    require(!router.prepare(luax::TimerAwait{2000000001}, {}, value.player), "unbounded timer accepted");
}
void live(const std::filesystem::path& assets) {
    ConcurrentConfig config;
    config.instances = config.workers = 4;
    config.completionCapacity = 1;
    config.completionBytes = 128;
    ConcurrentHost host(assets, config, false, false);
    const auto start = std::chrono::steady_clock::now();
    for (unsigned i = 0; i < 8; ++i) {
        auto value = request(60 + i);
        value.delayMs = 10;
        value.duplicateCompletion = i == 0;
        (void)host.submit(value);
    }
    std::this_thread::sleep_for(
        std::chrono::milliseconds(30)); // Deliberately pause consumption to force worker backpressure.
    while (!host.idle()) {
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        require(elapsed < 3000, "live worker/timer queues did not drain");
        host.advance(static_cast<std::uint64_t>(elapsed));
        host.poll();
        host.wait();
    }
    require(count(host, "success") == 8 && count(host, "effects") == 8 && count(host, "timer_waits") == 8 &&
                count(host, "duplicate_completions") == 2,
            "live queue lost completion or duplicated commit");
    std::ostringstream metrics;
    auto* output = std::cout.rdbuf(metrics.rdbuf());
    host.printMetrics();
    std::cout.rdbuf(output);
    require(metrics.str().find("completion_peak=1 ") != std::string::npos &&
                metrics.str().find("completion_backpressure=0 ") == std::string::npos,
            "bounded outbox did not exercise worker backpressure");
    closed(host);
    require(replayConcurrent(assets, host.record()) == 0, "live timer replay diverged");
}
} // namespace
int main(int argc, char** argv) {
    try {
        if (argc != 2)
            throw std::runtime_error("contract requires signed reference assets");
        executionCases(argv[1]);
        admissionCases(argv[1]);
        failures(argv[1]);
        generations(argv[1]);
        replay(argv[1]);
        budgets(argv[1]);
        live(argv[1]);
        std::cout << "P7 reference contract passed: zero/one/multi Await, routing, admission, cancellation, budgets, "
                     "generations, replay and live backpressure\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "P7 reference contract: " << error.what() << '\n';
        return 1;
    }
}
