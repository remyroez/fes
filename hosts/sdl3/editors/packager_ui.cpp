#include "packager_ui.hpp"

#include "file_io.hpp"
#include "packager.hpp"

#include <array>
#include <cstdio>
#include <utility>

namespace fes::host {

namespace {

// Replaces .wasm or .fes by .fes.png.
std::string suggested_output(const std::string& input) {
    std::filesystem::path path = path_from_utf8(input);
    path.replace_extension(".fes.png");
    return path_to_utf8(path);
}

void property(const char* name, const std::string& value) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", name);
    ImGui::TableNextColumn();
    ImGui::PushTextWrapPos(0.0F);
    ImGui::TextUnformatted(value.empty() ? "-" : value.c_str());
    ImGui::PopTextWrapPos();
}

} // namespace

void PackagerUi::set_input(const std::string& path) {
    input_ = path;
    inspected_ = path;
    if (output_is_automatic_) {
        output_.clear(); // Never the file of another cartridge.
    }
    info_.reset();
    packaged_.clear();
    status_.clear();
    fes_cart_info_t info{};
    IoResult result = inspect_cartridge(path, info);
    if (result.ok() && info.format != FES_CART_FORMAT_WASM) {
        result = IoResult::failure("This is already a PNG image. Choose a .wasm or .fes file.");
    }
    if (result.ok()) {
        info_ = info;
        if (output_is_automatic_) {
            output_ = suggested_output(path);
        }
    }
    input_status_.show(result, "");
}

void PackagerUi::set_output(const std::string& path) {
    std::string problem;
    const std::string name = complete_path(path, std::array<std::string, 2>{"fes.png", "png"}, problem);
    if (problem.empty()) {
        output_ = name;
        output_is_automatic_ = false;
        status_.clear();
    } else {
        status_.show_error(problem);
    }
}

void PackagerUi::package() {
    if (input_ != inspected_) {
        set_input(std::string(input_)); // Typing has not ended yet.
    }
    if (!info_ || output_.empty()) {
        return;
    }
    fes_cart_info_t info{};
    const IoResult result = package_cartridge(input_, cover_, output_, info);
    if (result.ok()) {
        info_ = info;
        packaged_ = output_;
    }
    status_.show(result, "Packaged " + output_);
}

void PackagerUi::draw_metadata() const {
    if (!info_ || !ImGui::BeginTable("metadata", 2, ImGuiTableFlags_SizingFixedFit)) {
        return;
    }
    ImGui::TableSetupColumn("name");
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
    std::string hash;
    for (const std::uint8_t byte : info_->sha256) {
        std::array<char, 3> text{};
        (void)std::snprintf(text.data(), text.size(), "%02x", unsigned{byte});
        hash += text.data();
    }
    property("Title", single_line(info_->title));
    property("Author", single_line(info_->author));
    property("Version", single_line(info_->version));
    property("ID", single_line(info_->key));
    property("Program", std::to_string(info_->wasm_size) + " bytes");
    property("Save data", std::to_string(info_->save_bytes) + " bytes");
    property("SHA-256", hash);
    ImGui::EndTable();
}

void PackagerUi::draw(EditorContext& context, ShellRequests& requests, bool* open) {
    ImGui::SetNextWindowSize(ImVec2(640.0F, 420.0F), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(kPackagerWindow, open)) {
        ImGui::End();
        return;
    }
    // A path that can be typed, and a button for the dialog. Returns whether it has changed, and
    // whether typing has ended.
    const auto path_row = [&](const char* name, std::string& path, FileRequest request) {
        ImGui::PushID(name);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(name);
        ImGui::SameLine(ImGui::GetFontSize() * 6.0F);
        ImGui::SetNextItemWidth(-ImGui::GetFontSize() * 6.0F);
        const bool typed = input_text("##path", path, 4096);
        const bool finished = ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SameLine();
        if (ImGui::Button("Browse...")) {
            context.dialogs.show(std::move(request));
        }
        ImGui::PopID();
        return std::pair(typed, finished);
    };
    if (path_row(
            "Cartridge", input_,
            {.save = false,
             .filters = {{"WebAssembly cartridges (.wasm, .fes)", "wasm;fes"}, {"All files", "*"}},
             .default_path = input_,
             .done = [this](const std::string& path) { set_input(path); }}
        ).second) {
        set_input(std::string(input_));
    }
    input_status_.draw();
    (void)path_row(
        "Cover", cover_,
        {.save = false,
         .filters = {{"PNG images (.png)", "png"}},
         .default_path = cover_,
         .done = [this](const std::string& path) { set_cover(path); }}
    );
    if (cover_.empty()) {
        ImGui::TextDisabled("Without a cover, the image shows the built-in label.");
    }
    const auto [output_typed, output_finished] = path_row(
        "Output", output_,
        {.save = true,
         .filters = {{"FES cartridges (.fes.png)", "fes.png;png"}},
         .default_path = output_,
         .done = [this](const std::string& path) { set_output(path); }}
    );
    if (output_typed) {
        output_is_automatic_ = false;
    }
    if (output_finished && output_.empty()) {
        output_is_automatic_ = true; // Emptied: back to the suggestion.
        output_ = info_ ? suggested_output(input_) : std::string();
    }
    ImGui::Spacing();
    if (button_if(info_.has_value() && !output_.empty(), "Package")) {
        package();
    }
    ImGui::SameLine();
    if (button_if(!packaged_.empty(), "Play It")) {
        requests.open_cartridge = packaged_;
    }
    status_.draw();
    ImGui::SeparatorText("Cartridge");
    draw_metadata();
    ImGui::End();
}

} // namespace fes::host
