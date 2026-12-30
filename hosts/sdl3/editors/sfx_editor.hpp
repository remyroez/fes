#pragma once

#include "sound_ui.hpp"

namespace fes::host {

inline constexpr const char* kSfxEditorWindow = "SFX Editor";

// Sound effects as lists of commands for each channel.
class SfxEditor {
public:
    void draw(EditorContext& context, const Session& session, bool* open);
    [[nodiscard]] AssetFiles& files() { return files_; }

private:
    void draw_player(EditorContext& context);
    void draw_channels(EditorContext& context, const Session& session);

    AssetFiles files_{AssetKind::sfx};
    StreamEditor stream_editor_;
    SampleSource samples_;
    std::size_t selected_ = 0;
    bool play_changes_ = true;
    bool changed_ = false; // Since the last time it was played.
};

} // namespace fes::host
