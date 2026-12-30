#include "editor_ui.hpp"

#include "file_io.hpp"

#include <SDL3/SDL_stdinc.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cmath>
#include <system_error>

namespace fes::host {

namespace {

bool has_extension(const std::string& path, const std::string& extension) {
    const std::string ending = "." + extension;
    return path.size() > ending.size() &&
           SDL_strcasecmp(path.c_str() + (path.size() - ending.size()), ending.c_str()) == 0;
}

} // namespace

/* ---- Messages ---- */

void StatusLine::show(const IoResult& result, const std::string& success) {
    text_ = result.ok() ? success : result.message;
    is_error_ = !result.ok();
}

void StatusLine::show_error(std::string text) {
    text_ = std::move(text);
    is_error_ = true;
}

void StatusLine::draw() const {
    if (text_.empty()) {
        return;
    }
    ImGui::PushStyleColor(
        ImGuiCol_Text, is_error_ ? IM_COL32(255, 120, 120, 255) : IM_COL32(150, 210, 150, 255)
    );
    ImGui::PushTextWrapPos(0.0F);
    ImGui::TextUnformatted(text_.data(), text_.data() + text_.size());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}

/* ---- Files ---- */

std::string file_name(const std::string& path) {
    return path_to_utf8(path_from_utf8(path).filename());
}

std::string complete_path(
    const std::string& path,
    std::span<const std::string> accepted,
    std::string& problem
) {
    problem.clear();
    for (const std::string& extension : accepted) {
        if (has_extension(path, extension)) {
            return path;
        }
    }
    std::string result = path + "." + accepted.front();
    std::error_code error;
    if (std::filesystem::exists(path_from_utf8(result), error)) {
        problem = file_name(result) + " exists already. Choose it in the dialog to replace it.";
    }
    return result;
}

void AssetFiles::open(EditorContext& context, const std::string& path) {
    status_.show(context.workspace.load_asset(kind_, path), "Opened " + file_name(path));
}

void AssetFiles::ask_to_open(EditorContext& context) {
    const AssetKindInfo& info = asset_kind_info(kind_);
    const std::string extension = info.extension;
    context.dialogs.show({
        .save = false,
        // "json" as well, because some systems only compare what follows the last period.
        .filters =
            {{std::string(info.name) + " (." + extension + ", ." + extension + ".json)",
              extension + ";" + extension + ".json;json"},
             {"All files", "*"}},
        .default_path = {},
        .done = [this, &context](const std::string& path) { context.open_asset(kind_, path); },
    });
}

bool AssetFiles::save_to(EditorContext& context, const std::string& path) {
    const IoResult result = context.workspace.save_asset(kind_, path);
    status_.show(result, "Saved " + file_name(path));
    return result.ok();
}

void AssetFiles::ask_to_save(
    EditorContext& context,
    bool as_json,
    const std::function<void()>& then
) {
    const AssetKindInfo& info = asset_kind_info(kind_);
    const std::string binary = info.extension;
    const std::string extension = as_json ? binary + ".json" : binary;
    const std::string current =
        context.workspace.with(kind_, [](const auto& document) { return document.path; });
    context.dialogs.show({
        .save = true,
        .filters = {{std::string(info.name) + " (." + extension + ")",
                     as_json ? extension + ";json" : extension}},
        .default_path = !current.empty() && is_json_path(current) == as_json
                            ? current
                            : "untitled." + extension,
        .done =
            [this, &context, as_json, extension, then](const std::string& chosen) {
                const std::array<std::string, 2> accepted = {
                    extension, as_json ? "json" : extension,
                };
                std::string problem;
                const std::string path = complete_path(chosen, accepted, problem);
                if (!problem.empty()) {
                    status_.show_error(problem);
                    return;
                }
                if (save_to(context, path) && then) {
                    then();
                }
            },
    });
}

void AssetFiles::save(EditorContext& context, const std::function<void()>& then) {
    const std::string path =
        context.workspace.with(kind_, [](const auto& document) { return document.path; });
    // A sound that was opened from a binary has names and rows now, which a binary would lose.
    if (path.empty() ||
        ((kind_ == AssetKind::sfx || kind_ == AssetKind::bgm) && !is_json_path(path))) {
        ask_to_save(context, true, then);
        return;
    }
    if (save_to(context, path) && then) {
        then();
    }
}

void AssetFiles::ask_to_export(EditorContext& context) {
    const auto language = static_cast<std::size_t>(language_);
    const std::string extension = kSourceExtensions[language];
    context.dialogs.show({
        .save = true,
        .filters = {{std::string(kSourceLanguageNames[language]) + " (." + extension + ")",
                     extension},
                    {"All files", "*"}},
        .default_path = symbol_ + "." + extension,
        .done =
            [this, &context, language, extension, symbol = symbol_](const std::string& chosen) {
                std::string problem;
                std::string path = chosen;
                if (!path_from_utf8(chosen).has_extension()) {
                    path = complete_path(chosen, std::array{extension}, problem);
                }
                if (!problem.empty()) {
                    status_.show_error(problem);
                    return;
                }
                status_.show(
                    context.workspace.export_source(
                        kind_, static_cast<language_t>(language), symbol, path
                    ),
                    "Exported " + file_name(path)
                );
            },
    });
}

void AssetFiles::draw_export_popup(EditorContext& context) {
    constexpr const char* kPopup = "Export Source";
    if (std::exchange(open_export_, false)) {
        if (symbol_.empty()) {
            symbol_ = std::string(asset_kind_info(kind_).extension) + "_data";
        }
        ImGui::OpenPopup(kPopup);
    }
    if (!ImGui::BeginPopupModal(kPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    ImGui::TextUnformatted("The binary as an array for your cartridge's source code.");
    ImGui::Combo(
        "Language", &language_, kSourceLanguageNames.data(),
        static_cast<int>(kSourceLanguageNames.size())
    );
    input_text("Name", symbol_, 128);
    const char* problem = name_problem(static_cast<language_t>(language_), symbol_.c_str());
    if (problem != nullptr) {
        ImGui::TextDisabled("This name %s", problem);
    } else {
        ImGui::TextDisabled(" ");
    }
    if (button_if(problem == nullptr, "Export...")) {
        ask_to_export(context);
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void AssetFiles::draw(EditorContext& context) {
    context.workspace.with(kind_, [&](auto& document) {
        if (ImGui::BeginMenuBar()) {
            if (ImGui::BeginMenu("File")) {
                if (ImGui::MenuItem("Open...")) {
                    ask_to_open(context);
                }
                if (ImGui::MenuItem("Save", "Ctrl+S")) {
                    save(context);
                }
                if (ImGui::MenuItem("Save as JSON...")) {
                    ask_to_save(context, true);
                }
                if (ImGui::MenuItem("Save as Binary...")) {
                    ask_to_save(context, false);
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Export Source Array...")) {
                    open_export_ = true;
                }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Edit")) {
                if (ImGui::MenuItem("Undo", "Ctrl+Z", false, document.can_undo())) {
                    document.undo();
                }
                if (ImGui::MenuItem("Redo", "Ctrl+Y", false, document.can_redo())) {
                    document.redo();
                }
                ImGui::EndMenu();
            }
            const std::string name =
                (document.path.empty() ? std::string("untitled") : file_name(document.path)) +
                (document.is_dirty() ? " *" : "");
            ImGui::TextDisabled("%s", name.c_str());
            ImGui::EndMenuBar();
        }
        // ImGui uses Command instead of Ctrl on macOS.
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, ImGuiInputFlags_Repeat)) {
            document.undo();
        }
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, ImGuiInputFlags_Repeat) ||
            ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, ImGuiInputFlags_Repeat)) {
            document.redo();
        }
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S)) {
            save(context);
        }
    });
    context.workspace.clamp_selection();
    draw_export_popup(context);
    status_.draw();
}

