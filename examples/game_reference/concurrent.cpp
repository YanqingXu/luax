#include "completion_workers.hpp"
#include <algorithm>
#include <map>
#include <set>

namespace reference {
namespace {
TV number(std::uint64_t value) {
    if (value > INT64_MAX)
        throw std::runtime_error("owner counter overflow");
    return TV::integer(static_cast<std::int64_t>(value));
}
std::uint64_t unsignedNumber(const TV& value) {
    const auto result = integer(value);
    if (result < 0)
        throw std::runtime_error("negative owner counter");
    return static_cast<std::uint64_t>(result);
}
TV routeValue(CompletionRoute route) {
    return object({{"epoch", number(route.epoch)},
                   {"instance", TV::taggedScalar(instanceTag, route.instance)},
                   {"invocation", TV::taggedScalar(invocationTag, route.invocation)},
                   {"request", TV::taggedScalar(requestTag, route.request)},
                   {"await_seq", number(route.awaitSeq)}});
}
CompletionRoute routeFrom(const TV& value) {
    return {unsignedNumber(field(value, "epoch")), tagBits(field(value, "instance"), instanceTag),
            tagBits(field(value, "invocation"), invocationTag), tagBits(field(value, "request"), requestTag),
            unsignedNumber(field(value, "await_seq"))};
}
std::optional<CompletionRoute> eventRoute(const TV& event) {
    const auto& data = field(event, "data");
    if (data.kind() != luax::TransferValueKind::object)
        return {};
    const auto keys = data.objectKeys();
    if (std::find(keys.begin(), keys.end(), "route") != keys.end())
        return routeFrom(field(data, "route"));
    if (std::find(keys.begin(), keys.end(), "await_seq") != keys.end())
        return routeFrom(data);
    return {};
}
TV scheduledValue(const ScheduledRequest& spec) {
    return object({{"request", requestValue(spec.request)},
                   {"delay_ms", TV::integer(spec.delayMs)},
                   {"timeout_ms", TV::integer(spec.timeoutMs)},
                   {"duplicate_completion", TV::boolean(spec.duplicateCompletion)},
                   {"entrypoint", TV::string(spec.entrypoint)}});
}
ScheduledRequest scheduledFrom(const TV& value) {
    return {requestFrom(field(value, "request")), integer(field(value, "delay_ms")),
            integer(field(value, "timeout_ms")), boolean(field(value, "duplicate_completion")),
            text(field(value, "entrypoint"))};
}
TV configValue(const ConcurrentConfig& c) {
    return object({{"instances", number(c.instances)},
                   {"workers", number(c.workers)},
                   {"max_requests", number(c.maxRequests)},
                   {"request_bytes", number(c.requestBytes)},
                   {"job_capacity", number(c.jobCapacity)},
                   {"job_bytes", number(c.jobBytes)},
                   {"completion_capacity", number(c.completionCapacity)},
                   {"completion_bytes", number(c.completionBytes)},
                   {"dedup_capacity", number(c.dedupCapacity)},
                   {"dedup_bytes", number(c.dedupBytes)},
                   {"max_await_rounds", number(c.maxAwaitRounds)}});
}
ConcurrentConfig configFrom(const TV& v) {
    return {unsignedNumber(field(v, "instances")),           unsignedNumber(field(v, "workers")),
            unsignedNumber(field(v, "max_requests")),        unsignedNumber(field(v, "request_bytes")),
            unsignedNumber(field(v, "job_capacity")),        unsignedNumber(field(v, "job_bytes")),
            unsignedNumber(field(v, "completion_capacity")), unsignedNumber(field(v, "completion_bytes")),
            unsignedNumber(field(v, "dedup_capacity")),      unsignedNumber(field(v, "dedup_bytes")),
            unsignedNumber(field(v, "max_await_rounds"))};
}
void validateConfig(const ConcurrentConfig& c) {
    auto bound = [](std::size_t n, std::size_t min, std::size_t max) { return n >= min && n <= max; };
    if (!bound(c.instances, 1, 8) || !bound(c.workers, 1, 8) || !bound(c.maxRequests, 1, 256) ||
        !bound(c.requestBytes, 256, 1048576) || !bound(c.jobCapacity, 1, 64) ||
        !bound(c.jobBytes, awaitJobHeaderBytes, 1048576) || !bound(c.completionCapacity, 1, 64) ||
        !bound(c.completionBytes, 128, 1048576) || !bound(c.dedupCapacity, 1, 256) ||
        !bound(c.dedupBytes, 1024, 1048576) || !bound(c.maxAwaitRounds, 1, 1024))
        throw std::runtime_error("concurrent configuration outside supported bounds");
}
Outcome failure(std::string message, luax::StopReason stop = luax::StopReason::runtime_fault) {
    Outcome result;
    result.failure = std::move(message);
    result.stop = stop;
    return result;
}
} // namespace

struct ConcurrentHost::Impl {
    struct Slot {
        std::uint64_t id;
        std::unique_ptr<Generation> generation;
        std::optional<std::uint64_t> busy;
    };
    struct Job {
        ScheduledRequest spec;
        TV fingerprint;
        std::vector<std::uint64_t> tickets;
        std::uint64_t bytes, deadline;
        std::optional<CompletionRoute> route;
        std::optional<AwaitWork> work;
    };
    struct Cached {
        TV fingerprint;
        Outcome outcome;
        CompletionRoute route;
        std::uint64_t bytes;
    };
    std::filesystem::path assets;
    ConcurrentConfig config;
    bool replay, echo, recordEvents, stopped = false, shadowed = false;
    const std::thread::id owner = std::this_thread::get_id();
    std::shared_ptr<luax::MemoryBudgetGroup> process, service;
    OwnerWake wake;
    ConcurrentOutbox outbox;
    std::unique_ptr<CompletionWorkers> workers;
    std::map<std::uint64_t, std::vector<Slot>> pools;
    std::uint64_t active = 1, now = 0, nextInstance = 1, nextInvocation = 1, nextTicket = 1;
    std::optional<std::uint64_t> candidate, rollback;
    std::map<std::uint64_t, State> profiles;
    std::map<std::uint64_t, std::uint64_t> busyPlayers;
    std::map<std::uint64_t, Job> jobs;
    std::deque<std::uint64_t> queue, awaitingQueue, cacheOrder;
    std::map<std::uint64_t, Cached> cache;
    struct Reservation {
        CompletionRoute route;
        std::uint64_t bytes;
        bool timer;
    };
    using AwaitKey = std::pair<std::uint64_t, std::uint64_t>;
    std::map<AwaitKey, Reservation> reservations;
    std::map<CompletionRoute, std::uint64_t> timers;
    AwaitRouter router;
    std::uint64_t reservationBytes = 0, awaitingBytes = 0;
    std::set<CompletionRoute> seen;
    std::deque<CompletionRoute> seenOrder;
    std::map<std::string, std::uint64_t> counters;
    std::uint64_t requestBytes = 0, cacheBytes = 0, journalBytes = 0;
    TV::Array journal;

