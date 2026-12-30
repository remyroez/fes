#pragma once

/*
 * The grid of the music editor. Songs are stored as command streams (asset_formats.hpp); a track is
 * the same stream cut into rows of equal length. Converting is exact, or refused with a reason: what
 * the grid shows and writes back always sounds like the stream did.
 */

#include "asset_formats.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace fes::host {

struct TrackCell {
    enum class Action {
        none, // What sounds goes on.
        rest,
        note,
    };

    Action action = Action::none;
    std::uint8_t note = 0;
    // Set at the start of the row, before the action. They stay in effect.
    std::optional<std::uint8_t> volume;
    std::optional<std::uint8_t> duty;
    std::optional<std::uint8_t> sweep;
    std::optional<std::array<std::uint8_t, 2>> sample;
    std::optional<std::uint16_t> period;
    bool loop = false; // The song continues here after the last row. At most once per track.

    [[nodiscard]] bool empty() const { return *this == TrackCell(); }

    bool operator==(const TrackCell&) const = default;
};
using Track = std::vector<TrackCell>;

inline constexpr std::size_t kMaxTrackRows = 4096;

struct TrackResult {
    std::optional<Track> track;
    std::string problem; // Without a track.
};
// `channel` is an FES_APU_* index.
[[nodiscard]] TrackResult track_from_stream(
    std::size_t channel,
    const SoundStream& stream,
    int frames_per_row
);

// Of several loop marks, only the last one counts, as in a stream.
[[nodiscard]] SoundStream stream_from_track(const Track& track, int frames_per_row);

// The row that a track plays `row` rows after its start, or nothing after its end.
[[nodiscard]] std::optional<std::size_t> playing_row(
    const Track& track,
    std::size_t row,
    bool song_loops
);

/* ---- Whole songs. They change nothing and return false if a channel does not fit the grid. ---- */

// Plays every row for another number of frames.
[[nodiscard]] bool set_tempo(Sound& song, int frames_per_row);
// Cuts or extends all channels to the same number of rows, at least one.
[[nodiscard]] bool set_row_count(Sound& song, std::size_t rows);
// Makes all channels continue at `row` after the end, or, without a row, at the start.
[[nodiscard]] bool set_loop_row(Sound& song, std::optional<std::size_t> row);
// Moves what follows in all channels. A single one must not stay behind.
[[nodiscard]] bool insert_row(Sound& song, std::size_t row);
[[nodiscard]] bool delete_row(Sound& song, std::size_t row);

} // namespace fes::host
