#include "sfx_editor.hpp"

#include <algorithm>

namespace fes::host {

void SfxEditor::draw(EditorContext& context, const Session& session, bool* open) {
    ImGui::SetNextWindowSize(ImVec2(760.0F, 560.0F), ImGuiCond_FirstUseEver);
    if (ImGui::Begin(kSfxEditorWindow, open, ImGuiWindowFlags_MenuBar)) {
        files_.draw(context);
        draw_sound_list(context.workspace.sfx, selected_);
        draw_player(context);
        const std::uint64_t before = context.workspace.sfx.revision();
        draw_channels(context, session);
        changed_ = changed_ || context.workspace.sfx.revision() != before;
    }
    ImGui::End();
}

void SfxEditor::draw_player(EditorContext& context) {
    const auto play = [&] {
        const Sound& sound = context.workspace.sfx.value().sounds[selected_];
        files_.status().show(context.preview.play(FES_SOUND_SFX, sound), "");
    };
    if (ImGui::Button("Play")) {
        play();
    }
    ImGui::SameLine();
    if (button_if(context.preview.is_playing(), "Stop")) {
        context.preview.stop();
    }
    ImGui::SameLine();
    ImGui::Checkbox("Play changes", &play_changes_);
    ImGui::SameLine();
    draw_waveform(context.preview);
    // Once the mouse is released, not for every step of a slider.
    if (changed_ && !ImGui::IsAnyItemActive()) {
        changed_ = false;
        if (play_changes_) {
            play();
        }
    }
}

void SfxEditor::draw_channels(EditorContext& context, const Session& session) {
    Document<SoundAsset>& document = context.workspace.sfx;
    if (!ImGui::BeginTabBar("channels")) {
        return;
    }
    for (std::size_t channel = 0; channel < FES_APU_CHANNEL_COUNT; ++channel) {
        const auto& streams = document.value().sounds[selected_].channels;
        const bool used = streams[channel].has_value();
        const std::string label =
            std::string(kChannelNames[channel]) + (used ? " *" : "") + "###" + kChannelKeys[channel];
        if (!ImGui::BeginTabItem(label.c_str())) {
            continue;
        }
        const auto used_count = std::ranges::count_if(
            streams, [](const auto& stream) { return stream.has_value(); }
        );
        bool use = used;
        ImGui::BeginDisabled(used && used_count == 1); // A sound needs at least one.
        if (ImGui::Checkbox("Use this channel", &use)) {
            document.change([&](SoundAsset& asset) {
                auto& stream = asset.sounds[selected_].channels[channel];
                if (use) {
                    stream = SoundStream{{FES_SOUND_OP_LENGTH, 8}, {default_note(channel)}};
                } else {
                    stream.reset();
                }
            });
        }
        ImGui::EndDisabled();
        if (channel == FES_APU_DMC) {
            samples_.draw(context, session);
        }
        if (const auto& current = document.value().sounds[selected_].channels[channel]) {
            SoundStream stream = *current;
            if (stream_editor_.draw(channel, stream, ImVec2(0.0F, 0.0F))) {
                document.change([&](SoundAsset& asset) {
                    asset.sounds[selected_].channels[channel] = std::move(stream);
                });
            }
        }
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

} // namespace fes::host
