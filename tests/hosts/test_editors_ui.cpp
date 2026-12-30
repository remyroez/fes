/*
 * Uses the editors like a user, on SDL's dummy drivers with the software renderer.
 *
 *     fes_test_editors_ui [screenshot directory]
 */

#include "host_test.hpp"

#include "app_shell.hpp"
#include "editors/editor_suite.hpp"
#include "editors/packager.hpp"
#include "editors/user_files.hpp"
#include "file_dialogs.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_internal.h> // To press widgets by their names.

#include <memory>
#include <optional>

using namespace fes::host;
using fes::host::test::MemoryStorage;
using fes::host::test::TemporaryDirectory;
using fes::host::test::write_cart;

namespace {

constexpr std::uint64_t kFrameNs = 16'666'667;
const char* screenshot_directory = nullptr;

struct Destroy {
    void operator()(SDL_Window* window) const { SDL_DestroyWindow(window); }
    void operator()(SDL_Renderer* renderer) const { SDL_DestroyRenderer(renderer); }
    void operator()(SDL_Surface* surface) const { SDL_DestroySurface(surface); }
};
using Surface = std::unique_ptr<SDL_Surface, Destroy>;

// Keeps the requests, for the test to answer.
class FakeDialogs final : public FileDialogs {
public:
    std::optional<FileRequest> request;

    void show(FileRequest shown) override { request = std::move(shown); }
    void answer(const std::string& path) {
        REQUIRE(request.has_value());
        std::exchange(request, std::nullopt)->done(path);
    }
};

struct App {
    TemporaryDirectory directory;
    std::unique_ptr<SDL_Window, Destroy> window{SDL_CreateWindow("test", 1280, 900, 0)};
    std::unique_ptr<SDL_Renderer, Destroy> renderer{SDL_CreateRenderer(window.get(), "software")};
    MemoryStorage storage;
    FakeDialogs dialogs;
    std::optional<EditorSuite> editors;
    std::optional<AppShell> shell;

    App() {
        REQUIRE(window != nullptr && renderer != nullptr);
        editors.emplace(renderer.get(), dialogs);
        shell.emplace(
            window.get(), renderer.get(), storage,
            Platform{
                .show_open_dialog = {}, .confirm_save_resize = {}, .extension = &*editors
            },
            false
        );
        shell->open_audio();
        run(2);
    }

    [[nodiscard]] AssetWorkspace& workspace() { return editors->workspace(); }
    [[nodiscard]] std::string path(const char* name) const {
        return path_to_utf8(directory.path() / name);
    }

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

    // Lets time pass on a slow display, as drawing takes most of the time here.
    void wait(int frames) {
        for (int i = 0; i < frames; ++i) {
            shell->update(kFrameNs);
            if (i % 10 == 9) {
                shell->draw();
            }
        }
    }

    // Opens an editor and brings it to the front.
    void show(AssetKind kind, const char* window_name) {
        editors->show(kind);
        focus(window_name);
    }
    void focus(const char* window_name) {
        run(2);
        ImGui::SetWindowFocus(window_name);
        run(2);
    }

    // Presses a button, menu item, or checkbox of a window. `scopes` are the IDs around it.
    void press(const char* window_name, const char* label, std::initializer_list<const char*> scopes = {}) {
        const ImGuiWindow* found = ImGui::FindWindowByName(window_name);
        REQUIRE(found != nullptr);
        ImGuiID id = found->ID;
        for (const char* scope : scopes) {
            id = ImHashStr(scope, 0, id);
        }
        id = ImHashStr(label, 0, id);
        ImGui::ActivateItemByID(id);
        run(3);
    }
    // A widget in a row of the table that was drawn last. `scope` is the ID around it, or nullptr.
    void press_in_table(int row, const char* scope, const char* label) {
        ImGuiContext& context = *ImGui::GetCurrentContext();
        const ImGuiTable* table = nullptr;
        for (int i = 0; i < context.Tables.GetMapSize(); ++i) {
            const ImGuiTable* candidate = context.Tables.TryGetMapData(i);
            if (candidate != nullptr &&
                (table == nullptr || candidate->LastFrameActive > table->LastFrameActive)) {
                table = candidate;
            }
        }
        REQUIRE(table != nullptr);
        ImGuiID id = ImHashData(&row, sizeof(row), table->ID);
        if (scope != nullptr) {
            id = ImHashStr(scope, 0, id);
        }
        ImGui::ActivateItemByID(ImHashStr(label, 0, id));
        run(3);
    }
    void drop(const std::string& file) {
        SDL_Event event{};
        event.type = SDL_EVENT_DROP_FILE;
        event.drop.data = file.c_str();
        shell->handle_event(event);
        run(3);
    }
    // Types into the text field, whose text is selected then.
    void type(const char* window_name, const char* label, const char* text,
              std::initializer_list<const char*> scopes = {}) {
        press(window_name, label, scopes);
        ImGui::GetIO().AddInputCharactersUTF8(text);
        run(2);
    }
    // Of the menu bar of a window.
    void choose(const char* window_name, const char* menu, const char* item) {
        press(window_name, menu, {"##MenuBar"});
        press("###Menu_00", item);
    }

