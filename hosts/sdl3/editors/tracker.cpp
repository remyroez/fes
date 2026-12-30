#include "tracker.hpp"

#include <algorithm>
#include <utility>

namespace fes::host {

namespace {

// What commands leave behind for the rest of the stream. The driver starts with these values.
struct StreamState {
    std::uint8_t length = 1;
    std::uint8_t volume = 0x1F;
    std::uint8_t duty = 2;
    std::uint8_t sweep = 0;
    std::array<std::uint8_t, 2> sample{};
};

// Whether repeating the settings of `cell` at the end of the stream would change nothing.
bool keeps_state(std::size_t channel, const TrackCell& cell, const StreamState& end) {
    if (channel == FES_APU_NOISE && cell.duty) {
        return false; // Noise notes change it, too.
    }
    return cell.volume.value_or(end.volume) == end.volume &&
           cell.duty.value_or(end.duty) == end.duty &&
           cell.sweep.value_or(end.sweep) == end.sweep &&
           cell.sample.value_or(end.sample) == end.sample && !cell.period;
}

bool uses_length(const SoundCommand& command) {
    return command.is_note() || command.op == FES_SOUND_OP_REST;
}

TrackResult refuse(const char* problem) {
    return {std::nullopt, problem};
}

} // namespace

TrackResult track_from_stream(
    std::size_t channel,
    const SoundStream& stream,
    int frames_per_row
) {
    if (frames_per_row < 1 || frames_per_row > kMaxFramesPerRow) {
        return refuse("The number of frames per row is invalid.");
    }
    const auto row_frames = static_cast<std::size_t>(frames_per_row);
    // Playing passes every loop mark before it reaches the end, so the last one wins.
    std::size_t loop_at = stream.size();
    for (std::size_t i = 0; i < stream.size(); ++i) {
        loop_at = stream[i].op == FES_SOUND_OP_LOOP ? i : loop_at;
    }
    const bool has_loop = loop_at != stream.size();

    Track track;
    StreamState state;
    TrackCell pending;       // The settings since the last wait.
    TrackCell before_loop;   // Those of them that the loop does not repeat.
    std::size_t time = 0;    // Frames.
    std::optional<std::uint8_t> length_after_loop; // Used without setting it again.
    bool length_is_set = false; // Since the loop mark or the start.
    for (std::size_t i = 0; i < stream.size(); ++i) {
        const SoundCommand& command = stream[i];
        switch (command.op) {
        case FES_SOUND_OP_LENGTH:
            state.length = command.a;
            length_is_set = true;
            continue;
        case FES_SOUND_OP_VOLUME:
            pending.volume = state.volume = command.a;
            continue;
        case FES_SOUND_OP_DUTY:
            pending.duty = state.duty = command.a;
            continue;
        case FES_SOUND_OP_SWEEP:
            if (pending.period) {
                return refuse("A sweep follows a period in the same frame.");
            }
            pending.sweep = state.sweep = command.a;
            continue;
        case FES_SOUND_OP_SAMPLE:
            pending.sample = state.sample = {command.a, command.b};
            continue;
        case FES_SOUND_OP_PERIOD:
            pending.period = static_cast<std::uint16_t>(command.a | (command.b << 8));
            continue;
        case FES_SOUND_OP_LOOP:
            if (i == loop_at) {
                before_loop = pending;
                pending.loop = true;
                length_is_set = false;
                length_after_loop.reset();
            }
            continue;
        default:
            break; // It waits.
        }
        if (time % row_frames != 0U) {
            return refuse("The notes do not fit into rows of this length.");
        }
        const std::size_t row = time / row_frames;
        if (row >= kMaxTrackRows) {
            return refuse("The song is too long for the grid.");
        }
        if (uses_length(command) && !length_is_set) {
            length_is_set = true;
            length_after_loop = state.length;
        }
        if (command.is_note()) {
            pending.action = TrackCell::Action::note;
            pending.note = command.op;
        } else if (command.op == FES_SOUND_OP_REST) {
            pending.action = TrackCell::Action::rest;
        }
        track.resize(row + 1U);
        track[row] = std::exchange(pending, {});
        time += command.op == FES_SOUND_OP_HOLD ? command.a : state.length;
    }
    if (time % row_frames != 0U) {
        return refuse("The notes do not fit into rows of this length.");
    }
    if (time / row_frames > kMaxTrackRows) {
        return refuse("The song is too long for the grid.");
    }
    if (!pending.empty()) {
        return refuse("There are commands after the last note.");
    }
    // The grid repeats whole rows, and always sets the length of what it plays.
    if (has_loop && !keeps_state(channel, before_loop, state)) {
        return refuse("The loop starts between the commands of one frame.");
    }
    if (length_after_loop && *length_after_loop != state.length) {
        return refuse("A note has another length when the song repeats.");
    }
    track.resize(time / row_frames);
    return {std::move(track), {}};
}

SoundStream stream_from_track(const Track& track, int frames_per_row) {
    const auto row_frames =
        static_cast<std::size_t>(std::clamp(frames_per_row, 1, kMaxFramesPerRow));
    // Longer waits are split where a row starts.
    const std::size_t max_wait = 255U - 255U % row_frames;
    std::size_t loop_row = track.size();
    for (std::size_t row = 0; row < track.size(); ++row) {
        loop_row = track[row].loop ? row : loop_row;
    }
    SoundStream stream;
    std::optional<std::size_t> length; // As far as it is certain.
    const auto add = [&stream](std::uint8_t op, unsigned a = 0, unsigned b = 0) {
        stream.push_back({op, static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b)});
    };
    for (std::size_t row = 0; row < track.size();) {
        const TrackCell& cell = track[row];
        std::size_t next = row + 1U;
        const auto continues = [&](std::size_t at) {
            TrackCell rest = track[at];
            rest.loop = at == loop_row;
            return rest.empty();
        };
        while (next < track.size() && continues(next)) {
            ++next;
        }
        std::size_t frames = (next - row) * row_frames;
        if (row == loop_row) {
            add(FES_SOUND_OP_LOOP);
            length.reset(); // It may be another one when the song repeats.
        }
        if (cell.volume) {
            add(FES_SOUND_OP_VOLUME, *cell.volume);
        }
        if (cell.duty) {
            add(FES_SOUND_OP_DUTY, *cell.duty);
        }
        if (cell.sample) {
            add(FES_SOUND_OP_SAMPLE, (*cell.sample)[0], (*cell.sample)[1]);
        }
        if (cell.sweep) {
            add(FES_SOUND_OP_SWEEP, *cell.sweep);
        }
        if (cell.period) {
            add(FES_SOUND_OP_PERIOD, *cell.period & 0xFFU, *cell.period >> 8U);
        }
        if (cell.action != TrackCell::Action::none) {
            const std::size_t first = std::min(frames, max_wait);
            if (length != first) {
                add(FES_SOUND_OP_LENGTH, static_cast<unsigned>(first));
                length = first;
            }
            add(cell.action == TrackCell::Action::note
                    ? cell.note
                    : static_cast<std::uint8_t>(FES_SOUND_OP_REST));
            frames -= first;
        }
        while (frames > 0U) {
            const std::size_t wait = std::min(frames, max_wait);
            add(FES_SOUND_OP_HOLD, static_cast<unsigned>(wait));
            frames -= wait;
        }
        row = next;
    }
    return stream;
}

