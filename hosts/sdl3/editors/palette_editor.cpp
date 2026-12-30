#include "palette_editor.hpp"

namespace fes::host {

namespace {

// The color that the selection points to. All palettes share color 0, the backdrop.
std::uint8_t& selected_color(PaletteAsset& palette, const Selection& selection) {
    if (selection.color == 0U) {
        return palette.backdrop;
    }
    return (selection.sprites ? palette.obj : palette.bg)[selection.sub_palette]
                                                         [selection.color - 1U];
}

} // namespace

PaletteEditor::PaletteEditor(SDL_Renderer* renderer)
    : tiles_(renderer, static_cast<int>(kPatternTableSize), static_cast<int>(kPatternTableSize)),
      rgba_(kPatternRgbaBytes) {}

void PaletteEditor::reset_textures() {
    tiles_.reset();
}

void PaletteEditor::draw(EditorContext& context, bool* open) {
    ImGui::SetNextWindowSize(ImVec2(620.0F, 560.0F), ImGuiCond_FirstUseEver);
    if (ImGui::Begin(kPaletteEditorWindow, open, ImGuiWindowFlags_MenuBar)) {
        files_.draw(context);
        ImGui::SeparatorText("Palettes");
        draw_slots(context.workspace);
        ImGui::SeparatorText("Master palette");
        draw_master_palette(context.workspace);
        ImGui::SeparatorText("Preview");
        draw_preview(context.workspace);
    }
    ImGui::End();
}

void PaletteEditor::draw_slots(AssetWorkspace& workspace) {
    Selection& selection = workspace.selection;
    const float size = ImGui::GetFrameHeight() * 1.3F;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Backdrop");
    ImGui::SameLine();
    if (color_button("##backdrop", workspace.palette.value().backdrop, size, selection.color == 0U)) {
        selection.color = 0;
    }
    for (const bool sprites : {false, true}) {
        ImGui::BeginGroup();
        for (std::size_t i = 0; i < FES_SUBPALETTE_COUNT; ++i) {
            ImGui::PushID(static_cast<int>(i) + (sprites ? 10 : 0));
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%s %d", sprites ? "OBJ" : "BG ", static_cast<int>(i));
            const auto colors = workspace.colors(sprites, i);
            for (std::size_t color = 1; color < colors.size(); ++color) {
                ImGui::PushID(static_cast<int>(color));
                ImGui::SameLine();
                const bool selected = selection.sprites == sprites && selection.sub_palette == i &&
                                      selection.color == color;
                if (color_button("##slot", colors[color], size, selected)) {
                    selection.sprites = sprites;
                    selection.sub_palette = i;
                    selection.color = static_cast<std::uint8_t>(color);
                }
                ImGui::PopID();
            }
            ImGui::PopID();
        }
        ImGui::EndGroup();
        if (!sprites) {
            ImGui::SameLine(0.0F, size);
        }
    }
}

void PaletteEditor::draw_master_palette(AssetWorkspace& workspace) {
    constexpr int kColumns = 16;
    PaletteAsset palette = workspace.palette.value();
    const std::uint8_t current = selected_color(palette, workspace.selection);
    const float size = ImGui::GetFrameHeight() * 1.2F;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0F, 2.0F));
    for (int i = 0; i < static_cast<int>(FES_PALETTE_SIZE); ++i) {
        if (i % kColumns != 0) {
            ImGui::SameLine();
        }
        const std::string id = "##master" + std::to_string(i);
        const auto color = static_cast<std::uint8_t>(i);
        if (color_button(id.c_str(), color, size, color == current)) {
            workspace.palette.change([&](PaletteAsset& changed) {
                selected_color(changed, workspace.selection) = color;
            });
        }
    }
    ImGui::PopStyleVar();
    ImGui::Text(
        "%s: $%02X", workspace.selection.color == 0U ? "Backdrop" : "Selected color",
        unsigned{current}
    );
}

void PaletteEditor::draw_preview(AssetWorkspace& workspace) {
    const Selection& selection = workspace.selection;
    draw_pattern_table(
        pattern_from(workspace.chr.value(), selection.bank),
        workspace.colors(selection.sprites, selection.sub_palette),
        std::span<std::uint8_t, kPatternRgbaBytes>(rgba_)
    );
    tiles_.update(rgba_);
    // The selected bank is the first quarter of the pattern table.
    const float scale = std::max(1.0F, std::floor(ImGui::GetFontSize() / 5.0F));
    pixel_image(tiles_, ImVec2(128.0F * scale, 32.0F * scale), ImVec2(0.0F, 0.0F), ImVec2(1.0F, 0.25F));
    ImGui::TextDisabled(
        "CHR bank %d in %s %d", static_cast<int>(selection.bank), selection.sprites ? "OBJ" : "BG",
        static_cast<int>(selection.sub_palette)
    );
}

} // namespace fes::host
