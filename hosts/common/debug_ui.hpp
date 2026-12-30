#pragma once

// Debugger windows. They only read the console, through fes_debug_*().

#include "ppu_view.hpp"
#include "session.hpp"
#include "settings.hpp"
#include "texture.hpp"

#include <fes/fes.h>

#include <array>
#include <cstdint>
#include <vector>

namespace fes::host {

// Window titles, which also identify the windows in the dock layout.
inline constexpr const char* kPpuWindow = "PPU Inspector";
inline constexpr const char* kApuWindow = "APU Inspector";
inline constexpr const char* kSystemWindow = "VM & State";
inline constexpr const char* kLogWindow = "Console Log";

class DebugUi {
public:
    explicit DebugUi(SDL_Renderer* renderer);

    // Draws the windows whose show_* setting is on, and turns it off when one is closed.
    void draw(const Session& session, Settings& settings);

    // After the graphics device was reset. The next draw() creates the textures again.
    void reset_textures();

private:
    void draw_ppu(const fes_console_t* console);
    void draw_patterns(const fes_console_t* console);
    void draw_nametables(const fes_console_t* console);
    void draw_palettes();
    void draw_sprites() const;
    void draw_registers() const;
    void draw_apu(const fes_console_t* console);
    void draw_waveform(const fes_console_t* console);
    void draw_log(const fes_console_t* console);

    fes_debug_video_t video_{}; // Refreshed whenever the PPU window is visible.
    PatternPixels pattern_{};
    std::vector<std::uint8_t> rgba_; // Scratch space for the textures.
    std::array<RgbaTexture, FES_PATTERN_TABLE_COUNT> pattern_textures_;
    std::array<RgbaTexture, FES_NAMETABLE_COUNT> nametable_textures_;
    int pattern_palette_ = 0; // 0..3 background, 4..7 sprites.
    bool show_scroll_ = true;

    std::vector<std::int16_t> pcm_;
    std::vector<float> wave_;

    std::uint64_t log_cleared_before_ = 0; // Sequence number of the first message to show.
    bool log_follow_ = true;
};

} // namespace fes::host
