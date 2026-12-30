#include "bgm_editor.hpp"

#include <algorithm>
#include <cstdio>

namespace fes::host {

namespace {

constexpr int kChannels = static_cast<int>(FES_APU_CHANNEL_COUNT);
constexpr int kRowsPerBeat = 4;
constexpr std::size_t kNewRows = 32; // For a channel in a song without any rows.

// Two octaves of a piano, as in other trackers. By position, not by letter.
constexpr std::array<ImGuiKey, 24> kPiano = {
    ImGuiKey_Z, ImGuiKey_S, ImGuiKey_X, ImGuiKey_D, ImGuiKey_C, ImGuiKey_V,
    ImGuiKey_G, ImGuiKey_B, ImGuiKey_H, ImGuiKey_N, ImGuiKey_J, ImGuiKey_M,
    ImGuiKey_Q, ImGuiKey_2, ImGuiKey_W, ImGuiKey_3, ImGuiKey_E, ImGuiKey_R,
    ImGuiKey_5, ImGuiKey_T, ImGuiKey_6, ImGuiKey_Y, ImGuiKey_7, ImGuiKey_U,
};

std::string cell_text(std::size_t channel, const TrackCell& cell) {
    std::string text = cell.action == TrackCell::Action::note   ? note_name(channel, cell.note)
                       : cell.action == TrackCell::Action::rest ? "==="
                                                                : "...";
    std::array<char, 16> buffer{};
    const auto add = [&](const char* format, unsigned value) {
        (void)std::snprintf(buffer.data(), buffer.size(), format, value);
        text += buffer.data();
    };
    if (cell.volume) {
        add(" v%02X", *cell.volume);
    }
    if (cell.duty) {
        add(" d%u", *cell.duty);
    }
    if (cell.sweep) {
        add(" s%02X", *cell.sweep);
    }
    if (cell.sample) {
        add(" @%02X", (*cell.sample)[0]);
        add("%02X", (*cell.sample)[1]);
    }
    if (cell.period) {
        add(" p%X", *cell.period);
    }
    return text;
}

// The track with the settings that are in effect at `row`.
TrackCell cell_in_effect(const Track& track, std::size_t row) {
    TrackCell result;
    for (std::size_t i = 0; i <= row && i < track.size(); ++i) {
        const TrackCell& cell = track[i];
        result.volume = cell.volume ? cell.volume : result.volume;
        result.duty = cell.duty ? cell.duty : result.duty;
        result.sweep = cell.sweep ? cell.sweep : result.sweep;
        result.sample = cell.sample ? cell.sample : result.sample;
        result.period = cell.period;
        result.action = cell.action;
        result.note = cell.note;
    }
    return result;
}

// A checkbox for an optional setting. Returns whether it has changed.
template <typename T>
bool optional_flag(const char* label, std::optional<T>& value, T initial) {
    bool set = value.has_value();
    if (!ImGui::Checkbox(label, &set)) {
        return false;
    }
    value = set ? std::optional<T>(initial) : std::nullopt;
    return true;
}

} // namespace

bool BgmEditor::PatientInt::draw(const char* label, int& value, int min, int max) {
    int shown = editing_.value_or(value);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0F);
    if (ImGui::InputInt(label, &shown)) {
        editing_ = shown;
    }
    if (!editing_ || ImGui::IsItemActive()) {
        return false;
    }
    const int result = std::clamp(*std::exchange(editing_, std::nullopt), min, max);
    return std::exchange(value, result) != result;
}

/* ---- Data ---- */

const Sound& BgmEditor::song(const EditorContext& context) const {
    return context.workspace.bgm.value().sounds[selected_];
}

void BgmEditor::convert(const EditorContext& context) {
    const Document<SoundAsset>& document = context.workspace.bgm;
    if (tracks_revision_ != document.revision() || tracks_song_ != selected_) {
        tracks_revision_ = document.revision();
        tracks_song_ = selected_;
        for (std::size_t channel = 0; channel < tracks_.size(); ++channel) {
            const auto& stream = song(context).channels[channel];
            tracks_[channel].reset();
            if (stream) {
                tracks_[channel] =
                    track_from_stream(channel, *stream, song(context).frames_per_row);
            }
        }
    }
    cursor_.y = std::clamp(cursor_.y, 0, std::max(0, static_cast<int>(row_count()) - 1));
}

