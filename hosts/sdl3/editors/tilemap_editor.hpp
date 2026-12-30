#pragma once

#include "editor_ui.hpp"

#include <memory>
#include <vector>

namespace fes::host {

inline constexpr const char* kTilemapEditorWindow = "Tilemap Editor";

// Places the tiles of four CHR banks on one nametable, and palettes on blocks of 2x2 tiles.
class TilemapEditor {
public:
    explicit TilemapEditor(SDL_Renderer* renderer);

    void draw(EditorContext& context, bool* open);
    [[nodiscard]] AssetFiles& files() { return files_; }
    void reset_textures();

    enum class Tool { tiles, attributes };
    // For tests, which have to find the cells.
    [[nodiscard]] const GridCanvas& canvas() const { return canvas_; }

private:
    void render(const AssetWorkspace& workspace);
    void draw_tools(AssetWorkspace& workspace);
    void draw_tiles(AssetWorkspace& workspace);
    void draw_canvas(AssetWorkspace& workspace);
    void draw_scrolled();

    AssetFiles files_{AssetKind::tilemap};
    RgbaTexture picture_;
    RgbaTexture tiles_;
    std::vector<std::uint8_t> picture_rgba_;
    std::vector<std::uint8_t> tiles_rgba_;
    std::unique_ptr<fes_debug_video_t> video_; // What the PPU would hold. Too large for the stack.
    GridCanvas canvas_;
    GridCanvas tile_canvas_;
    Tool tool_ = Tool::tiles;
    int base_bank_ = 0;
    std::uint8_t tile_ = 0;
    std::uint8_t palette_ = 0;
    bool show_grid_ = true;
    bool show_attributes_ = true;
    bool show_scrolled_ = false;
    bool auto_scroll_ = false;
    int scroll_x_ = 0;
    int scroll_y_ = 0;
};

} // namespace fes::host
