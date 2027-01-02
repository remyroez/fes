#include "app_shell.hpp"

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_time.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_version.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>
#include <imgui_internal.h> // DockBuilder, and what has the focus

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string_view>
#include <utility>

namespace fes::host {

namespace {

constexpr const char* kScreenWindow = "Screen";
constexpr const char* kControlsWindow = "Controls";
constexpr const char* kErrorPopup = "Error";
constexpr const char* kSaveLossPopup = "Save data not stored";
constexpr int kQuickSlot = 0;
constexpr std::uint64_t kNoticeNs = 2'500'000'000;
constexpr std::uint64_t kSettingsIntervalNs = 1'000'000'000;

// Sharp pixels even when they do not all have the same size.
SDL_ScaleMode uneven_scale_mode() {
#if SDL_VERSION_ATLEAST(3, 4, 0)
    if (SDL_GetVersion() >= SDL_VERSIONNUM(3, 4, 0)) {
        return SDL_SCALEMODE_PIXELART;
    }
#endif
    return SDL_SCALEMODE_NEAREST;
}

std::string format_time(std::int64_t time) {
    SDL_DateTime date{};
    if (!SDL_TimeToDateTime(time, &date, true)) {
        return "?";
    }
    std::array<char, 80> buffer{};
    (void)std::snprintf(
        buffer.data(), buffer.size(), "%04d-%02d-%02d %02d:%02d:%02d", date.year, date.month,
        date.day, date.hour, date.minute, date.second
    );
    return buffer.data();
}

void draw_centered_text(
    ImDrawList* draw_list,
    ImVec2 center,
    ImU32 color,
    const std::string& text,
    float wrap_width
) {
    const ImVec2 size =
        ImGui::CalcTextSize(text.data(), text.data() + text.size(), false, wrap_width);
    const ImVec2 min(center.x - size.x / 2.0F, center.y - size.y / 2.0F);
    const float padding = ImGui::GetFontSize() * 0.5F;
    draw_list->AddRectFilled(
        ImVec2(min.x - padding, min.y - padding),
        ImVec2(min.x + size.x + padding, min.y + size.y + padding), IM_COL32(0, 0, 0, 200), padding
    );
    draw_list->AddText(
        ImGui::GetFont(), ImGui::GetFontSize(), min, color, text.data(), text.data() + text.size(),
        wrap_width
    );
}

void wrapped_text(const std::string& text) {
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 32.0F);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::PopTextWrapPos();
}

} // namespace

std::optional<DevModeBadge> dev_mode_badge(bool running, bool next) {
    if (running && next) {
        return DevModeBadge{
            "DEV MODE",
            "The cartridge runs in developer mode, and so will the next one that is loaded."
        };
    }
    if (running) {
        return DevModeBadge{
            "DEV (active; normal on reload)",
            "The cartridge still runs in developer mode.\n"
            "The next one that is loaded, or this one after File > Reload, will not."
        };
    }
    if (next) {
        return DevModeBadge{
            "DEV (next load)",
            "Developer mode is on for the next cartridge that is loaded.\n"
            "Open only cartridges you trust."
        };
    }
    return std::nullopt;
}

/* ---- Life cycle ---- */

AppShell::ImGuiContextOwner::ImGuiContextOwner(
    SDL_Window* window,
    SDL_Renderer* renderer,
    const std::string& layout
) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    // No keyboard or gamepad navigation: these inputs belong to the game.
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    // ImGui would truncate the file in place, and follow links. store_settings() writes it instead.
    io.IniFilename = nullptr;
    ImGui::LoadIniSettingsFromMemory(layout.data(), layout.size());
    ImGui::StyleColorsDark();
    const float scale = SDL_GetDisplayContentScale(SDL_GetDisplayForWindow(window));
    if (scale > 0.0F) {
        ImGui::GetStyle().ScaleAllSizes(scale);
        ImGui::GetStyle().FontScaleDpi = scale;
    }
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual, nullptr, 0);
    ImGui_ImplSDLRenderer3_Init(renderer);
}

AppShell::ImGuiContextOwner::~ImGuiContextOwner() {
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
}