std::size_t BgmEditor::row_count() const {
    std::size_t rows = 0;
    for (const auto& result : tracks_) {
        rows = result && result->track ? std::max(rows, result->track->size()) : rows;
    }
    return rows;
}

void BgmEditor::edit_track(
    EditorContext& context,
    std::size_t channel,
    const std::function<void(Track&)>& edit
) {
    convert(context);
    if (!tracks_[channel] || !tracks_[channel]->track) {
        return;
    }
    Track track = *tracks_[channel]->track;
    edit(track);
    if (track != *tracks_[channel]->track) {
        context.workspace.bgm.change([&](SoundAsset& asset) {
            Sound& changed = asset.sounds[selected_];
            changed.channels[channel] = stream_from_track(track, changed.frames_per_row);
        });
        convert(context);
    }
}

void BgmEditor::edit_cell(EditorContext& context, const std::function<void(TrackCell&)>& edit) {
    const auto row = static_cast<std::size_t>(cursor_.y);
    edit_track(context, static_cast<std::size_t>(cursor_.x), [&](Track& track) {
        if (track.size() <= row) {
            track.resize(row + 1U);
        }
        edit(track[row]);
    });
}

void BgmEditor::edit_song(EditorContext& context, const std::function<bool(Sound&)>& edit) {
    Sound changed = song(context);
    if (!edit(changed)) {
        std::string names;
        for (std::size_t channel = 0; channel < tracks_.size(); ++channel) {
            if (tracks_[channel] && !tracks_[channel]->track) {
                names += (names.empty() ? "" : ", ") + std::string(kChannelNames[channel]);
            }
        }
        files_.status().show_error(
            "This changes all channels together, but not all of them fit into the grid (" + names +
            "). Nothing was changed. Edit their commands, or try Fit Rows."
        );
        return;
    }
    context.workspace.bgm.change([&](SoundAsset& asset) {
        asset.sounds[selected_] = std::move(changed);
    });
    convert(context);
}

/* ---- Playing ---- */

void BgmEditor::play(EditorContext& context, std::size_t row) {
    const auto tempo = static_cast<std::size_t>(song(context).frames_per_row);
    const IoResult result =
        context.preview.play(FES_SOUND_BGM, song(context), loop_, row * tempo);
    files_.status().show(result, "");
    playing_song_ = result.ok() ? std::optional(selected_) : std::nullopt;
    playing_tempo_ = song(context).frames_per_row;
}

void BgmEditor::play_cell(EditorContext& context) {
    const auto channel = static_cast<std::size_t>(cursor_.x);
    if (context.preview.playing() == FES_SOUND_BGM || !tracks_[channel] ||
        !tracks_[channel]->track) {
        return;
    }
    TrackCell cell = cell_in_effect(*tracks_[channel]->track, static_cast<std::size_t>(cursor_.y));
    if (cell.action != TrackCell::Action::note) {
        return;
    }
    constexpr int kFrames = 15;
    Sound sound;
    sound.channels[channel] = stream_from_track({cell}, kFrames);
    files_.status().show(context.preview.play(FES_SOUND_SFX, sound), "");
}

/* ---- Window ---- */

