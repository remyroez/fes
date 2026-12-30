#include "editor_suite.hpp"

#include <imgui_internal.h> // To find out which window has the focus.

#include <algorithm>
#include <utility>

namespace fes::host {

namespace {

constexpr std::array<const char*, kAssetKindCount> kEditorWindows = {
    kPaletteEditorWindow, kChrEditorWindow, kTilemapEditorWindow, kSfxEditorWindow, kBgmEditorWindow,
};
constexpr std::array<const char*, kAssetKindCount + 1U> kDockedWindows = {
    kPaletteEditorWindow, kChrEditorWindow, kTilemapEditorWindow,
    kSfxEditorWindow,     kBgmEditorWindow, kPackagerWindow,
};
constexpr const char* kUnsavedPopup = "Unsaved assets";
constexpr const char* kErrorPopup = "Workspace";

std::vector<FileFilter> workspace_filters() {
    return {{std::string("FES workspaces (.") + kWorkspaceExtension + ")",
             std::string(kWorkspaceExtension) + ";json"}};
}

} // namespace

EditorSuite::EditorSuite(SDL_Renderer* renderer, FileDialogs& dialogs)
    : context_{
          workspace_, dialogs, preview_,
          [this](AssetKind kind, const std::string& path) {
              request({.kind = Action::Kind::open_asset, .path = path, .asset = kind});
          }
      },
      palette_editor_(renderer),
      chr_editor_(renderer),
      tilemap_editor_(renderer) {}

void EditorSuite::update(std::uint64_t elapsed_ns, const Settings& settings) {
    preview_.update(elapsed_ns, settings);
}

std::span<const char* const> EditorSuite::docked_windows() const {
    return kDockedWindows;
}

void EditorSuite::reset_textures() {
    palette_editor_.reset_textures();
    chr_editor_.reset_textures();
    tilemap_editor_.reset_textures();
}

AssetFiles& EditorSuite::files(AssetKind kind) {
    switch (kind) {
    case AssetKind::palette:
        return palette_editor_.files();
    case AssetKind::chr:
        return chr_editor_.files();
    case AssetKind::tilemap:
        return tilemap_editor_.files();
    case AssetKind::sfx:
        return sfx_editor_.files();
    default:
        return bgm_editor_.files();
    }
}

/* ---- Workspace files ---- */

bool EditorSuite::open_file(const std::string& path) {
    if (is_workspace_path(path)) {
        request({.kind = Action::Kind::open_workspace, .path = path});
        return true;
    }
    if (const std::optional<AssetKind> kind = asset_kind_of_path(path)) {
        context_.open_asset(*kind, path);
        return true;
    }
    return false;
}

bool EditorSuite::may_quit() {
    const Action quit{.kind = Action::Kind::quit, .path = {}};
    if (!would_lose_changes(quit)) {
        return true;
    }
    if (std::ranges::find(questions_, Action::Kind::quit, &Action::kind) == questions_.end()) {
        questions_.push_back(quit);
    }
    return false;
}

bool EditorSuite::would_lose_changes(const Action& action) const {
    if (action.kind != Action::Kind::open_asset) {
        return workspace_.is_dirty();
    }
    return workspace_.with(action.asset, [](const auto& document) { return document.is_dirty(); });
}

void EditorSuite::request(Action action) {
    if (would_lose_changes(action)) {
        questions_.push_back(std::move(action));
    } else {
        perform(action);
    }
}

void EditorSuite::perform(const Action& action) {
    switch (action.kind) {
    case Action::Kind::new_workspace:
        preview_.stop();
        workspace_ = AssetWorkspace();
        break;
    case Action::Kind::open_workspace:
        load_workspace(action.path);
        break;
    case Action::Kind::open_asset:
        files(action.asset).open(context_, action.path);
        show(action.asset);
        break;
    case Action::Kind::quit:
        request_quit_ = true;
        break;
    }
}

void EditorSuite::save_before(const Action& action) {
    const auto then = [this, action] { perform(action); };
    if (action.kind == Action::Kind::open_asset) {
        show(action.asset); // It shows why saving fails.
        files(action.asset).save(context_, then);
    } else {
        save_workspace(false, then);
    }
}

void EditorSuite::load_workspace(const std::string& path) {
    if (const IoResult result = workspace_.load(path); !result.ok()) {
        error_ = "Cannot open " + file_name(path) + ": " + result.message;
        return;
    }
    preview_.stop();
}

void EditorSuite::save_workspace(bool ask, std::function<void()> then) {
    const auto save_to = [this](const std::string& path) {
        const IoResult result = workspace_.save(path);
        if (!result.ok()) {
            error_ = "Cannot save the workspace: " + result.message;
        }
        return result.ok();
    };
    if (!ask && !workspace_.path.empty()) {
        if (save_to(workspace_.path) && then) {
            then();
        }
        return;
    }
    context_.dialogs.show({
        .save = true,
        .filters = workspace_filters(),
        .default_path = workspace_.path.empty() ? std::string("untitled.") + kWorkspaceExtension
                                                : workspace_.path,
        .done =
            [this, save_to, then = std::move(then)](const std::string& chosen) {
                const std::array<std::string, 2> accepted = {kWorkspaceExtension, "json"};
                std::string problem;
                const std::string path = complete_path(chosen, accepted, problem);
                if (!problem.empty()) {
                    error_ = problem;
                } else if (save_to(path) && then) {
                    then();
                }
            },
    });
}

/* ---- Drawing ---- */

void EditorSuite::draw_menus() {
    if (ImGui::BeginMenu("Editors")) {
        for (std::size_t i = 0; i < kEditorWindows.size(); ++i) {
            ImGui::MenuItem(kEditorWindows[i], nullptr, &open_[i]);
        }
        ImGui::Separator();
        if (ImGui::MenuItem("New Workspace")) {
            request({.kind = Action::Kind::new_workspace, .path = {}});
        }
        if (ImGui::MenuItem("Open Workspace...")) {
            context_.dialogs.show({
                .save = false,
                .filters = workspace_filters(),
                .default_path = workspace_.path,
                .done =
                    [this](const std::string& path) {
                        request({.kind = Action::Kind::open_workspace, .path = path});
                    },
            });
        }
        if (ImGui::MenuItem("Save Workspace")) {
            save_workspace(false);
        }
        if (ImGui::MenuItem("Save Workspace As...")) {
            save_workspace(true);
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Tools")) {
        ImGui::MenuItem("Package .fes.png...", nullptr, &packager_open_);
        ImGui::EndMenu();
    }
}

void EditorSuite::draw(const Session& session, ShellRequests& requests) {
    const auto draw_if_open = [this](AssetKind kind, auto&& draw_window) {
        bool& open = open_[static_cast<std::size_t>(kind)];
        if (open) {
            draw_window(&open);
        }
    };
    // The palette and the tiles first: the others show their changes in the same frame.
    draw_if_open(AssetKind::palette, [&](bool* open) { palette_editor_.draw(context_, open); });
    draw_if_open(AssetKind::chr, [&](bool* open) { chr_editor_.draw(context_, open); });
    draw_if_open(AssetKind::tilemap, [&](bool* open) { tilemap_editor_.draw(context_, open); });
    draw_if_open(AssetKind::sfx, [&](bool* open) { sfx_editor_.draw(context_, session, open); });
    draw_if_open(AssetKind::bgm, [&](bool* open) { bgm_editor_.draw(context_, session, open); });
    if (packager_open_) {
        packager_.draw(context_, requests, &packager_open_);
    }
    draw_dialogs(requests);
    // Including the popups that belong to them.
    focused_ = !questions_.empty() || !error_.empty();
    ImGuiWindow* focused = ImGui::GetCurrentContext()->NavWindow;
    for (const char* name : kDockedWindows) {
        ImGuiWindow* window = ImGui::FindWindowByName(name);
        focused_ = focused_ || (window != nullptr && window->Active && focused != nullptr &&
                                ImGui::IsWindowChildOf(focused, window, true, false));
    }
    if (!ImGui::IsAnyMouseDown() && !ImGui::IsAnyItemActive()) {
        workspace_.end_strokes();
    }
}

void EditorSuite::draw_question() {
    // An earlier answer may have settled it.
    while (!questions_.empty() && !would_lose_changes(questions_.front())) {
        const Action action = std::move(questions_.front());
        questions_.pop_front();
        perform(action);
    }
    if (!questions_.empty() && !ImGui::IsPopupOpen(kUnsavedPopup)) {
        ImGui::OpenPopup(kUnsavedPopup);
    }
    ImGui::SetNextWindowPos(
        ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5F, 0.5F)
    );
    if (!ImGui::BeginPopupModal(kUnsavedPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    if (questions_.empty()) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    const Action action = questions_.front();
    const bool one_asset = action.kind == Action::Kind::open_asset;
    if (one_asset) {
        ImGui::Text(
            "Opening %s replaces the %s, which has unsaved changes.",
            file_name(action.path).c_str(), asset_kind_info(action.asset).name
        );
    } else {
        ImGui::TextUnformatted("The editors contain changes that are not saved in the workspace.");
    }
    const bool save = ImGui::Button(one_asset ? "Save" : "Save Workspace");
    ImGui::SameLine();
    const bool lose = ImGui::Button("Lose Changes");
    ImGui::SameLine();
    const bool cancel = ImGui::Button("Cancel");
    if (save || lose || cancel) {
        questions_.pop_front();
        ImGui::CloseCurrentPopup(); // The next question opens it again.
        if (save) {
            save_before(action);
        } else if (lose) {
            perform(action);
        }
    }
    ImGui::EndPopup();
}

void EditorSuite::draw_dialogs(ShellRequests& requests) {
    draw_question();
    if (!error_.empty() && questions_.empty() && !ImGui::IsPopupOpen(kErrorPopup)) {
        ImGui::OpenPopup(kErrorPopup);
    }
    ImGui::SetNextWindowPos(
        ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5F, 0.5F)
    );
    if (ImGui::BeginPopupModal(kErrorPopup, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 32.0F);
        ImGui::TextUnformatted(error_.c_str());
        ImGui::PopTextWrapPos();
        if (ImGui::Button("OK")) {
            error_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    requests.quit = std::exchange(request_quit_, false);
}

} // namespace fes::host
