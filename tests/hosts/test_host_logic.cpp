// The small parts without files or windows: timing, input, settings, command line, PPU and APU views.

#include "host_test.hpp"

#include "apu_view.hpp"
#include "cart_watcher.hpp"
#include "cli.hpp"
#include "config_file.hpp"
#include "frame_clock.hpp"
#include "input.hpp"
#include "ppu_view.hpp"
#include "settings.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string_view>
#include <vector>

using namespace fes::host;

namespace {

/* ---- Frame clock ---- */

void test_clock_rate() {
    // One minute on displays of various speeds.
    for (const int hertz : {30, 50, 59, 60, 61, 75, 120, 144, 240}) {
        FrameClock clock;
        const auto period = static_cast<std::uint64_t>(1'000'000'000 / hertz);
        int steps = 0;
        int most = 0;
        for (int i = 0; i < 60 * hertz; ++i) {
            const int now = clock.advance(period);
            steps += now;
            most = std::max(most, now);
        }
        CHECK(steps >= 3598 && steps <= 3601);
        CHECK(most <= 2);
    }
}

void test_clock_jitter() {
    // Refreshes that wobble around 1/60 s still show one new frame each.
    FrameClock clock;
    std::uint32_t seed = 7;
    std::int64_t last_error = 0;
    for (int i = 0; i < 10000; ++i) {
        const auto error = static_cast<std::int64_t>(test_random(&seed) % 2'000'000U) - 1'000'000;
        const std::int64_t elapsed = 16'666'667 + error - last_error;
        last_error = error;
        CHECK_INT(clock.advance(static_cast<std::uint64_t>(elapsed)), 1);
    }
}

void test_clock_hiccup() {
    FrameClock clock;
    CHECK_INT(clock.advance(UINT64_MAX), FrameClock::kMaxSteps);
    int steps = 0;
    for (int i = 0; i < 60; ++i) {
        steps += clock.advance(16'666'667);
    }
    CHECK(steps <= 62); // It does not try to catch up.
    clock.reset();
    CHECK_INT(clock.advance(0), 0);
}

/* ---- Input ---- */

SDL_Event key_event(SDL_Scancode key, bool down) {
    SDL_Event event{};
    event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    event.key.scancode = key;
    event.key.down = down;
    return event;
}

void test_input_keys() {
    Input input;
    input.handle_event(key_event(SDL_SCANCODE_X, true));
    input.handle_event(key_event(SDL_SCANCODE_W, true));
    input.handle_event(key_event(SDL_SCANCODE_N, true));
    CHECK_INT(input.poll(true)[0], FES_BTN_A | FES_BTN_UP);
    CHECK_INT(input.poll(true)[1], FES_BTN_B);
    CHECK_INT(input.poll(false)[0], 0);
    input.handle_event(key_event(SDL_SCANCODE_X, false));
    CHECK_INT(input.poll(true)[0], FES_BTN_UP);

    // A tap between two frames is not lost, but lasts for one frame only.
    input.handle_event(key_event(SDL_SCANCODE_Z, true));
    input.handle_event(key_event(SDL_SCANCODE_Z, false));
    CHECK_INT(input.poll(true)[0], FES_BTN_B | FES_BTN_UP);
    CHECK_INT(input.poll(true)[0], FES_BTN_UP);

    SDL_Event lost{};
    lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    input.handle_event(lost);
    CHECK_INT(input.poll(true)[0], 0);
    CHECK(input.gamepad_name(0) == nullptr);
}

void test_input_opposites() {
    CHECK_INT(without_opposites(FES_BTN_UP | FES_BTN_DOWN | FES_BTN_A), FES_BTN_A);
    CHECK_INT(without_opposites(0xFF), 0x0F);
    CHECK_INT(without_opposites(FES_BTN_UP | FES_BTN_LEFT), FES_BTN_UP | FES_BTN_LEFT);
}

void test_default_keys() {
    const KeyBindings keys = KeyBindings::defaults();
    // The keys of the specification, in the order of kButtonNames.
    constexpr std::array<SDL_Scancode, kButtonCount> kArrows = {
        SDL_SCANCODE_X, SDL_SCANCODE_Z, SDL_SCANCODE_RSHIFT, SDL_SCANCODE_RETURN,
        SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT,
    };
    for (std::size_t i = 0; i < kButtonCount; ++i) {
        CHECK(keys.keys[0][i][0] == kArrows[i]);
    }
    for (const SDL_Scancode hotkey :
         {SDL_SCANCODE_F5, SDL_SCANCODE_F7, SDL_SCANCODE_F10, SDL_SCANCODE_SPACE, SDL_SCANCODE_P}) {
        CHECK(!keys.uses(hotkey));
    }
}

/* ---- Settings ---- */

void test_settings() {
    Settings settings;
    settings.display = {PixelAspect::ntsc, true, false};
    settings.volume = 35;
    settings.muted = true;
    settings.show_apu = true;
    settings.bindings.assign(1, 3, 1, SDL_SCANCODE_F12);
    settings.bindings.assign(0, 0, 0, SDL_SCANCODE_Z); // Taken from B.
    CHECK(settings.bindings.keys[0][1][0] == SDL_SCANCODE_UNKNOWN);

    const std::string text = settings.serialize();
    const Settings copy = Settings::parse(text);
    CHECK(copy.serialize() == text);
    CHECK(copy.display.aspect == PixelAspect::ntsc);
    CHECK(copy.display.crop_overscan && !copy.display.integer_scale);
    CHECK_INT(copy.volume, 35);
    CHECK(copy.muted && copy.show_apu && !copy.show_ppu);
    CHECK(copy.bindings == settings.bindings);

    const std::string defaults = Settings().serialize();
    CHECK(Settings::parse("").serialize() == defaults);
    CHECK(
        Settings::parse("nonsense\n=\nmuted\nmuted=\nvolume=x\nvolume=1e9\naspect=7\n"
                        "key.1.A.0=-1\nkey.1.A.0=99999\nkey.9.A.0=4\n\xFF\x00=1")
            .serialize() == defaults
    );
    CHECK_INT(Settings::parse("volume=900\r\n").volume, 100);
    CHECK_INT(Settings::parse("volume=-3").volume, 0);
}

/* ---- Configuration files ---- */

void test_config_file() {
    constexpr std::uint64_t kSecond = 1'000'000'000;
    fes::host::test::MemoryStorage storage;
    ConfigFile file(storage, "x.ini");
    CHECK(file.load().empty());
    file.store("a", 0);
    file.store("a", kSecond);
    CHECK_INT(storage.config_attempts, 1); // Only changes.
    CHECK((storage.configs["x.ini"] == Bytes{'a'}));

    // A full disk: neither an attempt per second nor giving up.
    storage.fail_stores = true;
    for (std::uint64_t i = 0; i < 60; ++i) {
        file.store("b", i * kSecond);
    }
    CHECK_INT(storage.config_attempts, 3);
    storage.fail_stores = false;
    file.store("b", 100 * kSecond);
    CHECK((storage.configs["x.ini"] == Bytes{'b'}));

    storage.out_of_memory = true;
    file.store("c", 101 * kSecond);
    file.store_now("c");
    CHECK_INT(storage.config_attempts, 6);
    storage.out_of_memory = false;
    file.store("c", 102 * kSecond); // Too early.
    CHECK((storage.configs["x.ini"] == Bytes{'b'}));
    file.store_now("c"); // The end of the program does not wait.
    CHECK((storage.configs["x.ini"] == Bytes{'c'}));
    CHECK(ConfigFile(storage, "x.ini").load() == "c");
    storage.out_of_memory = true;
    CHECK(ConfigFile(storage, "x.ini").load().empty());
}

/* ---- Command line ---- */

CliOptions parse(std::initializer_list<const char*> args) {
    return parse_command_line(std::span(args.begin(), args.size()));
}

void test_command_line() {
    const CliOptions none = parse({});
    CHECK(none.error.empty() && !none.cartridge && !none.data_dir && !none.dev_mode && !none.help);

    const CliOptions all = parse({"game.fes", "--data-dir", "/tmp/x y", "--dev"});
    CHECK(all.error.empty() && all.dev_mode);
    CHECK(all.cartridge == "game.fes");
    CHECK(all.data_dir == "/tmp/x y");

    CHECK(parse({"--data-dir=here", "a.wasm"}).data_dir == "here");
    CHECK(parse({"--", "--dev"}).cartridge == "--dev");
    CHECK(parse({"--help"}).help);
    CHECK(!none.watch);
    CHECK(parse({"a.fes", "--watch"}).watch);
    CHECK(parse({"--watch"}).error.empty());
    CHECK(!parse({"--watch=yes"}).error.empty());
    CHECK(std::string_view(kUsage).find("--watch") != std::string_view::npos);

    CHECK(!parse({"--data-dir"}).error.empty());
    CHECK(!parse({"--data-dir="}).error.empty());
    CHECK(!parse({"--unknown"}).error.empty());
    CHECK(!parse({"a.fes", "b.fes"}).error.empty());
    CHECK(!parse({""}).error.empty());
}

/* ---- Watching the cartridge ---- */

constexpr std::uint64_t kMs = 1'000'000;

FileSnapshot snapshot(int version, std::uintmax_t size = 100) {
    return {std::filesystem::file_time_type(std::filesystem::file_time_type::duration(version)), size};
}

void test_watch_settles() {
    CartWatcher watcher;
    CHECK(!watcher.update("a", snapshot(1), 0, true)); // As loaded.
    CHECK(!watcher.update("a", snapshot(1), 1000 * kMs, true));
    // Still being written: every change starts the wait again.
    CHECK(!watcher.update("a", snapshot(2, 10), 1100 * kMs, true));
    CHECK(!watcher.update("a", snapshot(2, 20), 1250 * kMs, true));
    CHECK(!watcher.update("a", snapshot(2, 20), 1449 * kMs, true));
    CHECK(watcher.update("a", snapshot(2, 20), 1450 * kMs, true));
    CHECK(!watcher.update("a", snapshot(2, 20), 9000 * kMs, true)); // Once.
    // The size alone is enough.
    CHECK(!watcher.update("a", snapshot(2, 30), 9100 * kMs, true));
    CHECK(watcher.update("a", snapshot(2, 30), 9300 * kMs, true));
}

void test_watch_missing_file() {
    CartWatcher watcher;
    CHECK(!watcher.update("a", snapshot(1), 0, true));
    CHECK(!watcher.update("a", std::nullopt, 100 * kMs, true));
    CHECK(!watcher.update("a", std::nullopt, 5000 * kMs, true));
    CHECK(!watcher.update("a", snapshot(2, 0), 5100 * kMs, true)); // Created, nothing in it yet.
    CHECK(!watcher.update("a", snapshot(2, 0), 9000 * kMs, true));
    CHECK(!watcher.update("a", snapshot(3), 9100 * kMs, true));
    CHECK(watcher.update("a", snapshot(3), 9300 * kMs, true));
    // Gone and back unchanged.
    CHECK(!watcher.update("a", std::nullopt, 9400 * kMs, true));
    CHECK(!watcher.update("a", snapshot(3), 9500 * kMs, true));
    CHECK(!watcher.update("a", snapshot(3), 9900 * kMs, true));
}

void test_watch_held_back() {
    CartWatcher watcher;
    CHECK(!watcher.update("a", snapshot(1), 0, false));
    CHECK(!watcher.update("a", snapshot(2), 100 * kMs, false));
    CHECK(!watcher.update("a", snapshot(2), 900 * kMs, false));
    CHECK(watcher.update("a", snapshot(2), 901 * kMs, true));
}

void test_watch_follows_the_cartridge() {
    CartWatcher watcher;
    CHECK(!watcher.update("a", snapshot(1), 0, true));
    CHECK(!watcher.update("a", snapshot(2), 100 * kMs, true));
    CHECK(!watcher.update("b", snapshot(7), 400 * kMs, true)); // Another one was opened.
    CHECK(!watcher.update("b", snapshot(7), 900 * kMs, true));
    CHECK(!watcher.update("b", snapshot(8), 1000 * kMs, true));
    CHECK(watcher.update("b", snapshot(8), 1200 * kMs, true));
    CHECK(!watcher.update("", std::nullopt, 1300 * kMs, true)); // Ejected.
    CHECK(!watcher.update("", std::nullopt, 2000 * kMs, true));
    CHECK(!watcher.update("b", snapshot(9), 2100 * kMs, true));
    CHECK(!watcher.update("b", snapshot(9), 2500 * kMs, true));
}

void test_file_snapshot() {
    const fes::host::test::TemporaryDirectory directory;
    const std::filesystem::path file = directory.path() / "a.fes";
    const std::string path = path_to_utf8(file);
    CHECK(!file_snapshot(""));
    CHECK(!file_snapshot(path));
    CHECK(!file_snapshot(path_to_utf8(directory.path())));
    const std::array<std::uint8_t, 3> bytes{1, 2, 3};
    REQUIRE(write_file_atomic(file, bytes).ok());
    const auto found = file_snapshot(path);
    REQUIRE(found.has_value());
    CHECK_INT(found->size, 3);
}

/* ---- PPU views ---- */

void test_visible_rects() {
    using Rects = std::vector<NametableRect>;
    CHECK((visible_nametable_rects(FES_MIRROR_VERTICAL, 0, 0) == Rects{{0, 0, 0, 256, 240}}));
    CHECK((visible_nametable_rects(FES_MIRROR_VERTICAL, 256, 0) == Rects{{1, 0, 0, 256, 240}}));
    CHECK((visible_nametable_rects(FES_MIRROR_HORIZONTAL, 256, 0) == Rects{{0, 0, 0, 256, 240}}));
    CHECK((
        visible_nametable_rects(FES_MIRROR_VERTICAL, 100, 0) ==
        Rects{{0, 100, 0, 156, 240}, {1, 0, 0, 100, 240}}
    ));
    CHECK((
        visible_nametable_rects(FES_MIRROR_HORIZONTAL, 0, 479) ==
        Rects{{1, 0, 239, 256, 1}, {0, 0, 0, 256, 239}}
    ));
}

// Puts the visible parts of the nametable views together and compares them with the real picture.
void test_nametable_views() {
    struct Case {
        std::uint8_t mirroring;
        int x;
        int y;
    };
    for (const auto& [mirroring, x, y] : {
             Case{FES_MIRROR_HORIZONTAL, 0, 0},
             Case{FES_MIRROR_HORIZONTAL, 300, 101},
             Case{FES_MIRROR_VERTICAL, 300, 101},
             Case{FES_MIRROR_VERTICAL, 511, 479},
             Case{FES_MIRROR_SINGLE, 77, 333},
         }) {
        fes_console_t* console = console_new(false);
        bytes_t cart = background_cart(mirroring, x, y);
        REQUIRE(fes_load_cartridge(console, cart.data, cart.size) == FES_OK);
        bytes_free(&cart);
        console_step(console, 2U);

        fes_debug_video_t video{};
        REQUIRE(fes_debug_get_video(console, &video));
        PatternPixels pattern{};
        REQUIRE(fes_debug_get_pattern_table(console, video.bg_table, pattern.data()));
        std::array<std::vector<std::uint8_t>, FES_NAMETABLE_COUNT> tables;
        for (std::size_t i = 0; i < tables.size(); ++i) {
            tables[i].resize(kScreenRgbaBytes);
            draw_nametable(
                video, i, pattern, std::span<std::uint8_t, kScreenRgbaBytes>(tables[i])
            );
        }

        std::vector<std::uint8_t> view(kScreenRgbaBytes);
        const auto offset = [](int column, int row) {
            return (static_cast<std::size_t>(row) * FES_SCREEN_WIDTH +
                    static_cast<std::size_t>(column)) *
                   4U;
        };
        int to_x = 0;
        int to_y = 0;
        for (const NametableRect& rect :
             visible_nametable_rects(video.mirroring, video.scroll_x, video.scroll_y)) {
            const auto& table = tables[static_cast<std::size_t>(rect.table)];
            for (int row = 0; row < rect.height; ++row) {
                std::copy_n(
                    &table[offset(rect.x, rect.y + row)], static_cast<std::size_t>(rect.width) * 4U,
                    &view[offset(to_x, to_y + row)]
                );
            }
            to_x += rect.width;
            if (to_x == static_cast<int>(FES_SCREEN_WIDTH)) {
                to_x = 0;
                to_y += rect.height;
            }
        }
        std::vector<std::uint8_t> picture(kScreenRgbaBytes);
        REQUIRE(
            fes_convert_rgba8888(console, picture.data(), std::size_t{FES_SCREEN_WIDTH} * 4U) ==
            FES_OK
        );
        CHECK(view == picture);
        fes_destroy(console);
    }
}

void test_pattern_view() {
    PatternPixels pattern{};
    pattern[17U * FES_TILE_PIXELS + 3U * 8U + 5U] = 2; // Tile 17 is in column 1 of row 1.
    std::vector<std::uint8_t> rgba(kPatternRgbaBytes);
    draw_pattern_table(
        pattern, {0x0F, 1, 0x30, 3}, std::span<std::uint8_t, kPatternRgbaBytes>(rgba)
    );
    const std::size_t at = ((8U + 3U) * kPatternTableSize + 8U + 5U) * 4U;
    for (std::size_t pixel = 0; pixel < rgba.size(); pixel += 4U) {
        const std::uint32_t expected = fes_palette_rgb888[pixel == at ? 0x30 : 0x0F];
        CHECK_INT(rgba[pixel], (expected >> 16U) & 0xFFU);
        CHECK_INT(rgba[pixel + 2U], expected & 0xFFU);
        CHECK_INT(rgba[pixel + 3U], 0xFF);
    }
}

/* ---- APU view ---- */

void test_channel_frequency() {
    CHECK(std::abs(channel_frequency(FES_APU_PULSE2, 253U) - 440.4) < 0.1);
    CHECK(std::abs(channel_frequency(FES_APU_TRIANGLE, 126U) - 440.4) < 0.1);
    CHECK(std::abs(channel_frequency(FES_APU_DMC, 54U) - 33143.9) < 0.1);
    CHECK(channel_frequency(FES_APU_NOISE, 0U) == 0.0); // Before the first write.
}

void test_channel_views() {
    using namespace std::string_view_literals;
    fes_debug_channel_t pulse{};
    CHECK(channel_state(FES_APU_PULSE1, pulse) == "off"sv);
    pulse.enabled = true;
    CHECK(channel_state(FES_APU_PULSE1, pulse) == "silent"sv);
    pulse.period_muted = true;
    CHECK(channel_state(FES_APU_PULSE1, pulse) == "muted"sv);
    pulse.period_muted = false;
    pulse.audible = true;
    CHECK(channel_state(FES_APU_PULSE1, pulse) == "playing"sv);

    pulse.period = 200;
    pulse.live_period = 200;
    CHECK(channel_period(FES_APU_PULSE1, pulse) == "200");
    pulse.live_period = 225;
    CHECK(channel_period(FES_APU_PULSE1, pulse) == "225 (set 200)");
    pulse.duty = 1;
    pulse.vol_env = 0x1C;
    pulse.sweep = 0x83;
    pulse.length = 0xFF;
    CHECK(!uses_length_counter(pulse));
    pulse.length = 0x130;
    CHECK(uses_length_counter(pulse));
    CHECK(channel_settings(FES_APU_PULSE1, pulse) == "duty 25%, volume 12, sweep $83");

    fes_debug_channel_t triangle{};
    triangle.enabled = true;
    CHECK(channel_state(FES_APU_TRIANGLE, triangle) == "halted"sv);
    triangle.linear = 0x114;
    CHECK(uses_linear_counter(triangle) && !uses_length_counter(triangle));
    CHECK(channel_settings(FES_APU_TRIANGLE, triangle) == "linear $114");

    fes_debug_channel_t noise{};
    noise.duty = 1;
    noise.vol_env = 0x05;
    CHECK(channel_settings(FES_APU_NOISE, noise) == "short mode, decay 5");

    // The period of a stopped sample is no news: only the sweep changes periods.
    fes_debug_channel_t dmc{};
    dmc.live_period = 54;
    dmc.dmc_length = 33;
    dmc.dmc_flags = 3;
    CHECK(channel_period(FES_APU_DMC, dmc) == "54");
    CHECK(channel_settings(FES_APU_DMC, dmc) == "offset 0, 33 bytes, loop, irq");
}

} // namespace

int main() {
    RUN(test_clock_rate);
    RUN(test_clock_jitter);
    RUN(test_clock_hiccup);
    RUN(test_input_keys);
    RUN(test_input_opposites);
    RUN(test_default_keys);
    RUN(test_settings);
    RUN(test_config_file);
    RUN(test_command_line);
    RUN(test_watch_settles);
    RUN(test_watch_missing_file);
    RUN(test_watch_held_back);
    RUN(test_watch_follows_the_cartridge);
    RUN(test_file_snapshot);
    RUN(test_visible_rects);
    RUN(test_nametable_views);
    RUN(test_pattern_view);
    RUN(test_channel_frequency);
    RUN(test_channel_views);
    return test_finish();
}
