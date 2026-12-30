// The music grid: converting between streams and rows must never change the sound.

#include "host_test.hpp"

#include "editors/tracker.hpp"

#include <fes/preview.h>

#include <algorithm>
#include <memory>

using namespace fes::host;

namespace {

std::uint32_t random_state = 5;

std::uint32_t random_below(std::uint32_t limit) {
    return test_random(&random_state) % limit;
}
bool chance(std::uint32_t percent) {
    return random_below(100) < percent;
}

struct Destroy {
    void operator()(fes_sound_preview_t* preview) const { fes_sound_preview_destroy(preview); }
};

std::vector<std::int16_t> render(const SoundStream& stream, std::size_t channel, bool loop) {
    Sound song;
    song.channels[channel] = stream;
    Bytes bank;
    const IoResult written = to_binary(SoundAsset{FES_SOUND_BGM, {song}}, bank);
    if (!written.ok()) {
        (void)std::fprintf(stderr, "%s\n", written.message.c_str());
    }
    REQUIRE(written.ok());
    fes_sound_preview_t* raw = nullptr;
    REQUIRE(fes_sound_preview_create(&raw) == FES_OK);
    const std::unique_ptr<fes_sound_preview_t, Destroy> preview(raw);
    std::array<std::uint8_t, 4096> samples{};
    std::ranges::generate(samples, [n = 0U]() mutable { return static_cast<std::uint8_t>(++n * 29U); });
    CHECK_INT(fes_sound_preview_set_dmc_memory(raw, samples.data(), samples.size()), FES_OK);
    CHECK_INT(fes_sound_preview_load_bgm(raw, bank.data(), bank.size()), FES_OK);
    CHECK_INT(fes_sound_preview_play_bgm(raw, 0, loop), FES_OK);
    constexpr std::size_t kFrames = 150;
    std::vector<std::int16_t> pcm(kFrames * FES_SOUND_PREVIEW_SAMPLES);
    for (std::size_t i = 0; i < kFrames; ++i) {
        CHECK_INT(fes_sound_preview_step_pcm(raw, &pcm[i * FES_SOUND_PREVIEW_SAMPLES]), FES_OK);
    }
    return pcm;
}

std::uint8_t random_note(std::size_t channel) {
    return static_cast<std::uint8_t>(
        channel == FES_APU_NOISE ? random_below(32)
        : channel == FES_APU_DMC ? random_below(16)
                                 : 40U + random_below(50)
    );
}

SoundCommand random_command(std::size_t channel) {
    const auto byte = [](std::uint32_t value) { return static_cast<std::uint8_t>(value); };
    switch (random_below(channel == FES_APU_DMC ? 9 : 10)) {
    case 0:
        return {FES_SOUND_OP_LENGTH, byte(2U * (1U + random_below(5)))};
    case 1:
        return {FES_SOUND_OP_VOLUME, byte(random_below(64))};
    case 2:
        return {FES_SOUND_OP_DUTY, byte(random_below(4))};
    case 3:
        return {FES_SOUND_OP_SWEEP, byte(random_below(256))};
    case 4:
        return {FES_SOUND_OP_HOLD, byte(2U * (1U + random_below(8)))};
    case 5:
        return {FES_SOUND_OP_REST};
    case 6:
        return {FES_SOUND_OP_SAMPLE, byte(random_below(32)), byte(random_below(64))};
    case 9:
        return {FES_SOUND_OP_PERIOD, byte(100U + random_below(100)), byte(random_below(4))};
    default:
        return {random_note(channel)};
    }
}

// Whatever the grid accepts sounds the same after it was written back, sample by sample.
void test_streams_keep_their_sound() {
    int accepted = 0;
    int looping = 0;
    for (int i = 0; i < 500; ++i) {
        const std::size_t channel = random_below(FES_APU_CHANNEL_COUNT);
        SoundStream stream;
        if (chance(80)) {
            stream.push_back({FES_SOUND_OP_LENGTH, 4});
        }
        for (std::uint32_t n = 1U + random_below(14); n > 0U; --n) {
            stream.push_back(random_command(channel));
        }
        const bool marked = chance(50);
        if (marked) {
            stream.insert(
                stream.begin() + static_cast<std::ptrdiff_t>(random_below(
                                     static_cast<std::uint32_t>(stream.size())
                                 )),
                SoundCommand{FES_SOUND_OP_LOOP}
            );
        }
        Sound song;
        song.channels[channel] = stream;
        const int frames_per_row = natural_frames_per_row(song);
        const TrackResult result = track_from_stream(channel, stream, frames_per_row);
        CHECK(result.track.has_value() == result.problem.empty());
        if (!result.track) {
            continue;
        }
        ++accepted;
        looping += marked ? 1 : 0;
        const SoundStream again = stream_from_track(*result.track, frames_per_row);
        CHECK(track_from_stream(channel, again, frames_per_row).track == result.track);
        for (const bool loop : {false, true}) {
            const bool same_sound = render(stream, channel, loop) == render(again, channel, loop);
            CHECK(same_sound);
            if (!same_sound) {
                (void)std::fprintf(
                    stderr, "%s%s", json::write(to_json(SoundAsset{FES_SOUND_BGM, {song}})).c_str(),
                    loop ? "looped\n" : "once\n"
                );
                return;
            }
        }
    }
    CHECK(accepted > 100);
    CHECK(looping > 20);
}

// What the user enters in the grid comes back unchanged.
void test_tracks_round_trip() {
    for (int i = 0; i < 2000; ++i) {
        Track track(random_below(80));
        for (TrackCell& cell : track) {
            if (chance(40)) {
                cell.action = chance(70) ? TrackCell::Action::note : TrackCell::Action::rest;
                cell.note = cell.action == TrackCell::Action::note ? random_note(0) : std::uint8_t{0};
            }
            const auto byte = [](std::uint32_t limit) {
                return static_cast<std::uint8_t>(random_below(limit));
            };
            if (chance(15)) {
                cell.volume = byte(64);
            }
            if (chance(10)) {
                cell.duty = byte(4);
            }
            if (chance(10)) {
                cell.sweep = byte(255);
            }
            if (chance(5)) {
                cell.sample = {byte(32), byte(64)};
            }
            if (chance(5)) {
                cell.period = static_cast<std::uint16_t>(random_below(2048));
            }
        }
        if (!track.empty() && chance(50)) {
            track[random_below(static_cast<std::uint32_t>(track.size()))].loop = true;
        }
        const int frames_per_row = static_cast<int>(1U + random_below(255));
        const SoundStream stream = stream_from_track(track, frames_per_row);
        CHECK(!sound_stream_problem(0, stream));
        const TrackResult result = track_from_stream(0, stream, frames_per_row);
        const bool same_track = result.track == track;
        CHECK(same_track);
        if (!same_track) {
            return;
        }
    }
}

void test_refusals() {
    const auto refused = [](const SoundStream& stream, int frames_per_row) {
        const TrackResult result = track_from_stream(0, stream, frames_per_row);
        return !result.track && !result.problem.empty();
    };
    const SoundStream notes = {{FES_SOUND_OP_LENGTH, 6}, {60}, {62}};
    CHECK_INT(track_from_stream(0, notes, 6).track->size(), 2);
    CHECK_INT(track_from_stream(0, notes, 3).track->size(), 4);
    CHECK(refused(notes, 4) && refused(notes, 12) && refused(notes, 0) && refused(notes, 256));
    // Loops that would play something else than the grid shows.
    CHECK(refused({{60}, {FES_SOUND_OP_LOOP}}, 1));
    CHECK(refused({{60}, {FES_SOUND_OP_VOLUME, 1}}, 1));
    CHECK(refused({{60}, {FES_SOUND_OP_LENGTH, 2}, {62}}, 1));
    CHECK(refused(
        {{FES_SOUND_OP_VOLUME, 0x15}, {FES_SOUND_OP_LOOP}, {60}, {FES_SOUND_OP_VOLUME, 0x1F}, {60}}, 1
    ));
    // The usual header before a loop is fine, as nothing in the loop changes it.
    const TrackResult header = track_from_stream(
        0, {{FES_SOUND_OP_VOLUME, 0x15}, {FES_SOUND_OP_LENGTH, 6}, {FES_SOUND_OP_LOOP}, {60}, {62}}, 6
    );
    REQUIRE(header.track.has_value());
    CHECK((*header.track)[0].loop && (*header.track)[0].volume == 0x15);
    // The grid has an end, even for a stream of a few bytes per minute.
    CHECK(refused(SoundStream(17U, {FES_SOUND_OP_HOLD, 255}), 1));
    CHECK(track_from_stream(0, {}, 6).track->empty());
}

void test_songs() {
    Sound song;
    song.frames_per_row = 6;
    song.channels[0] = SoundStream{{FES_SOUND_OP_LENGTH, 6}, {60}, {62}, {64}, {65}};
    song.channels[2] = SoundStream{{FES_SOUND_OP_LENGTH, 12}, {40}, {FES_SOUND_OP_REST}};
    Sound faster = song;
    CHECK(set_tempo(faster, 3));
    CHECK_INT(faster.frames_per_row, 3);
    CHECK(*faster.channels[2] == (SoundStream{{FES_SOUND_OP_LENGTH, 6}, {40}, {FES_SOUND_OP_REST}}));
    CHECK(set_tempo(faster, 6) && faster == song);
    CHECK(!set_tempo(faster, 0) && !set_tempo(faster, 256) && faster == song);

    CHECK(set_loop_row(song, 1));
    const Track looped = *track_from_stream(0, *song.channels[0], 6).track;
    CHECK(!looped[0].loop && looped[1].loop && !looped[2].loop);
    CHECK_INT(*playing_row(looped, 3, true), 3);
    CHECK_INT(*playing_row(looped, 4, true), 1);
    CHECK_INT(*playing_row(looped, 9, true), 3);
    CHECK(!playing_row(looped, 4, false) && !playing_row({}, 0, true));
    CHECK(set_loop_row(song, std::nullopt));
    CHECK_INT(*playing_row(*track_from_stream(0, *song.channels[0], 6).track, 4, true), 0);

    CHECK(set_row_count(song, 6));
    CHECK_INT(track_from_stream(0, *song.channels[0], 6).track->size(), 6);
    CHECK(set_row_count(song, 1));
    CHECK(*song.channels[0] == (SoundStream{{FES_SOUND_OP_LENGTH, 6}, {60}}));
    CHECK(!set_row_count(song, 0) && !set_row_count(song, kMaxTrackRows + 1U));

    song.channels[0] = SoundStream{{FES_SOUND_OP_LENGTH, 6}, {60}, {62}};
    song.channels[2] = SoundStream{{FES_SOUND_OP_LENGTH, 12}, {40}};
    CHECK(insert_row(song, 1));
    CHECK(*song.channels[0] ==
          (SoundStream{{FES_SOUND_OP_LENGTH, 12}, {60}, {FES_SOUND_OP_LENGTH, 6}, {62}}));
    CHECK(*song.channels[2] == (SoundStream{{FES_SOUND_OP_LENGTH, 18}, {40}}));
    CHECK(delete_row(song, 0));
    CHECK_INT(track_from_stream(0, *song.channels[0], 6).track->size(), 2);
    CHECK_INT(track_from_stream(2, *song.channels[2], 6).track->size(), 2);

    // One channel outside of the grid: the others must not move without it.
    song.channels[3] = SoundStream{{FES_SOUND_OP_LENGTH, 5}, {1}};
    const Sound before = song;
    CHECK(!insert_row(song, 0) && !delete_row(song, 0));
    CHECK(!set_tempo(song, 3) && !set_row_count(song, 9) && !set_loop_row(song, 0));
    CHECK(song == before);
}

} // namespace

int main() {
    RUN(test_streams_keep_their_sound);
    RUN(test_tracks_round_trip);
    RUN(test_refusals);
    RUN(test_songs);
    return test_finish();
}
