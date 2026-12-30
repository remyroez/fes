#pragma once

#include "editor_ui.hpp"

#include <vector>

namespace fes::host {

inline constexpr const char* kPaletteEditorWindow = "Palette Editor";

// The backdrop, four palettes for the background, and four for sprites.
class PaletteEditor {
public:
    explicit PaletteEditor(SDL_Renderer* renderer);

    void draw(EditorContext& context, bool* open);
    [[nodiscard]] AssetFiles& files() { return files_; }
    void reset_textures();

private:
    void draw_slots(AssetWorkspace& workspace);
    void draw_master_palette(AssetWorkspace& workspace);
    void draw_preview(AssetWorkspace& workspace);

    AssetFiles files_{AssetKind::palette};
    RgbaTexture tiles_;
    std::vector<std::uint8_t> rgba_;
};

} // namespace fes::host
