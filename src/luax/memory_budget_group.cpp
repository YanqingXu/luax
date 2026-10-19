#include <luax/Memory.hpp>

#include "luax/hierarchical_memory_resource.hpp"

#include <memory>
#include <new>
#include <utility>

namespace luax {

namespace {

[[nodiscard]] bool validLimits(const MemoryBudgetLimits& limits) noexcept {
    if (limits.hardLimitBytes == MemoryBudgetLimits::unlimited) {
        return limits.emergencyReserveBytes == 0;
    }
    if (limits.emergencyReserveBytes > limits.hardLimitBytes) {
        return false;
    }
    const luax::usize normalLimit = limits.hardLimitBytes - limits.emergencyReserveBytes;
    return limits.softLimitBytes == MemoryBudgetLimits::unlimited || limits.softLimitBytes <= normalLimit;
}

[[nodiscard]] Error invalidLimitsError() {
    return Error(ErrorCode::invalid_argument, ErrorPhase::configuration,
                 "MemoryBudgetGroup requires soft <= hard - reserve and a finite reserve owner");
}

[[nodiscard]] Error allocationError() {
    return Error(ErrorCode::resource_limit, ErrorPhase::configuration, "MemoryBudgetGroup allocation failed",
                 StopReason::memory_limit);
}

} // 命名空间

MemoryBudgetGroup::MemoryBudgetGroup(luax::Ptr<detail::MemoryBudgetGroupState> state) noexcept
    : state_(std::move(state)) {}

MemoryBudgetGroup::~MemoryBudgetGroup() = default;

Result<luax::Ptr<MemoryBudgetGroup>>
MemoryBudgetGroup::createProcess(MemoryBudgetLimits limits, luax::Ptr<MemoryResource> resource) noexcept {
    try {
        if (!validLimits(limits)) {
            return luax::Unexpect<luax::Error>(invalidLimitsError());
        }
        auto state = std::make_shared<detail::MemoryBudgetGroupState>();
        state->scope = MemoryScope::process;
        state->upstream = std::move(resource);
        state->process = detail::HierarchicalMemoryResource::makeLedger(MemoryScope::process, limits);
        return luax::Ptr<MemoryBudgetGroup>(new MemoryBudgetGroup(std::move(state)));
    } catch (const std::bad_alloc&) {
        return luax::Unexpect<luax::Error>(allocationError());
    } catch (...) {
        return luax::Unexpect<luax::Error>(Error(ErrorCode::internal_error, ErrorPhase::configuration,
                                     "Unknown MemoryBudgetGroup construction failure", StopReason::runtime_fault));
    }
}

Result<luax::Ptr<MemoryBudgetGroup>>
MemoryBudgetGroup::createService(MemoryBudgetLimits limits) const noexcept {
    try {
        if (state_ == nullptr || state_->scope != MemoryScope::process) {
            return luax::Unexpect<luax::Error>(Error(ErrorCode::invalid_state, ErrorPhase::configuration,
                                         "Only a process MemoryBudgetGroup can create a service child"));
        }
        if (!validLimits(limits)) {
            return luax::Unexpect<luax::Error>(invalidLimitsError());
        }
        auto state = std::make_shared<detail::MemoryBudgetGroupState>();
        state->scope = MemoryScope::service;
        state->upstream = state_->upstream;
        state->process = state_->process;
        state->service = detail::HierarchicalMemoryResource::makeLedger(MemoryScope::service, limits);
        return luax::Ptr<MemoryBudgetGroup>(new MemoryBudgetGroup(std::move(state)));
    } catch (const std::bad_alloc&) {
        return luax::Unexpect<luax::Error>(allocationError());
    } catch (...) {
        return luax::Unexpect<luax::Error>(Error(ErrorCode::internal_error, ErrorPhase::configuration,
                                     "Unknown service MemoryBudgetGroup construction failure",
                                     StopReason::runtime_fault));
    }
}

MemoryScope MemoryBudgetGroup::scope() const noexcept {
    return state_ != nullptr ? state_->scope : MemoryScope::process;
}

MemoryLedgerSnapshot MemoryBudgetGroup::snapshot() const noexcept {
    if (state_ == nullptr) {
        return {};
    }
    return state_->scope == MemoryScope::process ? state_->process->snapshot() : state_->service->snapshot();
}

} // 命名空间 luax