/* ---- Widgets ---- */

ImU32 master_color(std::uint8_t index) {
    const std::uint32_t rgb = fes_palette_rgb888[index % FES_PALETTE_SIZE];
    return IM_COL32((rgb >> 16U) & 0xFFU, (rgb >> 8U) & 0xFFU, rgb & 0xFFU, 255);
}

bool color_button(const char* id, std::uint8_t color, float size, bool selected) {
    const bool pressed = ImGui::ColorButton(
        id, ImGui::ColorConvertU32ToFloat4(master_color(color)),
        ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(size, size)
    );
    ImGui::SetItemTooltip(
        "$%02X  #%06" PRIX32, unsigned{color}, fes_palette_rgb888[color % FES_PALETTE_SIZE]
    );
    if (selected) {
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        ImDrawList* draw_list = ImGui::GetWindowDrawList();
        draw_list->AddRect(min, max, IM_COL32_BLACK, 0.0F, 4.0F);
        draw_list->AddRect(min, max, IM_COL32_WHITE, 0.0F, 2.0F);
    }
    return pressed;
}

void draw_palette_selector(AssetWorkspace& workspace, bool with_colors) {
    Selection& selection = workspace.selection;
    const float size = ImGui::GetFrameHeight();
    ImGui::BeginGroup();
    for (const bool sprites : {false, true}) {
        for (std::size_t i = 0; i < FES_SUBPALETTE_COUNT; ++i) {
            const std::string name = (sprites ? "OBJ " : "BG ") + std::to_string(i);
            const bool selected = selection.sprites == sprites && selection.sub_palette == i;
            if (i != 0U) {
                ImGui::SameLine();
            }
            if (ImGui::RadioButton(name.c_str(), selected)) {
                selection.sprites = sprites;
                selection.sub_palette = i;
            }
        }
    }
    if (with_colors) {
        const auto colors = workspace.colors(selection.sprites, selection.sub_palette);
        for (std::size_t i = 0; i < colors.size(); ++i) {
            if (i != 0U) {
                ImGui::SameLine();
            }
            const std::string id = "##color" + std::to_string(i);
            if (color_button(id.c_str(), colors[i], size * 1.4F, selection.color == i)) {
                selection.color = static_cast<std::uint8_t>(i);
            }
        }
    }
    ImGui::EndGroup();
}

