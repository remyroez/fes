/*
 * Runs the whole user interface on SDL's dummy video and audio drivers with the software renderer.
 *
 *     fes_test_app_shell [cartridge [screenshot directory]]
 *
 * With a cartridge such as nes_suite.fes, it only plays that with every debugger window open.
 */

#include "host_test.hpp"

#include "app_shell.hpp"
#include "file_dialogs.hpp"
#include "fs_storage.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h> // For the context hook of set_density().

#include <functional>
#include <memory>
#include <optional>

using namespace fes::host;
using fes::host::test::MemoryStorage;
using fes::host::test::TemporaryDirectory;
using fes::host::test::write_cart;

namespace {

constexpr std::uint64_t kFrameNs = 16'666'667;
constexpr int kWidth = 1100;
constexpr int kHeight = 800;

struct Destroy {
    void operator()(SDL_Window* window) const { SDL_DestroyWindow(window); }
    void operator()(SDL_Renderer* renderer) const { SDL_DestroyRenderer(renderer); }
    void operator()(SDL_Surface* surface) const { SDL_DestroySurface(surface); }
};
using Surface = std::unique_ptr<SDL_Surface, Destroy>;

struct App {
    TemporaryDirectory directory;
    std::unique_ptr<SDL_Window, Destroy> window{
        SDL_CreateWindow("test", kWidth, kHeight, SDL_WINDOW_RESIZABLE)
    };
    std::unique_ptr<SDL_Renderer, Destroy> renderer{SDL_CreateRenderer(window.get(), "software")};
    FsStorage storage{directory.path() / "data"};
    int prompts = 0;
    int open_dialogs = 0;
    bool dialog_stays_open = false; // Otherwise, the user cancels at once.
    bool dialog_is_open = false;
    std::uint64_t dialogs_shown = 0; // Those of the editors. The shell must notice its own anyway.
    ShellExtension* extension = nullptr; // Takes effect at the next start().
    std::optional<AppShell> shell;

    // Uses files unless there is a `replacement`.
    explicit App(Storage* replacement = nullptr) : replacement_(replacement) { start(); }

    void start(bool dev_mode = false) {
        REQUIRE(window != nullptr && renderer != nullptr);
        shell.emplace(
            window.get(), renderer.get(), replacement_ != nullptr ? *replacement_ : storage,
            Platform{
                .show_open_dialog =
                    [this] {
                        ++open_dialogs;
                        dialog_is_open = dialog_stays_open;
                    },
                .is_native_dialog_open = [this] { return dialog_is_open; },
                .native_dialogs_shown = [this] { return dialogs_shown; },
                .confirm_save_resize =
                    [this](const SaveResizeRequest&) {
                        ++prompts;
                        return true;
                    },
                .extension = extension,
            },
            dev_mode
        );
        shell->open_audio();
    }

    // The main loop of main.cpp, with exact time.
    void run(int refreshes) {
        for (int i = 0; i < refreshes; ++i) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                shell->handle_event(event);
            }
            shell->update(kFrameNs);
            shell->draw();
            SDL_RenderPresent(renderer.get());
        }
    }

    void key(SDL_Scancode scancode, SDL_Keymod modifiers = SDL_KMOD_NONE) {
        for (const bool down : {true, false}) {
            key_event(scancode, modifiers, down);
        }
    }
    void key_event(SDL_Scancode scancode, SDL_Keymod modifiers, bool down) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.windowID = SDL_GetWindowID(window.get());
        event.key.scancode = scancode;
        event.key.key = SDL_GetKeyFromScancode(scancode, SDL_KMOD_NONE, false);
        event.key.mod = modifiers;
        event.key.down = down;
        shell->handle_event(event);
    }
    // The buttons of player 1 as the cartridge sees them.
    [[nodiscard]] int held() const {
        fes_debug_system_t system{};
        REQUIRE(fes_debug_get_system(console(), &system));
        return system.held[0];
    }

    // Makes the window as large as before in pixels, with 2 x 2 of them per point, as on a Retina
    // display. The dummy video driver cannot do that.
    void simulate_high_density() {
        ImGuiContextHook hook;
        hook.Type = ImGuiContextHookType_NewFramePre;
        hook.Callback = [](ImGuiContext* context, ImGuiContextHook*) {
            context->IO.DisplaySize = ImVec2(kWidth / 2.0F, kHeight / 2.0F);
            context->IO.DisplayFramebufferScale = ImVec2(2.0F, 2.0F);
        };
        ImGui::AddContextHook(ImGui::GetCurrentContext(), &hook);
    }

    void click(float x, float y) {
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(x, y);
        run(2);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        run(1);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        run(2);
    }

    Surface screenshot() {
        shell->draw();
        Surface surface(SDL_RenderReadPixels(renderer.get(), nullptr));
        REQUIRE(surface != nullptr);
        return Surface(SDL_ConvertSurface(surface.get(), SDL_PIXELFORMAT_RGBA32));
    }

    [[nodiscard]] const fes_console_t* console() const { return shell->session().console(); }
    [[nodiscard]] std::uint64_t frames() const { return fes_get_frame_count(console()); }