void BgmEditor::draw(EditorContext& context, const Session& session, bool* open) {
    ImGui::SetNextWindowSize(ImVec2(960.0F, 680.0F), ImGuiCond_FirstUseEver);
    if (ImGui::Begin(kBgmEditorWindow, open, ImGuiWindowFlags_MenuBar)) {
        files_.draw(context);
        draw_sound_list(context.workspace.bgm, selected_);
        convert(context);
        draw_player(context);
        draw_timing(context);
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) &&
            !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() && !as_commands_) {
            handle_keys(context);
        }
        const float panel_width = ImGui::GetFontSize() * 21.0F;
        const ImVec2 area = ImGui::GetContentRegionAvail();
        const ImVec2 main(std::max(area.x - panel_width, panel_width), 0.0F);
        ImGui::BeginGroup();
        if (as_commands_) {
            draw_commands(context, main);
        } else {
            draw_grid(main);
        }
        ImGui::EndGroup();
        ImGui::SameLine();
        if (ImGui::BeginChild("panel")) {
            draw_cell_panel(context, session);
        }
        ImGui::EndChild();
    } else {
        heard_row_.reset();
    }
    ImGui::End();
}

void BgmEditor::draw_player(EditorContext& context) {
    const bool playing = context.preview.playing() == FES_SOUND_BGM && playing_song_ == selected_;
    heard_row_ = playing ? std::optional(
                               context.preview.frame() / static_cast<std::size_t>(playing_tempo_)
                           )
                         : std::nullopt;
    if (ImGui::Button("Play")) {
        play(context, 0);
    }
    ImGui::SetItemTooltip("Space");
    ImGui::SameLine();
    if (ImGui::Button("Play from Cursor")) {
        play(context, static_cast<std::size_t>(cursor_.y));
    }
    ImGui::SetItemTooltip("Enter");
    ImGui::SameLine();
    if (button_if(context.preview.is_playing(), "Stop")) {
        context.preview.stop();
    }
    ImGui::SameLine();
    ImGui::Checkbox("Loop", &loop_);
    ImGui::SameLine();
    ImGui::Checkbox("Follow", &follow_);
    ImGui::SameLine();
    draw_waveform(context.preview);
}

void BgmEditor::draw_timing(EditorContext& context) {
    int tempo = song(context).frames_per_row;
    if (tempo_input_.draw("Frames/row", tempo, 1, kMaxFramesPerRow)) {
        edit_song(context, [tempo](Sound& changed) { return set_tempo(changed, tempo); });
    }
    ImGui::SameLine();
    ImGui::TextDisabled(
        "%.1f BPM",
        double{FES_FRAME_RATE} * 60.0 / (kRowsPerBeat * song(context).frames_per_row)
    );
    ImGui::SameLine();
    int rows = static_cast<int>(row_count());
    if (rows_input_.draw("Rows", rows, 1, static_cast<int>(kMaxTrackRows))) {
        edit_song(context, [rows](Sound& changed) {
            return set_row_count(changed, static_cast<std::size_t>(rows));
        });
    }
    ImGui::SameLine();
    tempo = song(context).frames_per_row;
    if (button_if(tempo % 2 == 0, "Split Rows")) {
        edit_song(context, [tempo](Sound& changed) {
            changed.frames_per_row = tempo / 2; // Only the grid gets finer.
            return true;
        });
    }
    ImGui::SetItemTooltip("Twice as many rows, half as long. The song sounds the same.");
    ImGui::SameLine();
    if (ImGui::Button("Fit Rows")) {
        edit_song(context, [](Sound& changed) {
            changed.frames_per_row = natural_frames_per_row(changed);
            return true;
        });
    }
    ImGui::SetItemTooltip("Makes the rows as long as the notes allow. The song sounds the same.");
}

/* ---- Grid ---- */

