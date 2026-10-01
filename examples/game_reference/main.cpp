#include "execution.hpp"
#include "concurrent.hpp"

#include <chrono>
#include <bit>
#include <charconv>
#include <deque>
#include <exception>
#include <iostream>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>

namespace reference {
class CompletionQueue {
public:
    bool post(Packet packet) {
        auto stats = luax::validateTransferValues(packet.values);
        if (!stats)
            return false;
        const auto bytes = stats->logicalBytes + 16;
        std::lock_guard lock(mutex_);
        if (closed_ || entries_.size() >= 8 || bytes > 65536 - bytes_)
            return false;
        entries_.push_back({std::move(packet), bytes});
        bytes_ += bytes;
        return true;
    }
    Packet pop() {
        std::lock_guard lock(mutex_);
        if (entries_.empty())
            throw std::runtime_error("completion queue empty");
        auto entry = std::move(entries_.front());
        entries_.pop_front();
        bytes_ -= entry.second;
        return std::move(entry.first);
    }
    void close() {
        std::lock_guard lock(mutex_);
        closed_ = true;
        entries_.clear();
        bytes_ = 0;
    }

private:
    std::mutex mutex_;
    std::deque<std::pair<Packet, std::uint64_t>> entries_;
    std::uint64_t bytes_ = 0;
    bool closed_ = false;
};
Outcome execute(Generation& generation, const Request& request, State& state, bool cancel = false,
                const std::vector<TV>* recordedCompletion = nullptr) {
    const auto step = generation.begin(request, state);
    if (!std::holds_alternative<luax::ExecutionSuspended>(step))
        throw std::runtime_error("profile must Await");
    if (cancel)
        return generation.cancel();
    CompletionQueue queue;
    auto packet = generation.completion(state);
    if (recordedCompletion)
        packet.values = *recordedCompletion;
    if (!queue.post(std::move(packet))) {
        auto outcome = generation.cancel();
        outcome.failure = "queue_full";
        return outcome;
    }
    auto outcome = generation.resume(queue.pop());
    queue.close();
    commit(state, outcome);
    return outcome;
}
class Generations {
public:
    explicit Generations(std::filesystem::path assets) : assets_(std::move(assets)) {
        luax::MemoryBudgetLimits limits;
        limits.hardLimitBytes = 128 * 1024 * 1024;
        process_ = take(luax::MemoryBudgetGroup::createProcess(limits));
        service_ = take(process_->createService(limits));
        resident_.emplace(1, std::make_unique<Generation>(assets_, 1, service_));
        audit("start", 1);
    }
    Generation& active() {
        return *resident_.at(active_);
    }
    void prepare(std::uint64_t epoch) {
        if (candidate_ || rollback_ || resident_.contains(epoch) || resident_.size() >= 3)
            throw std::runtime_error("generation admission limit or transition in progress");
        // Construction is transactional: active ownership changes only after complete loading.
        auto generation = std::make_unique<Generation>(assets_, epoch, service_);
        resident_.emplace(epoch, std::move(generation));
        candidate_ = epoch;
        shadowed_ = false;
        audit("prepare", epoch);
    }
    void shadow(const Request& request, State state) {
        if (!candidate_ || active().pending())
            throw std::runtime_error("shadow requires an idle active and candidate");
        auto activeState = state, candidateState = state;
        const auto baseline = execute(active(), request, activeState);
        const auto candidate = execute(*resident_.at(*candidate_), request, candidateState);
        auto mismatch = difference(outcomeValue(baseline), outcomeValue(candidate), "shadow.outcome");
        if (!mismatch)
            mismatch = difference(stateValue(activeState), stateValue(candidateState), "shadow.state");
        if (mismatch) {
            const auto epoch = *candidate_;
            resident_.erase(epoch);
            candidate_.reset();
            shadowed_ = false;
            audit("shadow_diverged", epoch);
            throw std::runtime_error(*mismatch);
        }
        shadowed_ = true;
        audit("shadow", *candidate_);
    }
    void activate() {
        if (!candidate_ || !shadowed_ || rollback_)
            throw std::runtime_error("candidate has not completed shadow");
        rollback_ = active_;
        active_ = *candidate_;
        candidate_.reset();
        shadowed_ = false;
        audit("activate", active_);
    }
    void commitReload() {
        if (!rollback_)
            throw std::runtime_error("no activation to commit");
        rollback_.reset();
        audit("commit", active_);
        collect();
    }
    void rollback() {
        if (!rollback_)
            throw std::runtime_error("rollback window is closed");
        active_ = *rollback_;
        rollback_.reset();
        audit("rollback", active_);
        collect();
    }
    void collect() {
        for (auto entry = resident_.begin(); entry != resident_.end();) {
            const auto epoch = entry->first;
            if (epoch == active_ || candidate_ == epoch || rollback_ == epoch || entry->second->pending()) {
                ++entry;
                continue;
            }
            entry = resident_.erase(entry);
            audit("collect", epoch);
        }
    }
    void shutdown() {
        resident_.clear();
        candidate_.reset();
        rollback_.reset();
        audit("shutdown", 0);
        std::cout << "shutdown process_live=" << process_->snapshot().liveBytes << " resident=0\n";
    }

private:
    void audit(std::string_view action, std::uint64_t epoch) const {
        std::size_t retiring = 0, pending = 0;
        for (const auto& [id, generation] : resident_) {
            if (id != active_ && candidate_ != id)
                ++retiring;
            if (generation->pending())
                ++pending;
        }
        std::cout << "generation action=" << action << " epoch=" << epoch << " active=" << active_
                  << " candidate=" << candidate_.value_or(0) << " retiring=" << retiring << " pending=" << pending
                  << " rollback=" << rollback_.value_or(0) << " resident=" << resident_.size()
                  << " process_live=" << process_->snapshot().liveBytes << '\n';
    }
    std::filesystem::path assets_;
    std::shared_ptr<luax::MemoryBudgetGroup> process_, service_;
    std::map<std::uint64_t, std::unique_ptr<Generation>> resident_;
    std::uint64_t active_ = 1;
    std::optional<std::uint64_t> candidate_, rollback_;
    bool shadowed_ = false;
};
void reloadDemo(const std::filesystem::path& assets) {
    Generations generations(assets);
    State state;
    Request request;
    generations.prepare(2);
    generations.shadow(request, state);
    auto& old = generations.active();
    (void)old.begin(request, state);
    auto packet = old.completion(state);
    generations.activate();
    generations.collect(); // Old generation remains pinned by its Await.
    auto outcome = old.resume(std::move(packet));
    commit(state, outcome);
    print(request, state, outcome, old.epoch());
    ++request.id.bits;
    ++request.clock;
    outcome = execute(generations.active(), request, state);
    print(request, state, outcome, generations.active().epoch());
    generations.rollback();
    ++request.id.bits;
    ++request.clock;
    outcome = execute(generations.active(), request, state);
    print(request, state, outcome, generations.active().epoch());
    generations.prepare(2);
    generations.shadow(request, state);
    ++request.id.bits;
    ++request.clock;
    auto& retiring = generations.active();
    (void)retiring.begin(request, state);
    auto retainedPacket = retiring.completion(state);
    generations.activate();
    generations.commitReload();
    outcome = retiring.resume(std::move(retainedPacket));
    commit(state, outcome);
    print(request, state, outcome, retiring.epoch());
    generations.collect();
    generations.shutdown();
}
TV recordSession(const std::filesystem::path& assets) {
    Generation first(assets, 1), second(assets, 2);
    State state;
    TV::Array entries;
    for (int index = 0; index < 5; ++index) {
        auto& generation = index % 2 == 0 ? first : second;
        Request request;
        request.id.bits += static_cast<std::uint64_t>(index);
        request.clock += index;
        request.seed += index;
        request.failAfterStage = index == 3;
        const State before = state;
        const std::vector<TV> completion{TV::integer(state.balance), TV::integer(state.version)};
        const bool cancel = index == 4;
        auto outcome = execute(generation, request, state, cancel);
        print(request, state, outcome, generation.epoch());
        entries.push_back(object({{"request", requestValue(request)},
                                  {"before", stateValue(before)},
                                  {"after", stateValue(state)},
                                  {"epoch", TV::integer(static_cast<std::int64_t>(generation.epoch()))},
                                  {"await", generation.awaitValue()},
                                  {"completion", TV::array(completion)},
                                  {"cancel", TV::boolean(cancel)},
                                  {"outcome", outcomeValue(outcome)}}));
    }
    return object({{"format", TV::string("luax.reference.replay")},
                   {"version", TV::integer(2)},
                   {"identities", identities()},
                   {"initial", stateValue({})},
                   {"generations", TV::array({first.identityValue(), second.identityValue()})},
                   {"entries", TV::array(std::move(entries))}});
}
int replaySession(const std::filesystem::path& assets, const TV& record) {
    if (text(field(record, "format")) != "luax.reference.replay" || integer(field(record, "version")) != 2)
        throw std::runtime_error("unsupported record format");
    if (auto mismatch = difference(field(record, "identities"), identities(), "$.identities"))
        throw std::runtime_error(*mismatch);
    std::map<std::uint64_t, std::unique_ptr<Generation>> generations;
    const auto& starts = array(field(record, "generations"));
    if (starts.empty() || starts.size() > 2)
        throw std::runtime_error("record generation limit");
    for (const auto& start : starts) {
        const auto epoch = integer(field(start, "epoch"));
        if (epoch < 1 || epoch > 2 || generations.contains(static_cast<std::uint64_t>(epoch)))
            throw std::runtime_error("invalid/duplicate record epoch");
        auto generation = std::make_unique<Generation>(assets, static_cast<std::uint64_t>(epoch));
        if (auto mismatch =
                difference(start, generation->identityValue(), "$.generations[" + std::to_string(epoch) + "]"))
            throw std::runtime_error(*mismatch);
        generations.emplace(static_cast<std::uint64_t>(epoch), std::move(generation));
    }
    State state = stateFrom(field(record, "initial"));
    const auto& entries = array(field(record, "entries"));
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        const auto epoch = integer(field(entry, "epoch"));
        if (epoch < 1 || !generations.contains(static_cast<std::uint64_t>(epoch)))
            throw std::runtime_error("unsupported record epoch");
        auto& generation = *generations.at(static_cast<std::uint64_t>(epoch));
        if (auto mismatch = difference(field(entry, "before"), stateValue(state), "before")) {
            std::cout << "divergence entry=" << i << " path=" << *mismatch << '\n';
            return 2;
        }
        auto request = requestFrom(field(entry, "request"));
        auto outcome =
            execute(generation, request, state, boolean(field(entry, "cancel")), &array(field(entry, "completion")));
        for (const auto& [name, actual] : std::vector<std::pair<std::string, TV>>{{"await", generation.awaitValue()},
                                                                                  {"outcome", outcomeValue(outcome)},
                                                                                  {"after", stateValue(state)}}) {
            if (auto mismatch = difference(field(entry, name), actual, name)) {
                std::cout << "divergence entry=" << i << " request=" << request.id.bits << " path=" << *mismatch
                          << '\n';
                return 2;
            }
        }
        print(request, state, outcome, generation.epoch());
    }
    std::cout << "replay matched entries=" << entries.size() << " external_io=0 authoritative_effects=0\n";
    return 0;
}
TV tamperRecord(const TV& record) {
    auto entries = array(field(record, "entries"));
    if (entries.empty())
        throw std::runtime_error("record has no entries");
    auto completion = array(field(entries[0], "completion"));
    if (completion.empty() || integer(completion[0]) == std::numeric_limits<std::int64_t>::max())
        throw std::runtime_error("cannot alter completion");
    completion[0] = TV::integer(integer(completion[0]) + 1);
    entries[0] = replace(entries[0], "completion", TV::array(std::move(completion)));
    return replace(record, "entries", TV::array(std::move(entries)));
}
template <typename T> T decimal(std::string_view value) {
    T result{};
    const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
    if (parsed.ec != std::errc{} || parsed.ptr != value.data() + value.size())
        throw std::runtime_error("invalid decimal request field");
    return result;
}
Request parseRequest(std::span<const std::string_view> fields) {
    if (fields.size() != 3 && fields.size() != 5)
        throw std::runtime_error("request requires PLAYER REQUEST AMOUNT [SEED CLOCK]");
    Request request;
    request.player.bits = decimal<std::uint64_t>(fields[0]);
    request.id.bits = decimal<std::uint64_t>(fields[1]);
    request.amount = decimal<std::int64_t>(fields[2]);
    if (fields.size() == 5) {
        request.seed = decimal<std::int64_t>(fields[3]);
        request.clock = decimal<std::int64_t>(fields[4]);
    }
    return request;
}
void timeoutDemo(const std::filesystem::path& assets) {
    Generation generation(assets, 1);
    State state;
    Request request;
    (void)generation.begin(request, state, std::chrono::milliseconds(100));
    auto packet = generation.completion(state);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    auto outcome = generation.resume(std::move(packet));
    commit(state, outcome);
    print(request, state, outcome, 1);
    if (outcome.stop != luax::StopReason::deadline || state != State{} || !outcome.effects.empty() ||
        generation.pending())
        throw std::runtime_error("timeout did not preserve state and release Await");
}
void codecDemo() {
    const auto value =
        object({{"z", TV::array({TV::nil(), TV::boolean(true), TV::integer(std::numeric_limits<std::int64_t>::min()),
                                 TV::number(std::bit_cast<double>(0x7ff8000000000123ULL)), TV::number(-0.0),
                                 TV::taggedScalar(playerTag, UINT64_MAX)})},
                {"a", TV::buffer({std::byte{0}, std::byte{255}})},
                {"text", TV::string(std::string("a\0b", 3))}});
    const auto encoded = take(luax::encodeTransferValue(value));
    const auto decoded = take(luax::decodeTransferValue(encoded));
    if (take(luax::encodeTransferValue(decoded)) != encoded)
        throw std::runtime_error("codec round-trip differs");
    if (luax::decodeTransferValue(std::span(encoded).first(encoded.size() - 1)))
        throw std::runtime_error("codec accepted truncated value");
    std::cout << "codec bit_exact=1 canonical_keys=1 truncated_rejected=1 bytes=" << encoded.size() << '\n';
}
} // namespace reference