AppShell::AppShell(
    SDL_Window* window,
    SDL_Renderer* renderer,
    Storage& storage,
    Platform platform,
    bool dev_mode
)
    : window_(window),
      renderer_(renderer),
      storage_(storage),
      platform_(std::move(platform)),
      settings_file_(storage, "settings.ini"),
      layout_file_(storage, "imgui.ini"),
      settings_(Settings::parse(settings_file_.load())),
      layout_(layout_file_.load()),
      imgui_(window, renderer, layout_),
      session_(
          storage,
          [this](const SaveResizeRequest& request) {
              prompt_shown_ = true;
              return platform_.confirm_save_resize && platform_.confirm_save_resize(request);
          },
          dev_mode
      ),
      screen_(renderer, FES_SCREEN_WIDTH, FES_SCREEN_HEIGHT),
      screen_rgba_(kScreenRgbaBytes),
      debug_ui_(renderer) {
    input_.bindings = settings_.bindings;
    refresh_picture();
    update_window_title();
}

AppShell::~AppShell() {
    store_everything();
}

void AppShell::store_everything() {
    try {
        if (!should_quit_) {
            if (const SessionResult stored = session_.store_save_data(); !stored.ok()) {
                SDL_Log("Save data is not stored: %s", stored.message.c_str());
            }
        }
        settings_file_.store_now(settings_text());
        // Before the first frame, ImGui does not know its windows yet.
        if (ImGui::GetFrameCount() > 0) {
            update_layout();
            layout_file_.store_now(layout_);
        }
    } catch (const std::exception& error) {
        SDL_Log("Cannot store everything: %s", error.what());
    }
}

void AppShell::open_audio() {
    audio_.open();
}

std::string AppShell::settings_text() {
    settings_.bindings = input_.bindings;
    return settings_.serialize();
}

void AppShell::store_settings(std::uint64_t now_ns) {
    settings_file_.store(settings_text(), now_ns);
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantSaveIniSettings) {
        io.WantSaveIniSettings = false;
        update_layout();
    }
    layout_file_.store(layout_, now_ns); // Also tries again after a failure.
}

void AppShell::update_layout() {
    std::size_t size = 0;
    const char* layout = ImGui::SaveIniSettingsToMemory(&size);
    layout_.assign(layout, size);
}

/* ---- Commands ---- */

void AppShell::push(Command::Kind kind, int slot) {
    commands_.push_back({.kind = kind, .path = {}, .slot = slot});
}

void AppShell::open_cartridge(std::string path) {
    commands_.push_back({.kind = Command::Kind::load, .path = std::move(path)});
}

void AppShell::reload_cartridge() {
    if (session_.can_reload()) {
        push(Command::Kind::reload);
    }
}

bool AppShell::can_auto_reload() const {
    // native_dialog_open_ is only as fresh as the last update().
    if (should_quit_ || !commands_.empty() || blocked_command_ || native_dialog_open_ ||
        (platform_.is_native_dialog_open && platform_.is_native_dialog_open()) ||
        (!error_.empty() && !error_is_from_load_)) {
        return false;
    }
    const ImGuiWindow* modal = ImGui::GetTopMostPopupModal();
    return session_.can_reload() &&
           (modal == nullptr ||
            (error_is_from_load_ && std::string_view(modal->Name) == kErrorPopup));
}

bool AppShell::needs_file(const std::string& path) const {
    const auto loads = [&path](const Command& command) {
        return command.kind == Command::Kind::load && command.path == path;
    };
    return session_.path() == path || std::ranges::any_of(commands_, loads) ||
           (blocked_command_ && loads(*blocked_command_));
}

void AppShell::request_quit() {
    push(Command::Kind::quit);
}

void AppShell::execute_commands() {
    const auto quits = [](const Command& command) { return command.kind == Command::Kind::quit; };
    if (native_dialog_open_ && std::ranges::none_of(commands_, quits)) {
        return; // The user may still quit, and expects what was asked for before to be done.
    }
    for (Command& command : std::exchange(commands_, {})) {
        execute(std::move(command));
        // What the user asked for next was meant to follow the success of this one.
        if (should_quit_ || blocked_command_) {
            break;
        }
    }
}

void AppShell::execute(Command command) {
    blocked_command_.reset(); // A new command, such as a dropped file, replaces it.
    SessionResult result;
    try {
        result = perform(command);
    } catch (const std::exception& error) {
        result = {SessionResult::Status::failed, error.what()};
    }
    recover_from_prompt();
    finish(command, std::move(result));
}