    Impl(std::filesystem::path path, ConcurrentConfig c, bool replayMode, bool output, bool recording)
        : assets(std::move(path)), config(c), replay(replayMode), echo(output), recordEvents(recording),
          outbox(config, wake) {
        validateConfig(config);
        luax::MemoryBudgetLimits limits;
        limits.hardLimitBytes = 128 * 1024 * 1024;
        process = take(luax::MemoryBudgetGroup::createProcess(limits));
        service = take(process->createService(limits));
        pools.emplace(1, makePool(1));
        initialized(1);
        if (!replay)
            workers = std::make_unique<CompletionWorkers>(config, outbox, wake);
    }
    ~Impl() {
        if (workers)
            workers->stop();
        // Cleanup must also work when event allocation or recording limits throw.
        pools.clear();
    }
    void ownerCheck() const {
        if (owner != std::this_thread::get_id())
            throw std::runtime_error("concurrent host accessed outside owner thread");
    }
    void event(std::string kind, TV data, bool input = false) {
        ownerCheck();
        if (!recordEvents)
            return;
        auto value = object({{"sequence", number(journal.size())},
                             {"time_ms", number(now)},
                             {"input", TV::boolean(input)},
                             {"kind", TV::string(std::move(kind))},
                             {"data", std::move(data)}});
        const auto bytes = take(luax::encodeTransferValue(value)).size();
        if (journal.size() >= 4096 || bytes > 2097152 - journalBytes)
            throw std::runtime_error("owner event journal exhausted (4096 events / 2 MiB); rotate the session");
        journal.push_back(std::move(value));
        journalBytes += bytes;
    }
    std::uint64_t allocate(std::uint64_t& counter) {
        if (counter == UINT64_MAX)
            throw std::runtime_error("owner identity exhausted");
        return counter++;
    }
    State state(std::uint64_t player) const {
        const auto found = profiles.find(player);
        return found == profiles.end() ? State{} : found->second;
    }
    std::vector<Slot> makePool(std::uint64_t epoch) {
        std::vector<Slot> slots;
        slots.reserve(config.instances);
        for (std::size_t i = 0; i < config.instances; ++i)
            slots.push_back({allocate(nextInstance), std::make_unique<Generation>(assets, epoch, service), {}});
        return slots;
    }
    void initialized(std::uint64_t epoch) {
        for (const auto& slot : pools.at(epoch))
            event("initialized", object({{"instance", TV::taggedScalar(instanceTag, slot.id)},
                                         {"identity", slot.generation->identityValue()}}));
    }
    Slot& slotFor(CompletionRoute route) {
        for (auto& slot : pools.at(route.epoch))
            if (slot.id == route.instance)
                return slot;
        throw std::runtime_error("owner lost execution instance");
    }
    std::size_t pending() const {
        return busyPlayers.size();
    }
    void peak(std::string name, std::uint64_t value) {
        counters[name] = std::max(counters[name], value);
    }
    TV roles() const {
        TV::Array resident;
        std::uint64_t retiring = 0;
        for (const auto& [epoch, slots] : pools) {
            if (epoch != active && candidate != epoch)
                ++retiring;
            std::uint64_t count = 0;
            for (const auto& slot : slots)
                if (slot.busy)
                    ++count;
            resident.push_back(
                object({{"epoch", number(epoch)}, {"instances", number(slots.size())}, {"pending", number(count)}}));
        }
        return object({{"active", number(active)},
                       {"candidate", number(candidate.value_or(0))},
                       {"rollback", number(rollback.value_or(0))},
                       {"retiring", number(retiring)},
                       {"resident", TV::array(std::move(resident))}});
    }
    void audit(std::string action) {
        const auto status = roles();
        event("roles", object({{"action", TV::string(action)}, {"roles", status}}));
        if (echo)
            std::cout << "generation action=" << action << " active=" << active
                      << " candidate=" << candidate.value_or(0) << " rollback=" << rollback.value_or(0)
                      << " retiring=" << integer(field(status, "retiring")) << " resident=" << pools.size()
                      << " pending=" << pending() << " process_live=" << process->snapshot().liveBytes << '\n';
    }
    bool rejectControl(std::string action) {
        event("control_rejected", TV::string(action));
        if (echo)
            std::cout << "control rejected=" << action << '\n';
        return false;
    }
    void response(const Request& request, std::uint64_t ticket, Outcome outcome, CompletionRoute route,
                  bool duplicate) {
        if (duplicate)
            outcome.effects.clear();
        ++counters["responses"];
        event("response", object({{"ticket", TV::taggedScalar(ticketTag, ticket)},
                                  {"route", routeValue(route)},
                                  {"request", requestValue(request)},
                                  {"duplicate", TV::boolean(duplicate)},
                                  {"state", stateValue(state(request.player.bits))},
                                  {"outcome", outcomeValue(outcome)}}));
        if (echo) {
            std::cout << "scheduler ticket=" << ticket << " instance=" << route.instance
                      << " invocation=" << route.invocation << " await_seq=" << route.awaitSeq
                      << " duplicate=" << duplicate << '\n';
            print(request, state(request.player.bits), outcome, route.epoch);
        }
    }
    void reject(const Request& request, std::uint64_t ticket, std::string reason) {
        ++counters["rejected"];
        event("rejected", object({{"ticket", TV::taggedScalar(ticketTag, ticket)}, {"reason", TV::string(reason)}}));
        response(request, ticket, failure(std::move(reason)), {}, false);
    }
    void cacheResult(const Job& job, const Outcome& outcome) {
        if (!outcome.failure.empty())
            return;
        const auto bytes =
            take(luax::encodeTransferValue(object({{"request", job.fingerprint}, {"outcome", outcomeValue(outcome)}})))
                .size() +
            64;
        if (bytes > config.dedupBytes)
            throw std::runtime_error("successful response exceeds idempotency cache budget");
        while (cache.size() >= config.dedupCapacity || bytes > config.dedupBytes - cacheBytes) {
            const auto id = cacheOrder.front();
            cacheOrder.pop_front();
            cacheBytes -= cache.at(id).bytes;
            cache.erase(id);
            event("cache_evicted", TV::taggedScalar(requestTag, id));
            ++counters["cache_evictions"];
        }
        cache.emplace(job.spec.request.id.bits, Cached{job.fingerprint, outcome, *job.route, bytes});
        cacheOrder.push_back(job.spec.request.id.bits);
        cacheBytes += bytes;
    }
    void terminal(std::uint64_t id, Outcome outcome) {
        auto job = std::move(jobs.at(id));
        jobs.erase(id);
        // Removing an unstarted request must not leave an unbounded cancelled-ID queue.
        std::erase(queue, id);
        if (job.work)
            awaitingBytes -= job.work->bytes;
        std::erase(awaitingQueue, id);
        if (job.route && timers.erase(*job.route))
            release(*job.route);
        const auto player = job.spec.request.player.bits;
        if (job.route) {
            slotFor(*job.route).busy.reset();
            busyPlayers.erase(player);
        }
        requestBytes -= job.bytes;
        if (job.route)
            commit(profiles.at(player), outcome);
        ++counters[outcome.failure.empty() ? "success" : "failed"];
        if (outcome.stop == luax::StopReason::cancelled)
            ++counters["cancelled"];
        if (outcome.stop == luax::StopReason::deadline)
            ++counters["timeouts"];
        counters["effects"] += outcome.effects.size();
        event("terminal", object({{"request", TV::taggedScalar(requestTag, id)},
                                  {"route", routeValue(job.route.value_or(CompletionRoute{}))},
                                  {"after", stateValue(state(player))},
                                  {"outcome", outcomeValue(outcome)}}));
        cacheResult(job, outcome);
        for (std::size_t i = 0; i < job.tickets.size(); ++i)
            response(job.spec.request, job.tickets[i], outcome, job.route.value_or(CompletionRoute{}), i != 0);
        collectInternal();
    }
    void collectInternal() {
        for (auto it = pools.begin(); it != pools.end();) {
            const auto epoch = it->first;
            if (epoch == active || candidate == epoch || rollback == epoch ||
                std::any_of(it->second.begin(), it->second.end(),
                            [](const Slot& slot) { return slot.busy.has_value(); })) {
                ++it;
                continue;
            }
            it = pools.erase(it);
            event("collected", number(epoch));
            if (echo)
                std::cout << "generation action=collect epoch=" << epoch << " resident=" << pools.size()
                          << " process_live=" << process->snapshot().liveBytes << '\n';
        }
    }
    void release(CompletionRoute route) {
        const auto it = reservations.find({route.invocation, route.awaitSeq});
        if (it == reservations.end() || it->second.route != route)
            return;
        reservationBytes -= it->second.bytes;
        reservations.erase(it);
        timers.erase(route);
        event("wait_released", routeValue(route));
    }
    void handle(std::uint64_t id, Progress progress) {
        if (auto* outcome = std::get_if<Outcome>(&progress)) {
            terminal(id, std::move(*outcome));
            return;
        }
        auto& job = jobs.at(id);
        ++job.route->awaitSeq;
        ++counters["await_rounds"];
        if (job.route->awaitSeq == 2)
            ++counters["multi_await_invocations"];
        auto& waiting = std::get<Awaiting>(progress);
        event("await",
              object({{"route", routeValue(*job.route)}, {"request", slotFor(*job.route).generation->awaitValue()}}));
        if (job.route->awaitSeq > config.maxAwaitRounds) {
            auto outcome = slotFor(*job.route).generation->cancel();
            outcome.failure = "await_round_limit";
            outcome.stop = luax::StopReason::runtime_fault;
            ++counters["round_limit_failures"];
            terminal(id, std::move(outcome));
            return;
        }
        auto work = router.prepare(waiting.request, state(job.spec.request.player.bits), job.spec.request.player);
        std::string rejected;
        if (!work)
            rejected = work.error().message();
        else if (work->bytes > config.jobBytes)
            rejected = "await_payload_limit";
        else if (take(luax::validateTransferValues(work->snapshot)).logicalBytes + completionHeaderBytes >
                 config.completionBytes)
            rejected = "await_completion_limit";
        if (!rejected.empty()) {
            auto outcome = slotFor(*job.route).generation->cancel();
            outcome.failure = std::move(rejected);
            outcome.stop = luax::StopReason::runtime_fault;
            terminal(id, std::move(outcome));
            return;
        }
        job.work = std::move(*work);
        awaitingQueue.push_back(id);
        awaitingBytes += job.work->bytes;
        peak("peak_await_queued", awaitingQueue.size());
        peak("peak_await_queued_bytes", awaitingBytes);
        event("wait_queued", routeValue(*job.route));
    }
    void admitWaits() {
        while (!awaitingQueue.empty()) {
            const auto id = awaitingQueue.front();
            auto& job = jobs.at(id);
            const auto& work = *job.work;
            if (reservations.size() >= config.jobCapacity || work.bytes > config.jobBytes - reservationBytes)
                return;
            awaitingQueue.pop_front();
            awaitingBytes -= work.bytes;
            reservations.emplace(AwaitKey{job.route->invocation, job.route->awaitSeq},
                                 Reservation{*job.route, work.bytes, work.timerDelayMs.has_value()});
            reservationBytes += work.bytes;
            peak("peak_reservation_bytes", reservationBytes);
            event("wait_admitted", object({{"route", routeValue(*job.route)},
                                           {"bytes", number(work.bytes)},
                                           {"kind", TV::string(work.timerDelayMs ? "timer" : "repository")}}));
            if (work.timerDelayMs) {
                timers.emplace(*job.route, now + *work.timerDelayMs);
                ++counters["timer_waits"];
            } else {
                ++counters["repository_waits"];
                if (workers && !workers->submit({*job.route, work, job.spec.delayMs, job.spec.duplicateCompletion}))
                    throw std::runtime_error("reserved repository job was rejected");
            }
            job.work.reset();
        }
    }
    void pump() {
        if (stopped)
            return;
        admitWaits();
        for (std::size_t index = 0; index < queue.size();) {
            auto& slots = pools.at(active);
            auto free = std::find_if(slots.begin(), slots.end(), [](const Slot& slot) { return !slot.busy; });
            if (free == slots.end())
                break;
            const auto id = queue[index];
            auto& job = jobs.at(id);
            if (busyPlayers.contains(job.spec.request.player.bits)) {
                ++index;
                continue;
            }
            queue.erase(queue.begin() + static_cast<std::ptrdiff_t>(index));
            job.route = CompletionRoute{active, free->id, allocate(nextInvocation), id, 0};
            free->busy = id;
            busyPlayers.emplace(job.spec.request.player.bits, id);
            ++counters["dispatched"];
            peak("peak_inflight", pending());
            const auto initial = state(job.spec.request.player.bits);
            event("dispatch", object({{"route", routeValue(*job.route)},
                                      {"before", stateValue(initial)},
                                      {"entrypoint", TV::string(job.spec.entrypoint)}}));
            handle(id, free->generation->begin(job.spec.request, initial, std::nullopt, job.spec.entrypoint));
            admitWaits();
        }
    }
};

ConcurrentHost::ConcurrentHost(std::filesystem::path assets, ConcurrentConfig config, bool replay, bool echo,
                               bool recordEvents)
    : impl_(std::make_unique<Impl>(std::move(assets), config, replay, echo, recordEvents)) {}
ConcurrentHost::~ConcurrentHost() = default;
std::uint64_t ConcurrentHost::submit(ScheduledRequest spec) {
    auto& h = *impl_;
    h.ownerCheck();
    if (spec.delayMs < 0 || spec.delayMs > 2000 || spec.timeoutMs < 1 || spec.timeoutMs > 60000)
        throw std::runtime_error("delay_ms must be 0..2000; timeout_ms must be 1..60000");
    if (spec.entrypoint.empty() || spec.entrypoint.size() > 128)
        throw std::runtime_error("invalid entrypoint length");
    const auto ticket = h.allocate(h.nextTicket);
    h.event("submit", scheduledValue(spec), true);
    ++h.counters["submitted"];
    const auto fingerprint =
        object({{"request", requestValue(spec.request)}, {"entrypoint", TV::string(spec.entrypoint)}});
    if (h.stopped) {
        h.reject(spec.request, ticket, "stopped");
        return ticket;
    }
    if (auto found = h.cache.find(spec.request.id.bits); found != h.cache.end()) {
        if (found->second.fingerprint != fingerprint)
            h.reject(spec.request, ticket, "request_id_conflict");
        else {
            ++h.counters["cache_hits"];
            h.response(spec.request, ticket, found->second.outcome, found->second.route, true);
        }
        return ticket;
    }
    if (auto found = h.jobs.find(spec.request.id.bits); found != h.jobs.end()) {
        if (found->second.fingerprint != fingerprint)
            h.reject(spec.request, ticket, "request_id_conflict");
        else if (found->second.tickets.size() >= 8 || 8 > h.config.requestBytes - h.requestBytes)
            h.reject(spec.request, ticket, "duplicate_waiter_limit");
        else {
            found->second.tickets.push_back(ticket);
            found->second.bytes += 8;
            h.requestBytes += 8;
            ++h.counters["coalesced"];
            h.peak("peak_request_bytes", h.requestBytes);
            h.event("coalesced", object({{"ticket", TV::taggedScalar(ticketTag, ticket)},
                                         {"request", TV::taggedScalar(requestTag, spec.request.id.bits)}}));
        }
        return ticket;
    }
    const auto bytes = take(luax::encodeTransferValue(scheduledValue(spec))).size() + 96;
    if (h.jobs.size() >= h.config.maxRequests || bytes > h.config.requestBytes - h.requestBytes) {
        h.reject(spec.request, ticket, "request_queue_full");
        return ticket;
    }
    if (!h.profiles.contains(spec.request.player.bits) && h.profiles.size() >= 256) {
        h.reject(spec.request, ticket, "profile_capacity");
        return ticket;
    }
    h.profiles.try_emplace(spec.request.player.bits);
    h.jobs.emplace(
        spec.request.id.bits,
        Impl::Job{spec, fingerprint, {ticket}, bytes, h.now + static_cast<std::uint64_t>(spec.timeoutMs), {}, {}});
    h.queue.push_back(spec.request.id.bits);
    h.requestBytes += bytes;
    ++h.counters["admitted"];
    h.peak("peak_requests", h.jobs.size());
    h.peak("peak_request_bytes", h.requestBytes);
    h.event("accepted", object({{"ticket", TV::taggedScalar(ticketTag, ticket)},
                                {"request", TV::taggedScalar(requestTag, spec.request.id.bits)},
                                {"deadline_ms", number(h.now + static_cast<std::uint64_t>(spec.timeoutMs))}}));
    h.pump();
    return ticket;
}
void ConcurrentHost::cancel(std::uint64_t request) {
    auto& h = *impl_;
    h.ownerCheck();
    h.event("cancel", TV::taggedScalar(requestTag, request), true);
    const auto found = h.jobs.find(request);
    if (found == h.jobs.end()) {
        h.event("cancel_absent", TV::taggedScalar(requestTag, request));
        return;
    }
    const auto outcome = found->second.route ? h.slotFor(*found->second.route).generation->cancel()
                                             : failure("cancelled", luax::StopReason::cancelled);
    h.terminal(request, outcome);
    h.pump();
}
void ConcurrentHost::advance(std::uint64_t nowMs) {
    auto& h = *impl_;
    h.ownerCheck();
    if (nowMs < h.now || nowMs > static_cast<std::uint64_t>(INT64_MAX) - 60000)
        throw std::runtime_error("invalid owner clock");
    h.now = nowMs;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> expired;
    for (const auto& [id, job] : h.jobs)
        if (job.deadline <= h.now)
            expired.emplace_back(job.deadline, id);
    if (expired.empty())
        return;
    h.event("advance", number(nowMs), true);
    std::sort(expired.begin(), expired.end());
    for (const auto& [deadline, id] : expired) {
        (void)deadline;
        const auto& job = h.jobs.at(id);
        auto outcome = job.route ? h.slotFor(*job.route).generation->cancel(luax::StopReason::deadline)
                                 : failure("deadline", luax::StopReason::deadline);
        h.terminal(id, std::move(outcome));
    }
    h.pump();
}
void ConcurrentHost::complete(ConcurrentCompletion completion) {
    auto& h = *impl_;
    h.ownerCheck();
    h.event("completion",
            object({{"route", routeValue(completion.route)},
                    {"values", TV::array(completion.values)},
                    {"repository_failure", TV::boolean(completion.repositoryFailure)}}),
            true);
    const auto reservation = h.reservations.find({completion.route.invocation, completion.route.awaitSeq});
    const bool delivered = reservation != h.reservations.end() && reservation->second.route == completion.route;
    const auto found = h.jobs.find(completion.route.request);
    const bool duplicate = h.seen.contains(completion.route);
    const bool current = delivered && found != h.jobs.end() && found->second.route == completion.route;
    if (delivered)
        h.release(completion.route);
    if (!current || duplicate) {
        ++h.counters[duplicate ? "duplicate_completions" : "stale_completions"];
        if (found != h.jobs.end() && found->second.route && found->second.route->epoch == completion.route.epoch &&
            found->second.route->instance == completion.route.instance &&
            found->second.route->invocation == completion.route.invocation &&
            completion.route.awaitSeq < found->second.route->awaitSeq)
            ++h.counters["old_round_completions"];
        h.event("completion_dropped",
                object({{"route", routeValue(completion.route)},
                        {"duplicate", TV::boolean(duplicate)},
                        {"current_pending", TV::boolean(found != h.jobs.end() && found->second.route.has_value())},
                        {"current_await_seq",
                         number(found != h.jobs.end() && found->second.route ? found->second.route->awaitSeq : 0)}}));
        if (h.echo)
            std::cout << "completion dropped=" << (duplicate ? "duplicate" : "stale")
                      << " invocation=" << completion.route.invocation << " await_seq=" << completion.route.awaitSeq
                      << " request=" << completion.route.request << '\n';
    } else {
        auto& slot = h.slotFor(completion.route);
        if (completion.repositoryFailure) {
            auto outcome = slot.generation->cancel();
            outcome.failure = "repository_failure";
            outcome.stop = luax::StopReason::runtime_fault;
            h.terminal(completion.route.request, std::move(outcome));
        } else
            h.handle(completion.route.request,
                     slot.generation->resume(
                         {completion.route.epoch, completion.route.request, std::move(completion.values)}));
    }
    // An unsolicited packet for an AwaitQueued identity must not poison later genuine delivery.
    if (delivered && !duplicate) {
        if (h.seenOrder.size() == 256) {
            h.seen.erase(h.seenOrder.front());
            h.seenOrder.pop_front();
        }
        h.seen.insert(completion.route);
        h.seenOrder.push_back(completion.route);
    }
    h.pump();
}
void ConcurrentHost::poll() {
    auto& h = *impl_;
    h.ownerCheck();
    for (int i = 0; i < 32; ++i) {
        if (!h.replay) {
            std::optional<std::pair<std::uint64_t, CompletionRoute>> due;
            for (const auto& [route, time] : h.timers)
                if (time <= h.now && (!due || std::pair{time, route} < *due))
                    due = std::pair{time, route};
            if (due) {
                complete({due->second, {}, false});
                continue;
            }
        }
        if (auto completion = h.outbox.take())
            complete(std::move(*completion));
        else if (h.workers) {
            if (auto route = h.workers->takeFailure())
                complete({*route, {}, true});
            else
                break;
        } else
            break;
    }
}
void ConcurrentHost::wait() {
    impl_->ownerCheck();
    impl_->wake.wait();
}
bool ConcurrentHost::idle() const {
    const auto& h = *impl_;
    h.ownerCheck();
    return h.jobs.empty() && h.reservations.empty() && h.outbox.stats().count == 0 &&
           (!h.workers || h.workers->stats().outstanding == 0);
}
bool ConcurrentHost::canPrepare(std::uint64_t epoch) const {
    const auto& h = *impl_;
    h.ownerCheck();
    return !h.stopped && (epoch == 1 || epoch == 2) && !h.candidate && !h.rollback && !h.pools.contains(epoch) &&
           h.pools.size() < 3;
}
bool ConcurrentHost::prepare(std::uint64_t epoch) {
    auto& h = *impl_;
    h.ownerCheck();
    h.event("prepare", number(epoch), true);
    if (!canPrepare(epoch))
        return h.rejectControl("prepare");
    h.pools.emplace(epoch, h.makePool(epoch));
    h.candidate = epoch;
    h.shadowed = false;
    h.initialized(epoch);
    h.audit("prepare");
    return true;
}
bool ConcurrentHost::shadow(const Request& request, std::string_view entrypoint) {
    auto& h = *impl_;
    h.ownerCheck();
    h.event("shadow", object({{"request", requestValue(request)}, {"entrypoint", TV::string(std::string(entrypoint))}}),
            true);
    if (h.stopped || !h.candidate)
        return h.rejectControl("shadow");
    // Stateless reference scripts: fresh private runtimes prevent shadow from modifying live module state.
    auto run = [&](std::uint64_t epoch) {
        Generation clone(h.assets, epoch, h.service);
        auto state = h.state(request.player.bits);
        auto outcome = executeImmediate(clone, request, state, entrypoint, false, nullptr, h.config.maxAwaitRounds);
        return object({{"state", stateValue(state)}, {"outcome", outcomeValue(outcome)}});
    };
    const auto baseline = run(h.active), candidate = run(*h.candidate);
    const auto mismatch = difference(baseline, candidate, "shadow");
    h.shadowed = !mismatch;
    h.event("shadow_result", object({{"baseline", baseline},
                                     {"candidate", candidate},
                                     {"matched", TV::boolean(h.shadowed)},
                                     {"divergence", TV::string(mismatch.value_or(""))}}));
    h.audit(h.shadowed ? "shadow" : "shadow_diverged");
    return h.shadowed;
}
bool ConcurrentHost::activate() {
    auto& h = *impl_;
    h.ownerCheck();
    h.event("activate", TV::nil(), true);
    if (h.stopped || !h.candidate || !h.shadowed || h.rollback)
        return h.rejectControl("activate");
    h.rollback = h.active;
    h.active = *h.candidate;
    h.candidate.reset();
    h.shadowed = false;
    h.audit("activate");
    h.pump();
    return true;
}
bool ConcurrentHost::commitReload() {
    auto& h = *impl_;
    h.ownerCheck();
    h.event("commit", TV::nil(), true);
    if (h.stopped || !h.rollback)
        return h.rejectControl("commit");
    h.rollback.reset();
    h.audit("commit");
    h.collectInternal();
    return true;
}
bool ConcurrentHost::rollback() {
    auto& h = *impl_;
    h.ownerCheck();
    h.event("rollback", TV::nil(), true);
    if (h.stopped || !h.rollback)
        return h.rejectControl("rollback");
    h.active = *h.rollback;
    h.rollback.reset();
    h.audit("rollback");
    h.collectInternal();
    h.pump();
    return true;
}
void ConcurrentHost::collect() {
    auto& h = *impl_;
    h.ownerCheck();
    h.event("collect", TV::nil(), true);
    h.collectInternal();
}
void ConcurrentHost::shutdown(std::string reason) {
    auto& h = *impl_;
    h.ownerCheck();
    if (h.stopped)
        return;
    h.event("shutdown", TV::string(std::move(reason)), true);
    h.stopped = true;
    while (!h.jobs.empty()) {
        const auto id = h.jobs.begin()->first;
        const auto route = h.jobs.begin()->second.route;
        h.terminal(id,
                   route ? h.slotFor(*route).generation->cancel() : failure("cancelled", luax::StopReason::cancelled));
    }
    if (h.workers)
        h.workers->stop();
    h.reservations.clear();
    h.reservationBytes = 0;
    h.timers.clear();
    h.awaitingQueue.clear();
    h.awaitingBytes = 0;
    h.pools.clear();
    h.active = 0;
    h.candidate.reset();
    h.rollback.reset();
    h.shadowed = false;
    h.audit("shutdown");
    if (h.process->snapshot().liveBytes != 0)
        throw std::runtime_error("shutdown retained VM memory");
}
void ConcurrentHost::printMetrics() const {
    const auto& h = *impl_;
    h.ownerCheck();
    const auto outbox = h.outbox.stats();
    const auto worker = h.workers ? h.workers->stats() : WorkerStats{};
    const auto roles = h.roles();
    std::cout << "metrics active=" << h.active << " candidate=" << h.candidate.value_or(0)
              << " rollback=" << h.rollback.value_or(0) << " instances_per_generation=" << h.config.instances
              << " retiring=" << integer(field(roles, "retiring")) << " workers=" << h.config.workers
              << " inflight=" << h.pending() << " waiting=" << h.queue.size() << " requests=" << h.jobs.size()
              << " request_bytes=" << h.requestBytes << " await_queued=" << h.awaitingQueue.size()
              << " await_queued_bytes=" << h.awaitingBytes << " reservations=" << h.reservations.size()
              << " reservation_bytes=" << h.reservationBytes << " timers=" << h.timers.size()
              << " worker_queued=" << worker.queued << " worker_running=" << worker.running
              << " worker_peak=" << worker.peakQueued << " job_peak_bytes=" << worker.peakQueueBytes
              << " completion_queued=" << outbox.count << " completion_peak=" << outbox.peakCount
              << " completion_peak_bytes=" << outbox.peakBytes << " completion_backpressure=" << outbox.backpressure
              << " dedup_entries=" << h.cache.size() << " dedup_bytes=" << h.cacheBytes
              << " journal_bytes=" << h.journalBytes << " resident=" << h.pools.size()
              << " process_live=" << h.process->snapshot().liveBytes;
    for (const auto& [key, value] : h.counters)
        std::cout << ' ' << key << '=' << value;
    std::cout << '\n';
}
const TV::Array& ConcurrentHost::events() const {
    impl_->ownerCheck();
    return impl_->journal;
}
TV ConcurrentHost::snapshot() const {
    const auto& h = *impl_;
    h.ownerCheck();
    TV::Array profiles, cache;
    std::vector<luax::TransferObjectEntry> counters;
    for (const auto& [player, state] : h.profiles)
        profiles.push_back(object({{"player", TV::taggedScalar(playerTag, player)}, {"state", stateValue(state)}}));
    for (const auto& [id, entry] : h.cache)
        cache.push_back(object({{"request", TV::taggedScalar(requestTag, id)},
                                {"fingerprint", entry.fingerprint},
                                {"outcome", outcomeValue(entry.outcome)},
                                {"route", routeValue(entry.route)}}));
    for (const auto& [key, value] : h.counters)
        counters.push_back({key, number(value)});
    return object({{"profiles", TV::array(std::move(profiles))},
                   {"cache", TV::array(std::move(cache))},
                   {"counters", object(std::move(counters))},
                   {"roles", h.roles()},
                   {"jobs", number(h.jobs.size())},
                   {"reservations", number(h.reservations.size())},
                   {"reservation_bytes", number(h.reservationBytes)},
                   {"await_queued", number(h.awaitingQueue.size())},
                   {"await_queued_bytes", number(h.awaitingBytes)},
                   {"timers", number(h.timers.size())},
                   {"pending", number(h.pending())},
                   {"stopped", TV::boolean(h.stopped)}});
}
TV ConcurrentHost::record() const {
    impl_->ownerCheck();
    if (!impl_->recordEvents)
        throw std::runtime_error("event recording is disabled for this host");
    return object({{"format", TV::string("luax.reference.concurrent")},
                   {"version", TV::integer(2)},
                   {"identities", identities()},
                   {"config", configValue(impl_->config)},
                   {"events", TV::array(events())},
                   {"final", snapshot()}});
}
void ConcurrentHost::applyRecordedInput(const TV& event) {
    auto& h = *impl_;
    h.ownerCheck();
    if (!h.replay || !boolean(field(event, "input")))
        throw std::runtime_error("replay input expected");
    const auto time = unsignedNumber(field(event, "time_ms"));
    if (time < h.now || time > static_cast<std::uint64_t>(INT64_MAX) - 60000)
        throw std::runtime_error("invalid replay clock");
    h.now = time;
    const auto kind = text(field(event, "kind"));
    const auto& data = field(event, "data");
    if (kind == "submit")
        (void)submit(scheduledFrom(data));
    else if (kind == "cancel")
        cancel(tagBits(data, requestTag));
    else if (kind == "advance")
        advance(unsignedNumber(data));
    else if (kind == "completion")
        complete({routeFrom(field(data, "route")), array(field(data, "values")),
                  boolean(field(data, "repository_failure"))});
    else if (kind == "prepare")
        (void)prepare(unsignedNumber(data));
    else if (kind == "shadow")
        (void)shadow(requestFrom(field(data, "request")), text(field(data, "entrypoint")));
    else if (kind == "activate")
        (void)activate();
    else if (kind == "commit")
        (void)commitReload();
    else if (kind == "rollback")
        (void)rollback();
    else if (kind == "collect")
        collect();
    else if (kind == "shutdown")
        shutdown(text(data));
    else
        throw std::runtime_error("unsupported replay input: " + kind);
}
luax::TransferValueLimits concurrentRecordLimits() {
    luax::TransferValueLimits limits;
    limits.maxTotalBytes = 4 * 1024 * 1024;
    limits.maxDepth = 64;
    limits.maxNodes = 262144;
    limits.maxArrayElements = 65536;
    limits.maxObjectEntries = 262144;
    limits.maxStringBytes = limits.maxBufferBytes = 4 * 1024 * 1024;
    limits.maxObjectKeyBytes = 1024;
    return limits;
}
void saveConcurrentRecord(const std::filesystem::path& path, const TV& record) {
    write(path, take(luax::encodeTransferValue(record, concurrentRecordLimits())));
}
TV loadConcurrentRecord(const std::filesystem::path& path) {
    if (std::filesystem::file_size(path) > 4 * 1024 * 1024 + 4)
        throw std::runtime_error("concurrent record file too large");
    return take(luax::decodeTransferValue(read(path), concurrentRecordLimits()));
}
int replayConcurrent(const std::filesystem::path& assets, const TV& record) {
    if (text(field(record, "format")) != "luax.reference.concurrent" || integer(field(record, "version")) != 2)
        throw std::runtime_error("unsupported concurrent record format: only v2 is supported");
    if (auto mismatch = difference(field(record, "identities"), identities(), "$.identities"))
        throw std::runtime_error(*mismatch);
    const auto& expected = array(field(record, "events"));
    if (expected.size() > 4096)
        throw std::runtime_error("concurrent event count limit");
    ConcurrentHost host(assets, configFrom(field(record, "config")), true, false);
    std::size_t cursor = 0;
    CompletionRoute context;
    auto report = [&](std::string_view path, const TV* event = nullptr) {
        auto route = context;
        if (route.invocation == 0 && event)
            if (const auto parsed = eventRoute(*event))
                route = *parsed;
        std::cout << "divergence event=" << cursor << " request=" << route.request << " invocation=" << route.invocation
                  << " await_seq=" << route.awaitSeq << " path=" << path << '\n';
    };
    auto compare = [&]() {
        const auto& actual = host.events();
        while (cursor < actual.size()) {
            const auto path = "$.events[" + std::to_string(cursor) + "]";
            auto mismatch = cursor < expected.size() ? difference(field(expected[cursor], "kind"),
                                                                  field(actual[cursor], "kind"), path + ".kind")
                                                     : std::optional<std::string>(path + ": unexpected event");
            if (!mismatch)
                mismatch = difference(expected[cursor], actual[cursor], path);
            if (mismatch) {
                report(*mismatch, &actual[cursor]);
                return false;
            }
            ++cursor;
        }
        return true;
    };
    if (!compare())
        return 2;
    while (cursor < expected.size()) {
        if (!boolean(field(expected[cursor], "input"))) {
            report("$.events[" + std::to_string(cursor) + "]: missing owner output", &expected[cursor]);
            return 2;
        }
        context = eventRoute(expected[cursor]).value_or(CompletionRoute{});
        if (text(field(expected[cursor], "kind")) == "submit")
            context.request = scheduledFrom(field(expected[cursor], "data")).request.id.bits;
        host.applyRecordedInput(expected[cursor]);
        if (!compare())
            return 2;
    }
    if (auto mismatch = difference(field(record, "final"), host.snapshot(), "$.final")) {
        report(*mismatch);
        return 2;
    }
    std::cout << "concurrent replay matched events=" << cursor << " external_io=0 authoritative_effects=0\n";
    return 0;
}
TV tamperConcurrentRecord(const TV& record) {
    auto events = array(field(record, "events"));
    std::size_t selected = events.size();
    for (std::size_t i = 0; i < events.size(); ++i) {
        const auto& event = events[i];
        if (boolean(field(event, "input")) && text(field(event, "kind")) == "completion" &&
            !array(field(field(event, "data"), "values")).empty()) {
            if (selected == events.size())
                selected = i;
            if (unsignedNumber(field(field(field(event, "data"), "route"), "await_seq")) == 2) {
                selected = i;
                break;
            }
        }
    }
    for (std::size_t i = 0; i < events.size(); ++i) {
        if (i != selected)
            continue;
        auto& event = events[i];
        if (!boolean(field(event, "input")) || text(field(event, "kind")) != "completion")
            continue;
        auto data = field(event, "data");
        auto values = array(field(data, "values"));
        if (values.empty() || integer(values[0]) == INT64_MAX)
            continue;
        values[0] = TV::integer(integer(values[0]) + 1);
        event = replace(event, "data", replace(data, "values", TV::array(std::move(values))));
        return replace(record, "events", TV::array(std::move(events)));
    }
    throw std::runtime_error("no mutable completion in concurrent record");
}
} // namespace reference