void draw_waveform(const SoundPreview& preview) {
    std::array<float, FES_AUDIO_FRAMES_PER_STEP> samples{};
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i] = static_cast<float>(preview.pcm()[i * FES_AUDIO_OUTPUT_CHANNELS]) / 32768.0F;
    }
    ImGui::PlotLines(
        "##waveform", samples.data(), static_cast<int>(samples.size()), 0, nullptr, -0.7F, 0.7F,
        ImVec2(ImGui::GetFontSize() * 14.0F, ImGui::GetFrameHeight() * 1.5F)
    );
}

bool input_text(const char* label, std::string& text, std::size_t max_bytes) {
    std::string edited = text;
    if (!ImGui::InputText(label, &edited) || edited == text || edited.size() > max_bytes) {
        return false;
    }
    text = std::move(edited);
    return true;
}

bool input_int(const char* label, int& value, int min, int max) {
    int edited = value;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0F);
    if (!ImGui::InputInt(label, &edited)) {
        return false;
    }
    edited = std::clamp(edited, min, max);
    return std::exchange(value, edited) != edited;
}

bool button_if(bool enabled, const char* label) {
    ImGui::BeginDisabled(!enabled);
    const bool pressed = ImGui::Button(label);
    ImGui::EndDisabled();
    return pressed;
}

void help_marker(const char* text) {
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    ImGui::SetItemTooltip("%s", text);
}

void pixel_image(const RgbaTexture& texture, ImVec2 size, ImVec2 uv_min, ImVec2 uv_max) {
    if (!texture.valid()) {
        ImGui::Dummy(size);
        return;
    }
    const ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    draw_list->AddCallback(platform.DrawCallback_SetSamplerNearest);
    ImGui::Image(texture.ref(), size, uv_min, uv_max);
    draw_list->AddCallback(platform.DrawCallback_SetSamplerLinear);
}

PatternPixels pattern_from(const ChrAsset& chr, std::size_t first_bank) {
    PatternPixels pattern{};
    for (std::size_t tile = 0; tile < FES_PATTERN_TABLE_TILES; ++tile) {
        std::ranges::copy(
            tile_pixels(chr, first_bank * kTilesPerBank + tile), &pattern[tile * FES_TILE_PIXELS]
        );
    }
    return pattern;
}

/* ---- GridCanvas ---- */

void GridCanvas::begin(const char* id, int columns, int rows, float cell) {
    min_ = ImGui::GetCursorScreenPos();
    cell_ = cell;
    columns_ = columns;
    rows_ = rows;
    ImGui::InvisibleButton(
        id, ImVec2(cell * static_cast<float>(columns), cell * static_cast<float>(rows)),
        ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight
    );
    const ImVec2 mouse = ImGui::GetMousePos();
    // The position is invalid, and huge, while there is no mouse.
    const auto to_cell = [cell](float offset) {
        return static_cast<int>(std::floor(std::clamp(offset / cell, -1000.0F, 1000.0F)));
    };
    mouse_ = {to_cell(mouse.x - min_.x), to_cell(mouse.y - min_.y)};
    hovered_.reset();
    if (ImGui::IsItemHovered()) {
        hovered_ = GridPoint{
            std::clamp(mouse_.x, 0, columns - 1), std::clamp(mouse_.y, 0, rows - 1)
        };
    }
    if (!ImGui::IsItemActive()) {
        last_.reset();
    }
}

bool GridCanvas::clicked(ImGuiMouseButton button) const {
    return hovered_.has_value() && ImGui::IsMouseClicked(button);
}

void GridCanvas::stroke(ImGuiMouseButton button, const std::function<void(GridPoint)>& visit) {
    if (!ImGui::IsItemActive() || !ImGui::IsMouseDown(button)) {
        return;
    }
    const GridPoint from = last_.value_or(mouse_);
    last_ = mouse_;
    for_each_on_line(from, mouse_, [&](GridPoint p) {
        if (p.x >= 0 && p.y >= 0 && p.x < columns_ && p.y < rows_) {
            visit(p);
        }
    });
}

ImVec2 GridCanvas::corner(int column, int row) const {
    return {min_.x + cell_ * static_cast<float>(column), min_.y + cell_ * static_cast<float>(row)};
}

void GridCanvas::outline(GridPoint cell, int columns, int rows, ImU32 color) const {
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    const ImVec2 min = corner(cell.x, cell.y);
    const ImVec2 max = corner(cell.x + columns, cell.y + rows);
    draw_list->AddRect(min, max, IM_COL32_BLACK, 0.0F, 3.0F);
    draw_list->AddRect(min, max, color, 0.0F, 1.0F);
}

void GridCanvas::grid_lines(int every, ImU32 color) const {
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    for (int x = 0; x <= columns_; x += every) {
        draw_list->AddLine(corner(x, 0), corner(x, rows_), color);
    }
    for (int y = 0; y <= rows_; y += every) {
        draw_list->AddLine(corner(0, y), corner(columns_, y), color);
    }
}

} // namespace fes::host