SessionResult AppShell::perform(Command& command) {
    switch (command.kind) {
    case Command::Kind::load:
        return session_.load(command.path, command.unsaved);
    case Command::Kind::reload:
        return session_.reload(command.unsaved);
    case Command::Kind::eject:
        return session_.eject(command.unsaved);
    case Command::Kind::reset:
        return session_.reset();
    case Command::Kind::step:
        set_paused(true);
        if (session_.has_cartridge()) {
            (void)run_frame(false);
        }
        return {};
    case Command::Kind::save_state:
        return session_.save_state(command.slot);
    case Command::Kind::load_state:
        return session_.load_state(command.slot);
    case Command::Kind::quit:
        if (platform_.extension != nullptr && !command.extension_agreed &&
            !platform_.extension->may_quit()) {
            return {SessionResult::Status::failed, {}};
        }
        command.extension_agreed = true; // Even if the save data now raises another question.
        if (command.unsaved == UnsavedData::store) {
            SessionResult result = session_.store_save_data();
            if (!result.ok()) {
                result.status = SessionResult::Status::save_not_stored;
            }
            return result;
        }
        return {};
    }
    return {};
}

void AppShell::finish(const Command& command, SessionResult result) {
    if (result.status == SessionResult::Status::save_not_stored) {
        blocked_command_ = command;
        blocked_reason_ = std::move(result.message);
        return;
    }
    const std::string slot = std::to_string(command.slot);
    switch (command.kind) {
    case Command::Kind::load:
    case Command::Kind::reload:
        if (!result.ok()) {
            show_error("Cannot load the cartridge: " + result.message);
            error_is_from_load_ = true;
        } else {
            if (std::exchange(error_is_from_load_, false)) {
                error_.clear(); // It is about an older file.
            }
            notify("Loaded " + session_.title());
        }
        if (result.ok() || !session_.has_cartridge()) {
            crash_.clear();
            set_paused(false);
        }
        break;
    case Command::Kind::eject:
        crash_.clear();
        set_paused(false);
        break;
    case Command::Kind::reset:
        crash_ = result.message;
        notify(result.ok() ? "Reset" : "Reset failed");
        break;
    case Command::Kind::save_state:
        notify(result.ok() ? "Saved slot " + slot : "Cannot save slot " + slot + ": " + result.message);
        return; // The console has not changed.
    case Command::Kind::load_state:
        if (!result.ok()) {
            notify("Cannot load slot " + slot + ": " + result.message);
            return;
        }
        crash_.clear();
        notify("Loaded slot " + slot);
        break;
    case Command::Kind::quit:
        // Only without an error: quitting with one would lose save data.
        if (result.ok()) {
            should_quit_ = true;
        } else if (!result.message.empty()) { // Otherwise, the extension asks the user.
            show_error("Cannot quit: " + result.message);
        }
        break;
    case Command::Kind::step:
        return; // run_frame() has done the rest.
    }
    resynchronize();
    refresh_picture();
    update_window_title();
}

void AppShell::resynchronize() {
    clock_.reset();
    audio_.clear();
    discard_elapsed_ = true;
}

void AppShell::recover_from_prompt() {
    if (std::exchange(prompt_shown_, false)) {
        input_.release_keys();
        resynchronize();
    }
}

void AppShell::set_paused(bool paused) {
    if (paused != paused_) {
        paused_ = paused;
        resynchronize();
    }
}

void AppShell::show_error(std::string message) {
    SDL_Log("%s", message.c_str());
    error_ = std::move(message);
    error_is_from_load_ = false;
}

void AppShell::notify(std::string message) {
    notice_ = std::move(message);
    notice_until_ns_ = SDL_GetTicksNS() + kNoticeNs;
}

void AppShell::show_open_dialog() {
    platform_.show_open_dialog();
    // Even if it is closed again before the next update(), that has something to recover from.
    native_dialog_open_ = true;
}

void AppShell::watch_native_dialogs() {
    const bool open = platform_.is_native_dialog_open && platform_.is_native_dialog_open();
    const std::uint64_t shown =
        platform_.native_dialogs_shown ? platform_.native_dialogs_shown() : native_dialogs_seen_;
    const bool missed = std::exchange(native_dialogs_seen_, shown) != shown;
    if (open || missed || native_dialog_open_) {
        // While it is open, too: nothing may pile up, and keys may be pressed or released elsewhere.
        prompt_shown_ = true;
        recover_from_prompt();
    }
    native_dialog_open_ = open;
}

/* ---- Running ---- */

