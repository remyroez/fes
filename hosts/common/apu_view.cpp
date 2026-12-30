#include "apu_view.hpp"

#include <fes/types.h>

#include <array>
#include <cstdio>

namespace fes::host {

namespace {

bool is_pulse(std::size_t channel) {
    return channel == FES_APU_PULSE1 || channel == FES_APU_PULSE2;
}

template <typename... Args>
std::string format(const char* text, Args... args) {
    std::array<char, 128> buffer{};
    (void)std::snprintf(buffer.data(), buffer.size(), text, args...);
    return buffer.data();
}

} // namespace

double channel_frequency(std::size_t channel, std::uint32_t period) {
    constexpr double kClock = FES_AUDIO_CLOCK_HZ;
    switch (channel) {
    case FES_APU_PULSE1:
    case FES_APU_PULSE2:
        return kClock / (16.0 * (period + 1U));
    case FES_APU_TRIANGLE:
        return kClock / (32.0 * (period + 1U));
    default:
        return period == 0U ? 0.0 : kClock / period;
    }
}

const char* channel_state(std::size_t channel, const fes_debug_channel_t& state) {
    if (state.audible) {
        return "playing";
    }
    if (!state.enabled) {
        return "off";
    }
    if (state.period_muted) {
        return "muted";
    }
    return channel == FES_APU_TRIANGLE ? "halted" : "silent";
}

std::string channel_period(std::size_t channel, const fes_debug_channel_t& state) {
    if (is_pulse(channel) && state.live_period != state.period) {
        return format("%u (set %u)", unsigned{state.live_period}, unsigned{state.period});
    }
    return format("%u", unsigned{state.live_period});
}

bool uses_length_counter(const fes_debug_channel_t& state) {
    return (state.length & 0x100U) != 0U;
}

bool uses_linear_counter(const fes_debug_channel_t& state) {
    return (state.linear & 0x100U) != 0U;
}

std::string channel_settings(std::size_t channel, const fes_debug_channel_t& state) {
    static constexpr std::array<const char*, 4> kDuties = {"12.5%", "25%", "50%", "75%"};
    const unsigned volume = state.vol_env & 0x0FU;
    const char* envelope = (state.vol_env & 0x10U) != 0U ? "volume" : "decay";
    switch (channel) {
    case FES_APU_PULSE1:
    case FES_APU_PULSE2:
        return format(
            "duty %s, %s %u, sweep $%02X", kDuties[state.duty % kDuties.size()], envelope, volume,
            unsigned{state.sweep}
        );
    case FES_APU_TRIANGLE:
        return format("linear $%03X", unsigned{state.linear});
    case FES_APU_NOISE:
        return format("%s mode, %s %u", state.duty != 0U ? "short" : "long", envelope, volume);
    default:
        return format(
            "offset %u, %u bytes%s%s", unsigned{state.dmc_offset}, unsigned{state.dmc_length},
            (state.dmc_flags & 1U) != 0U ? ", loop" : "", (state.dmc_flags & 2U) != 0U ? ", irq" : ""
        );
    }
}

} // namespace fes::host
