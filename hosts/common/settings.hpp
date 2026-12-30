#pragma once

#include "display_layout.hpp"
#include "input.hpp"

#include <string>
#include <string_view>

namespace fes::host {

// Everything the menus remember between sessions. ImGui keeps window positions in imgui.ini.
struct Settings {
    DisplayOptions display;
    int volume = 80; // Percent.
    bool muted = false;

    bool show_ppu = false;
    bool show_apu = false;
    bool show_system = false;
    bool show_log = false;

    KeyBindings bindings = KeyBindings::defaults();

    // Lines of "name=value". Parsing ignores what it does not understand and keeps the defaults.
    [[nodiscard]] std::string serialize() const;
    [[nodiscard]] static Settings parse(std::string_view text);
};

} // namespace fes::host
