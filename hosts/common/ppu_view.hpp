#pragma once

// Draws the PPU's memory into RGBA buffers (bytes R, G, B, A) for the debugger. Without SDL or ImGui.

#include <fes/debug.h>
#include <fes/types.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace fes::host {

inline constexpr std::size_t kPatternTableSize = 128; // Pixels: 16 x 16 tiles.
inline constexpr std::size_t kPatternPixels = std::size_t{FES_PATTERN_TABLE_TILES} * FES_TILE_PIXELS;
inline constexpr std::size_t kPatternRgbaBytes = kPatternTableSize * kPatternTableSize * 4U;
inline constexpr std::size_t kScreenRgbaBytes =
    std::size_t{FES_SCREEN_WIDTH} * FES_SCREEN_HEIGHT * 4U;

using PatternPixels = std::array<std::uint8_t, kPatternPixels>; // fes_debug_get_pattern_table()
using SubPalette = std::array<std::uint8_t, FES_SUBPALETTE_COLORS>; // Master palette indices.

// The colors as the PPU shows them: color 0 is the backdrop.
[[nodiscard]] SubPalette effective_palette(
    const fes_debug_video_t& video,
    bool sprites,
    std::size_t index
);

void draw_pattern_table(
    const PatternPixels& pattern,
    const SubPalette& palette,
    std::span<std::uint8_t, kPatternRgbaBytes> out
);

// `pattern` is the background's pattern table. `table` is 0 or 1.
void draw_nametable(
    const fes_debug_video_t& video,
    std::size_t table,
    const PatternPixels& pattern,
    std::span<std::uint8_t, kScreenRgbaBytes> out
);

struct NametableRect {
    int table = 0;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    bool operator==(const NametableRect&) const = default;
};

// The parts of the nametables that a screen scrolled to (scroll_x, scroll_y) shows: one to four.
[[nodiscard]] std::vector<NametableRect> visible_nametable_rects(
    std::uint8_t mirroring,
    int scroll_x,
    int scroll_y
);

} // namespace fes::host
