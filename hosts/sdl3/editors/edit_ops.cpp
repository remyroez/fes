#include "edit_ops.hpp"

#include <algorithm>
#include <cstdlib>
#include <vector>

namespace fes::host {

namespace {

std::size_t pixel_index(int x, int y) {
    return static_cast<std::size_t>(y * kTileSize + x);
}

} // namespace

TilePixels tile_pixels(const ChrAsset& chr, std::size_t tile) {
    TilePixels pixels{};
    if (tile < chr.tile_count()) {
        fes_chr_unpack_tile(&chr.data[tile * FES_TILE_BYTES], pixels.data());
    }
    return pixels;
}

void set_tile_pixels(ChrAsset& chr, std::size_t tile, const TilePixels& pixels) {
    if (tile < chr.tile_count()) {
        fes_chr_pack_tile(pixels.data(), &chr.data[tile * FES_TILE_BYTES]);
    }
}

TilePixels flipped_horizontally(const TilePixels& pixels) {
    TilePixels result{};
    for (int y = 0; y < kTileSize; ++y) {
        for (int x = 0; x < kTileSize; ++x) {
            result[pixel_index(x, y)] = pixels[pixel_index(kTileSize - 1 - x, y)];
        }
    }
    return result;
}

TilePixels flipped_vertically(const TilePixels& pixels) {
    TilePixels result{};
    for (int y = 0; y < kTileSize; ++y) {
        for (int x = 0; x < kTileSize; ++x) {
            result[pixel_index(x, y)] = pixels[pixel_index(x, kTileSize - 1 - y)];
        }
    }
    return result;
}

void flood_fill(TilePixels& pixels, int x, int y, std::uint8_t color) {
    const auto inside = [](GridPoint p) {
        return p.x >= 0 && p.y >= 0 && p.x < kTileSize && p.y < kTileSize;
    };
    if (!inside({x, y}) || pixels[pixel_index(x, y)] == color) {
        return;
    }
    const std::uint8_t old = pixels[pixel_index(x, y)];
    std::vector<GridPoint> open = {{x, y}};
    while (!open.empty()) {
        const GridPoint p = open.back();
        open.pop_back();
        if (inside(p) && pixels[pixel_index(p.x, p.y)] == old) {
            pixels[pixel_index(p.x, p.y)] = color;
            open.insert(open.end(), {{p.x - 1, p.y}, {p.x + 1, p.y}, {p.x, p.y - 1}, {p.x, p.y + 1}});
        }
    }
}

void add_bank(ChrAsset& chr, std::size_t bank, bool copy) {
    if (bank >= chr.bank_count() || chr.bank_count() >= FES_CHR_BANK_COUNT) {
        return;
    }
    Bytes added(FES_CHR_BANK_BYTES);
    const auto start = chr.data.begin() + static_cast<std::ptrdiff_t>(bank * FES_CHR_BANK_BYTES);
    if (copy) {
        std::copy_n(start, FES_CHR_BANK_BYTES, added.begin());
    }
    chr.data.insert(start + FES_CHR_BANK_BYTES, added.begin(), added.end());
}

void delete_bank(ChrAsset& chr, std::size_t bank) {
    if (bank < chr.bank_count() && chr.bank_count() > 1U) {
        const auto start =
            chr.data.begin() + static_cast<std::ptrdiff_t>(bank * FES_CHR_BANK_BYTES);
        chr.data.erase(start, start + FES_CHR_BANK_BYTES);
    }
}

void for_each_on_line(GridPoint from, GridPoint to, const std::function<void(GridPoint)>& visit) {
    // Bresenham's algorithm.
    const int dx = std::abs(to.x - from.x);
    const int dy = -std::abs(to.y - from.y);
    const int step_x = from.x < to.x ? 1 : -1;
    const int step_y = from.y < to.y ? 1 : -1;
    int error = dx + dy;
    for (GridPoint p = from;;) {
        visit(p);
        if (p == to) {
            return;
        }
        const int twice = 2 * error;
        if (twice >= dy) {
            error += dy;
            p.x += step_x;
        }
        if (twice <= dx) {
            error += dx;
            p.y += step_y;
        }
    }
}

} // namespace fes::host