private:
    Storage* replacement_;
};

std::uint32_t pixel(const SDL_Surface& surface, int x, int y) {
    std::uint32_t value = 0;
    const auto* row = static_cast<const std::uint8_t*>(surface.pixels) + y * surface.pitch;
    std::memcpy(&value, row + 4 * x, sizeof(value));
    return value;
}

// Finds the picture at `scale` anywhere on the surface, comparing the center of each pixel's block.
bool shows_picture(const SDL_Surface& surface, const fes_console_t* console, int scale) {
    std::vector<std::uint32_t> picture(std::size_t{FES_SCREEN_WIDTH} * FES_SCREEN_HEIGHT);
    REQUIRE(
        fes_convert_rgba8888(console, picture.data(), std::size_t{FES_SCREEN_WIDTH} * 4U) == FES_OK
    );
    const int width = static_cast<int>(FES_SCREEN_WIDTH);
    const int height = static_cast<int>(FES_SCREEN_HEIGHT);
    const auto matches = [&](int left, int top, int step) {
        for (int y = 0; y < height; y += step) {
            for (int x = 0; x < width; x += step) {
                if (pixel(surface, left + x * scale + scale / 2, top + y * scale + scale / 2) !=
                    picture[static_cast<std::size_t>(y * width + x)]) {
                    return false;
                }
            }
        }
        return true;
    };
    for (int top = 0; top + height * scale <= surface.h; ++top) {
        for (int left = 0; left + width * scale <= surface.w; ++left) {
            if (matches(left, top, 37) && matches(left, top, 1)) {
                return true;
            }
        }
    }
    return false;
}

bool same(const SDL_Surface& a, const SDL_Surface& b) {
    for (int y = 0; y < a.h; ++y) {
        for (int x = 0; x < a.w; ++x) {
            if (pixel(a, x, y) != pixel(b, x, y)) {
                return false;
            }
        }
    }
    return a.w == b.w && a.h == b.h;
}

// What a graphics driver does when it loses its memory.
void clear_all_textures() {
    const ImDrawData* data = ImGui::GetDrawData();
    int cleared = 0;
    for (const ImDrawList* list : data->CmdLists) {
        for (const ImDrawCmd& command : list->CmdBuffer) {
            if (command.UserCallback != nullptr) {
                continue;
            }
            auto* texture =
                reinterpret_cast<SDL_Texture*>(static_cast<std::uintptr_t>(command.GetTexID()));
            const std::vector<std::uint8_t> nothing(
                static_cast<std::size_t>(texture->w) * static_cast<std::size_t>(texture->h) * 4U
            );
            CHECK(SDL_UpdateTexture(texture, nullptr, nothing.data(), texture->w * 4));
            ++cleared;
        }
    }
    CHECK(cleared > 1);
}

void test_lost_textures(App& app) {
    app.key(SDL_SCANCODE_SPACE); // While paused, nothing draws the picture again by itself.
    app.shell->settings().show_ppu = true;
    app.run(5);
    const Surface before = app.screenshot();
    for (const std::uint32_t type : {SDL_EVENT_RENDER_DEVICE_RESET, SDL_EVENT_RENDER_TARGETS_RESET}) {
        clear_all_textures();
        app.run(1);
        CHECK(!same(*app.screenshot(), *before));
        SDL_Event event{};
        event.type = type;
        app.shell->handle_event(event);
        app.run(3);
        CHECK(same(*app.screenshot(), *before));
    }
    app.shell->settings().show_ppu = false;
    app.key(SDL_SCANCODE_SPACE);
    app.run(2);
}

