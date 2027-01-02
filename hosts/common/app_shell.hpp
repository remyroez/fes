#pragma once

// The user interface around a Session: menus, screen, hotkeys, dialogs, and debugger windows.

#include "audio_output.hpp"
#include "config_file.hpp"
#include "debug_ui.hpp"
#include "display_layout.hpp"
#include "frame_clock.hpp"
#include "input.hpp"
#include "session.hpp"
#include "settings.hpp"
#include "shell_extension.hpp"
#include "storage.hpp"
#include "texture.hpp"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_render.h>
#include <SDL3/SDL_video.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace fes::host {

// A cartridge that comes with the program.
struct BuiltInDemo {
    std::string title;
    std::string path;
};

// What differs between desktops and browsers.
struct Platform {
    // Shows a file picker. The choice arrives later, through AppShell::open_cartridge().
    std::function<void()> show_open_dialog;
    // Whether that picker, or any other native dialog that does not block, is open. The game waits
    // until it is closed.
    std::function<bool()> is_native_dialog_open = {};
    // How many of them have been shown so far. This is how the shell notices those that were opened
    // and closed again between two updates.
    std::function<std::uint64_t()> native_dialogs_shown = {};
    SaveResizePrompt confirm_save_resize;
    // May be nullptr. Must outlive the shell.
    ShellExtension* extension = nullptr;
    // For File > Built-in Demos, which is absent if there are none.
    std::vector<BuiltInDemo> demos = {};
    bool can_quit = true; // Whether there is a File > Quit.
};

// What the menu bar says about developer mode.
struct DevModeBadge {
    const char* label;
    const char* tooltip;
};

// `running`: the loaded cartridge runs in developer mode. `next`: the setting for the next one that
// is loaded. Nothing to say if both are off.
[[nodiscard]] std::optional<DevModeBadge> dev_mode_badge(bool running, bool next);

/*
 * Per display refresh, on the main thread:
 *
 *     handle_event() for each SDL event
 *     update()  runs the console; no ImGui frame is active, so it may block in a native dialog
 *     draw()    builds and renders the ImGui frame
 *     SDL_RenderPresent()
 *
 * Menus and hotkeys only queue commands, which update() executes. That keeps loading, resetting, and
 * state changes out of ImGui frames and out of libfes callbacks.
 */
class AppShell {
public:
    // The window, renderer, and storage must outlive the shell. SDL's video subsystem must be
    // initialized. Throws std::runtime_error.
    AppShell(
        SDL_Window* window,
        SDL_Renderer* renderer,
        Storage& storage,
        Platform platform,
        bool dev_mode
    );
    AppShell(const AppShell&) = delete;
    AppShell& operator=(const AppShell&) = delete;
    // Writes the settings, and, unless the user has quit, the save data: this is the last chance if an
    // exception ends the program.
    ~AppShell();

    void open_audio();

    void open_cartridge(std::string path);
    // Like File > Reload. Does nothing without a file to reload.
    void reload_cartridge();
    // Whether a reload that the user has not just asked for may happen now: not while quitting, while
    // another command waits, or while the user has to answer a question. The message about a cartridge
    // that could not be loaded does not count, because a newer file may well fix that.
    [[nodiscard]] bool can_auto_reload() const;
    // Shows a problem of the host until the user dismisses it. The game waits.
    void show_error(std::string message);
    // Shows a line of text over the picture for a moment.
    void notify(std::string message);
    // Writes the save data and settings that have changed, for hosts that may end without notice.
    // Problems are only logged: the usual occasions to store will try again, and report them.
    void store_everything();
    // Stores the save data first; the user can cancel if that fails.
    void request_quit();
    [[nodiscard]] bool should_quit() const { return should_quit_; }

    void handle_event(const SDL_Event& event);
    void update(std::uint64_t elapsed_ns);
    void draw();

    // Whether a file may still be read: it is the one that File > Reload reads, or waits to be loaded.
    // For hosts that keep temporary copies of cartridges.
    [[nodiscard]] bool needs_file(const std::string& path) const;

