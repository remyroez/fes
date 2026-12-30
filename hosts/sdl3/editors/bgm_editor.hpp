#pragma once

#include "sound_ui.hpp"
#include "tracker.hpp"

#include <functional>

namespace fes::host {

inline constexpr const char* kBgmEditorWindow = "BGM Tracker";

// Songs as a grid with one column per channel. Channels that do not fit into it are shown as commands.
class BgmEditor {
public:
    void draw(EditorContext& context, const Session& session, bool* open);
    [[nodiscard]] AssetFiles& files() { return files_; }

    // For tests.
    [[nodiscard]] const StatusLine& status() const { return files_.status(); }
    [[nodiscard]] GridPoint cursor() const { return cursor_; }
    [[nodiscard]] std::optional<std::size_t> heard_row() const { return heard_row_; }

private:
    // An integer that takes effect when the user has finished typing: on the way to 64 rows, a song
    // must not be cut to 6.
    class PatientInt {
    public:
        bool draw(const char* label, int& value, int min, int max);

    private:
        std::optional<int> editing_;
    };

    [[nodiscard]] const Sound& song(const EditorContext& context) const;
    void convert(const EditorContext& context);
    [[nodiscard]] std::size_t row_count() const;
    // Edits the track of a channel, which has to fit into the grid.
    void edit_track(
        EditorContext& context,
        std::size_t channel,
        const std::function<void(Track&)>& edit
    );
    void edit_cell(EditorContext& context, const std::function<void(TrackCell&)>& edit);
    void edit_song(EditorContext& context, const std::function<bool(Sound&)>& edit);

    void draw_player(EditorContext& context);
    void draw_timing(EditorContext& context);
    void draw_grid(ImVec2 size);
    void draw_cell_panel(EditorContext& context, const Session& session);
    void draw_commands(EditorContext& context, ImVec2 size);
    void handle_keys(EditorContext& context);
    void enter_note(EditorContext& context, int semitone);
    void play(EditorContext& context, std::size_t row);
    void play_cell(EditorContext& context);
    void move_cursor(int rows, int columns);

    AssetFiles files_{AssetKind::bgm};
    StreamEditor stream_editor_;
    SampleSource samples_;
    std::size_t selected_ = 0;
    GridPoint cursor_; // x: channel, y: row.
    bool scroll_to_cursor_ = false;
    int octave_ = 4;
    int step_ = 1;
    bool loop_ = true;
    bool follow_ = true;
    bool as_commands_ = false;
    PatientInt rows_input_;
    PatientInt tempo_input_;

    // The song that plays, if it is this one, and the row on which it is.
    std::optional<std::size_t> playing_song_;
    int playing_tempo_ = kDefaultFramesPerRow;
    std::optional<std::size_t> heard_row_;

    // The current song as a grid.
    std::array<std::optional<TrackResult>, FES_APU_CHANNEL_COUNT> tracks_;
    std::uint64_t tracks_revision_ = 0; // None.
    std::size_t tracks_song_ = 0;
};

} // namespace fes::host