void AppShell::update(std::uint64_t elapsed_ns) {
    watch_native_dialogs();
    const bool discard = std::exchange(discard_elapsed_, false);
    execute_commands();
    if (should_quit_) {
        return; // Everything is stored. Running on would change it again.
    }
    if (discard || discard_elapsed_) {
        elapsed_ns = 0;
    }

    if (platform_.extension != nullptr) {
        platform_.extension->update(elapsed_ns, settings_);
    }
    audio_.set_volume(settings_.volume, settings_.muted);
    const bool dialog_open =
        blocked_command_.has_value() || !error_.empty() || native_dialog_open_;
    if (session_.has_cartridge() && crash_.empty() && !paused_ && !dialog_open) {
        run_frames(elapsed_ns);
    } else {
        clock_.reset();
    }

    const std::uint64_t now = SDL_GetTicksNS();
    if (const SessionResult stored = session_.store_committed_save_data(now); !stored.ok()) {
        notify("Cannot store save data: " + stored.message);
    }
    if (now >= next_settings_check_ns_) {
        next_settings_check_ns_ = now + kSettingsIntervalNs;
        store_settings(now);
    }
}

void AppShell::run_frames(std::uint64_t elapsed_ns) {
    const int steps = clock_.advance(elapsed_ns);
    for (int i = 0; i < steps; ++i) {
        const bool running = run_frame(true);
        const bool interrupted = prompt_shown_;
        recover_from_prompt();
        if (!running || interrupted) {
            break;
        }
    }
}

bool AppShell::run_frame(bool with_sound) {
    const SessionResult result = session_.step(input_.poll(!capture_ && !keyboard_is_taken()));
    if (!result.ok()) {
        crash_ = result.message;
        audio_.clear();
        refresh_picture();
        return false;
    }
    if (with_sound) {
        std::size_t frames = 0;
        const std::int16_t* pcm = fes_get_audio_pcm(session_.console(), &frames);
        audio_.push(pcm, frames);
    }
    refresh_picture();
    return true;
}

void AppShell::refresh_picture() {
    // Not fes_convert_rgba8888(): a loaded state brings its own picture.
    std::size_t to = 0;
    for (const std::uint8_t index : session_.picture()) {
        const std::uint32_t rgb = fes_palette_rgb888[index % FES_PALETTE_SIZE];
        screen_rgba_[to++] = static_cast<std::uint8_t>(rgb >> 16U);
        screen_rgba_[to++] = static_cast<std::uint8_t>(rgb >> 8U);
        screen_rgba_[to++] = static_cast<std::uint8_t>(rgb);
        screen_rgba_[to++] = 0xFFU;
    }
    screen_.update(screen_rgba_);
}

void AppShell::recreate_textures() {
    screen_.reset();
    screen_.update(screen_rgba_);
    debug_ui_.reset_textures();
    if (platform_.extension != nullptr) {
        platform_.extension->reset_textures();
    }
    ImGui_ImplSDLRenderer3_DestroyDeviceObjects(); // The next frame creates the fonts again.
}

void AppShell::update_window_title() {
    const std::string title =
        session_.has_cartridge() ? session_.title() + " - FES" : std::string("FES");
    SDL_SetWindowTitle(window_, title.c_str());
}

/* ---- Events ---- */

void AppShell::handle_event(const SDL_Event& event) {
    const bool is_key = event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP;
    if (capture_ && event.type == SDL_EVENT_KEY_DOWN) {
        if (event.key.scancode != SDL_SCANCODE_ESCAPE) {
            const bool clear = event.key.scancode == SDL_SCANCODE_DELETE ||
                               event.key.scancode == SDL_SCANCODE_BACKSPACE;
            const auto [player, button, index] = *capture_;
            input_.bindings.assign(
                player, button, index, clear ? SDL_SCANCODE_UNKNOWN : event.key.scancode
            );
        }
        capture_.reset();
        return;
    }
    ImGui_ImplSDL3_ProcessEvent(&event);
    if (!is_key || event.type == SDL_EVENT_KEY_UP || !keyboard_is_taken()) {
        input_.handle_event(event);
    }
    switch (event.type) {
    case SDL_EVENT_QUIT:
        request_quit();
        break;
    case SDL_EVENT_RENDER_DEVICE_RESET:
    case SDL_EVENT_RENDER_TARGETS_RESET:
        recreate_textures();
        break;
    case SDL_EVENT_DROP_FILE:
        if (event.drop.data != nullptr &&
            (platform_.extension == nullptr || !platform_.extension->open_file(event.drop.data))) {
            open_cartridge(event.drop.data);
        }
        break;
    case SDL_EVENT_KEY_DOWN:
        handle_key(event.key);
        break;
    default:
        break;
    }
}

