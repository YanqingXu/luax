#pragma once

#include <chrono>
#include <string_view>

namespace luax::soak {

inline constexpr auto maxClockDrift = std::chrono::seconds(5);

struct ClockSample {
    std::chrono::steady_clock::time_point steady;
    std::chrono::system_clock::time_point wall;
};

enum class ClockFailure {
    none,
    invalid_duration,
    steady_clock_reversed,
    wall_clock_reversed,
    drift_exceeded,
};

[[nodiscard]] constexpr std::string_view failureName(ClockFailure failure) noexcept {
    switch (failure) {
    case ClockFailure::none:
        return "none";
    case ClockFailure::invalid_duration:
        return "invalid-duration";
    case ClockFailure::steady_clock_reversed:
        return "steady-clock-reversed";
    case ClockFailure::wall_clock_reversed:
        return "wall-clock-reversed";
    case ClockFailure::drift_exceeded:
        return "clock-drift-exceeded";
    }
    return "unknown-clock-failure";
}

struct ClockObservation {
    std::chrono::nanoseconds steadyElapsed;
    std::chrono::nanoseconds wallElapsed;
    std::chrono::nanoseconds drift;
    ClockFailure failure = ClockFailure::none;
    bool complete = false;
};

// The caller supplies paired clock samples; no sleeping or system clock changes are needed in tests.
class ClockMonitor {
public:
    ClockMonitor(ClockSample started, std::chrono::seconds requestedDuration) noexcept
        : started_(started), previous_(started), requestedDuration_(requestedDuration) {
        if (requestedDuration <= std::chrono::seconds::zero()) {
            failure_ = ClockFailure::invalid_duration;
        }
    }

    [[nodiscard]] ClockObservation observe(ClockSample sample) noexcept {
        const auto steadyElapsed =
            std::chrono::duration_cast<std::chrono::nanoseconds>(sample.steady - started_.steady);
        const auto wallElapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(sample.wall - started_.wall);
        const auto drift = wallElapsed - steadyElapsed;
        if (failure_ == ClockFailure::none) {
            if (sample.steady < previous_.steady) {
                failure_ = ClockFailure::steady_clock_reversed;
            } else if (sample.wall < previous_.wall) {
                failure_ = ClockFailure::wall_clock_reversed;
            } else if (drift > maxClockDrift || drift < -maxClockDrift) {
                failure_ = ClockFailure::drift_exceeded;
            }
        }
        previous_ = sample;
        // Keep the original elapsed times, including overshoot and failed samples, for diagnostics.
        return {steadyElapsed, wallElapsed, drift, failure_,
                failure_ == ClockFailure::none && steadyElapsed >= requestedDuration_ &&
                    wallElapsed >= requestedDuration_};
    }

private:
    ClockSample started_;
    ClockSample previous_;
    std::chrono::seconds requestedDuration_;
    ClockFailure failure_ = ClockFailure::none;
};

} // namespace luax::soak