void test_play() {
    App app;
    app.run(3); // Without a cartridge.
    app.shell->open_cartridge(
        write_cart(app.directory.path() / "bg.fes", background_cart(FES_MIRROR_VERTICAL, 40, 50))
    );
    app.run(1);
    CHECK(app.shell->session().has_cartridge());
    CHECK(std::string(SDL_GetWindowTitle(app.window.get())) == "bg - FES");
    app.run(180);
    CHECK(app.frames() >= 179U && app.frames() <= 181U);
    SDL_Delay(2600); // Until "Loaded bg" no longer covers the picture.
    app.run(1);
    // 256 x 240 at 3x in a window of 1100 x 800, exactly.
    CHECK(shows_picture(*app.screenshot(), app.console(), 3));
    test_lost_textures(app);
    app.simulate_high_density();
    app.run(2);
    CHECK(shows_picture(*app.screenshot(), app.console(), 3));

    app.shell->settings().display = {PixelAspect::ntsc, true, false};
    app.run(2);
    CHECK(!shows_picture(*app.screenshot(), app.console(), 3));
}

void test_hotkeys() {
    App app;
    app.key(SDL_SCANCODE_F10); // Nothing to act on yet.
    app.key(SDL_SCANCODE_O, SDL_KMOD_LCTRL);
    CHECK_INT(app.open_dialogs, 1);
    app.shell->open_cartridge(
        write_cart(app.directory.path() / "counter.fes", counter_cart(false))
    );
    app.run(11);
    const auto counter = [&app] { return peek(app.console(), COUNTER_ADDRESS); };
    const int start = counter();
    CHECK(start >= 9 && start <= 11);

    app.key(SDL_SCANCODE_F5);
    app.run(20);
    CHECK(counter() > start + 15);
    app.key(SDL_SCANCODE_SPACE);
    CHECK(app.shell->paused());
    const int paused = counter();
    app.run(5);
    CHECK_INT(counter(), paused);
    app.key(SDL_SCANCODE_F10);
    app.run(5);
    CHECK_INT(counter(), paused + 1);
    app.key(SDL_SCANCODE_F7); // Loading works while paused, and stays paused.
    app.run(5);
    CHECK_INT(counter(), start);
    app.key(SDL_SCANCODE_P);
    CHECK(!app.shell->paused());
    app.run(5);
    CHECK(counter() > start);
    app.key(SDL_SCANCODE_R, SDL_KMOD_LCTRL);
    app.run(3);
    CHECK(counter() <= 3);
    app.key(SDL_SCANCODE_F10); // Pauses first.
    app.run(1);
    CHECK(app.shell->paused());
}

// Only says whether one of its windows has the focus.
class FocusedEditor final : public ShellExtension {
public:
    bool focused = false;

    void update(std::uint64_t, const Settings&) override {}
    void draw_menus() override {}
    void draw(const Session&, ShellRequests&) override {}
    [[nodiscard]] std::span<const char* const> docked_windows() const override { return {}; }
    [[nodiscard]] bool wants_keyboard() const override { return focused; }
    [[nodiscard]] bool open_file(const std::string&) override { return false; }
    [[nodiscard]] bool may_quit() override { return true; }
    void reset_textures() override {}
};

void test_reload_hotkey() {
    const auto ctrl_shift = static_cast<SDL_Keymod>(SDL_KMOD_LCTRL | SDL_KMOD_LSHIFT);
    const auto gui_shift = static_cast<SDL_Keymod>(SDL_KMOD_LGUI | SDL_KMOD_RSHIFT);
    FocusedEditor editor;
    App app;
    app.shell.reset();
    app.extension = &editor;
    app.start();
    app.key(SDL_SCANCODE_R, ctrl_shift); // Nothing to reload.
    app.run(3);
    CHECK(!app.shell->session().has_cartridge());
    CHECK(!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup));

    const std::filesystem::path file = app.directory.path() / "game.fes";
    app.shell->open_cartridge(write_cart(file, counter_cart(false)));
    app.run(20);
    CHECK(app.frames() >= 15U);

    // The file on disk is read again, which a reset would not do.
    (void)write_cart(file, backdrop_cart());
    const auto reloaded = [&app] {
        app.run(3);
        return app.frames() <= 3U;
    };
    editor.focused = true;
    app.key(SDL_SCANCODE_R, ctrl_shift);
    CHECK(!reloaded());
    editor.focused = false;
    app.dialog_is_open = true;
    app.run(1);
    app.key(SDL_SCANCODE_R, ctrl_shift);
    app.dialog_is_open = false;
    CHECK(!reloaded());
    app.shell->show_error("Something else");
    app.run(2);
    app.key(SDL_SCANCODE_R, ctrl_shift); // A modal is open.
    CHECK(!reloaded());
    app.shell.reset();
    app.start();
    app.shell->open_cartridge(path_to_utf8(file));
    app.run(20);

    app.key(SDL_SCANCODE_R, ctrl_shift);
    CHECK(reloaded());
    app.run(20);
    app.key(SDL_SCANCODE_R, gui_shift); // Command on macOS.
    CHECK(reloaded());
}

