#include "display_layout.hpp"

#include <fes/types.h>

#include <algorithm>
#include <cmath>

namespace fes::host {

namespace {
constexpr int kOverscanLines = 8;
constexpr double kNtscPixelAspect = 8.0 / 7.0;
} // namespace

DisplayLayout compute_display_layout(
    int area_width,
    int area_height,
    const DisplayOptions& options
) {
    DisplayLayout layout;
    const int overscan = options.crop_overscan ? kOverscanLines : 0;
    const int source_width = static_cast<int>(FES_SCREEN_WIDTH);
    const int source_height = static_cast<int>(FES_SCREEN_HEIGHT) - 2 * overscan;
    layout.source = {0, overscan, source_width, source_height};
    if (area_width <= 0 || area_height <= 0) {
        return layout;
    }

    const double aspect = options.aspect == PixelAspect::ntsc ? kNtscPixelAspect : 1.0;
    double scale = std::min(
        area_width / (source_width * aspect), area_height / static_cast<double>(source_height)
    );
    if (options.integer_scale && scale >= 1.0) {
        scale = std::floor(scale);
    }
    // Rounding must not push the picture out of the area.
    const int width = static_cast<int>(std::lround(source_width * aspect * scale));
    const int height = static_cast<int>(std::lround(source_height * scale));
    layout.target.width = std::clamp(width, 1, area_width);
    layout.target.height = std::clamp(height, 1, area_height);
    layout.target.x = (area_width - layout.target.width) / 2;
    layout.target.y = (area_height - layout.target.height) / 2;
    layout.pixel_perfect =
        layout.target.width % source_width == 0 && layout.target.height % source_height == 0;
    return layout;
}

} // namespace fes::host