    [[nodiscard]] const Session& session() const { return session_; }
    [[nodiscard]] Settings& settings() { return settings_; }
    [[nodiscard]] bool paused() const { return paused_; }

private:
    struct Command {
        enum class Kind { load, reload, eject, reset, step, save_state, load_state, quit };
        Kind kind;
        std::string path; // load
        int slot = 0;     // save_state, load_state
        UnsavedData unsaved = UnsavedData::store;
        bool extension_agreed = false; // quit: may_quit() needs no other answer.
    };

    // Creates the ImGui context before, and destroys it after, everything that uses it.
    class ImGuiContextOwner {
    public:
        // `layout` is the text of imgui.ini.
        ImGuiContextOwner(
            SDL_Window* window,
            SDL_Renderer* renderer,
            const std::string& layout
        );
        ImGuiContextOwner(const ImGuiContextOwner&) = delete;
        ImGuiContextOwner& operator=(const ImGuiContextOwner&) = delete;
        ~ImGuiContextOwner();
    };

    struct KeyCapture {
        std::size_t player;
        std::size_t button;
        std::size_t index;
    };

    void push(Command::Kind kind, int slot = 0);
    // Executes the queued commands, up to one that ends the program or needs a decision. While a native
    // dialog is open, they wait, because most of them run the cartridge.
    void execute_commands();
    void show_open_dialog();
    // Stops the game when a native dialog opens, and forgets keys and time when it closes.
    void watch_native_dialogs();
    void execute(Command command);
    [[nodiscard]] SessionResult perform(Command& command);
    void finish(const Command& command, SessionResult result);
    void run_frames(std::uint64_t elapsed_ns);
    // Returns false if the cartridge has crashed.
    bool run_frame(bool with_sound);
    // Call after anything that takes long or makes the console jump.
    void resynchronize();
    // Call after anything that runs the cartridge. A native dialog may have been open meanwhile, and
    // has received the events for released keys.
    void recover_from_prompt();
    void set_paused(bool paused);
    void refresh_picture();
    void recreate_textures();
    void update_window_title();
    [[nodiscard]] std::string settings_text();
    void store_settings(std::uint64_t now_ns);
    void update_layout();

    void handle_key(const SDL_KeyboardEvent& key);
    // Whether the user is typing or has to answer a question: then no shortcut works.
    [[nodiscard]] bool shortcuts_are_blocked() const;
    // Whether the game and its hotkeys must not see the keyboard.
    [[nodiscard]] bool keyboard_is_taken() const;

    void draw_menu_bar();
    void draw_dev_mode_badge();
    void draw_file_menu();
    void draw_emulation_menu();
    void draw_state_menu(const char* label, Command::Kind kind);
    void draw_view_menu();
    void draw_audio_menu();
    void draw_debug_menu();
    void draw_dock_space();
    void draw_screen();
    void draw_screen_text(ImVec2 min, ImVec2 max) const;
    void draw_controls_window();
    void draw_dialogs();

    SDL_Window* window_;
    SDL_Renderer* renderer_;
    Storage& storage_;
    Platform platform_;
    ConfigFile settings_file_;
    ConfigFile layout_file_; // Window positions, in ImGui's own format.
    Settings settings_;
    std::string layout_; // As it was when ImGui last reported a change.
    std::uint64_t next_settings_check_ns_ = 0;

    ImGuiContextOwner imgui_;
    Session session_;
    Input input_;
    AudioOutput audio_;
    FrameClock clock_;
    RgbaTexture screen_;
    std::vector<std::uint8_t> screen_rgba_;
    DebugUi debug_ui_;

    std::vector<Command> commands_;
    std::optional<Command> blocked_command_; // Waits for a decision about lost save data.
    std::string blocked_reason_;
    // Shown until it is dismissed, or, if it says why loading has failed, until loading succeeds.
    std::string error_;
    bool error_is_from_load_ = false;
    std::string crash_; // Why the cartridge has stopped.
    std::string notice_;
    std::uint64_t notice_until_ns_ = 0;

    bool paused_ = false;
    bool should_quit_ = false;
    bool reset_layout_ = false;
    bool show_controls_ = false;
    bool native_dialog_open_ = false; // As far as the last update() knows.
    std::uint64_t native_dialogs_seen_ = 0; // Of Platform::native_dialogs_shown.
    bool prompt_shown_ = false; // A native dialog was open; see recover_from_prompt().
    bool discard_elapsed_ = false; // The time until the next update() is not the game's.
    std::optional<KeyCapture> capture_;
};

} // namespace fes::host