bool AppShell::shortcuts_are_blocked() const {
    // WantTextInput lags behind by a frame when a text field gets the focus.
    const ImGuiContext& imgui = *ImGui::GetCurrentContext();
    const bool typing = imgui.IO.WantTextInput ||
                        (imgui.ActiveId != 0U && imgui.ActiveId == imgui.InputTextState.ID);
    return typing || blocked_command_.has_value() || !error_.empty() || native_dialog_open_ ||
           ImGui::GetTopMostPopupModal() != nullptr;
}

bool AppShell::keyboard_is_taken() const {
    return shortcuts_are_blocked() ||
           (platform_.extension != nullptr && platform_.extension->wants_keyboard());
}

void AppShell::handle_key(const SDL_KeyboardEvent& key) {
    if (shortcuts_are_blocked()) {
        return;
    }
    const bool has_cartridge = session_.has_cartridge();
    const bool taken = keyboard_is_taken(); // Only Ctrl+O and Ctrl+R work everywhere.
    if (key.key == SDLK_F10 && has_cartridge && !taken) {
        push(Command::Kind::step); // Holding the key runs in slow motion.
        return;
    }
    if (key.repeat) {
        return;
    }
    if ((key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0) { // Command on macOS.
        if (key.key == SDLK_O && platform_.show_open_dialog) {
            show_open_dialog();
        } else if (key.key == SDLK_R && (key.mod & SDL_KMOD_SHIFT) != 0) {
            if (!taken) {
                reload_cartridge();
            }
        } else if (key.key == SDLK_R && has_cartridge) {
            push(Command::Kind::reset);
        }
        return;
    }
    if (!has_cartridge || taken || (key.mod & SDL_KMOD_ALT) != 0 || input_.bindings.uses(key.scancode)) {
        return; // Keys of the game win.
    }
    if (key.key == SDLK_F5) {
        push(Command::Kind::save_state, kQuickSlot);
    } else if (key.key == SDLK_F7) {
        push(Command::Kind::load_state, kQuickSlot);
    } else if (key.key == SDLK_SPACE || key.key == SDLK_P) {
        set_paused(!paused_);
    }
}

/* ---- Drawing ---- */

void AppShell::draw() {
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();

    draw_menu_bar();
    draw_dock_space();
    draw_screen();
    debug_ui_.draw(session_, settings_);
    draw_controls_window();
    if (platform_.extension != nullptr) {
        ShellRequests requests;
        platform_.extension->draw(session_, requests);
        if (!requests.open_cartridge.empty()) {
            open_cartridge(std::move(requests.open_cartridge));
        }
        if (requests.quit) {
            commands_.push_back(
                {.kind = Command::Kind::quit, .path = {}, .extension_agreed = true}
            );
        }
    }
    draw_dialogs();

    ImGui::Render();
    // Vertices are in points, which are several pixels on high-density displays.
    const ImVec2 density = ImGui::GetIO().DisplayFramebufferScale;
    SDL_SetRenderScale(renderer_, density.x, density.y);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, SDL_ALPHA_OPAQUE);
    SDL_RenderClear(renderer_);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer_);
    SDL_SetRenderScale(renderer_, 1.0F, 1.0F);
}

void AppShell::draw_menu_bar() {
    if (!ImGui::BeginMainMenuBar()) {
        return;
    }
    const auto menu = [](const char* name, auto&& contents) {
        if (ImGui::BeginMenu(name)) {
            contents();
            ImGui::EndMenu();
        }
    };
    menu("File", [this] { draw_file_menu(); });
    menu("Emulation", [this] { draw_emulation_menu(); });
    menu("View", [this] { draw_view_menu(); });
    menu("Audio", [this] { draw_audio_menu(); });
    menu("Debug", [this] { draw_debug_menu(); });
    if (platform_.extension != nullptr) {
        platform_.extension->draw_menus();
    }
    draw_dev_mode_badge();
    if (!crash_.empty()) {
        ImGui::TextColored(ImVec4(1.0F, 0.4F, 0.4F, 1.0F), "Crashed");
    } else if (paused_) {
        ImGui::TextDisabled("Paused");
    }
    ImGui::EndMainMenuBar();
}

