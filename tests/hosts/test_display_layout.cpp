#include "host_test.hpp"

#include "display_layout.hpp"

#include <cmath>

using namespace fes::host;

namespace {

constexpr DisplayOptions kDefault{};

void test_default() {
    CHECK(kDefault.aspect == PixelAspect::square);
    CHECK(!kDefault.crop_overscan);
    CHECK(kDefault.integer_scale);

    const DisplayLayout exact = compute_display_layout(256, 240, kDefault);
    CHECK((exact.source == PixelRect{0, 0, 256, 240}));
    CHECK((exact.target == PixelRect{0, 0, 256, 240}));
    CHECK(exact.pixel_perfect);

    // 1023 is just too narrow for 4x.
    const DisplayLayout triple = compute_display_layout(1023, 1000, kDefault);
    CHECK((triple.target == PixelRect{127, 140, 768, 720}));
    CHECK(triple.pixel_perfect);
}

void test_crop() {
    const DisplayOptions options{.crop_overscan = true};
    const DisplayLayout layout = compute_display_layout(800, 448, options);
    CHECK((layout.source == PixelRect{0, 8, 256, 224}));
    CHECK((layout.target == PixelRect{144, 0, 512, 448}));
    CHECK(layout.pixel_perfect);
}

void test_ntsc() {
    const DisplayOptions options{.aspect = PixelAspect::ntsc};
    // 256 * 8/7 = 292.57, so 7x is the first scale without rounding.
    const DisplayLayout layout = compute_display_layout(900, 740, options);
    CHECK((layout.target == PixelRect{11, 10, 878, 720}));
    CHECK(!layout.pixel_perfect);
    const DisplayLayout large = compute_display_layout(2048, 1680, options);
    CHECK((large.target == PixelRect{0, 0, 2048, 1680}));
    CHECK(large.pixel_perfect);

    // Too narrow for 3x now, although square pixels would fit.
    CHECK_INT(compute_display_layout(800, 740, options).target.height, 480);

    const DisplayOptions cropped{.aspect = PixelAspect::ntsc, .crop_overscan = true};
    const PixelRect target = compute_display_layout(4000, 2240, cropped).target;
    CHECK_INT(target.height, 2240);
    CHECK(std::abs(static_cast<double>(target.width) / target.height - 256.0 * 8 / 7 / 224) < 1e-3);
}

void test_fit() {
    const DisplayOptions options{.integer_scale = false};
    const DisplayLayout tall = compute_display_layout(640, 1000, options);
    CHECK((tall.target == PixelRect{0, 200, 640, 600}));
    CHECK(!tall.pixel_perfect);
    const DisplayLayout wide = compute_display_layout(1000, 480, options);
    CHECK((wide.target == PixelRect{244, 0, 512, 480}));
    CHECK(wide.pixel_perfect); // It happens to be 2x.
}

void test_small_areas() {
    // Not even 1x fits: shrink, although integers were asked for.
    const DisplayLayout small = compute_display_layout(128, 240, kDefault);
    CHECK((small.target == PixelRect{0, 60, 128, 120}));
    CHECK(!small.pixel_perfect);
    CHECK((compute_display_layout(1, 1, kDefault).target == PixelRect{0, 0, 1, 1}));
    for (const int size : {0, -5}) {
        CHECK((compute_display_layout(size, 100, kDefault).target == PixelRect{}));
        CHECK((compute_display_layout(100, size, kDefault).target == PixelRect{}));
        CHECK(!compute_display_layout(size, size, kDefault).pixel_perfect);
    }
}

// Whatever the size and options, the picture stays inside and keeps its shape.
void test_invariants() {
    for (int i = 0; i < 8; ++i) {
        const DisplayOptions options{
            .aspect = (i & 1) != 0 ? PixelAspect::ntsc : PixelAspect::square,
            .crop_overscan = (i & 2) != 0,
            .integer_scale = (i & 4) != 0,
        };
        for (int width = 1; width < 2600; width += 37) {
            for (int height = 1; height < 1700; height += 41) {
                const DisplayLayout layout = compute_display_layout(width, height, options);
                const PixelRect& to = layout.target;
                CHECK(to.x >= 0 && to.y >= 0 && to.width >= 1 && to.height >= 1);
                CHECK(to.x + to.width <= width && to.y + to.height <= height);
                CHECK(std::abs((width - to.width) - 2 * to.x) <= 1);
                CHECK(std::abs((height - to.height) - 2 * to.y) <= 1);
                const double aspect = options.aspect == PixelAspect::ntsc ? 8.0 / 7.0 : 1.0;
                const double expected = to.height * aspect * 256.0 / layout.source.height;
                CHECK(std::abs(expected - to.width) <= 2.0);
                if (options.integer_scale && to.height >= layout.source.height) {
                    CHECK_INT(to.height % layout.source.height, 0);
                }
            }
        }
    }
}

} // namespace

int main() {
    RUN(test_default);
    RUN(test_crop);
    RUN(test_ntsc);
    RUN(test_fit);
    RUN(test_small_areas);
    RUN(test_invariants);
    return test_finish();
}