    void key(SDL_Scancode scancode, SDL_Keymod modifiers = SDL_KMOD_NONE) {
        for (const bool down : {true, false}) {
            SDL_Event event{};
            event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            event.key.windowID = SDL_GetWindowID(window.get());
            event.key.scancode = scancode;
            event.key.key = SDL_GetKeyFromScancode(scancode, SDL_KMOD_NONE, false);
            event.key.mod = modifiers;
            event.key.down = down;
            shell->handle_event(event);
            run(1);
        }
        run(1);
    }
    // Ctrl, or Command on macOS, where ImGui uses that.
    void shortcut(SDL_Scancode scancode) {
        key(scancode, ImGui::GetIO().ConfigMacOSXBehaviors ? SDL_KMOD_LGUI : SDL_KMOD_LCTRL);
    }

    void drag(ImVec2 from, ImVec2 to, ImGuiMouseButton button = ImGuiMouseButton_Left) {
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(from.x, from.y);
        run(2);
        io.AddMouseButtonEvent(button, true);
        run(2);
        io.AddMousePosEvent(to.x, to.y);
        run(2);
        io.AddMouseButtonEvent(button, false);
        run(2);
    }

    Surface screenshot() {
        shell->draw();
        const Surface surface(SDL_RenderReadPixels(renderer.get(), nullptr));
        REQUIRE(surface != nullptr);
        return Surface(SDL_ConvertSurface(surface.get(), SDL_PIXELFORMAT_RGBA32));
    }
    void save_screenshot(const char* name) {
        if (screenshot_directory != nullptr) {
            const std::string file = std::string(screenshot_directory) + "/" + name + ".bmp";
            CHECK(SDL_SaveBMP(screenshot().get(), file.c_str()));
        }
    }
    // As 0xRRGGBB.
    std::uint32_t pixel(ImVec2 at) {
        const Surface surface = screenshot();
        const auto* bytes = static_cast<const std::uint8_t*>(surface->pixels) +
                            static_cast<int>(at.y) * surface->pitch + static_cast<int>(at.x) * 4;
        return (std::uint32_t{bytes[0]} << 16U) | (std::uint32_t{bytes[1]} << 8U) | bytes[2];
    }
};

ImVec2 center(const GridCanvas& canvas, int column, int row) {
    const ImVec2 min = canvas.corner(column, row);
    const ImVec2 max = canvas.corner(column + 1, row + 1);
    return {(min.x + max.x) / 2.0F, (min.y + max.y) / 2.0F};
}

// Every window opens from the menus, together, and survives without anything to edit.
void test_menus() {
    App app;
    float x = ImGui::GetStyle().ItemSpacing.x;
    for (const char* menu : {"File", "Emulation", "View", "Audio", "Debug"}) {
        x += ImGui::CalcTextSize(menu).x + 2.0F * ImGui::GetStyle().ItemSpacing.x;
    }
    const auto open_menu = [&](float at) {
        app.drag(ImVec2(at, 8.0F), ImVec2(at, 8.0F));
        REQUIRE(ImGui::FindWindowByName("###Menu_00") != nullptr);
    };
    const char* const names[] = {
        kPaletteEditorWindow, kChrEditorWindow, kTilemapEditorWindow, kSfxEditorWindow,
        kBgmEditorWindow,
    };
    for (const char* name : names) {
        open_menu(x + 12.0F);
        app.press("###Menu_00", name);
        CHECK(ImGui::FindWindowByName(name) != nullptr && ImGui::FindWindowByName(name)->Active);
    }
    open_menu(x + 12.0F + ImGui::CalcTextSize("Editors").x + 2.0F * ImGui::GetStyle().ItemSpacing.x);
    app.press("###Menu_00", "Package .fes.png...");
    CHECK(ImGui::FindWindowByName(kPackagerWindow) != nullptr);
    for (const char* name : names) {
        app.focus(name);
        CHECK(app.editors->wants_keyboard());
    }
    app.focus("Screen");
    CHECK(!app.editors->wants_keyboard());
    CHECK(!app.workspace().is_dirty());
}

// A color, a tile that uses it, and a map that uses the tile: each change shows everywhere.
void test_drawing() {
    App app;
    AssetWorkspace& workspace = app.workspace();
    app.show(AssetKind::chr, kChrEditorWindow);
    const GridCanvas& canvas = app.editors->chr_editor().canvas();
    app.drag(center(canvas, 0, 0), center(canvas, 7, 0));
    TilePixels expected{};
    std::fill_n(expected.begin(), 8, std::uint8_t{1});
    CHECK(tile_pixels(workspace.chr.value(), 0) == expected);
    app.press(kChrEditorWindow, "Fill");
    app.drag(center(canvas, 3, 3), center(canvas, 3, 3));
    CHECK(tile_pixels(workspace.chr.value(), 0)[63] == 1);
    app.shortcut(SDL_SCANCODE_Z);
    CHECK(tile_pixels(workspace.chr.value(), 0) == expected);
    app.press(kChrEditorWindow, "Flip V");
    CHECK(tile_pixels(workspace.chr.value(), 0) == flipped_vertically(expected));
    app.shortcut(SDL_SCANCODE_Z);
    app.shortcut(SDL_SCANCODE_Z); // The whole line at once.
    CHECK(tile_pixels(workspace.chr.value(), 0) == TilePixels{});
    CHECK(!workspace.chr.can_undo() && !workspace.is_dirty());
    app.shortcut(SDL_SCANCODE_Y);
    CHECK(tile_pixels(workspace.chr.value(), 0) == expected);
    workspace.selection.color = 3;
    app.drag(center(canvas, 5, 0), center(canvas, 5, 0), ImGuiMouseButton_Right);
    CHECK_INT(workspace.selection.color, 1);

    // The map consists of tile 0.
    app.show(AssetKind::tilemap, kTilemapEditorWindow);
    const GridCanvas& map = app.editors->tilemap_editor().canvas();
    const ImVec2 corner = map.corner(9, 9);
    const ImVec2 probe(corner.x + 8.0F, corner.y + 1.0F); // The first line of a tile.
    app.press(kTilemapEditorWindow, "Tile grid");
    app.press(kTilemapEditorWindow, "Palette grid");
    CHECK_INT(app.pixel(probe), fes_palette_rgb888[workspace.palette.value().bg[0][0]]);
    app.show(AssetKind::palette, kPaletteEditorWindow);
    app.press(kPaletteEditorWindow, "##master22");
    CHECK_INT(workspace.palette.value().bg[0][0], 22);
    app.save_screenshot("palette");
    app.focus(kTilemapEditorWindow);
    CHECK_INT(app.pixel(probe), fes_palette_rgb888[22]);

    app.press(kTilemapEditorWindow, "Palettes");
    app.press(kTilemapEditorWindow, "BG 2");
    app.drag(center(map, 8, 8), center(map, 11, 8));
    const TilemapAsset& after = workspace.tilemap.value();
    CHECK(after.attributes[attribute_index(8, 8)] == 2 && after.attributes[attribute_index(11, 9)] == 2);
    CHECK_INT(std::ranges::count(after.attributes, 2), 2);
    CHECK_INT(app.pixel(probe), fes_palette_rgb888[workspace.palette.value().bg[2][0]]);
    app.press(kTilemapEditorWindow, "Scroll preview");
    app.press(kTilemapEditorWindow, "Move");
    app.run(20);
    app.save_screenshot("tilemap");
    app.shortcut(SDL_SCANCODE_Z);
    CHECK_INT(std::ranges::count(workspace.tilemap.value().attributes, 2), 0);

    app.focus(kChrEditorWindow);
    app.press(kChrEditorWindow, "Duplicate");
    app.press(kChrEditorWindow, "Add");
    CHECK(workspace.chr.value().bank_count() == 3U && workspace.selection.bank == 2U);
    app.shortcut(SDL_SCANCODE_Z);
    CHECK(workspace.chr.value().bank_count() == 2U && workspace.selection.bank == 1U);
    app.save_screenshot("chr");
}

void test_textures_come_back() {
    App app;
    app.show(AssetKind::tilemap, kTilemapEditorWindow);
    SDL_Event event{};
    event.type = SDL_EVENT_RENDER_DEVICE_RESET;
    app.shell->handle_event(event);
    app.run(3);
    const ImVec2 at = center(app.editors->tilemap_editor().canvas(), 3, 4);
    CHECK_INT(app.pixel(at), fes_palette_rgb888[0x0F]);
}

void test_sfx() {
    App app;
    app.show(AssetKind::sfx, kSfxEditorWindow);
    SoundPreview& preview = app.editors->preview();
    CHECK(!preview.is_playing());
    app.press(kSfxEditorWindow, "Play");
    CHECK(preview.playing() == FES_SOUND_SFX);
    CHECK(std::ranges::any_of(preview.pcm(), [](std::int16_t sample) { return sample != 0; }));
    app.wait(30);
    CHECK(!preview.is_playing()); // It has ended by itself.
    app.press(kSfxEditorWindow, "Duplicate");
    app.press(kSfxEditorWindow, "Add");
    CHECK_INT(app.workspace().sfx.value().sounds.size(), 3);
    CHECK(app.workspace().sfx.value().sounds[0].channels == app.workspace().sfx.value().sounds[1].channels);
    app.press(kSfxEditorWindow, "Delete");
    CHECK_INT(app.workspace().sfx.value().sounds.size(), 2);
    app.save_screenshot("sfx");
}

void test_bgm() {
    App app;
    app.show(AssetKind::bgm, kBgmEditorWindow);
    Document<SoundAsset>& document = app.workspace().bgm;
    const auto track = [&](std::size_t channel) {
        const Sound& song = document.value().sounds[0];
        const TrackResult result =
            track_from_stream(channel, song.channels[channel].value(), song.frames_per_row);
        REQUIRE(result.track.has_value());
        return *result.track;
    };
    app.key(SDL_SCANCODE_Z);
    app.key(SDL_SCANCODE_DOWN);
    app.key(SDL_SCANCODE_Q);
    app.key(SDL_SCANCODE_PERIOD);
    Track pulse = track(FES_APU_PULSE1);
    CHECK_INT(pulse.size(), 32);
    CHECK(pulse[0].action == TrackCell::Action::note && pulse[0].note == 60);
    CHECK(pulse[2].action == TrackCell::Action::note && pulse[2].note == 72);
    CHECK(pulse[3].action == TrackCell::Action::rest);
    CHECK((app.editors->bgm_editor().cursor() == GridPoint{0, 4}));
    app.key(SDL_SCANCODE_RIGHT);
    app.key(SDL_SCANCODE_RIGHT);
    app.key(SDL_SCANCODE_HOME);
    app.key(SDL_SCANCODE_X);
    CHECK_INT(track(FES_APU_TRIANGLE)[0].note, 62);
    app.shortcut(SDL_SCANCODE_Z); // Only the last note.
    CHECK(track(FES_APU_TRIANGLE)[0].action != TrackCell::Action::note);
    CHECK_INT(track(FES_APU_PULSE1)[2].note, 72);

    app.press(kBgmEditorWindow, "Split Rows");
    CHECK_INT(document.value().sounds[0].frames_per_row, 3);
    CHECK_INT(track(FES_APU_PULSE1)[4].note, 72);
    app.press(kBgmEditorWindow, "Fit Rows");
    CHECK_INT(document.value().sounds[0].frames_per_row, 6);

    app.editors->preview().stop();
    app.key(SDL_SCANCODE_SPACE);
    CHECK(app.editors->preview().playing() == FES_SOUND_BGM);
    app.wait(10 * 6);
    const std::size_t row = app.editors->bgm_editor().heard_row().value_or(0);
    CHECK(row >= 7U && row <= 10U);
    app.save_screenshot("bgm");
    app.wait(40 * 6); // Longer than the song: it loops.
    CHECK(app.editors->preview().is_playing());
    app.key(SDL_SCANCODE_SPACE);
    CHECK(!app.editors->preview().is_playing());

    // Notes between the rows: this channel is shown as commands, the others stay in the grid.
    document.change([](SoundAsset& asset) {
        asset.sounds[0].channels[FES_APU_PULSE2] = SoundStream{{FES_SOUND_OP_LENGTH, 7}, {60}};
    });
    const SoundAsset before = document.value();
    app.run(2);
    app.key(SDL_SCANCODE_LEFT);
    app.key(SDL_SCANCODE_Z);
    CHECK(document.value() == before);
    app.press(kBgmEditorWindow, "Play");
    app.save_screenshot("bgm_commands");
}

void test_keyboard_belongs_to_one() {
    App app;
    app.shell->open_cartridge(
        write_cart(app.directory.path() / "counter.fes", counter_cart(false))
    );
    app.run(2);
    app.show(AssetKind::bgm, kBgmEditorWindow);
    app.key(SDL_SCANCODE_SPACE); // Plays the song, and does not pause the game.
    CHECK(app.editors->preview().is_playing() && !app.shell->paused());
    app.focus("Screen");
    app.key(SDL_SCANCODE_SPACE);
    CHECK(app.shell->paused());
    CHECK(app.editors->preview().is_playing()); // They are independent.
}

void test_files() {
    App app;
    app.show(AssetKind::palette, kPaletteEditorWindow);
    app.press(kPaletteEditorWindow, "##master33");
    app.shortcut(SDL_SCANCODE_S); // Asks for a name the first time.
    REQUIRE(app.dialogs.request.has_value());
    CHECK(app.dialogs.request->save);
    app.dialogs.answer(app.path("colors"));
    PaletteAsset saved;
    Bytes data;
    CHECK(read_user_file(app.path("colors.fespal.json"), 100'000, data).ok());
    CHECK(asset_from_file("colors.fespal.json", data, saved).ok());
    CHECK(saved == app.workspace().palette.value() && !app.workspace().is_dirty());
    app.press(kPaletteEditorWindow, "##master34");
    app.shortcut(SDL_SCANCODE_S);
    CHECK(!app.dialogs.request && !app.workspace().is_dirty());

    app.choose(kPaletteEditorWindow, "File", "Save as Binary...");
    app.dialogs.answer(app.path("colors.fespal"));
    CHECK_INT(std::filesystem::file_size(app.directory.path() / "colors.fespal"), kPaletteFileBytes);
    app.choose(kPaletteEditorWindow, "File", "Export Source Array...");
    app.press("Export Source", "Export...");
    app.dialogs.answer(app.path("colors"));
    CHECK(std::filesystem::exists(app.directory.path() / "colors.h"));

    // Dropped files open in their editor.
    app.press(kPaletteEditorWindow, "##master35");
    app.drop(app.path("colors.fespal"));
    app.press("Unsaved assets", "Lose Changes");
    CHECK_INT(app.workspace().palette.value().bg[0][0], 34);
    app.press(kPaletteEditorWindow, "##master36");
    CHECK(write_user_file(app.path("bad.fesmap"), Bytes{1, 2, 3}).ok());
    app.drop(app.path("bad.fesmap"));
    CHECK(ImGui::FindWindowByName(kTilemapEditorWindow) != nullptr);
    CHECK(app.workspace().tilemap.value() == TilemapAsset{});

    // A workspace asks before it replaces changes.
    AssetWorkspace other;
    other.tilemap.change([](TilemapAsset& map) { map.tiles.fill(9); });
    CHECK(other.save(app.path("other.fesws.json")).ok());
    app.drop(app.path("other.fesws.json"));
    CHECK_INT(app.workspace().palette.value().bg[0][0], 36);
    app.press("Unsaved assets", "Cancel");
    CHECK_INT(app.workspace().tilemap.value().tiles[0], 0);
    app.drop(app.path("other.fesws.json"));
    app.press("Unsaved assets", "Lose Changes");
    CHECK_INT(app.workspace().tilemap.value().tiles[0], 9);
    CHECK(!app.workspace().is_dirty());
}

// Opening a file over unsaved changes, dropped or from the menu.
void test_open_asks_first() {
    App app;
    CHECK(app.workspace().save_asset(AssetKind::palette, app.path("old.fespal")).ok());
    CHECK(app.workspace().load_asset(AssetKind::palette, app.path("old.fespal")).ok());
    CHECK(app.workspace().save_asset(AssetKind::palette, app.path("mine.fespal")).ok());
    app.show(AssetKind::palette, kPaletteEditorWindow);
    const auto color = [&app] { return app.workspace().palette.value().bg[0][0]; };
    const std::uint8_t old = color();
    app.press(kPaletteEditorWindow, "##master36");

    app.drop(app.path("old.fespal"));
    CHECK_INT(color(), 36); // Not yet.
    app.press("Unsaved assets", "Cancel");
    CHECK_INT(color(), 36);
    CHECK(app.workspace().palette.is_dirty());

    app.choose(kPaletteEditorWindow, "File", "Open...");
    app.dialogs.answer(app.path("old.fespal"));
    app.run(3);
    CHECK_INT(color(), 36);
    app.press("Unsaved assets", "Save"); // To mine.fespal.
    CHECK_INT(color(), old);
    AssetWorkspace saved;
    CHECK(saved.load_asset(AssetKind::palette, app.path("mine.fespal")).ok());
    CHECK_INT(saved.palette.value().bg[0][0], 36);

    // Two files at once are two questions. The first is about something that has no file yet.
    app.press(kPaletteEditorWindow, "##master37");
    app.workspace().tilemap.change([](TilemapAsset& map) { map.tiles.fill(3); });
    CHECK(saved.save_asset(AssetKind::tilemap, app.path("empty.fesmap")).ok());
    SDL_Event event{};
    event.type = SDL_EVENT_DROP_FILE;
    const std::array<std::string, 2> files = {app.path("empty.fesmap"), app.path("mine.fespal")};
    for (const std::string& file : files) {
        event.drop.data = file.c_str();
        app.shell->handle_event(event);
    }
    app.run(3);
    app.press("Unsaved assets", "Save");
    CHECK_INT(app.workspace().tilemap.value().tiles[0], 3); // Waits for the name.
    app.dialogs.answer(app.path("map.fesmap.json"));
    app.run(3);
    CHECK_INT(app.workspace().tilemap.value().tiles[0], 0);
    CHECK_INT(color(), 37);
    app.press("Unsaved assets", "Lose Changes");
    CHECK_INT(color(), 36);

    // Without changes there is no question, and other assets do not matter.
    app.workspace().chr.change([](ChrAsset& chr) { chr.data[0] = 1; });
    app.drop(app.path("old.fespal"));
    CHECK_INT(color(), old);
}

void make_dirty(App& app) {
    app.workspace().palette.change([](PaletteAsset& palette) { palette.backdrop = 1; });
}

void test_quit_and_save() {
    App app;
    make_dirty(app);
    app.shell->request_quit();
    app.run(3);
    CHECK(!app.shell->should_quit());
    app.press("Unsaved assets", "Cancel");
    CHECK(!app.shell->should_quit());
    app.shell->request_quit();
    app.run(3);
    app.press("Unsaved assets", "Save Workspace");
    CHECK(!app.shell->should_quit()); // Not before it is saved.
    app.dialogs.answer(app.path("work"));
    app.run(3);
    CHECK(app.shell->should_quit());
    CHECK(std::filesystem::exists(app.directory.path() / "work.fesws.json"));
}

void test_quit_without_saving() {
    App app;
    make_dirty(app);
    app.shell->request_quit();
    app.run(3);
    app.press("Unsaved assets", "Lose Changes");
    CHECK(app.shell->should_quit());
}

void test_quit_without_changes() {
    App app;
    app.shell->request_quit();
    app.run(1);
    CHECK(app.shell->should_quit());
}

// Both the assets and the save data are at stake: each question is asked once.
void test_quit_asks_once() {
    App app;
    app.shell->open_cartridge(
        write_cart(app.directory.path() / "counter.fes", counter_cart(false))
    );
    app.run(5);
    app.storage.fail_stores = true;
    make_dirty(app);
    app.shell->request_quit();
    app.run(3);
    app.press("Unsaved assets", "Lose Changes");
    CHECK(!app.shell->should_quit());
    app.press("Save data not stored", "Try Again"); // Still impossible.
    CHECK(!app.shell->should_quit());
    CHECK(!ImGui::FindWindowByName("Unsaved assets")->Active);

    // Another attempt starts from the beginning.
    app.press("Save data not stored", "Cancel");
    app.shell->request_quit();
    app.run(3);
    CHECK(ImGui::FindWindowByName("Unsaved assets")->Active);
    app.press("Unsaved assets", "Lose Changes");
    app.press("Save data not stored", "Lose Save Data");
    CHECK(app.shell->should_quit());
}

void test_shortcuts_while_typing() {
    App app;
    int open_dialogs = 0;
    app.shell.reset();
    app.shell.emplace(
        app.window.get(), app.renderer.get(), app.storage,
        Platform{
            .show_open_dialog = [&open_dialogs] { ++open_dialogs; },
            .confirm_save_resize = {},
            .extension = &*app.editors,
        },
        false
    );
    app.run(2);
    app.shell->open_cartridge(
        write_cart(app.directory.path() / "counter.fes", counter_cart(false))
    );
    app.run(20);
    app.show(AssetKind::sfx, kSfxEditorWindow);
    const auto counter = [&app] { return peek(app.shell->session().console(), COUNTER_ADDRESS); };
    const auto press_both = [&app] {
        for (const SDL_Keymod modifier : std::initializer_list<SDL_Keymod>{
                 SDL_KMOD_LCTRL, SDL_KMOD_LGUI
             }) {
            app.key(SDL_SCANCODE_O, modifier);
            app.key(SDL_SCANCODE_R, modifier);
        }
    };
    // One frame: the field has the focus, but ImGui does not report it yet.
    const ImGuiID name = ImHashStr("Name", 0, ImGui::FindWindowByName(kSfxEditorWindow)->ID);
    ImGui::ActivateItemByID(name);
    while (ImGui::GetActiveID() != name) {
        app.run(1);
    }
    const int before = counter();
    press_both();
    app.run(3);
    CHECK(ImGui::GetIO().WantTextInput);
    press_both();
    CHECK(counter() > before);
    CHECK_INT(open_dialogs, 0);

    // Nor behind a question.
    app.focus("Screen");
    make_dirty(app);
    app.shell->request_quit();
    app.run(3);
    press_both();
    CHECK(counter() > before);
    CHECK_INT(open_dialogs, 0);
    app.press("Unsaved assets", "Cancel");
    press_both();
    CHECK_INT(open_dialogs, 2);
    CHECK(counter() < before);
}

// Two buttons called "+" in one row: one repeats the command, the other raises the note.
void test_command_buttons() {
    App app;
    app.show(AssetKind::sfx, kSfxEditorWindow);
    const auto stream = [&app] { return *app.workspace().sfx.value().sounds[0].channels[0]; };
    const SoundStream before = stream(); // LENGTH, VOLUME, NOTE
    REQUIRE(before.size() == 3U && before[2].is_note());
    app.press_in_table(2, "value", "+");
    CHECK(stream().size() == 3U && stream()[2].op == before[2].op + 1);
    app.press_in_table(2, "value", "-");
    CHECK(stream() == before);
    app.press_in_table(2, nullptr, "+");
    CHECK(stream().size() == 4U && stream()[3] == before[2] && stream()[2] == before[2]);
}

void test_rows_need_all_channels() {
    App app;
    app.show(AssetKind::bgm, kBgmEditorWindow);
    app.key(SDL_SCANCODE_Z);
    Document<SoundAsset>& document = app.workspace().bgm;
    const std::size_t rows = 32;
    const auto row_count = [&](std::size_t channel) {
        const TrackResult result =
            track_from_stream(channel, *document.value().sounds[0].channels[channel], 6);
        return result.track ? result.track->size() : 0U;
    };
    // The panel is a child window, whose name ends with a number.
    const auto press_in_panel = [&app](const char* label) {
        for (const ImGuiWindow* window : ImGui::GetCurrentContext()->Windows) {
            const std::string_view name = window->Name;
            if (window->Active && name.find("/panel_") != std::string_view::npos) {
                app.press(window->Name, label);
                return;
            }
        }
        const bool found_panel = false;
        REQUIRE(found_panel);
    };
    press_in_panel("Insert Row");
    CHECK(row_count(FES_APU_PULSE1) == rows + 1U && row_count(FES_APU_NOISE) == rows + 1U);
    press_in_panel("Delete Row");
    CHECK(row_count(FES_APU_PULSE1) == rows && row_count(FES_APU_NOISE) == rows);

    document.change([](SoundAsset& asset) {
        asset.sounds[0].channels[FES_APU_PULSE2] = SoundStream{{FES_SOUND_OP_LENGTH, 7}, {60}};
    });
    const SoundAsset before = document.value();
    app.run(2);
    press_in_panel("Insert Row");
    CHECK(document.value() == before);
    const StatusLine& status = app.editors->bgm_editor().status();
    CHECK(status.is_error() && status.text().find("Pulse 2") != std::string::npos);
    press_in_panel("Delete Row");
    CHECK(document.value() == before);
}

void test_packager_output() {
    App app;
    app.editors->show_packager();
    app.focus(kPackagerWindow);
    PackagerUi& packager = app.editors->packager();
    for (const char* name : {"a.wasm", "b.wasm"}) {
        write_cart(app.directory.path() / name, counter_cart(false));
    }
    packager.set_input(app.path("a.wasm"));
    app.run(2);
    app.press(kPackagerWindow, "Package");
    const std::string packed_a = app.path("a.fes.png");
    CHECK(packager.output() == packed_a);
    std::filesystem::last_write_time(path_from_utf8(packed_a), {});
    const auto is_untouched = [&] {
        return std::filesystem::last_write_time(path_from_utf8(packed_a)) ==
               std::filesystem::file_time_type();
    };

    // Typed, not chosen: the output follows.
    app.type(kPackagerWindow, "##path", app.path("b.wasm").c_str(), {"Cartridge"});
    app.key(SDL_SCANCODE_TAB);
    app.run(2);
    CHECK(packager.output() == app.path("b.fes.png"));
    app.press(kPackagerWindow, "Package");
    CHECK(std::filesystem::exists(app.directory.path() / "b.fes.png") && is_untouched());

    // Even if packaging starts while the text is still being typed.
    packager.set_input(app.path("a.wasm"));
    app.type(kPackagerWindow, "##path", app.path("b.wasm").c_str(), {"Cartridge"});
    packager.package();
    CHECK(packager.output() == app.path("b.fes.png") && is_untouched());
    app.key(SDL_SCANCODE_TAB);

    // No cartridge, no output.
    packager.set_input(app.path("a.wasm"));
    packager.set_input(app.path("missing.wasm"));
    CHECK(packager.output().empty());
    packager.package();
    CHECK(is_untouched());

    // An output that the user has chosen stays, but never replaces the input.
    packager.set_input(app.path("a.wasm"));
    packager.set_output(app.path("mine.fes.png"));
    packager.set_input(app.path("b.wasm"));
    CHECK(packager.output() == app.path("mine.fes.png"));
    app.run(2);
    app.type(kPackagerWindow, "##path", app.path("b.wasm").c_str(), {"Output"});
    app.key(SDL_SCANCODE_TAB);
    app.press(kPackagerWindow, "Package");
    CHECK(packager.status().is_error());
    fes_cart_info_t info{};
    CHECK(inspect_cartridge(app.path("b.wasm"), info).ok());
    CHECK_INT(info.format, FES_CART_FORMAT_WASM);
}

void test_packager() {
    App app;
    app.editors->show_packager();
    app.focus(kPackagerWindow);
    PackagerUi& packager = app.editors->packager();
    packager.set_input(
        write_cart(app.directory.path() / "counter.wasm", counter_cart(false))
    );
    app.run(2);
    app.press(kPackagerWindow, "Package");
    CHECK(!packager.status().is_error() && !packager.status().text().empty());
    CHECK(std::filesystem::exists(app.directory.path() / "counter.fes.png"));
    app.save_screenshot("packager");
    app.press(kPackagerWindow, "Play It");
    CHECK(app.shell->session().has_cartridge());
    packager.set_input(app.path("counter.fes.png")); // Packed already: nothing to do.
    app.run(2);
    app.press(kPackagerWindow, "Browse...", {"Cover"});
    app.dialogs.answer(app.path("counter.fes.png"));
    app.run(2);
}

} // namespace

int main(int argc, char** argv) {
    screenshot_directory = argc > 1 ? argv[1] : nullptr;
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    REQUIRE(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO));
    RUN(test_menus);
    RUN(test_drawing);
    RUN(test_textures_come_back);
    RUN(test_sfx);
    RUN(test_bgm);
    RUN(test_keyboard_belongs_to_one);
    RUN(test_files);
    RUN(test_quit_and_save);
    RUN(test_quit_without_saving);
    RUN(test_quit_without_changes);
    RUN(test_quit_asks_once);
    RUN(test_open_asks_first);
    RUN(test_shortcuts_while_typing);
    RUN(test_command_buttons);
    RUN(test_rows_need_all_channels);
    RUN(test_packager_output);
    RUN(test_packager);
    SDL_Quit();
    return test_finish();
}
