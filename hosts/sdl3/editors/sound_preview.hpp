#pragma once

#include "asset_formats.hpp"
#include "audio_output.hpp"
#include "frame_clock.hpp"
#include "settings.hpp"

#include <fes/preview.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>

namespace fes::host {

/*
 * Plays the sounds of the editors with the console's own sound driver (fes/preview.h). It has its own
 * stream to the sound card, so it neither waits for a running cartridge nor changes what that plays:
 * the system mixes both.
 */
class SoundPreview {
public:
    SoundPreview(); // Throws std::runtime_error.

    /*
     * Replaces what is playing. Only this sound is compiled, so that a problem in another one does not
     * matter. Songs start `skip_frames` later than at their beginning. Sound effects loop as their
     * streams say.
     */
    [[nodiscard]] IoResult play(
        fes_sound_kind_t kind,
        const Sound& sound,
        bool loop_song = false,
        std::size_t skip_frames = 0
    );
    void stop();
    [[nodiscard]] bool is_playing() const { return playing_.has_value(); }
    [[nodiscard]] std::optional<fes_sound_kind_t> playing() const { return playing_; }
    // The frame that is heard now, counted from the beginning of the sound.
    [[nodiscard]] std::size_t frame() const;

    // Replaces the samples of the DMC channel. At most FES_DMC_MEMORY_BYTES.
    [[nodiscard]] IoResult set_samples(std::span<const std::uint8_t> data);

    void update(std::uint64_t elapsed_ns, const Settings& settings);

    // The last frame of interleaved stereo, for a picture of it.
    [[nodiscard]] std::span<const std::int16_t, FES_SOUND_PREVIEW_SAMPLES> pcm() const {
        return pcm_;
    }

private:
    struct Destroyer {
        void operator()(fes_sound_preview_t* preview) const { fes_sound_preview_destroy(preview); }
    };

    std::unique_ptr<fes_sound_preview_t, Destroyer> preview_;
    AudioOutput audio_; // Opened by the first sound.
    FrameClock clock_;
    std::optional<fes_sound_kind_t> playing_;
    std::size_t frame_ = 0;
    int tail_frames_ = 0; // Until the output filter has faded out.
    std::array<std::int16_t, FES_SOUND_PREVIEW_SAMPLES> pcm_{};
};

// Something to hear on the DMC channel without loading samples: a drum-like falling tone.
[[nodiscard]] Bytes test_samples();

} // namespace fes::host