void BgmEditor::draw_grid(ImVec2 size) {
    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV |
                                       ImGuiTableFlags_BordersOuter;
    if (!ImGui::BeginTable("tracker", 1 + kChannels, kFlags, size)) {
        return;
    }
    ImGui::TableSetupScrollFreeze(1, 1);
    ImGui::TableSetupColumn("Row", ImGuiTableColumnFlags_WidthFixed);
    for (const char* name : kChannelNames) {
        ImGui::TableSetupColumn(name, ImGuiTableColumnFlags_WidthStretch);
    }
    ImGui::TableHeadersRow();

    // Where each channel is: after the first round, they can be on different rows.
    std::array<std::optional<std::size_t>, FES_APU_CHANNEL_COUNT> heard;
    for (std::size_t channel = 0; channel < heard.size(); ++channel) {
        if (heard_row_ && tracks_[channel] && tracks_[channel]->track) {
            heard[channel] = playing_row(*tracks_[channel]->track, *heard_row_, loop_);
        }
    }
    const auto rows = static_cast<int>(row_count());
    const float row_height = ImGui::GetTextLineHeightWithSpacing();
    ImGuiListClipper clipper;
    clipper.Begin(rows, row_height);
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            const auto r = static_cast<std::size_t>(row);
            ImGui::PushID(row);
            ImGui::TableNextRow(0, row_height);
            if (row % kRowsPerBeat == 0) {
                ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, IM_COL32(255, 255, 255, 22));
            }
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%03d", row);
            for (int column = 0; column < kChannels; ++column) {
                const auto channel = static_cast<std::size_t>(column);
                ImGui::TableNextColumn();
                const auto& result = tracks_[channel];
                if (!result || !result->track) {
                    if (row == 0) {
                        ImGui::TextDisabled(result ? "(commands)" : "(unused)");
                    }
                    continue;
                }
                const Track& track = *result->track;
                if (heard[channel] == r) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, IM_COL32(50, 130, 70, 255));
                }
                std::string text = r < track.size() ? cell_text(channel, track[r]) : " ";
                if (r < track.size() && track[r].loop) {
                    text += " <loop";
                }
                const bool empty = r >= track.size() || track[r].empty();
                ImGui::PushID(column);
                if (empty) {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetColorU32(ImGuiCol_TextDisabled));
                }
                if (ImGui::Selectable(
                        (text + "###cell").c_str(), cursor_ == GridPoint{column, row}
                    )) {
                    cursor_ = {column, row};
                }
                if (empty) {
                    ImGui::PopStyleColor();
                }
                ImGui::PopID();
            }
            ImGui::PopID();
        }
    }
    // Keeps the row in the middle while it plays; otherwise moves only as far as necessary.
    const float view = ImGui::GetWindowHeight() - 2.0F * row_height;
    const auto top_of = [row_height](std::size_t row) {
        return static_cast<float>(row) * row_height;
    };
    const auto& followed = heard[static_cast<std::size_t>(cursor_.x)];
    if (follow_ && followed) {
        ImGui::SetScrollY(std::max(0.0F, top_of(*followed) - view / 2.0F));
    } else if (std::exchange(scroll_to_cursor_, false)) {
        const float top = top_of(static_cast<std::size_t>(cursor_.y));
        if (top < ImGui::GetScrollY()) {
            ImGui::SetScrollY(top);
        } else if (top + row_height > ImGui::GetScrollY() + view) {
            ImGui::SetScrollY(top + row_height - view);
        }
    }
    ImGui::EndTable();
}

void BgmEditor::draw_commands(EditorContext& context, ImVec2 size) {
    const auto channel = static_cast<std::size_t>(cursor_.x);
    const auto& current = song(context).channels[channel];
    if (!current) {
        ImGui::BeginDisabled();
        ImGui::Button("This channel is unused.", ImVec2(size.x, ImGui::GetFrameHeight() * 2.0F));
        ImGui::EndDisabled();
        return;
    }
    SoundStream stream = *current;
    if (stream_editor_.draw(channel, stream, size)) {
        context.workspace.bgm.change([&](SoundAsset& asset) {
            asset.sounds[selected_].channels[channel] = std::move(stream);
        });
        convert(context);
    }
}

/* ---- Side panel ---- */

