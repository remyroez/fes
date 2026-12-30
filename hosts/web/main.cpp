// The FES player for browsers: a canvas, Web Audio, and IndexedDB around hosts/common. It has no
// editors.

#include "app_shell.hpp"
#include "file_io.hpp"
#include "idb_storage.hpp"
#include "page.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#include <fes/console.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace {

using fes::host::AppShell;
using fes::host::BuiltInDemo;
using fes::host::Bytes;
using fes::host::IdbStorage;
using fes::host::SaveResizeRequest;

constexpr const char* kDemoDirectory = "/demos"; // Embedded by CMakeLists.txt.
constexpr const char* kCopyDirectory = "/cartridges/"; // See page.h.

// A string from page.js, if there is one.
std::optional<std::string> take(char* text) {
    const std::unique_ptr<char, void (*)(void*)> owner(text, std::free);
    return text == nullptr ? std::nullopt : std::optional<std::string>(text);
}

std::vector<BuiltInDemo> find_demos() {
    constexpr std::uintmax_t kMaxBytes = std::uintmax_t{64} << 20U;
    std::vector<BuiltInDemo> demos;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(kDemoDirectory, error)) {
        const std::string path = fes::host::path_to_utf8(entry.path());
        Bytes image;
        fes_cart_info_t info{};
        if (fes::host::read_file(entry.path(), kMaxBytes, image).ok() &&
            fes_cart_inspect(image.data(), image.size(), &info) == FES_OK) {
            demos.push_back({info.title[0] != '\0' ? std::string(info.title) : path, path});
        }
    }
    std::ranges::sort(demos, {}, &BuiltInDemo::path);
    return demos;
}

/*
 * The cartridge is in the middle of fes_save_write() and waits for the answer, so only a dialog that
 * blocks the whole page will do. Not window.confirm(): Enter, which is Start in the game, would grant
 * the request. Whoever types a word means it; everything else refuses, as in the desktop version.
 */
bool confirm_save_resize(const SaveResizeRequest& request) {
    const std::string message =
        "\"" + request.cartridge + "\" wants to keep " +
        std::to_string((request.requested_bytes + 1023U) / 1024U) +
        " KiB of save data in this browser (now: " +
        std::to_string((request.current_bytes + 1023U) / 1024U) +
        " KiB).\n\nMost games need no more than 64 KiB. If you trust this cartridge, type \"allow\". "
        "Cancel, or anything else, refuses.";
    return fes_page_ask_to_type(message.c_str(), "allow");
}

SDL_Renderer* checked(SDL_Renderer* renderer) {
    if (renderer == nullptr) {
        throw std::runtime_error(std::string("cannot draw with WebGL: ") + SDL_GetError());
    }
    return renderer;
}

SDL_Window* checked(SDL_Window* window) {
    if (window == nullptr) {
        throw std::runtime_error(std::string("cannot use the canvas: ") + SDL_GetError());
    }
    return window;
}

// Lives until the page is closed: nothing is ever destroyed.
class App {
public:
    App()
        // shell.html gives the canvas its size, whatever is asked for here.
        : demos_(find_demos()),
          window_(checked(SDL_CreateWindow(
              "FES", 800, 750, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY
          ))),
          renderer_(checked(SDL_CreateRenderer(window_, nullptr))),
          shell_(
              window_, renderer_, storage_,
              {
                  .show_open_dialog = fes_picker_show,
                  .is_native_dialog_open = fes_picker_is_open,
                  .confirm_save_resize = confirm_save_resize,
                  .demos = demos_,
                  .can_quit = false,
              },
              false
          ),
          last_(SDL_GetTicksNS()) {
        SDL_SetRenderVSync(renderer_, 1);
        shell_.open_audio();
        SDL_AddEventWatch(on_event, this);
        emscripten_set_webglcontextlost_callback("#canvas", this, false, on_context_lost);
    }

    [[nodiscard]] const std::vector<BuiltInDemo>& demos() const { return demos_; }
    void show_error(std::string message) { shell_.show_error(std::move(message)); }

