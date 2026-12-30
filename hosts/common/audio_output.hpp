#pragma once

#include <SDL3/SDL_audio.h>

#include <cstddef>
#include <cstdint>
#include <memory>

namespace fes::host {

/*
 * Plays the console's 44.1 kHz stereo PCM. The console runs on the display's clock and the sound
 * card on its own, so the playback speed is bent by up to 0.5 % to keep the queue near its target.
 */
class AudioOutput {
public:
    // Without a sound card everything still works, silently.
    void open();
    [[nodiscard]] bool is_open() const { return stream_ != nullptr; }

    void push(const std::int16_t* stereo, std::size_t frames);
    // Drops what is queued: when pausing, or when the console jumps to another state.
    void clear();
    void set_volume(int percent, bool muted);

    [[nodiscard]] std::size_t queued_frames() const;

private:
    struct StreamDestroyer {
        void operator()(SDL_AudioStream* stream) const { SDL_DestroyAudioStream(stream); }
    };
    std::unique_ptr<SDL_AudioStream, StreamDestroyer> stream_; // Owns the device, too.
};

} // namespace fes::host
