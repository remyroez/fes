#pragma once

// Where the 256x240 picture goes. Pure arithmetic in physical pixels, without SDL or ImGui.

namespace fes::host {

enum class PixelAspect {
    square, // 1:1
    ntsc,   // 8:7, which makes the picture about 4:3 as on a TV
};

struct DisplayOptions {
    PixelAspect aspect = PixelAspect::square;
    bool crop_overscan = false; // Hide the top and bottom 8 lines: 256x224.
    bool integer_scale = true;
};

struct PixelRect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    bool operator==(const PixelRect&) const = default;
};

struct DisplayLayout {
    PixelRect source; // Part of the 256x240 frame.
    PixelRect target; // Centered in the available area; empty if there is no room at all.
    // Every source pixel covers the same number of target pixels: nearest sampling is exact.
    bool pixel_perfect = false;
};

/*
 * With integer_scale, each line is a whole number of pixels high, and so is each column with square
 * pixels. If not even 1x fits, the picture is shrunk to the area instead.
 */
[[nodiscard]] DisplayLayout compute_display_layout(
    int area_width,
    int area_height,
    const DisplayOptions& options
);

} // namespace fes::host