    void refresh() {
        while (const std::optional<std::string> path = take(fes_picker_take_path())) {
            if (path->starts_with(kCopyDirectory)) {
                copies_.push_back(*path);
            }
            shell_.open_cartridge(*path);
        }
        if (std::optional<std::string> error = take(fes_page_take_error())) {
            shell_.show_error(*std::move(error));
        }
        if (std::optional<std::string> notice = take(fes_page_take_notice())) {
            shell_.notify(*std::move(notice));
        }
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            // There is nothing to quit to, and only the page itself could be closed.
            if (event.type != SDL_EVENT_QUIT) {
                shell_.handle_event(event);
            }
        }
        const std::uint64_t now = SDL_GetTicksNS();
        shell_.update(now - last_);
        last_ = now;
        delete_unused_copies();
        shell_.draw();
        SDL_RenderPresent(renderer_);
    }

    // The end, except that the page still shows the reason, and page.js still stores what it has got.
    void stop(const char* reason) {
        emscripten_cancel_main_loop();
        shell_.store_everything();
        fes_page_fail(reason);
    }

private:
    void delete_unused_copies() {
        std::erase_if(copies_, [this](const std::string& copy) {
            if (shell_.needs_file(copy)) {
                return false;
            }
            const std::filesystem::path path = fes::host::path_from_utf8(copy);
            std::error_code error; // There is nothing to be done about it.
            std::filesystem::remove(path, error);
            std::filesystem::remove(path.parent_path(), error);
            return true;
        });
    }

    // Drawing is impossible from now on, and a game that nobody sees must not run on.
    static bool on_context_lost(int /*type*/, const void* /*reserved*/, void* user_data) {
        static_cast<App*>(user_data)->stop("The browser has taken the graphics device away.");
        return true;
    }

    // Called at once, unlike the events of SDL_PollEvent(). A page that is hidden gets no refresh()
    // any more, and may be closed without another word.
    static bool SDLCALL on_event(void* user_data, SDL_Event* event) {
        if (event->type == SDL_EVENT_WINDOW_HIDDEN || event->type == SDL_EVENT_TERMINATING) {
            static_cast<App*>(user_data)->shell_.store_everything();
        }
        return true;
    }

    std::vector<BuiltInDemo> demos_;
    std::vector<std::string> copies_; // The user's cartridges, in Emscripten's file system.
    IdbStorage storage_;
    SDL_Window* window_;
    SDL_Renderer* renderer_;
    AppShell shell_;
    std::uint64_t last_;
};

void refresh(void* app) {
    try {
        static_cast<App*>(app)->refresh();
    } catch (const std::exception& error) {
        static_cast<App*>(app)->stop(error.what());
    }
}

void start(const char* storage_error) {
    try {
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            throw std::runtime_error(std::string("cannot initialize SDL: ") + SDL_GetError());
        }
        // Playing without sound or gamepads is better than not at all.
        for (const SDL_InitFlags subsystem : {SDL_INIT_AUDIO, SDL_INIT_GAMEPAD}) {
            if (!SDL_InitSubSystem(subsystem)) {
                SDL_Log("Cannot initialize an SDL subsystem: %s", SDL_GetError());
            }
        }
        auto* app = new App();
        if (*storage_error != '\0') {
            app->show_error(
                std::string("This browser does not let FES store anything: ") + storage_error +
                "\n\nSave data and states will be lost when this page is closed."
            );
        }
        for (const BuiltInDemo& demo : app->demos()) {
            fes_page_add_demo(demo.title.c_str(), demo.path.c_str());
        }
        emscripten_set_main_loop_arg(refresh, app, 0, false);
        fes_page_ready();
    } catch (const std::exception& error) {
        fes_page_fail(error.what());
    }
}

} // namespace

int main(int /*argc*/, char* /*argv*/[]) {
    SDL_SetAppMetadata("FES", FES_HOST_VERSION, nullptr);
    fes_store_open(start);
    return 0; // The program goes on in start().
}
