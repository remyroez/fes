#pragma once

// What the editor windows have in common.

#include "edit_ops.hpp"
#include "file_dialogs.hpp"
#include "ppu_view.hpp"
#include "session.hpp"
#include "sound_preview.hpp"
#include "texture.hpp"
#include "workspace.hpp"

#include <imgui.h>

#include <functional>
#include <optional>
#include <string>

namespace fes::host {

// What the editors work with. Outlives them and all file dialogs.
struct EditorContext {
    AssetWorkspace& workspace;
    FileDialogs& dialogs;
    SoundPreview& preview;
    // Loads a file into an asset. Asks first if that would replace unsaved changes.
    std::function<void(AssetKind kind, const std::string& path)> open_asset;
};

// The result of the last operation, shown until the next one.
class StatusLine {
public:
    void show(const IoResult& result, const std::string& success);
    void show_error(std::string text);
    void clear() { text_.clear(); }
    void draw() const; // Takes no space without a text.

    [[nodiscard]] const std::string& text() const { return text_; }
    [[nodiscard]] bool is_error() const { return is_error_; }

private:
    std::string text_;
    bool is_error_ = false;
};

/* ---- Files ---- */

// The last part of a path.
[[nodiscard]] std::string file_name(const std::string& path);

/*
 * The name to save under. Dialogs of some systems do not add the extension. If `path` does not end
 * with one of the period-less `accepted` extensions, the first is added; then the dialog has not asked
 * about replacing a file of that name, and `problem` says so if there is one.
 */
[[nodiscard]] std::string complete_path(
    const std::string& path,
    std::span<const std::string> accepted,
    std::string& problem
);

// The File and Edit menus of an editor with everything behind them.
class AssetFiles {
public:
    explicit AssetFiles(AssetKind kind) : kind_(kind) {}

    // Inside the window: its menu bar, shortcuts, and messages.
    void draw(EditorContext& context);
    // Replaces the asset, whether or not it is saved.
    void open(EditorContext& context, const std::string& path);
    // Asks for a path if there is none. Calls `then` once the asset is saved.
    void save(EditorContext& context, const std::function<void()>& then = {});
    [[nodiscard]] StatusLine& status() { return status_; }
    [[nodiscard]] const StatusLine& status() const { return status_; }

private:
    void ask_to_open(EditorContext& context);
    bool save_to(EditorContext& context, const std::string& path);
    void ask_to_save(
        EditorContext& context,
        bool as_json,
        const std::function<void()>& then = {}
    );
    void ask_to_export(EditorContext& context);
    void draw_export_popup(EditorContext& context);

    AssetKind kind_;
    StatusLine status_;
    bool open_export_ = false;
    int language_ = 0;
    std::string symbol_;
};

/* ---- Widgets ---- */

[[nodiscard]] ImU32 master_color(std::uint8_t index);
// A button with a color of the master palette.
bool color_button(const char* id, std::uint8_t color, float size, bool selected);
// Chooses one of the eight palettes, and a color of it.
void draw_palette_selector(AssetWorkspace& workspace, bool with_colors);
void draw_waveform(const SoundPreview& preview);
bool input_text(const char* label, std::string& text, std::size_t max_bytes);
// An integer from `min` to `max`, whatever is typed. Returns whether it has changed.
bool input_int(const char* label, int& value, int min, int max);
// A button that is disabled if `enabled` is false.
bool button_if(bool enabled, const char* label);
void help_marker(const char* text);

// Shows a part of a texture with exact pixels.
void pixel_image(const RgbaTexture& texture, ImVec2 size, ImVec2 uv_min, ImVec2 uv_max);

// The 256 tiles that start at a bank. Tiles after the last bank are empty.
[[nodiscard]] PatternPixels pattern_from(const ChrAsset& chr, std::size_t first_bank);

// A grid of cells that reacts to the mouse.
class GridCanvas {
public:
    // Takes the space. The caller draws into it.
    void begin(const char* id, int columns, int rows, float cell);

    [[nodiscard]] std::optional<GridPoint> hovered() const { return hovered_; }
    [[nodiscard]] bool clicked(ImGuiMouseButton button) const;
    // While `button` is held, calls visit for each cell that the mouse has passed since the last frame.
    void stroke(ImGuiMouseButton button, const std::function<void(GridPoint)>& visit);

    [[nodiscard]] ImVec2 min() const { return min_; }
    // The upper left corner of a cell.
    [[nodiscard]] ImVec2 corner(int column, int row) const;
    void outline(GridPoint cell, int columns, int rows, ImU32 color) const;
    void grid_lines(int every, ImU32 color) const;

private:
    ImVec2 min_;
    float cell_ = 1.0F;
    int columns_ = 0;
    int rows_ = 0;
    GridPoint mouse_;
    std::optional<GridPoint> hovered_;
    std::optional<GridPoint> last_; // Of the current stroke.
};

} // namespace fes::host
