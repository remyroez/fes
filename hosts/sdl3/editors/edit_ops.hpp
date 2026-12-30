#pragma once

// What the drawing tools of the CHR and tilemap editors do to the data. No user interface.

#include "asset_formats.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>

namespace fes::host {

inline constexpr int kTileSize = 8; // Pixels.
inline constexpr std::size_t kTilesPerBank = FES_CHR_BANK_BYTES / FES_TILE_BYTES;

using TilePixels = std::array<std::uint8_t, FES_TILE_PIXELS>; // Colors 0..3, row by row.

/* ---- CHR ---- */

// Tiles after the end are empty.
[[nodiscard]] TilePixels tile_pixels(const ChrAsset& chr, std::size_t tile);
void set_tile_pixels(ChrAsset& chr, std::size_t tile, const TilePixels& pixels);

[[nodiscard]] TilePixels flipped_horizontally(const TilePixels& pixels);
[[nodiscard]] TilePixels flipped_vertically(const TilePixels& pixels);
// Recolors the area around (x, y) that has the same color.
void flood_fill(TilePixels& pixels, int x, int y, std::uint8_t color);

// Inserts an empty bank, or a copy of `bank`, after `bank`. Does nothing if the limit is reached.
void add_bank(ChrAsset& chr, std::size_t bank, bool copy);
// Does nothing if it is the only one.
void delete_bank(ChrAsset& chr, std::size_t bank);

/* ---- Tilemaps ---- */

// The tiles share the palette with their block of 2x2.
[[nodiscard]] inline std::size_t attribute_index(int column, int row) {
    return static_cast<std::size_t>(row / 2) * FES_ATTRIBUTE_COLS +
           static_cast<std::size_t>(column / 2);
}
[[nodiscard]] inline std::size_t tile_index(int column, int row) {
    return static_cast<std::size_t>(row) * FES_NAMETABLE_COLS + static_cast<std::size_t>(column);
}

/* ---- Strokes ---- */

struct GridPoint {
    int x = 0;
    int y = 0;

    bool operator==(const GridPoint&) const = default;
};
// Visits every cell from `from` to `to`, both included: the mouse skips cells when it is fast.
void for_each_on_line(GridPoint from, GridPoint to, const std::function<void(GridPoint)>& visit);

} // namespace fes::host
