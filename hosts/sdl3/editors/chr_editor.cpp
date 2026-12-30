#include "chr_editor.hpp"

#include <algorithm>
#include <cmath>

namespace fes::host {

namespace {

constexpr int kSheetColumns = 16;
constexpr int kSheetRows = static_cast<int>(kTilesPerBank) / kSheetColumns;

} // namespace

ChrEditor::ChrEditor(SDL_Renderer* renderer)
    : sheet_(renderer, static_cast<int>(kPatternTableSize), static_cast<int>(kPatternTableSize)),
      rgba_(kPatternRgbaBytes) {}

void ChrEditor::reset_textures() {
    sheet_.reset();
}

void ChrEditor::draw(EditorContext& context, bool* open) {
    AssetWorkspace& workspace = context.workspace;
    ImGui::SetNextWindowSize(ImVec2(700.0F, 680.0F), ImGuiCond_FirstUseEver);
    if (ImGui::Begin(kChrEditorWindow, open, ImGuiWindowFlags_MenuBar)) {
        files_.draw(context);
        draw_pattern_table(
            pattern_from(workspace.chr.value(), workspace.selection.bank),
            workspace.colors(workspace.selection.sprites, workspace.selection.sub_palette),
            std::span<std::uint8_t, kPatternRgbaBytes>(rgba_)
        );
        sheet_.update(rgba_);
        draw_banks(workspace);
        draw_sheet(workspace);
        draw_palette_selector(workspace, true);
        draw_tools(workspace);
        draw_canvas(workspace);
        ImGui::SameLine(0.0F, ImGui::GetFontSize());
        draw_preview(workspace);
    }
    ImGui::End();
}

void ChrEditor::draw_banks(AssetWorkspace& workspace) {
    Selection& selection = workspace.selection;
    const auto count = static_cast<int>(workspace.chr.value().bank_count());
    int bank = static_cast<int>(selection.bank);
    if (input_int("Bank", bank, 0, count - 1)) {
        selection.bank = static_cast<std::size_t>(bank);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("of %d", count);
    ImGui::SameLine();
    const bool can_add = count < static_cast<int>(FES_CHR_BANK_COUNT);
    for (const bool copy : {false, true}) {
        if (button_if(can_add, copy ? "Duplicate" : "Add")) {
            workspace.chr.change([&](ChrAsset& chr) { add_bank(chr, selection.bank, copy); });
            ++selection.bank;
        }
        ImGui::SameLine();
    }
    if (button_if(count > 1, "Delete")) {
        workspace.chr.change([&](ChrAsset& chr) { delete_bank(chr, selection.bank); });
        workspace.clamp_selection();
    }
}

void ChrEditor::draw_sheet(AssetWorkspace& workspace) {
    Selection& selection = workspace.selection;
    const float cell = std::max(16.0F, std::floor(ImGui::GetFontSize() / 8.0F * 2.0F) * 8.0F);
    const ImVec2 position = ImGui::GetCursorScreenPos();
    pixel_image(
        sheet_, ImVec2(cell * kSheetColumns, cell * kSheetRows), ImVec2(0.0F, 0.0F),
        ImVec2(1.0F, 0.25F)
    );
    ImGui::SetCursorScreenPos(position);
    sheet_canvas_.begin("sheet", kSheetColumns, kSheetRows, cell);
    sheet_canvas_.grid_lines(1, IM_COL32(255, 255, 255, 40));
    if (const auto hovered = sheet_canvas_.hovered()) {
        const auto tile = static_cast<std::size_t>(hovered->y * kSheetColumns + hovered->x);
        ImGui::SetTooltip("Tile $%02X", static_cast<unsigned>(tile));
        if (sheet_canvas_.clicked(ImGuiMouseButton_Left)) {
            selection.tile = tile;
        }
    }
    const int tile = static_cast<int>(selection.tile);
    sheet_canvas_.outline(
        {tile % kSheetColumns, tile / kSheetColumns}, 1, 1, IM_COL32(255, 255, 0, 255)
    );
}

void ChrEditor::draw_tools(AssetWorkspace& workspace) {
    const std::size_t tile = workspace.selection.bank * kTilesPerBank + workspace.selection.tile;
    const auto change = [&](auto&& edit) {
        workspace.chr.change([&](ChrAsset& chr) {
            set_tile_pixels(chr, tile, edit(tile_pixels(chr, tile)));
        });
    };
    if (ImGui::RadioButton("Pen", tool_ == Tool::pen)) {
        tool_ = Tool::pen;
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Fill", tool_ == Tool::fill)) {
        tool_ = Tool::fill;
    }
    ImGui::SameLine();
    if (ImGui::Button("Flip H")) {
        change(flipped_horizontally);
    }
    ImGui::SameLine();
    if (ImGui::Button("Flip V")) {
        change(flipped_vertically);
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear")) {
        change([](const TilePixels&) { return TilePixels{}; });
    }
    ImGui::SameLine();
    if (ImGui::Button("Copy")) {
        clipboard_ = tile_pixels(workspace.chr.value(), tile);
    }
    ImGui::SameLine();
    if (button_if(clipboard_.has_value(), "Paste") && clipboard_) {
        change([this](const TilePixels&) { return *clipboard_; });
    }
}

void ChrEditor::draw_canvas(AssetWorkspace& workspace) {
    Selection& selection = workspace.selection;
    const std::size_t tile = selection.bank * kTilesPerBank + selection.tile;
    const float cell = std::floor(ImGui::GetFontSize() * 2.2F);
    canvas_.begin("canvas", kTileSize, kTileSize, cell);
    const auto index = [](GridPoint p) { return static_cast<std::size_t>(p.y * kTileSize + p.x); };
    if (tool_ == Tool::pen) {
        canvas_.stroke(ImGuiMouseButton_Left, [&](GridPoint p) {
            workspace.chr.change([&](ChrAsset& chr) {
                TilePixels pixels = tile_pixels(chr, tile);
                pixels[index(p)] = selection.color;
                set_tile_pixels(chr, tile, pixels);
            });
        });
    } else if (canvas_.hovered() && canvas_.clicked(ImGuiMouseButton_Left)) {
        workspace.chr.change([&](ChrAsset& chr) {
            TilePixels pixels = tile_pixels(chr, tile);
            flood_fill(pixels, canvas_.hovered()->x, canvas_.hovered()->y, selection.color);
            set_tile_pixels(chr, tile, pixels);
        });
    }
    canvas_.stroke(ImGuiMouseButton_Right, [&](GridPoint p) {
        selection.color = tile_pixels(workspace.chr.value(), tile)[index(p)];
    });

    const TilePixels pixels = tile_pixels(workspace.chr.value(), tile);
    const auto colors = workspace.colors(selection.sprites, selection.sub_palette);
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    for (int y = 0; y < kTileSize; ++y) {
        for (int x = 0; x < kTileSize; ++x) {
            draw_list->AddRectFilled(
                canvas_.corner(x, y), canvas_.corner(x + 1, y + 1),
                master_color(colors[pixels[index({x, y})]])
            );
        }
    }
    canvas_.grid_lines(1, IM_COL32(128, 128, 128, 90));
    canvas_.grid_lines(4, IM_COL32(160, 160, 160, 160));
    if (const auto hovered = canvas_.hovered()) {
        canvas_.outline(*hovered, 1, 1, IM_COL32_WHITE);
    }
}

void ChrEditor::draw_preview(AssetWorkspace& workspace) {
    const std::size_t selected = workspace.selection.tile;
    const auto column_uv = [](std::size_t tile) {
        return ImVec2(
            static_cast<float>(tile % kSheetColumns) / kSheetColumns,
            static_cast<float>(tile / kSheetColumns) / kSheetColumns
        );
    };
    const auto draw_tile = [&](std::size_t tile, float scale) {
        const ImVec2 uv = column_uv(tile);
        const float size = scale * static_cast<float>(kTileSize);
        pixel_image(
            sheet_, ImVec2(size, size), uv,
            ImVec2(uv.x + 1.0F / kSheetColumns, uv.y + 1.0F / kSheetColumns)
        );
    };
    ImGui::BeginGroup();
    ImGui::Checkbox("8x16", &tall_);
    help_marker("Tall sprites consist of an even tile and the one after it.");
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetFontSize(), 0.0F));
    const std::size_t first = tall_ ? selected & ~std::size_t{1} : selected;
    for (const float scale : {2.0F, 4.0F, 8.0F}) {
        ImGui::BeginGroup();
        draw_tile(first, scale);
        if (tall_) {
            draw_tile(first + 1U, scale);
        }
        ImGui::EndGroup();
        ImGui::SameLine();
    }
    ImGui::NewLine();
    ImGui::PopStyleVar();
    // Seams only show when a tile repeats.
    if (!tall_) {
        ImGui::TextDisabled("Repeated");
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0F, 0.0F));
        for (int i = 0; i < 9; ++i) {
            draw_tile(selected, 4.0F);
            if (i % 3 != 2) {
                ImGui::SameLine();
            }
        }
        ImGui::PopStyleVar();
    }
    ImGui::Spacing();
    ImGui::TextDisabled(
        "Tile $%02X\nLeft: draw\nRight: pick a color", static_cast<unsigned>(selected)
    );
    ImGui::EndGroup();
}

} // namespace fes::host
