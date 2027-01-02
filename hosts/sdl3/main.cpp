// The standalone FES player: a window, a sound device, native dialogs, and asset editors around
// hosts/common.

#include "app_shell.hpp"
#include "cart_watcher.hpp"
#include "cli.hpp"
#include "editors/editor_suite.hpp"
#include "file_dialogs.hpp"
#include "file_io.hpp"
#include "fs_storage.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <array>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

using fes::host::AppShell;
using fes::host::CartWatcher;
using fes::host::CliOptions;
using fes::host::EditorSuite;
using fes::host::FileDialogs;
using fes::host::FsStorage;
using fes::host::SaveResizeRequest;
using fes::host::SdlFileDialogs;

struct SdlDeleter {
    void operator()(SDL_Window* window) const { SDL_DestroyWindow(window); }
    void operator()(SDL_Renderer* renderer) const { SDL_DestroyRenderer(renderer); }
    void operator()(char* text) const { SDL_free(text); }
};

struct SdlLibrary {
    SdlLibrary() {
        SDL_SetAppMetadata("FES", FES_HOST_VERSION, nullptr);
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            throw std::runtime_error(std::string("cannot initialize SDL: ") + SDL_GetError());
        }
        // Playing without sound or gamepads is better than not at all.
        for (const SDL_InitFlags subsystem : {SDL_INIT_AUDIO, SDL_INIT_GAMEPAD}) {
            if (!SDL_InitSubSystem(subsystem)) {
                SDL_Log("Cannot initialize an SDL subsystem: %s", SDL_GetError());
            }
        }
    }
    SdlLibrary(const SdlLibrary&) = delete;
    SdlLibrary& operator=(const SdlLibrary&) = delete;
    ~SdlLibrary() { SDL_Quit(); }
};

/* ---- Dialogs ---- */

void show_open_dialog(FileDialogs& dialogs, AppShell& shell) {
    dialogs.show({
        .save = false,
        // "png" as well, because some systems only compare what follows the last period.
        .filters =
            {{"FES cartridges (.wasm, .fes, .fes.png)", "wasm;fes;fes.png;png"}, {"All files", "*"}},
        .default_path = {},
        .done = [&shell](std::string path) { shell.open_cartridge(std::move(path)); },
    });
}

/*
 * A native dialog rather than an ImGui one. The cartridge is in the middle of fes_save_write() and
 * waits for the answer, so an ImGui dialog would need a second, nested event and render loop here.
 */
bool confirm_save_resize(SDL_Window* window, const SaveResizeRequest& request) {
    enum Button : int { deny, allow };
    // A key pressed for the game must not grant anything: both Enter and Escape refuse.
    constexpr std::array<SDL_MessageBoxButtonData, 2> kButtons = {{
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, deny,
         "Don't Allow"},
        {0, allow, "Allow"},
    }};
    const std::string message =
        "\"" + request.cartridge + "\" wants to keep " +
        std::to_string((request.requested_bytes + 1023U) / 1024U) +
        " KiB of save data on this computer (now: " +
        std::to_string((request.current_bytes + 1023U) / 1024U) +
        " KiB).\n\nMost games need no more than 64 KiB. Allow it only if you trust this cartridge.";
    const SDL_MessageBoxData box = {
        .flags = SDL_MESSAGEBOX_WARNING | SDL_MESSAGEBOX_BUTTONS_LEFT_TO_RIGHT,
        .window = window,
        .title = "Allow more save data?",
        .message = message.c_str(),
        .numbuttons = static_cast<int>(kButtons.size()),
        .buttons = kButtons.data(),
        .colorScheme = nullptr,
    };
    int button = deny;
    if (!SDL_ShowMessageBox(&box, &button)) {
        SDL_Log("Refusing more save data, because the dialog failed: %s", SDL_GetError());
        return false;
    }
    return button == allow;
}

/* ---- Program ---- */

std::filesystem::path data_directory(const CliOptions& options) {
    if (options.data_dir) {
        return fes::host::path_from_utf8(*options.data_dir);
    }
    const std::unique_ptr<char, SdlDeleter> path(SDL_GetPrefPath("fes", "fes"));
    if (!path) {
        throw std::runtime_error(std::string("no application data directory: ") + SDL_GetError());
    }
    return fes::host::path_from_utf8(path.get());
}

void run(const CliOptions& options) {
    const SdlLibrary sdl;
    FsStorage storage(data_directory(options));

    const float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    const float window_scale = scale > 0.0F ? scale : 1.0F;
    const std::unique_ptr<SDL_Window, SdlDeleter> window(SDL_CreateWindow(
        "FES", static_cast<int>(800.0F * window_scale), static_cast<int>(750.0F * window_scale),
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY
    ));
    if (!window) {
        throw std::runtime_error(std::string("cannot create a window: ") + SDL_GetError());
    }
    const std::unique_ptr<SDL_Renderer, SdlDeleter> renderer(
        SDL_CreateRenderer(window.get(), nullptr)
    );
    if (!renderer) {
        throw std::runtime_error(std::string("cannot create a renderer: ") + SDL_GetError());
    }
    const bool vsync = SDL_SetRenderVSync(renderer.get(), 1);

    SdlFileDialogs dialogs(window.get());
    EditorSuite editors(renderer.get(), dialogs);
    AppShell shell(
        window.get(), renderer.get(), storage,
        {
            .show_open_dialog = [&] { show_open_dialog(dialogs, shell); },
            .is_native_dialog_open = [&] { return dialogs.is_open(); },
            .native_dialogs_shown = [&] { return dialogs.shown(); },
            .confirm_save_resize =
                [&](const SaveResizeRequest& request) {
                    return confirm_save_resize(window.get(), request);
                },
            .extension = &editors,
        },
        options.dev_mode
    );
    shell.open_audio();
    if (options.cartridge) {
        shell.open_cartridge(*options.cartridge);
    }

    std::optional<CartWatcher> watcher;
    if (options.watch) {
        watcher.emplace();
    }

    std::uint64_t last = SDL_GetTicksNS();
    while (!shell.should_quit()) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            shell.handle_event(event);
        }
        dialogs.poll();
        const std::uint64_t now = SDL_GetTicksNS();
        if (watcher) {
            const std::string& path = shell.session().path();
            if (watcher->update(
                    path, fes::host::file_snapshot(path), now, shell.can_auto_reload()
                )) {
                shell.reload_cartridge();
            }
        }
        shell.update(now - last);
        last = now;
        shell.draw();
        SDL_RenderPresent(renderer.get());

        // Presenting does not wait for the display without vsync or when nothing is visible.
        constexpr SDL_WindowFlags kInvisible =
            SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED;
        if (!vsync || (SDL_GetWindowFlags(window.get()) & kInvisible) != 0U) {
            SDL_Delay(4);
        }
    }
}

} // namespace

int main(int argc, char* argv[]) {
    const std::span<char* const> args(argv, static_cast<std::size_t>(argc));
    const CliOptions options =
        fes::host::parse_command_line(args.subspan(args.empty() ? 0U : 1U));
    if (!options.error.empty()) {
        (void)std::fprintf(stderr, "fes: %s\n\n%s", options.error.c_str(), fes::host::kUsage);
        return 2;
    }
    if (options.help) {
        (void)std::fputs(fes::host::kUsage, stdout);
        return 0;
    }
    try {
        run(options);
    } catch (const std::exception& error) {
        (void)std::fprintf(stderr, "fes: %s\n", error.what());
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "FES", error.what(), nullptr);
        return 1;
    }
    return 0;
}
