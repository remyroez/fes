#pragma once

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_render.h>
#include <imgui.h>

#include <cstdint>
#include <memory>
#include <span>

namespace fes::host {

/*
 * A streaming texture with the byte order R, G, B, A. It is created by the first update(), and again
 * after reset() or a failure, because graphics devices can lose their textures at any time.
 */
class RgbaTexture {
public:
    RgbaTexture(SDL_Renderer* renderer, int width, int height)
        : renderer_(renderer), width_(width), height_(height) {}

    // `pixels` must cover the whole texture. On failure, valid() is false until an update succeeds.
    void update(std::span<const std::uint8_t> pixels) {
        if (!texture_) {
            create();
        }
        if (texture_ && !SDL_UpdateTexture(texture_.get(), nullptr, pixels.data(), width_ * 4)) {
            texture_.reset();
        }
        if (!texture_ && !failed_) {
            SDL_Log("Cannot update a texture: %s", SDL_GetError()); // Once, not in every frame.
        }
        failed_ = !texture_;
    }

    // Call this when the renderer reports that its textures are gone.
    void reset() { texture_.reset(); }

    // Whether there is anything to draw.
    [[nodiscard]] bool valid() const { return texture_ != nullptr; }

    void set_scale_mode(SDL_ScaleMode mode) {
        if (texture_) {
            SDL_SetTextureScaleMode(texture_.get(), mode);
        }
    }

    // Only if valid().
    [[nodiscard]] ImTextureRef ref() const {
        return ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(texture_.get())));
    }

private:
    struct Destroyer {
        void operator()(SDL_Texture* texture) const { SDL_DestroyTexture(texture); }
    };

    void create() {
        texture_.reset(SDL_CreateTexture(
            renderer_, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, width_, height_
        ));
        if (texture_) {
            SDL_SetTextureScaleMode(texture_.get(), SDL_SCALEMODE_NEAREST);
            SDL_SetTextureBlendMode(texture_.get(), SDL_BLENDMODE_NONE);
        }
    }

    SDL_Renderer* renderer_;
    int width_;
    int height_;
    std::unique_ptr<SDL_Texture, Destroyer> texture_;
    bool failed_ = false;
};

} // namespace fes::host
