#pragma once

// What the editors for sound effects and music have in common.

#include "editor_ui.hpp"

#include <optional>
#include <string>

namespace fes::host {

inline constexpr std::array<const char*, FES_APU_CHANNEL_COUNT> kChannelNames = {
    "Pulse 1", "Pulse 2", "Triangle", "Noise", "DMC",
};

// "C#4", or "$1F" for noise and DMC. Always three characters or more.
[[nodiscard]] std::string note_name(std::size_t channel, std::uint8_t note);
[[nodiscard]] int max_note(std::size_t channel);
[[nodiscard]] std::uint8_t default_note(std::size_t channel);

/* ---- Editing values. They return whether the value has changed. ---- */

bool edit_note(std::size_t channel, std::uint8_t& note);
bool edit_volume(std::uint8_t& volume);
bool edit_duty(std::size_t channel, std::uint8_t& duty);
bool edit_sweep(std::uint8_t& sweep);
bool edit_period(std::size_t channel, std::uint16_t& period);
bool edit_sample(std::uint8_t& offset, std::uint8_t& length);
// The `length` of SAMPLE with at least `bytes` bytes, as far as the sample RAM goes after `offset`.
[[nodiscard]] std::uint8_t sample_length(int bytes, std::uint8_t offset);

/* ---- Lists ---- */

// Selects, adds, copies, deletes, and renames sounds. Keeps `selected` valid.
void draw_sound_list(Document<SoundAsset>& document, std::size_t& selected);

// The commands of one channel as a table. Changes that a cartridge could not play are refused.
class StreamEditor {
public:
    // Returns whether `stream` has changed.
    bool draw(std::size_t channel, SoundStream& stream, ImVec2 size);

private:
    std::string problem_;
};

// The samples that the preview plays on the DMC channel.
class SampleSource {
public:
    void draw(EditorContext& context, const Session& session);
    void open(EditorContext& context, const std::string& path);

private:
    std::string name_ = "test tone";
    StatusLine status_;
};

} // namespace fes::host
