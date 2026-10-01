#pragma once
#include "records.hpp"

namespace reference {
inline TV detached(const luax::OwnedValue& value) {
    switch (value.kind()) {
    case luax::ValueKind::nil:
        return TV::nil();
    case luax::ValueKind::boolean:
        return TV::boolean(*value.booleanIf());
    case luax::ValueKind::integer:
        return TV::integer(*value.integerIf());
    case luax::ValueKind::number:
        return TV::number(*value.numberIf());
    case luax::ValueKind::string:
        return TV::string(*value.stringIf());
    case luax::ValueKind::buffer:
        return TV::buffer(*value.bufferIf());
    case luax::ValueKind::tagged_scalar:
        return TV::taggedScalar(*value.taggedScalarIf());
    case luax::ValueKind::object_handle:
        throw std::runtime_error("object handles cannot escape into records");
    }
    throw std::runtime_error("unknown result kind");
}
inline TV awaitRequestValue(const luax::AwaitRequest& value) {
    if (const auto* request = std::get_if<luax::RepositoryAwait>(&value))
        return object({{"kind", TV::string("repository")},
                       {"repository", TV::string(request->repository)},
                       {"operation", TV::string(request->operation)},
                       {"payload", request->payload}});
    if (const auto* request = std::get_if<luax::TimerAwait>(&value)) {
        return object(
            {{"kind", TV::string("timer")}, {"delay_ns", TV::string(std::to_string(request->delayNanoseconds))}});
    }
    if (const auto* request = std::get_if<luax::RpcAwait>(&value))
        return object({{"kind", TV::string("rpc")},
                       {"service", TV::string(request->service)},
                       {"method", TV::string(request->method)},
                       {"payload", request->payload}});
    const auto& request = std::get<luax::ActorMessageAwait>(value);
    return object({{"kind", TV::string("actor_message")},
                   {"recipient", TV::taggedScalar(request.recipient)},
                   {"message", TV::string(request.message)},
                   {"payload", request.payload}});
}
struct Awaiting {
    luax::AwaitRequest request;
    luax::ExecutionSnapshot execution;
    luax::IsolateMetricsSnapshot metrics;
};
struct InvocationResult {
    std::vector<TV> values;
    std::string failure;
    luax::StopReason stop = luax::StopReason::none;
    luax::ExecutionSnapshot execution;
    luax::IsolateMetricsSnapshot metrics;
};
using DriverProgress = std::variant<Awaiting, InvocationResult>;
using Progress = std::variant<Awaiting, Outcome>;

// Borrowed Isolate; owner-only. No business response schema or Effect policy lives here.
class ExecutionDriver {
public:
    explicit ExecutionDriver(luax::Isolate isolate) : isolate_(isolate) {}
    bool pending() const {
        return pending_.has_value();
    }
    const luax::AwaitRequest& awaiting() const {
        if (!pending_)
            throw std::runtime_error("no pending Await");
        return pending_->request;
    }
    DriverProgress begin(luax::FunctionHandle function, std::span<const luax::ValueView> args,
                         luax::ExecutionOptions options) {
        if (pending_)
            throw std::runtime_error("driver already pending");
        return process(isolate_.dispatch(function, args, std::move(options)));
    }
    DriverProgress resume(std::span<const TV> values) {
        if (!pending_)
            throw std::runtime_error("driver is not pending");
        auto result = isolate_.resume(pending_->continuation, values);
        // Completion rejection may preserve a frame. This host chooses a terminal failure.
        if (!result && take(isolate_.metricsSnapshot()).continuation.activeContinuations != 0)
            check(isolate_.cancel(pending_->continuation));
        pending_.reset();
        return process(std::move(result));
    }
    InvocationResult cancel(luax::StopReason reason = luax::StopReason::cancelled) {
        if (!pending_)
            throw std::runtime_error("no pending cancellation");
        check(isolate_.cancel(pending_->continuation));
        pending_.reset();
        InvocationResult result;
        result.failure = reason == luax::StopReason::deadline ? "deadline" : "cancelled";
        result.stop = reason;
        snapshot(result);
        return result;
    }

private:
    template <typename T> void snapshot(T& result) {
        result.execution = take(isolate_.executionSnapshot());
        result.metrics = take(isolate_.metricsSnapshot());
    }
    DriverProgress process(luax::Result<luax::ExecutionStep> step) {
        if (step && std::holds_alternative<luax::ExecutionSuspended>(*step)) {
            pending_ = std::get<luax::ExecutionSuspended>(std::move(*step));
            Awaiting result{pending_->request, {}, {}};
            snapshot(result);
            return result;
        }
        InvocationResult result;
        if (!step) {
            result.failure = step.error().message();
            result.stop = step.error().stopReason();
            if (result.stop == luax::StopReason::none)
                result.stop = luax::StopReason::runtime_fault;
        } else {
            try {
                for (const auto& value : std::get<luax::ExecutionCompleted>(*step).result.values)
                    result.values.push_back(detached(value));
                result.stop = luax::StopReason::completed;
            } catch (const std::runtime_error& error) {
                result.values.clear();
                result.failure = error.what();
                result.stop = luax::StopReason::runtime_fault;
            }
        }
        snapshot(result);
        return result;
    }
    luax::Isolate isolate_;
    std::optional<luax::ExecutionSuspended> pending_;
};
} // namespace reference
