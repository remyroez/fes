#pragma once

// How a host adds windows and menus of its own to the AppShell. The desktop host adds the editors this
// way; hosts without an extension do not even compile them.

#include "session.hpp"
#include "settings.hpp"

#include <cstdint>
#include <span>
#include <string>

namespace fes::host {

// Filled in by ShellExtension::draw(), and carried out by the shell afterwards.
struct ShellRequests {
    std::string open_cartridge; // A path.
    bool quit = false;          // Without asking may_quit() again.
};

/*
 * All functions are called on the main thread: draw_menus() and draw() inside an ImGui frame, the
 * others outside.
 */
class ShellExtension {
public:
    ShellExtension() = default;
    ShellExtension(const ShellExtension&) = delete;
    ShellExtension& operator=(const ShellExtension&) = delete;
    virtual ~ShellExtension() = default;

    // Once per display refresh, whether or not a cartridge runs.
    virtual void update(std::uint64_t elapsed_ns, const Settings& settings) = 0;

    // Inside the main menu bar, after the shell's own menus.
    virtual void draw_menus() = 0;
    virtual void draw(const Session& session, ShellRequests& requests) = 0;
    // The windows that start as tabs next to the screen.
    [[nodiscard]] virtual std::span<const char* const> docked_windows() const = 0;

    // Whether one of its windows has the focus: then the game and its hotkeys get no keys.
    [[nodiscard]] virtual bool wants_keyboard() const = 0;
    // A file was dropped on the window. Returns false if it is none of the extension's.
    [[nodiscard]] virtual bool open_file(const std::string& path) = 0;
    // Returns false if something is unsaved. The extension then asks the user, and requests to quit if
    // that is all right. It is asked once per attempt to quit, whatever else gets in the way.
    [[nodiscard]] virtual bool may_quit() = 0;
    // The renderer has lost its textures.
    virtual void reset_textures() = 0;
};

} // namespace fes::host
