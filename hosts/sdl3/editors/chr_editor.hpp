#pragma once

#include "editor_ui.hpp"

#include <optional>
#include <vector>

namespace fes::host {

inline constexpr const char* kChrEditorWindow = "CHR Editor";

// Draws tiles, bank by bank.
class ChrEditor {
public:
    explicit ChrEditor(SDL_Renderer* renderer);

    void draw(EditorContext& context, bool* open);
    [[nodiscard]] AssetFiles& files() { return files_; }
    void reset_textures();

    enum class Tool { pen, fill };
    // For tests, which have to find the cells.
    [[nodiscard]] const GridCanvas& canvas() const { return canvas_; }

private:
    void draw_banks(AssetWorkspace& workspace);
    void draw_sheet(AssetWorkspace& workspace);
    void draw_tools(AssetWorkspace& workspace);
    void draw_canvas(AssetWorkspace& workspace);
    void draw_preview(AssetWorkspace& workspace);

    AssetFiles files_{AssetKind::chr};
    RgbaTexture sheet_;
    std::vector<std::uint8_t> rgba_;
    GridCanvas canvas_;
    GridCanvas sheet_canvas_;
    Tool tool_ = Tool::pen;
    bool tall_ = false; // Preview as an 8x16 sprite.
    std::optional<TilePixels> clipboard_;
};

} // namespace fes::host
