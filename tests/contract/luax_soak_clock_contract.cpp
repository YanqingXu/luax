#include "soak/soak_clock.hpp"

#include <chrono>
#include <cstdlib>
#include <initializer_list>
#include <iostream>
#include <string_view>

namespace {

using namespace std::chrono_literals;
using luax::soak::ClockFailure;
using luax::soak::ClockMonitor;
using luax::soak::ClockSample;

void require(bool condition, std::string_view message) {
    if (!condition) {
        std::cerr << "Soak clock: " << message << '\n';
        std::exit(1);
    }
}

ClockSample sample(std::chrono::milliseconds steady, std::chrono::milliseconds wall) {
    return {std::chrono::steady_clock::time_point(steady), std::chrono::system_clock::time_point(wall)};
}

void completionAndElapsedTimes() {
    ClockMonitor clock(sample(120s, 1000s), 10s);
    auto observation = clock.observe(sample(120s, 1000s));
    require(observation.failure == ClockFailure::none && !observation.complete && observation.steadyElapsed == 0s,
            "an unchanged sample must be valid and incomplete");
    observation = clock.observe(sample(129s, 1009s));
    require(observation.failure == ClockFailure::none && !observation.complete, "a short run must not complete");
    observation = clock.observe(sample(130s, 1010s));
    require(observation.failure == ClockFailure::none && observation.complete, "both clocks must reach the deadline");
    observation = clock.observe(sample(131250ms, 1011500ms));
    require(observation.steadyElapsed == 11250ms && observation.wallElapsed == 11500ms && observation.drift == 250ms,
            "real elapsed times and overshoot must remain unmodified");

    ClockMonitor steadyAhead(sample(0s, 100s), 10s);
    observation = steadyAhead.observe(sample(10s, 109s));
    require(observation.failure == ClockFailure::none && !observation.complete,
            "steady completion must not replace wall completion");
    observation = steadyAhead.observe(sample(11s, 110s));
    require(observation.complete && observation.steadyElapsed == 11s,
            "waiting for wall time must preserve steady time");

    ClockMonitor wallAhead(sample(0s, 100s), 10s);
    observation = wallAhead.observe(sample(9s, 110s));
    require(observation.failure == ClockFailure::none && !observation.complete,
            "wall completion must not replace steady completion");
    observation = wallAhead.observe(sample(10s, 111s));
    require(observation.complete && observation.wallElapsed == 11s, "waiting for steady time must preserve wall time");
}

void driftAndFailureRetention() {
    ClockMonitor ahead(sample(0s, 0s), 60s);
    auto observation = ahead.observe(sample(10s, 15s));
    require(observation.failure == ClockFailure::none && observation.drift == 5s,
            "the exact positive drift boundary must be accepted");
    observation = ahead.observe(sample(20s, 25001ms));
    require(observation.failure == ClockFailure::drift_exceeded && !observation.complete,
            "positive drift beyond the fixed budget must fail");
    observation = ahead.observe(sample(60s, 60s));
    require(observation.failure == ClockFailure::drift_exceeded && !observation.complete,
            "later agreement must not erase an earlier clock failure");

    ClockMonitor behind(sample(0s, 0s), 60s);
    observation = behind.observe(sample(15s, 10s));
    require(observation.failure == ClockFailure::none && observation.drift == -5s,
            "the exact negative drift boundary must be accepted");
    observation = behind.observe(sample(25001ms, 20s));
    require(observation.failure == ClockFailure::drift_exceeded && observation.steadyElapsed == 25001ms,
            "negative drift must fail without capping elapsed time");

    ClockMonitor gradual(sample(0s, 0s), 120s);
    for (int index = 1; index <= 6; ++index) {
        observation = gradual.observe(sample(10s * index, 11s * index));
        require(observation.failure == (index <= 5 ? ClockFailure::none : ClockFailure::drift_exceeded),
                "small repeated drift must be checked against the original start");
    }

    ClockMonitor oldCandidate(sample(0s, 0s), 86400s);
    observation = oldCandidate.observe(sample(86400s, 85247s));
    require(observation.failure == ClockFailure::drift_exceeded && !observation.complete &&
                observation.steadyElapsed == 86400s && observation.wallElapsed == 85247s,
            "the archived 24-hour candidate clock mismatch must fail without rewriting either duration");
}

void reversedClocksAndInvalidDuration() {
    ClockMonitor steady(sample(0s, 100s), 20s);
    require(steady.observe(sample(10s, 110s)).failure == ClockFailure::none, "steady baseline must be accepted");
    auto observation = steady.observe(sample(9999ms, 111s));
    require(observation.failure == ClockFailure::steady_clock_reversed && !observation.complete,
            "even a one-millisecond steady reversal within the drift budget must fail");

    ClockMonitor wall(sample(0s, 100s), 20s);
    require(wall.observe(sample(10s, 110s)).failure == ClockFailure::none, "wall baseline must be accepted");
    observation = wall.observe(sample(11s, 109999ms));
    require(observation.failure == ClockFailure::wall_clock_reversed && !observation.complete,
            "even a one-millisecond wall reversal within the drift budget must fail");

    ClockMonitor beforeStart(sample(10s, 100s), 20s);
    observation = beforeStart.observe(sample(9s, 101s));
    require(observation.failure == ClockFailure::steady_clock_reversed && observation.steadyElapsed == -1s,
            "samples before the start must fail and retain their actual elapsed time");

    for (const auto requested : {0s, -1s}) {
        ClockMonitor invalid(sample(0s, 0s), requested);
        observation = invalid.observe(sample(20s, 20s));
        require(observation.failure == ClockFailure::invalid_duration && !observation.complete,
                "a non-positive requested duration must never complete successfully");
    }
}

} // namespace

int main() {
    completionAndElapsedTimes();
    driftAndFailureRetention();
    reversedClocksAndInvalidDuration();
    std::cout << "Luax soak dual-clock contract passed.\n";
    return 0;
}
