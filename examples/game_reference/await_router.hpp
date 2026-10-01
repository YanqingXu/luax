#pragma once
#include "execution.hpp"
#include <functional>
#include <map>

namespace reference {
inline constexpr std::uint64_t awaitJobHeaderBytes = 104, completionHeaderBytes = 72;
struct AwaitWork {
    luax::AwaitRequest request;
    std::vector<TV> snapshot;
    std::uint64_t bytes = 0;
    std::optional<std::uint64_t> timerDelayMs;
};
// Reference-only provider registry. Each handler produces detached input for the transport.
class AwaitRouter {
public:
    using Handler = std::function<luax::Result<std::vector<TV>>(const TV&, State, PlayerId)>;
    AwaitRouter() {
        repositories_.emplace(std::pair{"profiles", "load"},
                              [](const TV& payload, State state, PlayerId player) -> luax::Result<std::vector<TV>> {
                                  if (payload != TV::taggedScalar(playerTag, player.bits))
                                      return std::unexpected(error("profile identity mismatch"));
                                  return std::vector<TV>{TV::integer(state.balance), TV::integer(state.version)};
                              });
    }
    luax::Result<AwaitWork> prepare(const luax::AwaitRequest& request, State state, PlayerId player) const {
        luax::AwaitRequestLimits limits;
        limits.maxTimerDelayNanoseconds = 2000000000ULL;
        auto measured = luax::validateAwaitRequest(request, limits);
        if (!measured)
            return std::unexpected(measured.error());
        AwaitWork result{request, {}, awaitJobHeaderBytes + measured->logicalBytes, {}};
        if (const auto* repository = std::get_if<luax::RepositoryAwait>(&request)) {
            const auto found = repositories_.find({repository->repository, repository->operation});
            if (found == repositories_.end())
                return std::unexpected(error("unsupported_repository_operation"));
            auto values = found->second(repository->payload, state, player);
            if (!values)
                return std::unexpected(values.error());
            result.snapshot = std::move(*values);
            result.bytes += take(luax::validateTransferValues(result.snapshot)).logicalBytes;
        } else if (const auto* timer = std::get_if<luax::TimerAwait>(&request)) {
            result.timerDelayMs = (timer->delayNanoseconds + 999999) / 1000000;
        } else
            return std::unexpected(error("unsupported_await_kind"));
        return result;
    }
    void addRepository(std::string repository, std::string operation, Handler handler) {
        if (repositories_.size() >= 16 || !handler || repository.size() > 128 || operation.size() > 128 ||
            !repositories_.emplace(std::pair{std::move(repository), std::move(operation)}, std::move(handler)).second)
            throw std::runtime_error("invalid reference provider registration");
    }

private:
    std::map<std::pair<std::string, std::string>, Handler> repositories_;
};
inline std::vector<TV> immediateCompletion(const luax::AwaitRequest& request, State state, PlayerId player) {
    return take(AwaitRouter{}.prepare(request, state, player)).snapshot;
}
inline Outcome finishImmediate(Generation& generation, const Request& request, State& state, Progress progress,
                               bool cancel = false, const std::vector<TV>* recordedCompletion = nullptr,
                               std::size_t maxRounds = 64, std::size_t rounds = 0) {
    while (auto* waiting = std::get_if<Awaiting>(&progress)) {
        if (cancel)
            return generation.cancel();
        if (++rounds > maxRounds) {
            auto outcome = generation.cancel();
            outcome.failure = "await_round_limit";
            outcome.stop = luax::StopReason::runtime_fault;
            return outcome;
        }
        auto prepared = AwaitRouter{}.prepare(waiting->request, state, request.player);
        if (!prepared) {
            auto outcome = generation.cancel();
            outcome.failure = prepared.error().message();
            outcome.stop = luax::StopReason::runtime_fault;
            return outcome;
        }
        auto values = recordedCompletion && rounds == 1 ? *recordedCompletion : std::move(prepared->snapshot);
        progress = generation.resume({generation.epoch(), request.id.bits, std::move(values)});
    }
    auto outcome = std::get<Outcome>(std::move(progress));
    commit(state, outcome);
    return outcome;
}
inline Outcome executeImmediate(Generation& generation, const Request& request, State& state,
                                std::string_view entrypoint = "grant", bool cancel = false,
                                const std::vector<TV>* recordedCompletion = nullptr, std::size_t maxRounds = 64) {
    return finishImmediate(generation, request, state, generation.begin(request, state, std::nullopt, entrypoint),
                           cancel, recordedCompletion, maxRounds);
}
} // namespace reference
