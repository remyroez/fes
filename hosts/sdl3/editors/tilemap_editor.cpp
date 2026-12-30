#include "tilemap_editor.hpp"

#include <algorithm>
#include <cmath>

namespace fes::host {

namespace {

constexpr int kColumns = static_cast<int>(FES_NAMETABLE_COLS);
constexpr int kRows = static_cast<int>(FES_NAMETABLE_ROWS);
constexpr int kWidth = static_cast<int>(FES_SCREEN_WIDTH);
constexpr int kHeight = static_cast<int>(FES_SCREEN_HEIGHT);
constexpr int kTableColumns = 16;
constexpr int kBanksPerTable = static_cast<int>(FES_PATTERN_TABLE_TILES / kTilesPerBank);
constexpr std::array<ImU32, FES_SUBPALETTE_COUNT> kPaletteMarks = {
    IM_COL32(255, 90, 90, 255),
    IM_COL32(90, 230, 90, 255),
    IM_COL32(110, 150, 255, 255),
    IM_COL32(255, 220, 80, 255),
};

} // namespace

TilemapEditor::TilemapEditor(SDL_Renderer* renderer)
    : picture_(renderer, kWidth, kHeight),
      tiles_(renderer, static_cast<int>(kPatternTableSize), static_cast<int>(kPatternTableSize)),
      picture_rgba_(kScreenRgbaBytes),
      tiles_rgba_(kPatternRgbaBytes),
      video_(std::make_unique<fes_debug_video_t>()) {}

void TilemapEditor::reset_textures() {
    picture_.reset();
    tiles_.reset();
}

void TilemapEditor::draw(EditorContext& context, bool* open) {
    AssetWorkspace& workspace = context.workspace;
    ImGui::SetNextWindowSize(ImVec2(900.0F, 700.0F), ImGuiCond_FirstUseEver);
    if (ImGui::Begin(kTilemapEditorWindow, open, ImGuiWindowFlags_MenuBar)) {
        files_.draw(context);
        base_bank_ =
            std::clamp(base_bank_, 0, static_cast<int>(workspace.chr.value().bank_count()) - 1);
        ImGui::BeginGroup();
        draw_tools(workspace);
        draw_tiles(workspace);
        ImGui::EndGroup();
        ImGui::SameLine();
        ImGui::BeginGroup();
        draw_canvas(workspace);
        if (show_scrolled_) {
            draw_scrolled();
        }
        ImGui::EndGroup();
    }
    ImGui::End();
}

void TilemapEditor::render(const AssetWorkspace& workspace) {
    const PaletteAsset& palette = workspace.palette.value();
    video_->backdrop = palette.backdrop;
    for (std::size_t i = 0; i < FES_SUBPALETTE_COUNT; ++i) {
        std::ranges::copy(workspace.colors(false, i), video_->bg_palettes[i]);
    }
    std::ranges::copy(workspace.tilemap.value().tiles, video_->tiles[0]);
    std::ranges::copy(workspace.tilemap.value().attributes, video_->attributes[0]);
    const PatternPixels pattern =
        pattern_from(workspace.chr.value(), static_cast<std::size_t>(base_bank_));
    draw_nametable(
        *video_, 0, pattern, std::span<std::uint8_t, kScreenRgbaBytes>(picture_rgba_)
    );
    picture_.update(picture_rgba_);
    draw_pattern_table(
        pattern, workspace.colors(false, palette_),
        std::span<std::uint8_t, kPatternRgbaBytes>(tiles_rgba_)
    );
    tiles_.update(tiles_rgba_);
}

void TilemapEditor::draw_tools(AssetWorkspace& workspace) {
    if (ImGui::RadioButton("Tiles", tool_ == Tool::tiles)) {
        tool_ = Tool::tiles;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Palettes", tool_ == Tool::attributes)) {
        tool_ = Tool::attributes;
    }
    for (int i = 0; i < static_cast<int>(FES_SUBPALETTE_COUNT); ++i) {
        if (i != 0) {
            ImGui::SameLine();
        }
        const std::string name = "BG " + std::to_string(i);
        ImGui::PushStyleColor(ImGuiCol_CheckMark, kPaletteMarks[static_cast<std::size_t>(i)]);
        if (ImGui::RadioButton(name.c_str(), palette_ == i)) {
            palette_ = static_cast<std::uint8_t>(i);
        }
        ImGui::PopStyleColor();
    }
    (void)input_int(
        "First CHR bank", base_bank_, 0, static_cast<int>(workspace.chr.value().bank_count()) - 1
    );
    help_marker("The pattern table consists of this bank and the three after it.");
    ImGui::Checkbox("Tile grid", &show_grid_);
    ImGui::SameLine();
    ImGui::Checkbox("Palette grid", &show_attributes_);
    ImGui::Checkbox("Scroll preview", &show_scrolled_);
    if (ImGui::Button("Fill")) {
        workspace.tilemap.change([this](TilemapAsset& map) {
            if (tool_ == Tool::tiles) {
                map.tiles.fill(tile_);
            } else {
                map.attributes.fill(palette_);
            }
        });
    }
    ImGui::SetItemTooltip("Puts the selected tile or palette everywhere.");
    ImGui::SameLine();
    if (ImGui::Button("Clear")) {
        workspace.tilemap.change([](TilemapAsset& map) { map = {}; });
    }
}

void TilemapEditor::draw_tiles(AssetWorkspace& workspace) {
    render(workspace); // Here, so that a click on the tools shows at once.
    const float cell = std::max(16.0F, std::floor(ImGui::GetFontSize() * 1.25F / 8.0F) * 8.0F);
    const ImVec2 position = ImGui::GetCursorScreenPos();
    pixel_image(
        tiles_, ImVec2(cell * kTableColumns, cell * kTableColumns), ImVec2(0.0F, 0.0F),
        ImVec2(1.0F, 1.0F)
    );
    ImGui::SetCursorScreenPos(position);
    tile_canvas_.begin("tiles", kTableColumns, kTableColumns, cell);
    if (const auto hovered = tile_canvas_.hovered()) {
        const int tile = hovered->y * kTableColumns + hovered->x;
        ImGui::SetTooltip("Tile $%02X", static_cast<unsigned>(tile));
        if (tile_canvas_.clicked(ImGuiMouseButton_Left)) {
            tile_ = static_cast<std::uint8_t>(tile);
            tool_ = Tool::tiles;
            // The CHR editor follows.
            const std::size_t bank = static_cast<std::size_t>(base_bank_ + tile / 64);
            if (bank < workspace.chr.value().bank_count()) {
                workspace.selection.bank = bank;
                workspace.selection.tile = static_cast<std::size_t>(tile) % kTilesPerBank;
            }
        }
    }
    for (int bank = 1; bank < kBanksPerTable; ++bank) {
        const int row = kTableColumns / kBanksPerTable * bank;
        ImGui::GetWindowDrawList()->AddLine(
            tile_canvas_.corner(0, row), tile_canvas_.corner(kTableColumns, row),
            IM_COL32(255, 255, 255, 80)
        );
    }
    tile_canvas_.outline(
        {tile_ % kTableColumns, tile_ / kTableColumns}, 1, 1, IM_COL32(255, 255, 0, 255)
    );
    ImGui::TextDisabled("Left: draw    Right: pick");
}

void TilemapEditor::draw_canvas(AssetWorkspace& workspace) {
    const float available = ImGui::GetContentRegionAvail().x / static_cast<float>(kColumns);
    const float cell = std::clamp(std::floor(available / 8.0F) * 8.0F, 16.0F, 32.0F);
    const ImVec2 position = ImGui::GetCursorScreenPos();
    pixel_image(
        picture_, ImVec2(cell * kColumns, cell * kRows), ImVec2(0.0F, 0.0F), ImVec2(1.0F, 1.0F)
    );
    ImGui::SetCursorScreenPos(position);
    canvas_.begin("map", kColumns, kRows, cell);
    canvas_.stroke(ImGuiMouseButton_Left, [&](GridPoint p) {
        workspace.tilemap.change([&](TilemapAsset& map) {
            if (tool_ == Tool::tiles) {
                map.tiles[tile_index(p.x, p.y)] = tile_;
            } else {
                map.attributes[attribute_index(p.x, p.y)] = palette_;
            }
        });
    });
    canvas_.stroke(ImGuiMouseButton_Right, [&](GridPoint p) {
        const TilemapAsset& map = workspace.tilemap.value();
        palette_ = map.attributes[attribute_index(p.x, p.y)];
        if (tool_ == Tool::tiles) {
            tile_ = map.tiles[tile_index(p.x, p.y)];
        }
    });

    if (show_grid_) {
        canvas_.grid_lines(1, IM_COL32(255, 255, 255, 28));
    }
    const TilemapAsset& map = workspace.tilemap.value();
    if (show_attributes_ || tool_ == Tool::attributes) {
        canvas_.grid_lines(2, IM_COL32(255, 255, 255, 70));
        ImDrawList* draw_list = ImGui::GetWindowDrawList();
        for (int y = 0; y < kRows; y += 2) {
            for (int x = 0; x < kColumns; x += 2) {
                const ImVec2 min = canvas_.corner(x, y);
                draw_list->AddRectFilled(
                    ImVec2(min.x + 1.0F, min.y + 1.0F), ImVec2(min.x + 5.0F, min.y + 5.0F),
                    kPaletteMarks[map.attributes[attribute_index(x, y)]]
                );
            }
        }
    }
    if (const auto hovered = canvas_.hovered()) {
        if (tool_ == Tool::tiles) {
            canvas_.outline(*hovered, 1, 1, IM_COL32_WHITE);
        } else {
            canvas_.outline(
                {hovered->x / 2 * 2, hovered->y / 2 * 2}, 2, 2, kPaletteMarks[palette_]
            );
        }
        ImGui::Text(
            "(%d, %d)  tile $%02X, BG %d", hovered->x, hovered->y,
            unsigned{map.tiles[tile_index(hovered->x, hovered->y)]},
            int{map.attributes[attribute_index(hovered->x, hovered->y)]}
        );
    } else {
        ImGui::TextDisabled("32 x 30 tiles, 16 x 15 palette blocks");
    }
}

void TilemapEditor::draw_scrolled() {
    ImGui::SeparatorText("Scroll preview");
    ImGui::Checkbox("Move", &auto_scroll_);
    if (auto_scroll_) {
        scroll_x_ = (scroll_x_ + 1) % kWidth;
        scroll_y_ = (scroll_y_ + 1) % kHeight;
    }
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12.0F);
    ImGui::SliderInt("X", &scroll_x_, 0, kWidth - 1, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12.0F);
    ImGui::SliderInt("Y", &scroll_y_, 0, kHeight - 1, "%d", ImGuiSliderFlags_AlwaysClamp);
    // A screen that shows only this nametable, around whose edges it continues.
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size(static_cast<float>(kWidth), static_cast<float>(kHeight));
    if (picture_.valid()) {
        ImDrawList* draw_list = ImGui::GetWindowDrawList();
        const ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
        draw_list->AddCallback(platform.DrawCallback_SetSamplerNearest);
        ImVec2 to = origin;
        for (const NametableRect& rect :
             visible_nametable_rects(FES_MIRROR_SINGLE, scroll_x_, scroll_y_)) {
            const ImVec2 extent(static_cast<float>(rect.width), static_cast<float>(rect.height));
            const auto uv = [](int x, int y) {
                return ImVec2(
                    static_cast<float>(x) / static_cast<float>(kWidth),
                    static_cast<float>(y) / static_cast<float>(kHeight)
                );
            };
            draw_list->AddImage(
                picture_.ref(), to, ImVec2(to.x + extent.x, to.y + extent.y), uv(rect.x, rect.y),
                uv(rect.x + rect.width, rect.y + rect.height)
            );
            to.x += extent.x;
            if (to.x >= origin.x + size.x) {
                to = ImVec2(origin.x, to.y + extent.y);
            }
        }
        draw_list->AddCallback(platform.DrawCallback_SetSamplerLinear);
    }
    ImGui::Dummy(size);
}

} // namespace fes::host
