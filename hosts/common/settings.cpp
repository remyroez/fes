#include "settings.hpp"

#include <algorithm>
#include <charconv>
#include <optional>

namespace fes::host {

namespace {

std::optional<int> parse_int(std::string_view text) {
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

// Calls visit(name, value reference) for every flag, so that reading and writing cannot disagree.
template <typename S, typename Visitor>
void visit_flags(S& settings, Visitor visit) {
    visit("crop_overscan", settings.display.crop_overscan);
    visit("integer_scale", settings.display.integer_scale);
    visit("muted", settings.muted);
    visit("show_ppu", settings.show_ppu);
    visit("show_apu", settings.show_apu);
    visit("show_system", settings.show_system);
    visit("show_log", settings.show_log);
}

// Likewise for key bindings: "key.<player>.<button>.<index>", with SDL scancodes as values.
template <typename Bindings, typename Visitor>
void visit_keys(Bindings& bindings, Visitor visit) {
    for (std::size_t player = 0; player < kPlayerCount; ++player) {
        for (std::size_t button = 0; button < kButtonCount; ++button) {
            for (std::size_t index = 0; index < kKeysPerButton; ++index) {
                const std::string name = "key." + std::to_string(player + 1U) + "." +
                                         kButtonNames[button] + "." + std::to_string(index);
                visit(name, bindings.keys[player][button][index]);
            }
        }
    }
}

void parse_line(Settings& settings, std::string_view name, int value) {
    if (name == "aspect") {
        settings.display.aspect = value == 1 ? PixelAspect::ntsc : PixelAspect::square;
    } else if (name == "volume") {
        settings.volume = std::clamp(value, 0, 100);
    }
    visit_flags(settings, [&](std::string_view flag, bool& target) {
        if (flag == name) {
            target = value != 0;
        }
    });
    if (value >= 0 && value < SDL_SCANCODE_COUNT) {
        visit_keys(settings.bindings, [&](std::string_view key, SDL_Scancode& target) {
            if (key == name) {
                target = static_cast<SDL_Scancode>(value);
            }
        });
    }
}

} // namespace

std::string Settings::serialize() const {
    std::string text;
    const auto add = [&text](std::string_view name, int value) {
        text.append(name).append("=").append(std::to_string(value)).append("\n");
    };
    add("aspect", display.aspect == PixelAspect::ntsc ? 1 : 0);
    add("volume", volume);
    visit_flags(*this, [&](std::string_view name, bool value) { add(name, value ? 1 : 0); });
    visit_keys(bindings, [&](std::string_view name, SDL_Scancode value) {
        add(name, static_cast<int>(value));
    });
    return text;
}

Settings Settings::parse(std::string_view text) {
    Settings settings;
    while (!text.empty()) {
        const std::size_t end = std::min(text.find('\n'), text.size());
        std::string_view line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1U, text.size()));
        if (line.ends_with('\r')) {
            line.remove_suffix(1U);
        }
        const std::size_t equals = line.find('=');
        if (equals == std::string_view::npos) {
            continue;
        }
        if (const std::optional<int> value = parse_int(line.substr(equals + 1U))) {
            parse_line(settings, line.substr(0, equals), *value);
        }
    }
    return settings;
}

} // namespace fes::host