void AppShell::draw_dev_mode_badge() {
    // Without a cartridge, fes_is_dev_mode() reports the setting for the next one.
    const bool running = session_.has_cartridge() && fes_is_dev_mode(session_.console());
    if (const auto badge = dev_mode_badge(running, session_.dev_mode_setting())) {
        ImGui::TextColored(ImVec4(1.0F, 0.75F, 0.2F, 1.0F), "%s", badge->label);
        ImGui::SetItemTooltip("%s", badge->tooltip);
    }
}

void AppShell::draw_file_menu() {
    const bool has_cartridge = session_.has_cartridge();
    if (ImGui::MenuItem("Open Cartridge...", "Ctrl+O", false, bool{platform_.show_open_dialog})) {
        show_open_dialog();
    }
    if (!platform_.demos.empty() && ImGui::BeginMenu("Built-in Demos")) {
        for (const BuiltInDemo& demo : platform_.demos) {
            if (ImGui::MenuItem(demo.title.c_str())) {
                open_cartridge(demo.path);
            }
        }
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Reload", "Ctrl+Shift+R", false, session_.can_reload())) {
        reload_cartridge();
    }
    if (ImGui::MenuItem("Eject", nullptr, false, has_cartridge)) {
        push(Command::Kind::eject);
    }
    if (platform_.can_quit) {
        ImGui::Separator();
        if (ImGui::MenuItem("Quit")) {
            request_quit();
        }
    }
}

void AppShell::draw_emulation_menu() {
    const bool has_cartridge = session_.has_cartridge();
    if (ImGui::MenuItem("Pause", "Space", paused_, has_cartridge)) {
        set_paused(!paused_);
    }
    if (ImGui::MenuItem("Step Frame", "F10", false, has_cartridge)) {
        push(Command::Kind::step);
    }
    if (ImGui::MenuItem("Reset", "Ctrl+R", false, has_cartridge)) {
        push(Command::Kind::reset);
    }
    ImGui::Separator();
    draw_state_menu("Save State", Command::Kind::save_state);
    draw_state_menu("Load State", Command::Kind::load_state);
    if (ImGui::MenuItem("Quick Save (Slot 0)", "F5", false, has_cartridge)) {
        push(Command::Kind::save_state, kQuickSlot);
    }
    if (ImGui::MenuItem("Quick Load (Slot 0)", "F7", false, has_cartridge)) {
        push(Command::Kind::load_state, kQuickSlot);
    }
    ImGui::Separator();
    ImGui::MenuItem("Controls...", nullptr, &show_controls_);
    if (ImGui::MenuItem("Developer Mode", nullptr, session_.dev_mode_setting())) {
        session_.set_dev_mode(!session_.dev_mode_setting());
        if (has_cartridge) {
            notify("Developer mode changes when a cartridge is loaded: use File > Reload");
        }
    }
    ImGui::SetItemTooltip(
        "Raises the limits for memory, CHR banks, and save data,\n"
        "and grants save data without asking. Only for cartridges you trust."
    );
}

void AppShell::draw_state_menu(const char* label, Command::Kind kind) {
    const fes_cart_info_t* cart = session_.cartridge();
    if (!ImGui::BeginMenu(label, cart != nullptr)) {
        return;
    }
    for (int slot = 0; cart != nullptr && slot < kStateSlotCount; ++slot) {
        const std::optional<std::int64_t> time = storage_.state_time(cart->key, slot);
        const std::string text =
            "Slot " + std::to_string(slot) + "  " + (time ? format_time(*time) : "(empty)");
        const bool usable = kind == Command::Kind::save_state || time.has_value();
        if (ImGui::MenuItem(text.c_str(), nullptr, false, usable)) {
            push(kind, slot);
        }
    }
    ImGui::EndMenu();
}

void AppShell::draw_view_menu() {
    DisplayOptions& display = settings_.display;
    if (ImGui::MenuItem("Square Pixels (1:1)", nullptr, display.aspect == PixelAspect::square)) {
        display.aspect = PixelAspect::square;
    }
    if (ImGui::MenuItem("NTSC Pixels (8:7, about 4:3)", nullptr, display.aspect == PixelAspect::ntsc)) {
        display.aspect = PixelAspect::ntsc;
    }
    ImGui::Separator();
    ImGui::MenuItem("Crop Overscan (256x224)", nullptr, &display.crop_overscan);
    ImGui::MenuItem("Integer Scale", nullptr, &display.integer_scale);
    ImGui::Separator();
    if (ImGui::MenuItem("Reset Window Layout")) {
        reset_layout_ = true;
    }
}

