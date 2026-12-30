#pragma once

#include <fes/types.h>

#include <algorithm>
#include <cstdint>

namespace fes::host {

/*
 * Turns the time between display refreshes into a number of 60 Hz console frames.
 *
 * The first frame of each refresh may come a little early. On a display of about 60 Hz, whose timing
 * always jitters around the 1/60 s threshold, this gives one frame per refresh instead of a stutter
 * of none and two.
 */
class FrameClock {
public:
    static constexpr int kMaxSteps = 4; // After a hiccup, drop time instead of racing.

    void reset() { credit_ = 0; }

    [[nodiscard]] int advance(std::uint64_t elapsed_ns) {
        credit_ += static_cast<std::int64_t>(std::min(elapsed_ns, kMaxElapsedNs)) *
                   std::int64_t{FES_FRAME_RATE};
        int steps = 0;
        while (steps < kMaxSteps && credit_ >= (steps == 0 ? kFrame - kSlack : kFrame)) {
            credit_ -= kFrame;
            ++steps;
        }
        credit_ = std::min(credit_, kFrame);
        return steps;
    }

private:
    // Time in units of 1/60 ns, so that one console frame is a whole number.
    static constexpr std::int64_t kFrame = 1'000'000'000;
    static constexpr std::int64_t kSlack = kFrame / 4;
    static constexpr std::uint64_t kMaxElapsedNs = 100'000'000;

    std::int64_t credit_ = 0;
};

} // namespace fes::host