void BgmEditor::draw_cell_panel(EditorContext& context, const Session& session) {
    const auto channel = static_cast<std::size_t>(cursor_.x);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0F);
    ImGui::Combo("Channel", &cursor_.x, kChannelNames.data(), kChannels);
    ImGui::SameLine();
    ImGui::Checkbox("Commands", &as_commands_);
    ImGui::SetItemTooltip("Shows the commands of this channel instead of the grid.");

    const auto& channels = song(context).channels;
    const auto used_count =
        std::ranges::count_if(channels, [](const auto& stream) { return stream.has_value(); });
    bool use = channels[channel].has_value();
    ImGui::BeginDisabled(use && used_count == 1); // A song needs at least one.
    if (ImGui::Checkbox("Use this channel", &use)) {
        const std::size_t rows = row_count() == 0U ? kNewRows : row_count();
        context.workspace.bgm.change([&](SoundAsset& asset) {
            Sound& changed = asset.sounds[selected_];
            changed.channels[channel] =
                use ? std::optional(silent_stream(changed, rows)) : std::nullopt;
        });
        convert(context);
    }
    ImGui::EndDisabled();
    if (channel == FES_APU_DMC) {
        samples_.draw(context, session);
    }
    if (!tracks_[channel]) {
        return;
    }
    if (!tracks_[channel]->track) {
        ImGui::TextWrapped(
            "This channel does not fit into the grid: %s Edit its commands, or try Fit Rows.",
            tracks_[channel]->problem.c_str()
        );
        return;
    }
    if (as_commands_) {
        return;
    }

    ImGui::SeparatorText(("Row " + std::to_string(cursor_.y)).c_str());
    const Track& track = *tracks_[channel]->track;
    const auto row = static_cast<std::size_t>(cursor_.y);
    TrackCell cell = row < track.size() ? track[row] : TrackCell();
    bool changed = false;
    bool heard = false; // Whether to play it.
    int action = static_cast<int>(cell.action);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7.0F);
    if (ImGui::Combo("##action", &action, "continue\0rest\0note\0")) {
        cell.action = static_cast<TrackCell::Action>(action);
        cell.note = cell.action == TrackCell::Action::note ? default_note(channel) : std::uint8_t{0};
        changed = heard = true;
    }
    if (cell.action == TrackCell::Action::note && edit_note(channel, cell.note)) {
        changed = heard = true;
    }
    if (channel != FES_APU_DMC) {
        ImGui::PushID("volume");
        changed = optional_flag("Volume", cell.volume, std::uint8_t{0x1F}) || changed;
        changed = (cell.volume && edit_volume(*cell.volume)) || changed;
        ImGui::PopID();
    }
    if (channel != FES_APU_DMC && channel != FES_APU_TRIANGLE) {
        ImGui::PushID("duty");
        const std::uint8_t initial = channel == FES_APU_NOISE ? 0 : 2;
        changed = optional_flag(channel == FES_APU_NOISE ? "Mode" : "Duty", cell.duty, initial) ||
                  changed;
        changed = (cell.duty && edit_duty(channel, *cell.duty)) || changed;
        ImGui::PopID();
    }
    if (channel == FES_APU_PULSE1 || channel == FES_APU_PULSE2) {
        ImGui::PushID("sweep");
        changed = optional_flag("Sweep", cell.sweep, std::uint8_t{0x08}) || changed;
        changed = (cell.sweep && edit_sweep(*cell.sweep)) || changed;
        ImGui::PopID();
    }
    if (channel == FES_APU_DMC) {
        ImGui::PushID("sample");
        changed = optional_flag("Sample", cell.sample, {std::uint8_t{0}, std::uint8_t{0xFF}}) ||
                  changed;
        changed = (cell.sample && edit_sample((*cell.sample)[0], (*cell.sample)[1])) || changed;
        ImGui::PopID();
    } else {
        ImGui::PushID("period");
        changed = optional_flag("Period", cell.period, std::uint16_t{0xFD}) || changed;
        changed = (cell.period && edit_period(channel, *cell.period)) || changed;
        ImGui::PopID();
    }
    if (changed) {
        edit_cell(context, [&](TrackCell& edited) { edited = cell; });
        if (heard) {
            play_cell(context);
        }
    }

    ImGui::SeparatorText("All channels");
    const bool starts_loop = cell.loop;
    if (ImGui::Button(starts_loop ? "Remove Loop Start" : "Loop Starts Here")) {
        edit_song(context, [&](Sound& edited) {
            return set_loop_row(edited, starts_loop ? std::nullopt : std::optional(row));
        });
    }
    ImGui::SetItemTooltip("Where the song continues after the last row. Otherwise: at row 0.");
    const std::size_t rows = row_count();
    if (button_if(rows < kMaxTrackRows, "Insert Row")) {
        edit_song(context, [row](Sound& edited) { return insert_row(edited, row); });
    }
    ImGui::SameLine();
    if (button_if(rows > 1U, "Delete Row")) {
        edit_song(context, [row](Sound& edited) { return delete_row(edited, row); });
    }

    ImGui::SeparatorText("Keyboard");
    (void)input_int("Octave", octave_, 0, 8);
    (void)input_int("Step", step_, 0, 16);
    ImGui::TextDisabled(
        "Z S X D C ... Q 2 W 3 E ...: notes\n"
        "Period: rest\nDelete: clear\n"
        "Arrows, Page Up/Down, Home, End: move\n"
        "Space: play or stop\nEnter: play from here"
    );
}