// What --watch relies on.
void test_auto_reload() {
    App app;
    app.run(2);
    CHECK(!app.shell->can_auto_reload()); // Nothing to reload.
    const std::filesystem::path file = app.directory.path() / "game.fes";
    const std::string path = write_cart(file, counter_cart(false));
    app.shell->open_cartridge(path);
    CHECK(!app.shell->can_auto_reload()); // Something else comes first.
    app.run(10);
    CHECK(app.shell->can_auto_reload());

    app.dialog_is_open = true; // Before update() has noticed it.
    CHECK(!app.shell->can_auto_reload());
    app.dialog_is_open = false;
    app.shell->show_error("Something else");
    CHECK(!app.shell->can_auto_reload());
    app.shell.reset();
    app.start();
    app.shell->open_cartridge(path);
    app.run(10);

    // A broken build is reported, and the next one replaces both it and the message.
    REQUIRE(write_file_atomic(file, Bytes{'n', 'o'}).ok());
    app.shell->reload_cartridge();
    app.run(3);
    CHECK(app.shell->session().has_cartridge());
    CHECK(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup));
    CHECK(app.shell->can_auto_reload());
    (void)write_cart(file, counter_cart(false));
    app.shell->reload_cartridge();
    app.run(5);
    CHECK(!ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup));
    CHECK(app.frames() >= 3U && app.frames() <= 5U);

    app.shell->request_quit();
    app.run(1);
    CHECK(!app.shell->can_auto_reload());
}

void test_quit_stores_everything() {
    App app;
    const std::string path =
        write_cart(app.directory.path() / "counter.fes", counter_cart(false));
    app.shell->open_cartridge(path);
    app.run(10);
    const int counter = peek(app.console(), COUNTER_ADDRESS);
    app.shell->settings().show_log = true;
    app.shell->settings().volume = 12;
    SDL_Event quit{};
    quit.type = SDL_EVENT_QUIT;
    app.shell->handle_event(quit);
    app.shell->update(0);
    CHECK(app.shell->should_quit());
    app.shell.reset();
    CHECK(std::filesystem::exists(app.storage.root() / "imgui.ini"));

    app.start();
    CHECK_INT(app.shell->settings().volume, 12);
    CHECK(app.shell->settings().show_log);
    app.shell->open_cartridge(path);
    app.run(1);
    CHECK_INT(peek(app.console(), BOOT_SAVE_ADDRESS), counter);
}

// What the browser host does whenever its page is hidden: it may be the end, or not.
void test_store_everything_and_go_on() {
    MemoryStorage storage;
    App app(&storage);
    app.shell->open_cartridge(write_cart(app.directory.path() / "counter.fes", counter_cart(false)));
    app.run(5);
    CHECK_INT(storage.save_stores, 0);
    app.shell->settings().volume = 56;
    app.shell->store_everything();
    CHECK_INT(storage.save_stores, 1);
    CHECK_INT(storage.saves.at("org.fes.counter").at(0), peek(app.console(), COUNTER_ADDRESS));
    const Bytes layout = storage.configs.at("imgui.ini");
    CHECK(!layout.empty());
    const std::uint64_t frames = app.frames();
    SDL_Delay(1100); // Settings are due again.
    app.run(3);
    CHECK(storage.configs.at("imgui.ini") == layout);
    CHECK(app.frames() > frames);
}

