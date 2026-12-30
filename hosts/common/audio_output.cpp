#include "audio_output.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_log.h>
#include <fes/types.h>

#include <algorithm>
#include <array>

namespace fes::host {

namespace {
constexpr std::size_t kFrameBytes = FES_AUDIO_OUTPUT_CHANNELS * sizeof(std::int16_t);
constexpr std::size_t kTargetFrames = 3U * FES_AUDIO_FRAMES_PER_STEP; // 50 ms
constexpr std::size_t kMaxFrames = 8U * FES_AUDIO_FRAMES_PER_STEP;
constexpr float kMaxSpeedChange = 0.005F;
} // namespace

void AudioOutput::open() {
    const SDL_AudioSpec spec = {
        SDL_AUDIO_S16, static_cast<int>(FES_AUDIO_OUTPUT_CHANNELS),
        static_cast<int>(FES_AUDIO_SAMPLE_RATE)
    };
    stream_.reset(
        SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr)
    );
    if (!stream_ || !SDL_ResumeAudioStreamDevice(stream_.get())) {
        SDL_Log("No audio: %s", SDL_GetError());
        stream_.reset();
    }
}

std::size_t AudioOutput::queued_frames() const {
    const int bytes = stream_ ? SDL_GetAudioStreamQueued(stream_.get()) : 0;
    return bytes <= 0 ? 0U : static_cast<std::size_t>(bytes) / kFrameBytes;
}

void AudioOutput::push(const std::int16_t* stereo, std::size_t frames) {
    if (!stream_ || stereo == nullptr) {
        return;
    }
    const std::size_t queued = queued_frames();
    if (queued + frames > kMaxFrames) {
        return; // The device has stalled. Skipping this keeps the delay bounded.
    }
    if (queued == 0U) {
        static constexpr std::array<std::int16_t, kTargetFrames * FES_AUDIO_OUTPUT_CHANNELS>
            kSilence{};
        SDL_PutAudioStreamData(stream_.get(), kSilence.data(), static_cast<int>(sizeof(kSilence)));
    } else {
        const float error = (static_cast<float>(queued) - static_cast<float>(kTargetFrames)) /
                            static_cast<float>(kTargetFrames);
        SDL_SetAudioStreamFrequencyRatio(
            stream_.get(), 1.0F + kMaxSpeedChange * std::clamp(error, -1.0F, 1.0F)
        );
    }
    SDL_PutAudioStreamData(stream_.get(), stereo, static_cast<int>(frames * kFrameBytes));
}

void AudioOutput::clear() {
    if (stream_) {
        SDL_ClearAudioStream(stream_.get());
    }
}

void AudioOutput::set_volume(int percent, bool muted) {
    if (stream_) {
        SDL_SetAudioStreamGain(stream_.get(), muted ? 0.0F : static_cast<float>(percent) / 100.0F);
    }
}

} // namespace fes::host
