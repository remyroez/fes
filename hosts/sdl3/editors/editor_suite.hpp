#pragma once

// The asset editors and tools of the desktop host, connected to the shell's menus.

#include "bgm_editor.hpp"
#include "chr_editor.hpp"
#include "packager_ui.hpp"
#include "palette_editor.hpp"
#include "sfx_editor.hpp"
#include "shell_extension.hpp"
#include "tilemap_editor.hpp"

#include <deque>
#include <functional>

namespace fes::host {

class EditorSuite final : public ShellExtension {
public:
    // Both must outlive the suite. Throws std::runtime_error.
    EditorSuite(SDL_Renderer* renderer, FileDialogs& dialogs);

    void update(std::uint64_t elapsed_ns, const Settings& settings) override;
    void draw_menus() override;
    void draw(const Session& session, ShellRequests& requests) override;
    [[nodiscard]] std::span<const char* const> docked_windows() const override;
    [[nodiscard]] bool wants_keyboard() const override { return focused_; }
    [[nodiscard]] bool open_file(const std::string& path) override;
    [[nodiscard]] bool may_quit() override;
    void reset_textures() override;

    // For tests.
    void show(AssetKind kind) { open_[static_cast<std::size_t>(kind)] = true; }
    void show_packager() { packager_open_ = true; }
    [[nodiscard]] AssetWorkspace& workspace() { return workspace_; }
    [[nodiscard]] SoundPreview& preview() { return preview_; }
    [[nodiscard]] const ChrEditor& chr_editor() const { return chr_editor_; }
    [[nodiscard]] const TilemapEditor& tilemap_editor() const { return tilemap_editor_; }
    [[nodiscard]] const BgmEditor& bgm_editor() const { return bgm_editor_; }
    [[nodiscard]] PackagerUi& packager() { return packager_; }

private:
    // Something that replaces assets, or ends the program.
    struct Action {
        enum class Kind { new_workspace, open_workspace, open_asset, quit };
        Kind kind;
        std::string path;                   // open_*
        AssetKind asset = AssetKind::palette; // open_asset
    };

    [[nodiscard]] bool would_lose_changes(const Action& action) const;
    // Does it now, or after the user has saved the changes or agreed to lose them.
    void request(Action action);
    void perform(const Action& action);
    void save_before(const Action& action);
    void draw_question();
    void load_workspace(const std::string& path);
    void save_workspace(bool ask, std::function<void()> then = {});
    void draw_dialogs(ShellRequests& requests);
    [[nodiscard]] AssetFiles& files(AssetKind kind);

    AssetWorkspace workspace_;
    SoundPreview preview_;
    EditorContext context_;

    PaletteEditor palette_editor_;
    ChrEditor chr_editor_;
    TilemapEditor tilemap_editor_;
    SfxEditor sfx_editor_;
    BgmEditor bgm_editor_;
    PackagerUi packager_;
    std::array<bool, kAssetKindCount> open_{};
    bool packager_open_ = false;
    bool focused_ = false;

    std::deque<Action> questions_; // Actions that wait for a decision about unsaved changes.
    std::string error_;                // Of a workspace file.
    bool request_quit_ = false;
};

} // namespace fes::host
