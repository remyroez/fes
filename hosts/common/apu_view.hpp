#pragma once

// Describes the APU's channels in words for the debugger. Without SDL or ImGui.

#include <fes/debug.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace fes::host {

// `channel` is a fes_apu_channel_t everywhere.

// The pitch in Hz. For noise and DMC, the rate of the shift register or sample bits.
[[nodiscard]] double channel_frequency(std::size_t channel, std::uint32_t period);

// "playing", "off", or why a channel that is on makes no sound: "muted" by its period or sweep,
// "halted" (triangle), or else "silent".
[[nodiscard]] const char* channel_state(std::size_t channel, const fes_debug_channel_t& state);

// The period in use, and the written one if the sweep has moved away from it.
[[nodiscard]] std::string channel_period(std::size_t channel, const fes_debug_channel_t& state);

// Whether the channel stops when the counter reaches 0. Otherwise the counter runs without effect.
[[nodiscard]] bool uses_length_counter(const fes_debug_channel_t& state);
[[nodiscard]] bool uses_linear_counter(const fes_debug_channel_t& state);

// What was written to the channel, except for the period.
[[nodiscard]] std::string channel_settings(std::size_t channel, const fes_debug_channel_t& state);

} // namespace fes::host