void AppShell::draw_audio_menu() {
    ImGui::MenuItem("Mute", nullptr, &settings_.muted);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0F);
    ImGui::SliderInt("Volume", &settings_.volume, 0, 100, "%d%%", ImGuiSliderFlags_AlwaysClamp);
    if (!audio_.is_open()) {
        ImGui::TextDisabled("No audio device");
    }
}

void AppShell::draw_debug_menu() {
    ImGui::MenuItem(kPpuWindow, nullptr, &settings_.show_ppu);
    ImGui::MenuItem(kApuWindow, nullptr, &settings_.show_apu);
    ImGui::MenuItem(kSystemWindow, nullptr, &settings_.show_system);
    ImGui::MenuItem(kLogWindow, nullptr, &settings_.show_log);
}

void AppShell::draw_dock_space() {
    const ImGuiID dock = ImGui::GetID("FesDockSpace");
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    // Without a layout from imgui.ini: the screen fills everything, and debugger windows open at the
    // side and below. Empty places take no room.
    if (std::exchange(reset_layout_, false) || ImGui::DockBuilderGetNode(dock) == nullptr) {
        ImGui::DockBuilderRemoveNode(dock);
        ImGui::DockBuilderAddNode(dock, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dock, viewport->WorkSize);
        ImGuiID center = dock;
        const ImGuiID side =
            ImGui::DockBuilderSplitNode(center, ImGuiDir_Right, 0.42F, nullptr, &center);
        const ImGuiID bottom =
            ImGui::DockBuilderSplitNode(center, ImGuiDir_Down, 0.25F, nullptr, &center);
        ImGui::DockBuilderDockWindow(kScreenWindow, center);
        if (platform_.extension != nullptr) {
            for (const char* window : platform_.extension->docked_windows()) {
                ImGui::DockBuilderDockWindow(window, center);
            }
        }
        for (const char* window : {kPpuWindow, kApuWindow, kSystemWindow}) {
            ImGui::DockBuilderDockWindow(window, side);
        }
        ImGui::DockBuilderDockWindow(kLogWindow, bottom);
        ImGui::DockBuilderFinish(dock);
    }
    ImGui::DockSpaceOverViewport(dock, viewport, ImGuiDockNodeFlags_AutoHideTabBar);
}

void AppShell::draw_screen() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0F, 0.0F));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32_BLACK);
    const bool visible = ImGui::Begin(
        kScreenWindow, nullptr,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
            ImGuiWindowFlags_NoCollapse
    );
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (visible) {
        const ImVec2 min = ImGui::GetCursorScreenPos();
        const ImVec2 area = ImGui::GetContentRegionAvail();
        const ImVec2 max(min.x + area.x, min.y + area.y);
        ImDrawList* draw_list = ImGui::GetWindowDrawList();
        if (session_.has_cartridge()) {
            // The layout is exact in physical pixels, of which a point has two on Retina displays.
            const ImVec2 density = ImGui::GetIO().DisplayFramebufferScale;
            const DisplayLayout layout = compute_display_layout(
                static_cast<int>(area.x * density.x), static_cast<int>(area.y * density.y),
                settings_.display
            );
            const auto to_points = [&](int x, int y) {
                return ImVec2(
                    (std::round(min.x * density.x) + static_cast<float>(x)) / density.x,
                    (std::round(min.y * density.y) + static_cast<float>(y)) / density.y
                );
            };
            const PixelRect& to = layout.target;
            const auto line = [](int y) {
                return static_cast<float>(y) / static_cast<float>(FES_SCREEN_HEIGHT);
            };
            screen_.set_scale_mode(
                layout.pixel_perfect ? SDL_SCALEMODE_NEAREST : uneven_scale_mode()
            );
            if (screen_.valid()) {
                const ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
                draw_list->AddCallback(platform.DrawCallback_SetSamplerFromTex);
                draw_list->AddImage(
                    screen_.ref(), to_points(to.x, to.y),
                    to_points(to.x + to.width, to.y + to.height),
                    ImVec2(0.0F, line(layout.source.y)),
                    ImVec2(1.0F, line(layout.source.y + layout.source.height))
                );
                draw_list->AddCallback(platform.DrawCallback_SetSamplerLinear);
            }
        }
        draw_screen_text(min, max);
    }
    ImGui::End();
}

