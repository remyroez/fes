#include "ppu_view.hpp"

#include <fes/assets.h>

#include <algorithm>

namespace fes::host {

namespace {

constexpr std::size_t kTileSize = 8;
constexpr int kWidth = static_cast<int>(FES_SCREEN_WIDTH);
constexpr int kHeight = static_cast<int>(FES_SCREEN_HEIGHT);

using RgbaPalette = std::array<std::array<std::uint8_t, 4>, FES_SUBPALETTE_COLORS>;

RgbaPalette to_rgba(const SubPalette& palette) {
    RgbaPalette result{};
    for (std::size_t i = 0; i < palette.size(); ++i) {
        const std::uint32_t rgb = fes_palette_rgb888[palette[i] % FES_PALETTE_SIZE];
        result[i] = {
            static_cast<std::uint8_t>(rgb >> 16U),
            static_cast<std::uint8_t>(rgb >> 8U),
            static_cast<std::uint8_t>(rgb),
            0xFFU,
        };
    }
    return result;
}

// Draws a tile at tile coordinates (column, row) of an image that is `columns` tiles wide.
void draw_tile(
    const PatternPixels& pattern,
    std::size_t tile,
    const RgbaPalette& colors,
    std::span<std::uint8_t> out,
    std::size_t columns,
    std::size_t column,
    std::size_t row
) {
    const std::size_t stride = columns * kTileSize * 4U;
    for (std::size_t y = 0; y < kTileSize; ++y) {
        std::size_t to = (row * kTileSize + y) * stride + column * kTileSize * 4U;
        for (std::size_t x = 0; x < kTileSize; ++x, to += 4U) {
            const std::uint8_t pixel = pattern[tile * FES_TILE_PIXELS + y * kTileSize + x];
            std::ranges::copy(colors[pixel % FES_SUBPALETTE_COLORS], &out[to]);
        }
    }
}

int nametable_at(std::uint8_t mirroring, bool right, bool bottom) {
    switch (mirroring) {
    case FES_MIRROR_HORIZONTAL:
        return bottom ? 1 : 0;
    case FES_MIRROR_VERTICAL:
        return right ? 1 : 0;
    default:
        return 0;
    }
}

int wrap(int value, int size) {
    return ((value % size) + size) % size;
}

} // namespace

SubPalette effective_palette(const fes_debug_video_t& video, bool sprites, std::size_t index) {
    const auto& palettes = sprites ? video.obj_palettes : video.bg_palettes;
    SubPalette result{};
    std::ranges::copy(palettes[index % FES_SUBPALETTE_COUNT], result.begin());
    result[0] = video.backdrop;
    return result;
}

void draw_pattern_table(
    const PatternPixels& pattern,
    const SubPalette& palette,
    std::span<std::uint8_t, kPatternRgbaBytes> out
) {
    constexpr std::size_t kColumns = kPatternTableSize / kTileSize;
    const RgbaPalette colors = to_rgba(palette);
    for (std::size_t tile = 0; tile < FES_PATTERN_TABLE_TILES; ++tile) {
        draw_tile(pattern, tile, colors, out, kColumns, tile % kColumns, tile / kColumns);
    }
}

void draw_nametable(
    const fes_debug_video_t& video,
    std::size_t table,
    const PatternPixels& pattern,
    std::span<std::uint8_t, kScreenRgbaBytes> out
) {
    std::array<RgbaPalette, FES_SUBPALETTE_COUNT> palettes{};
    for (std::size_t i = 0; i < palettes.size(); ++i) {
        palettes[i] = to_rgba(effective_palette(video, false, i));
    }
    const auto& tiles = video.tiles[table % FES_NAMETABLE_COUNT];
    const auto& attributes = video.attributes[table % FES_NAMETABLE_COUNT];
    for (std::size_t row = 0; row < FES_NAMETABLE_ROWS; ++row) {
        for (std::size_t column = 0; column < FES_NAMETABLE_COLS; ++column) {
            const std::size_t palette = attributes[row / 2U * FES_ATTRIBUTE_COLS + column / 2U];
            draw_tile(
                pattern, tiles[row * FES_NAMETABLE_COLS + column],
                palettes[palette % FES_SUBPALETTE_COUNT], out, FES_NAMETABLE_COLS, column, row
            );
        }
    }
}

std::vector<NametableRect> visible_nametable_rects(
    std::uint8_t mirroring,
    int scroll_x,
    int scroll_y
) {
    const int left = wrap(scroll_x, 2 * kWidth);
    const int top = wrap(scroll_y, 2 * kHeight);
    std::vector<NametableRect> rects;
    // Split the screen where it crosses from one nametable into the next.
    for (int y = 0; y < kHeight;) {
        const int from_y = wrap(top + y, 2 * kHeight);
        const int height = std::min(kHeight - y, kHeight - from_y % kHeight);
        for (int x = 0; x < kWidth;) {
            const int from_x = wrap(left + x, 2 * kWidth);
            const int width = std::min(kWidth - x, kWidth - from_x % kWidth);
            rects.push_back({
                nametable_at(mirroring, from_x >= kWidth, from_y >= kHeight),
                from_x % kWidth,
                from_y % kHeight,
                width,
                height,
            });
            x += width;
        }
        y += height;
    }
    return rects;
}

} // namespace fes::host