int main(int argc, char** argv) {
    try {
        if (argc < 2 || argc > 64)
            throw std::runtime_error(
                "usage: luax-game-reference ASSETS [run|cancel|error|timeout|codec|reload|serve|request PLAYER REQUEST "
                "AMOUNT [SEED CLOCK]|record FILE|replay FILE|tamper INPUT OUTPUT|concurrent|overload|"
                "concurrent-record FILE|concurrent-replay FILE|concurrent-tamper INPUT OUTPUT] [CONCURRENT OPTIONS]");
        const std::string mode = argc >= 3 ? argv[2] : "run";
        if (mode == "codec" && argc == 3) {
            reference::codecDemo();
            return 0;
        }
        if (mode == "timeout" && argc == 3) {
            reference::timeoutDemo(argv[1]);
            return 0;
        }
        if (mode == "serve" || mode.starts_with("concurrent") || mode == "overload") {
            return reference::runConcurrent(argc, argv);
        }
        if (mode == "reload" && argc == 3) {
            reference::reloadDemo(argv[1]);
            return 0;
        }
        if (mode == "record" && argc == 4) {
            reference::saveRecord(argv[3], reference::recordSession(argv[1]));
            return 0;
        }
        if (mode == "replay" && argc == 4)
            return reference::replaySession(argv[1], reference::loadRecord(argv[3]));
        if (mode == "tamper" && argc == 5) {
            reference::saveRecord(argv[4], reference::tamperRecord(reference::loadRecord(argv[3])));
            return 0;
        }
        if (mode != "run" && mode != "cancel" && mode != "error" && mode != "request")
            throw std::runtime_error("unknown mode");
        if (mode != "request" && argc > 3)
            throw std::runtime_error("unexpected mode arguments");
        reference::Generation generation(argv[1], 1);
        reference::State state;
        reference::Request request;
        if (mode == "request") {
            std::vector<std::string_view> fields;
            for (int i = 3; i < argc; ++i)
                fields.push_back(argv[i]);
            request = reference::parseRequest(fields);
        }
        request.failAfterStage = mode == "error";
        const auto outcome = reference::execute(generation, request, state, mode == "cancel");
        reference::print(request, state, outcome, 1);
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "luax-game-reference: " << e.what() << '\n';
        return 1;
    }
}
