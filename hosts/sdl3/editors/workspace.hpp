#pragma once

/*
 * The assets that all editors work on. They share one workspace, so that a change in one editor shows
 * in the others in the same frame.
 */

#include "asset_formats.hpp"
#include "source_export.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace fes::host {

/*
 * An asset with its history. The changes until end_stroke() are undone together: a line drawn with the
 * mouse, a slider that is dragged, or a text that is typed.
 */
template <typename T>
class Document {
public:
    static constexpr std::size_t kMaxUndo = 64;

    Document() = default;
    explicit Document(T value) : value_(std::move(value)) {}

    [[nodiscard]] const T& value() const { return value_; }
    // Another number for every state of every document, so that what is made from the asset can tell
    // when it is outdated.
    [[nodiscard]] std::uint64_t revision() const { return revision_; }

    // Calls edit(T&).
    template <typename Edit>
    void change(Edit&& edit) {
        T changed = value_;
        std::forward<Edit>(edit)(changed);
        if (changed == value_) {
            return;
        }
        if (!stroke_) {
            undo_.push_back({std::move(value_), revision_});
            if (undo_.size() > kMaxUndo) {
                undo_.pop_front();
            }
        }
        stroke_ = true;
        redo_.clear();
        value_ = std::move(changed);
        revision_ = new_revision();
    }
    void end_stroke() { stroke_ = false; }

    [[nodiscard]] bool can_undo() const { return !undo_.empty(); }
    [[nodiscard]] bool can_redo() const { return !redo_.empty(); }
    void undo() { step(undo_, redo_); }
    void redo() { step(redo_, undo_); }

    // Whether the asset has changed since it was last saved or loaded, by itself or with the
    // workspace. Going back to an older state is a change, too: the last file does not have it.
    [[nodiscard]] bool is_dirty() const { return revision_ != last_saved_; }
    // Whether the file of the workspace has the current state.
    [[nodiscard]] bool is_in_workspace_file() const { return revision_ == in_workspace_file_; }
    void mark_saved_in_file() { last_saved_ = revision_; }
    void mark_saved_in_workspace() { last_saved_ = in_workspace_file_ = revision_; }

    std::string path; // Where Save writes to. Empty before the first time.

private:
    struct State {
        T value;
        std::uint64_t revision;
    };

    void step(std::deque<State>& from, std::deque<State>& to) {
        if (from.empty()) {
            return;
        }
        to.push_back({std::move(value_), revision_});
        value_ = std::move(from.back().value);
        revision_ = from.back().revision;
        from.pop_back();
        stroke_ = false;
    }

    static std::uint64_t new_revision() {
        static std::uint64_t last = 0;
        return ++last;
    }

    T value_;
    std::uint64_t revision_ = new_revision();
    std::uint64_t last_saved_ = revision_; // Nobody misses what a new workspace starts with.
    std::uint64_t in_workspace_file_ = 0;  // None.
    bool stroke_ = false;
    std::deque<State> undo_;
    std::deque<State> redo_;
};

// What is being edited. The editors share this as well: a tile picked for the tilemap opens in the CHR
// editor, in the same colors.
struct Selection {
    bool sprites = false;        // Sprite palettes rather than those of the background.
    std::size_t sub_palette = 0; // 0..3
    std::uint8_t color = 1;      // 0..3; 0 is the backdrop.
    std::size_t bank = 0;
    std::size_t tile = 0; // In the bank.
};

class AssetWorkspace {
public:
    AssetWorkspace(); // Something to start with: a few colors, an empty bank, and empty sounds.

    Document<PaletteAsset> palette;
    Document<ChrAsset> chr;
    Document<TilemapAsset> tilemap;
    Document<SoundAsset> sfx;
    Document<SoundAsset> bgm;
    std::string path; // Of the workspace file.
    Selection selection;

    // Calls visit(document) for each of them, in the order of AssetKind.
    template <typename Visit>
    void for_each(Visit&& visit) {
        visit(palette);
        visit(chr);
        visit(tilemap);
        visit(sfx);
        visit(bgm);
    }
    // Calls visit(document) for one of them.
    template <typename Visit>
    decltype(auto) with(AssetKind kind, Visit&& visit) {
        return with(*this, kind, visit);
    }
    template <typename Visit>
    decltype(auto) with(AssetKind kind, Visit&& visit) const {
        return with(*this, kind, visit);
    }

    // Files cannot be larger. Saving fails before it replaces a file with one that could not be
    // opened again. Tests lower the limit.
    std::size_t max_file_bytes = std::size_t{64} << 20U;

    // Whether something would be lost, or the file of the workspace is not up to date.
    [[nodiscard]] bool is_dirty() const;
    // Call this while the user holds neither a mouse button nor a widget.
    void end_strokes();
    // Undo and loading can remove what is selected.
    void clamp_selection();

    // The colors as the console shows them: color 0 is the backdrop.
    [[nodiscard]] std::array<std::uint8_t, FES_SUBPALETTE_COLORS> colors(
        bool sprites,
        std::size_t sub_palette
    ) const;

    /*
     * One JSON file with all five assets:
     *
     *     {"format": "fes-workspace", "version": 1,
     *      "palette": {...}, "chr": {...}, "tilemap": {...}, "sfx": {...}, "bgm": {...}}
     *
     * Each of them has the format of its own file. Loading replaces everything, including the undo
     * history, or fails and changes nothing.
     */
    [[nodiscard]] IoResult save(const std::string& to);
    [[nodiscard]] IoResult load(const std::string& from);

    /* ---- Files of single assets. The extension selects JSON or the binary. ---- */

    // Loading can be undone.
    [[nodiscard]] IoResult load_asset(AssetKind kind, const std::string& from);
    // Remembers the path for the next time, unless the file cannot keep everything: names and rows are
    // missing in the binaries of sounds.
    [[nodiscard]] IoResult save_asset(AssetKind kind, const std::string& to);
    // Writes the binary as an array in source code.
    [[nodiscard]] IoResult export_source(
        AssetKind kind,
        language_t language,
        const std::string& name,
        const std::string& to
    );

private:
    template <typename Self, typename Visit>
    static decltype(auto) with(Self& self, AssetKind kind, Visit& visit) {
        switch (kind) {
        case AssetKind::palette:
            return visit(self.palette);
        case AssetKind::chr:
            return visit(self.chr);
        case AssetKind::tilemap:
            return visit(self.tilemap);
        case AssetKind::sfx:
            return visit(self.sfx);
        default:
            return visit(self.bgm);
        }
    }
};

inline constexpr const char* kWorkspaceExtension = "fesws.json";
[[nodiscard]] bool is_workspace_path(std::string_view path);

/* ---- Sounds ---- */

// Rests on `rows` rows, for a channel that has nothing to play yet.
[[nodiscard]] SoundStream silent_stream(const Sound& sound, std::size_t rows);
[[nodiscard]] Sound new_sound(fes_sound_kind_t kind, std::size_t number);

} // namespace fes::host