std::optional<std::size_t> playing_row(const Track& track, std::size_t row, bool song_loops) {
    if (row < track.size()) {
        return row;
    }
    if (!song_loops || track.empty()) {
        return std::nullopt;
    }
    std::size_t start = 0;
    for (std::size_t i = 0; i < track.size(); ++i) {
        start = track[i].loop ? i : start;
    }
    return start + (row - track.size()) % (track.size() - start);
}

namespace {

// Applies `edit` to each track, and writes the song with a new row length if all of them fit.
template <typename Edit>
bool edit_tracks(Sound& song, int frames_per_row, Edit edit) {
    Sound result = song;
    result.frames_per_row = frames_per_row;
    for (std::size_t channel = 0; channel < result.channels.size(); ++channel) {
        auto& stream = result.channels[channel];
        if (!stream) {
            continue;
        }
        TrackResult converted = track_from_stream(channel, *stream, song.frames_per_row);
        if (!converted.track) {
            return false;
        }
        edit(*converted.track);
        stream = stream_from_track(*converted.track, frames_per_row);
    }
    song = std::move(result);
    return true;
}

} // namespace

bool set_tempo(Sound& song, int frames_per_row) {
    return frames_per_row >= 1 && frames_per_row <= kMaxFramesPerRow &&
           edit_tracks(song, frames_per_row, [](Track&) {});
}

bool set_row_count(Sound& song, std::size_t rows) {
    return rows >= 1U && rows <= kMaxTrackRows &&
           edit_tracks(song, song.frames_per_row, [rows](Track& track) { track.resize(rows); });
}

bool set_loop_row(Sound& song, std::optional<std::size_t> row) {
    return edit_tracks(song, song.frames_per_row, [row](Track& track) {
        for (std::size_t i = 0; i < track.size(); ++i) {
            track[i].loop = i == row;
        }
    });
}

bool insert_row(Sound& song, std::size_t row) {
    return edit_tracks(song, song.frames_per_row, [row](Track& track) {
        if (row <= track.size()) {
            track.insert(track.begin() + static_cast<std::ptrdiff_t>(row), TrackCell());
        }
    });
}

bool delete_row(Sound& song, std::size_t row) {
    return edit_tracks(song, song.frames_per_row, [row](Track& track) {
        if (row < track.size()) {
            track.erase(track.begin() + static_cast<std::ptrdiff_t>(row));
        }
    });
}

} // namespace fes::host
