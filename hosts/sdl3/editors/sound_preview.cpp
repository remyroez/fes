#include "sound_preview.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <string>

namespace fes::host {

namespace {

constexpr int kTailFrames = 12;
constexpr std::size_t kMaxSkippedFrames = std::size_t{10} * 60 * FES_FRAME_RATE; // 10 minutes.

IoResult to_result(fes_status_t status) {
    return status == FES_OK ? IoResult::success() : IoResult::failure(fes_status_string(status));
}

} // namespace

SoundPreview::SoundPreview() {
    fes_sound_preview_t* preview = nullptr;
    if (const fes_status_t status = fes_sound_preview_create(&preview); status != FES_OK) {
        throw std::runtime_error(
            std::string("cannot create the sound preview: ") + fes_status_string(status)
        );
    }
    preview_.reset(preview);
    (void)set_samples(test_samples());
}

IoResult SoundPreview::play(
    fes_sound_kind_t kind,
    const Sound& sound,
    bool loop_song,
    std::size_t skip_frames
) {
    stop();
    if (skip_frames > kMaxSkippedFrames) {
        return IoResult::failure("This is too far from the start of the song to play from here.");
    }
    Bytes bank;
    if (IoResult result = to_binary(SoundAsset{kind, {sound}}, bank); !result.ok()) {
        return result;
    }
    fes_sound_preview_t* preview = preview_.get();
    fes_status_t status = kind == FES_SOUND_SFX
                              ? fes_sound_preview_load_sfx(preview, bank.data(), bank.size())
                              : fes_sound_preview_load_bgm(preview, bank.data(), bank.size());
    if (status == FES_OK) {
        status = kind == FES_SOUND_SFX ? fes_sound_preview_play_sfx(preview, 0, 0)
                                       : fes_sound_preview_play_bgm(preview, 0, loop_song);
    }
    if (status != FES_OK) {
        return to_result(status);
    }
    if (!audio_.is_open()) {
        audio_.open();
    }
    for (std::size_t i = 0; i < skip_frames; ++i) {
        (void)fes_sound_preview_step_pcm(preview, pcm_.data());
    }
    playing_ = kind;
    frame_ = skip_frames;
    return IoResult::success();
}

void SoundPreview::stop() {
    fes_sound_preview_stop(preview_.get());
    playing_.reset();
    audio_.clear();
    clock_.reset();
    tail_frames_ = 0;
    pcm_.fill(0);
}

std::size_t SoundPreview::frame() const {
    const std::size_t queued = audio_.queued_frames() / FES_AUDIO_FRAMES_PER_STEP;
    return frame_ - std::min(frame_, queued + 1U);
}

IoResult SoundPreview::set_samples(std::span<const std::uint8_t> data) {
    return to_result(fes_sound_preview_set_dmc_memory(preview_.get(), data.data(), data.size()));
}

void SoundPreview::update(std::uint64_t elapsed_ns, const Settings& settings) {
    if (!playing_ && tail_frames_ == 0) {
        return;
    }
    audio_.set_volume(settings.volume, settings.muted);
    for (int steps = clock_.advance(elapsed_ns); steps > 0; --steps) {
        if (fes_sound_preview_step_pcm(preview_.get(), pcm_.data()) != FES_OK) {
            stop();
            return;
        }
        audio_.push(pcm_.data(), FES_AUDIO_FRAMES_PER_STEP);
        ++frame_;
        if (playing_ && !fes_sound_preview_is_playing(preview_.get())) {
            playing_.reset();
            tail_frames_ = kTailFrames;
        } else if (tail_frames_ > 0 && --tail_frames_ == 0) {
            clock_.reset();
            pcm_.fill(0);
            return;
        }
    }
}

Bytes test_samples() {
    // 1-bit delta modulation, as the DMC decodes it: each bit moves the level up or down by 2.
    Bytes data(FES_DMC_MEMORY_BYTES);
    const double bits = static_cast<double>(data.size()) * 8.0;
    int level = 64;
    double phase = 0.0;
    for (std::size_t bit = 0; bit < data.size() * 8U; ++bit) {
        const double time = static_cast<double>(bit) / bits;
        phase += 0.05 * std::exp(-6.0 * time) + 0.004;
        const double target =
            64.0 + 50.0 * std::exp(-4.0 * time) * std::sin(phase * 2.0 * std::numbers::pi / 4.0);
        const bool up = target > level;
        level += up ? 2 : -2;
        if (up) {
            data[bit / 8U] = static_cast<std::uint8_t>(data[bit / 8U] | (1U << (bit % 8U)));
        }
    }
    return data;
}

} // namespace fes::host