void AppShell::draw_screen_text(ImVec2 min, ImVec2 max) const {
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    const ImVec2 center((min.x + max.x) / 2.0F, (min.y + max.y) / 2.0F);
    const float line = ImGui::GetTextLineHeightWithSpacing();
    const float wrap_width = std::max((max.x - min.x) * 0.9F, line);
    if (!crash_.empty()) {
        draw_centered_text(
            draw_list, center, IM_COL32(255, 128, 128, 255),
            "The cartridge has crashed:\n" + crash_ + "\n\nReset it, or load a state.", wrap_width
        );
    } else if (!session_.has_cartridge()) {
        draw_centered_text(
            draw_list, center, IM_COL32(200, 200, 200, 255),
            "Drop a cartridge here (.wasm, .fes, .fes.png),\nor use File > Open Cartridge.",
            wrap_width
        );
    }
    if (SDL_GetTicksNS() < notice_until_ns_) {
        draw_centered_text(
            draw_list, ImVec2(center.x, max.y - 2.0F * line), IM_COL32_WHITE, notice_, wrap_width
        );
    }
}

void AppShell::draw_controls_window() {
    if (!show_controls_) {
        capture_.reset();
        return;
    }
    if (ImGui::Begin(kControlsWindow, &show_controls_, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Click a key to change it. Delete removes it, Escape cancels.");
        for (std::size_t player = 0; player < kPlayerCount; ++player) {
            ImGui::PushID(static_cast<int>(player));
            ImGui::SeparatorText(player == 0U ? "Player 1" : "Player 2");
            const char* gamepad = input_.gamepad_name(player);
            ImGui::Text("Gamepad: %s", gamepad == nullptr ? "not connected" : gamepad);
            const float key_width = ImGui::GetFontSize() * 9.0F;
            for (std::size_t button = 0; button < kButtonCount; ++button) {
                ImGui::PushID(static_cast<int>(button));
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(kButtonNames[button]);
                for (std::size_t index = 0; index < kKeysPerButton; ++index) {
                    ImGui::PushID(static_cast<int>(index));
                    ImGui::SameLine(
                        ImGui::GetFontSize() * 5.0F + static_cast<float>(index) * key_width * 1.05F
                    );
                    const SDL_Scancode key = input_.bindings.keys[player][button][index];
                    const bool capturing = capture_ && capture_->player == player &&
                                           capture_->button == button && capture_->index == index;
                    const char* name = capturing                      ? "Press a key..."
                                       : key == SDL_SCANCODE_UNKNOWN ? "-"
                                                                     : SDL_GetScancodeName(key);
                    // "###" keeps the button's identity while its text changes.
                    if (ImGui::Button(
                            (std::string(name) + "###key").c_str(), ImVec2(key_width, 0.0F)
                        )) {
                        capture_ = KeyCapture{player, button, index};
                    }
                    ImGui::PopID();
                }
                ImGui::PopID();
            }
            ImGui::PopID();
        }
        ImGui::Separator();
        if (ImGui::Button("Restore Defaults")) {
            input_.bindings = KeyBindings::defaults();
            capture_.reset();
        }
    }
    ImGui::End();
}

void AppShell::draw_dialogs() {
    const ImVec2 center = ImGui::GetMainViewport()->GetCenter();

    if (!error_.empty() && !ImGui::IsPopupOpen(kErrorPopup)) {
        ImGui::OpenPopup(kErrorPopup);
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5F, 0.5F));
    if (ImGui::BeginPopupModal(kErrorPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        wrapped_text(error_);
        if (ImGui::Button("OK") || error_.empty()) {
            error_.clear();
            error_is_from_load_ = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (blocked_command_ && error_.empty() && !ImGui::IsPopupOpen(kSaveLossPopup)) {
        ImGui::OpenPopup(kSaveLossPopup);
    }
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5F, 0.5F));
    if (ImGui::BeginPopupModal(kSaveLossPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        wrapped_text(
            "The save data of " + session_.title() + " cannot be stored:\n" + blocked_reason_
        );
        const auto decide = [this](std::optional<UnsavedData> decision) {
            if (decision && blocked_command_) {
                blocked_command_->unsaved = *decision;
                commands_.push_back(*std::move(blocked_command_));
            }
            blocked_command_.reset();
            ImGui::CloseCurrentPopup();
        };
        if (ImGui::Button("Try Again")) {
            decide(UnsavedData::store);
        }
        ImGui::SameLine();
        if (ImGui::Button("Lose Save Data")) {
            decide(UnsavedData::discard);
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel") || !blocked_command_) {
            decide(std::nullopt);
        }
        ImGui::EndPopup();
    }
}

} // namespace fes::host