void test_quit_with_unsaved_data() {
    App app;
    app.shell->open_cartridge(
        write_cart(app.directory.path() / "counter.fes", counter_cart(false))
    );
    app.run(5);
    // A directory in the way of the file makes storing fail.
    std::filesystem::create_directories(
        app.storage.root() / "carts" / "org.fes.counter" / "save.srm" / "x"
    );
    app.shell->request_quit();
    app.run(3);
    CHECK(!app.shell->should_quit()); // The dialog waits for a decision, and so does the game.
    const std::uint64_t frames = app.frames();
    app.run(3);
    CHECK_INT(app.frames(), frames);
    std::filesystem::remove_all(app.storage.root() / "carts");
    app.key(SDL_SCANCODE_F10); // Hotkeys do not work around the dialog.
    app.run(1);
    CHECK_INT(app.frames(), frames);
    app.shell->request_quit(); // The user closes the window again.
    app.run(1);
    CHECK(app.shell->should_quit());
    CHECK(std::filesystem::is_regular_file(
        app.storage.root() / "carts" / "org.fes.counter" / "save.srm"
    ));
}

// Commands after one that ends the program, or that waits for a decision, are dropped.
void test_command_queue() {
    MemoryStorage storage;
    App app(&storage);
    const std::string path = write_cart(app.directory.path() / "counter.fes", counter_cart(false));
    const std::string other = write_cart(app.directory.path() / "other.fes", backdrop_cart());
    app.shell->open_cartridge(path);
    app.run(5);
    const std::uint64_t frames = app.frames();
    storage.fail_stores = true;
    app.shell->open_cartridge(other);
    app.key(SDL_SCANCODE_R, SDL_KMOD_LCTRL);
    app.run(3);
    CHECK_INT(app.frames(), frames); // Neither reset nor running on.
    CHECK(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup));

    storage.fail_stores = false;
    app.shell->request_quit();
    app.shell->open_cartridge(other);
    app.run(1);
    CHECK(app.shell->should_quit());
    CHECK(app.shell->session().title() == "Counter Test");
    CHECK_INT(app.frames(), frames);
}

void test_paused_commit() {
    MemoryStorage storage;
    App app(&storage);
    app.shell->open_cartridge(write_cart(app.directory.path() / "boot.fes", boot_commit_cart()));
    app.run(1);
    CHECK_INT(storage.save_stores, 1);
    app.key(SDL_SCANCODE_SPACE);
    app.key(SDL_SCANCODE_R, SDL_KMOD_LCTRL);
    app.run(1);
    SDL_Delay(1100); // At most one file per second.
    app.run(1);
    CHECK(app.shell->paused());
    CHECK_INT(app.frames(), 0);
    CHECK_INT(storage.save_stores, 2);
}

void test_paused_state_picture() {
    App app;
    app.shell->open_cartridge(write_cart(app.directory.path() / "backdrop.fes", backdrop_cart()));
    app.run(10);
    const auto center = [&app] { return pixel(*app.screenshot(), kWidth / 2, kHeight / 2); };
    app.key(SDL_SCANCODE_SPACE);
    app.key(SDL_SCANCODE_F5);
    app.run(1);
    const std::uint32_t saved = center();
    app.key(SDL_SCANCODE_F10);
    app.run(1);
    CHECK(center() != saved);
    app.key(SDL_SCANCODE_F7);
    app.run(1);
    CHECK(app.shell->paused());
    CHECK(center() == saved);
}

// A native dialog swallows the release of a key that was held when it opened.
void test_keys_after_prompt() {
    const auto hold = [](App& app) { app.key_event(SDL_SCANCODE_X, SDL_KMOD_NONE, true); };
    {
        App app;
        hold(app);
        app.shell->open_cartridge(
            write_cart(app.directory.path() / "boot.fes", prompting_cart(PROMPT_ON_BOOT))
        );
        app.run(5);
        CHECK_INT(app.prompts, 1);
        CHECK(app.frames() > 0U);
        CHECK_INT(app.held(), 0);
        hold(app); // The key works again once it is pressed again.
        app.run(2);
        CHECK(app.held() != 0);
    }
    {
        App app;
        app.shell->open_cartridge(
            write_cart(app.directory.path() / "reset.fes", prompting_cart(PROMPT_ON_RESET))
        );
        app.run(5);
        hold(app);
        app.run(2);
        CHECK(app.held() != 0);
        CHECK_INT(app.prompts, 0);
        app.key(SDL_SCANCODE_R, SDL_KMOD_LCTRL);
        app.run(5);
        CHECK_INT(app.prompts, 1);
        CHECK(app.frames() > 0U);
        CHECK_INT(app.held(), 0);
    }
    {
        App app;
        app.shell->open_cartridge(
            write_cart(app.directory.path() / "step.fes", prompting_cart(PROMPT_ON_UPDATE))
        );
        app.key(SDL_SCANCODE_SPACE);
        app.shell->update(0); // Boots.
        app.key(SDL_SCANCODE_SPACE);
        REQUIRE(app.frames() == 0U && app.shell->paused());
        hold(app);
        app.key(SDL_SCANCODE_F10);
        app.run(1);
        CHECK_INT(app.prompts, 1);
        app.key(SDL_SCANCODE_F10);
        app.run(1);
        CHECK_INT(app.frames(), 2);
        CHECK_INT(app.held(), 0);
    }
}