/* ---- Keyboard ---- */

void BgmEditor::move_cursor(int rows, int columns) {
    cursor_.y =
        std::clamp(cursor_.y + rows, 0, std::max(0, static_cast<int>(row_count()) - 1));
    cursor_.x = std::clamp(cursor_.x + columns, 0, kChannels - 1);
    scroll_to_cursor_ = true;
}

void BgmEditor::enter_note(EditorContext& context, int semitone) {
    const auto channel = static_cast<std::size_t>(cursor_.x);
    // Noise and DMC have a few rates instead of notes.
    const bool has_octaves = channel != FES_APU_NOISE && channel != FES_APU_DMC;
    const int note = has_octaves ? (octave_ + 1) * 12 + semitone : semitone;
    if (note > max_note(channel)) {
        return;
    }
    edit_cell(context, [note](TrackCell& cell) {
        cell.action = TrackCell::Action::note;
        cell.note = static_cast<std::uint8_t>(note);
    });
    play_cell(context);
    move_cursor(step_, 0);
}

void BgmEditor::handle_keys(EditorContext& context) {
    if (ImGui::GetIO().KeyMods != ImGuiMod_None) {
        return;
    }
    const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key, true); };
    const std::array<std::pair<ImGuiKey, GridPoint>, 8> moves = {{
        {ImGuiKey_UpArrow, {0, -1}},
        {ImGuiKey_DownArrow, {0, 1}},
        {ImGuiKey_LeftArrow, {-1, 0}},
        {ImGuiKey_RightArrow, {1, 0}},
        {ImGuiKey_PageUp, {0, -16}},
        {ImGuiKey_PageDown, {0, 16}},
        {ImGuiKey_Home, {0, -static_cast<int>(kMaxTrackRows)}},
        {ImGuiKey_End, {0, static_cast<int>(kMaxTrackRows)}},
    }};
    for (const auto& [key, by] : moves) {
        if (pressed(key)) {
            move_cursor(by.y, by.x);
        }
    }
    for (std::size_t i = 0; i < kPiano.size(); ++i) {
        if (ImGui::IsKeyPressed(kPiano[i], false)) {
            enter_note(context, static_cast<int>(i));
        }
    }
    if (pressed(ImGuiKey_Period)) {
        edit_cell(context, [](TrackCell& cell) {
            cell.action = TrackCell::Action::rest;
            cell.note = 0;
        });
        move_cursor(step_, 0);
    }
    if (pressed(ImGuiKey_Delete) || pressed(ImGuiKey_Backspace)) {
        edit_cell(context, [](TrackCell& cell) {
            const bool loop = cell.loop;
            cell = {};
            cell.loop = loop;
        });
        move_cursor(step_, 0);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
        if (context.preview.is_playing()) {
            context.preview.stop();
        } else {
            play(context, 0);
        }
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
        play(context, static_cast<std::size_t>(cursor_.y));
    }
}

} // namespace fes::host