// The game waits while a file dialog is open, and goes on from the same frame.
void test_native_dialog_pauses() {
    App app;
    app.shell->open_cartridge(write_cart(app.directory.path() / "counter.fes", counter_cart(false)));
    app.run(10);
    app.key_event(SDL_SCANCODE_X, SDL_KMOD_NONE, true);
    app.run(2);
    CHECK(app.held() != 0);
    const auto counter = [&app] { return peek(app.console(), COUNTER_ADDRESS); };

    // Cancelled after a while. The dialog has swallowed the release of the key.
    app.dialog_stays_open = true;
    app.key(SDL_SCANCODE_O, SDL_KMOD_LCTRL);
    CHECK(app.dialog_is_open);
    const std::uint64_t frames = app.frames();
    const int count = counter();
    app.run(30);
    app.key(SDL_SCANCODE_F10); // Hotkeys do not work around the dialog.
    app.key(SDL_SCANCODE_O, SDL_KMOD_LCTRL);
    app.run(1);
    CHECK_INT(app.frames(), frames);
    CHECK_INT(app.open_dialogs, 1);
    CHECK(!app.shell->paused());
    app.dialog_is_open = false;
    app.shell->update(5'000'000'000); // All of that belongs to the dialog.
    CHECK_INT(app.frames(), frames);
    app.run(1);
    CHECK_INT(app.frames(), frames + 1U);
    CHECK_INT(counter(), count + 1);
    CHECK_INT(app.held(), 0);
    app.run(10);
    CHECK_INT(app.frames(), frames + 11U);

    // A dialog of the editors, which the shell has not opened itself, and which is answered.
    app.dialog_is_open = true;
    app.run(5);
    CHECK_INT(app.frames(), frames + 11U);
    app.dialog_is_open = false;
    app.shell->open_cartridge(write_cart(app.directory.path() / "other.fes", backdrop_cart()));
    app.shell->update(5'000'000'000);
    CHECK(app.shell->session().title() == "other");
    CHECK_INT(app.frames(), 0);
    app.run(4); // Loading discards the time of the first one, too.
    CHECK_INT(app.frames(), 3);

    // One that blocks the program until it is closed.
    app.key_event(SDL_SCANCODE_X, SDL_KMOD_NONE, true);
    app.dialog_stays_open = false;
    app.key(SDL_SCANCODE_O, SDL_KMOD_LCTRL);
    app.shell->update(5'000'000'000);
    CHECK_INT(app.frames(), 3);
    app.run(1);
    CHECK_INT(app.frames(), 4);
    CHECK_INT(app.held(), 0);

    // A paused game stays paused.
    app.key(SDL_SCANCODE_SPACE);
    app.key(SDL_SCANCODE_O, SDL_KMOD_LCTRL);
    app.run(3);
    CHECK(app.shell->paused());
    CHECK_INT(app.frames(), 4);
}

// A dialog of the editors opens while they are drawn, and is closed before the next update.
void test_dialog_between_updates() {
    App app;
    app.shell->open_cartridge(write_cart(app.directory.path() / "counter.fes", counter_cart(false)));
    app.run(10);
    app.key_event(SDL_SCANCODE_X, SDL_KMOD_NONE, true);
    app.run(2);
    CHECK(app.held() != 0);
    const std::uint64_t frames = app.frames();
    ++app.dialogs_shown;
    app.shell->update(5'000'000'000);
    CHECK_INT(app.frames(), frames); // That time belonged to the dialog.
    app.run(1);
    CHECK_INT(app.frames(), frames + 1U);
    CHECK_INT(app.held(), 0); // The dialog has swallowed the release of the key.
    app.run(5);
    CHECK_INT(app.frames(), frames + 6U); // It is noticed only once.
}

// What was asked for just before a dialog has opened waits until it is closed.
void test_commands_wait_for_dialog() {
    App app;
    app.shell->open_cartridge(write_cart(app.directory.path() / "counter.fes", counter_cart(false)));
    app.run(10);
    const std::uint64_t frames = app.frames();
    app.dialog_stays_open = true;
    app.key(SDL_SCANCODE_F10);
    app.key(SDL_SCANCODE_O, SDL_KMOD_LCTRL);
    CHECK(app.dialog_is_open);
    app.run(5);
    CHECK_INT(app.frames(), frames);
    CHECK(!app.shell->paused());
    app.dialog_is_open = false;
    app.run(3);
    CHECK_INT(app.frames(), frames + 1U); // One step, once.
    CHECK(app.shell->paused());

    // The same for a dialog of the editors, and a command that starts the cartridge again.
    app.key(SDL_SCANCODE_R, SDL_KMOD_LCTRL);
    ++app.dialogs_shown;
    app.dialog_is_open = true;
    app.run(5);
    CHECK_INT(app.frames(), frames + 1U);
    app.dialog_is_open = false;
    app.run(1);
    CHECK_INT(app.frames(), 0);

    // Files that wait must not disappear, and neither must the one to reload.
    const std::string old = app.shell->session().path();
    const std::string other = write_cart(app.directory.path() / "other.fes", backdrop_cart());
    CHECK(app.shell->needs_file(old) && !app.shell->needs_file(other));
    app.dialog_is_open = true;
    app.shell->open_cartridge(other);
    app.run(2);
    CHECK(app.shell->needs_file(old) && app.shell->needs_file(other));
    app.dialog_is_open = false;
    app.run(1);
    CHECK(!app.shell->needs_file(old) && app.shell->needs_file(other));

    // Quitting does not wait.
    app.dialog_is_open = true;
    app.shell->request_quit();
    app.run(1);
    CHECK(app.shell->should_quit());
}

// Only the failure can be tested without a user: SDL refuses the filter before it shows anything.
void test_failed_file_dialog_is_closed() {
    App app;
    SdlFileDialogs dialogs(app.window.get());
    CHECK(!dialogs.is_open());
    for (const bool save : {false, true}) {
        dialogs.show({
            .save = save,
            .filters = {{"Invalid", "not/an/extension"}},
            .default_path = {},
            .done = [](const std::string&) { CHECK(false); },
        });
        CHECK(!dialogs.is_open());
    }
    CHECK_INT(dialogs.shown(), 2);
    dialogs.poll();
}

// An exception, here in the storage, neither ends the program nor loses save data.
void test_out_of_memory() {
    MemoryStorage storage;
    App app(&storage);
    app.shell->open_cartridge(
        write_cart(app.directory.path() / "counter.fes", counter_cart(true))
    );
    app.run(5);
    storage.out_of_memory = true;
    app.key(SDL_SCANCODE_F5);
    app.key(SDL_SCANCODE_F7);
    app.run(5);
    SDL_Delay(1100); // Commits and settings are due.
    app.shell->settings().volume = 34;
    app.run(2);
    app.shell->request_quit();
    app.run(1);
    CHECK(!app.shell->should_quit());
    const int counter = peek(app.console(), COUNTER_ADDRESS);
    CHECK(counter >= 10);

    // The program ends without a decision, as after an exception elsewhere.
    storage.out_of_memory = false;
    app.shell.reset();
    CHECK_INT(storage.saves.at("org.fes.counter").at(0), counter);
    CHECK(storage.configs.contains("settings.ini") && storage.configs.contains("imgui.ini"));
    app.start();
    CHECK_INT(app.shell->settings().volume, 34);
    app.run(1);
    storage.out_of_memory = true;
    app.shell.reset(); // Must not throw.
}

void test_unloadable_file() {
    App app;
    app.shell->open_cartridge("/does/not/exist.fes");
    app.run(3);
    CHECK(!app.shell->session().has_cartridge());
    CHECK(ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup));
}

void test_crash_and_prompt() {
    App app;
    app.shell->open_cartridge(write_cart(app.directory.path() / "crash.fes", crashing_cart(false)));
    app.run(10);
    CHECK(fes_is_faulted(app.console()));
    CHECK_INT(app.frames(), 2);
    app.shell->open_cartridge(write_cart(app.directory.path() / "big.fes", big_save_cart(70000)));
    app.run(10);
    CHECK_INT(app.prompts, 1);
    CHECK(app.frames() > 5U);
}

void test_dev_mode_badge() {
    const auto label = [](bool running, bool next) {
        const auto badge = dev_mode_badge(running, next);
        return badge ? std::string(badge->label) : std::string();
    };
    CHECK(label(false, false).empty());
    CHECK(label(true, true) == "DEV MODE");
    CHECK(label(false, true) == "DEV (next load)");
    CHECK(label(true, false) == "DEV (active; normal on reload)");

    // It is drawn in the menu bar only when there is something to say.
    App app;
    const std::string path = write_cart(app.directory.path() / "counter.fes", counter_cart(false));
    app.shell->open_cartridge(path);
    app.run(3);
    const auto menu_bar = [&app] {
        const Surface surface = app.screenshot();
        std::vector<std::uint32_t> pixels;
        for (int y = 0; y < static_cast<int>(ImGui::GetFrameHeight()); ++y) {
            for (int x = 0; x < surface->w; ++x) {
                pixels.push_back(pixel(*surface, x, y));
            }
        }
        return pixels;
    };
    const auto normal = menu_bar();
    // The Developer Mode menu item cannot be reached from here, so the shell starts with it.
    app.shell.reset();
    app.start(true);
    app.run(3);
    CHECK(menu_bar() != normal); // For the next cartridge.
    app.shell->open_cartridge(path);
    app.run(3);
    CHECK(fes_is_dev_mode(app.console()));
    CHECK(menu_bar() != normal);
}

void play(const char* cartridge, const char* screenshots) {
    App app;
    const auto shoot = [&](const char* name) {
        if (screenshots != nullptr) {
            const std::string path = std::string(screenshots) + "/" + name + ".bmp";
            CHECK(SDL_SaveBMP(app.screenshot().get(), path.c_str()));
        }
    };
    app.run(2);
    shoot("empty");
    app.shell->open_cartridge(cartridge);
    app.run(30);
    REQUIRE(app.shell->session().has_cartridge());
    shoot("game");

    // Open each menu by clicking along the menu bar.
    for (int i = 0; i < 5; ++i) {
        const float x = 15.0F + 45.0F * static_cast<float>(i);
        app.click(x, 8.0F);
        shoot(("menu" + std::to_string(i)).c_str());
        app.click(600.0F, 500.0F);
    }

    Settings& settings = app.shell->settings();
    for (bool* show :
         {&settings.show_ppu, &settings.show_apu, &settings.show_system, &settings.show_log}) {
        *show = true;
        app.run(5);
    }
    // Each tab of the PPU window, whichever window is in front.
    for (const char* window : {kApuWindow, kSystemWindow, kPpuWindow}) {
        ImGui::SetWindowFocus(window);
        app.run(20);
        shoot(window);
    }
    for (int i = 0; i < 5; ++i) {
        app.click(660.0F + 75.0F * static_cast<float>(i), 50.0F);
        app.run(5);
        shoot(("ppu" + std::to_string(i)).c_str());
    }
    app.key(SDL_SCANCODE_RETURN);
    app.run(60);
    CHECK(!fes_is_faulted(app.console()));
    CHECK(app.frames() > 100U);
    shoot("later");
    ImGui::SetWindowFocus(kApuWindow); // Now with sound, if the cartridge makes any.
    app.run(5);
    shoot("sound");
}

} // namespace

int main(int argc, char* argv[]) {
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    REQUIRE(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO));
    if (argc > 1) {
        play(argv[1], argc > 2 ? argv[2] : nullptr);
    } else {
        RUN(test_play);
        RUN(test_dev_mode_badge);
        RUN(test_hotkeys);
        RUN(test_reload_hotkey);
        RUN(test_auto_reload);
        RUN(test_quit_stores_everything);
        RUN(test_store_everything_and_go_on);
        RUN(test_quit_with_unsaved_data);
        RUN(test_command_queue);
        RUN(test_paused_commit);
        RUN(test_paused_state_picture);
        RUN(test_keys_after_prompt);
        RUN(test_native_dialog_pauses);
        RUN(test_dialog_between_updates);
        RUN(test_commands_wait_for_dialog);
        RUN(test_failed_file_dialog_is_closed);
        RUN(test_out_of_memory);
        RUN(test_unloadable_file);
        RUN(test_crash_and_prompt);
    }
    SDL_Quit();
    return test_finish();
}
