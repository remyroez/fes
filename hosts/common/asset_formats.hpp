#pragma once

/*
 * The five kinds of assets that the editors make, and their files (docs/spec.md section 8): JSON for
 * editing and version control, and a binary for the cartridge.
 *
 * Reading checks everything, so that whatever these functions return is valid. They report every
 * problem, including a lack of memory, as a failure that leaves the output alone. They do not throw.
 */

#include "json.hpp"
#include "storage.hpp"

#include <fes/assets.h>
#include <fes/debug.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fes::host {

/* ---- Kinds ---- */

enum class AssetKind { palette, chr, tilemap, sfx, bgm };
inline constexpr std::size_t kAssetKindCount = 5;

struct AssetKindInfo {
    AssetKind kind;
    const char* name;      // "Palette"
    const char* extension; // Without a period: "fespal". JSON files end with ".fespal.json".
    const char* format;    // "fes-palette", the "format" member of JSON files.
};
[[nodiscard]] const AssetKindInfo& asset_kind_info(AssetKind kind);

// From the file extension, whatever its case.
[[nodiscard]] std::optional<AssetKind> asset_kind_of_path(std::string_view path);
// Whether a file with this name is read as JSON rather than as a binary.
[[nodiscard]] bool is_json_path(std::string_view path);

/* ---- Palette ---- */

using PaletteColors = std::array<std::uint8_t, FES_SUBPALETTE_COLORS - 1U>; // Colors 1..3.

struct PaletteAsset {
    std::uint8_t backdrop = 0x0F;
    std::array<PaletteColors, FES_SUBPALETTE_COUNT> bg{};
    std::array<PaletteColors, FES_SUBPALETTE_COUNT> obj{};

    bool operator==(const PaletteAsset&) const = default;
};

inline constexpr std::size_t kPaletteFileBytes =
    7U + 2U * std::size_t{FES_SUBPALETTE_COUNT} * FES_SUBPALETTE_COLORS;

/* ---- CHR ---- */

struct ChrAsset {
    Bytes data = Bytes(FES_CHR_BANK_BYTES); // 2bpp, whole banks: at least 1, at most FES_CHR_BANK_COUNT.

    [[nodiscard]] std::size_t bank_count() const { return data.size() / FES_CHR_BANK_BYTES; }
    [[nodiscard]] std::size_t tile_count() const { return data.size() / FES_TILE_BYTES; }

    bool operator==(const ChrAsset&) const = default;
};

/* ---- Tilemap ---- */

struct TilemapAsset {
    std::array<std::uint8_t, FES_NAMETABLE_TILES> tiles{};
    std::array<std::uint8_t, FES_ATTRIBUTE_BLOCKS> attributes{}; // Palettes 0..3.

    bool operator==(const TilemapAsset&) const = default;
};

inline constexpr std::size_t kTilemapHeaderBytes = 8U;
inline constexpr std::size_t kTilemapFileBytes =
    kTilemapHeaderBytes + FES_NAMETABLE_TILES + FES_ATTRIBUTE_BLOCKS;

/* ---- Sound effects and music ---- */

// A command of the FES Audio Format (fes/assets.h).
struct SoundCommand {
    std::uint8_t op = 0; // Below 0x80: a note. Never FES_SOUND_OP_END.
    std::uint8_t a = 0;  // Arguments; 0 if the command has fewer.
    std::uint8_t b = 0;

    [[nodiscard]] bool is_note() const { return op < 0x80U; }
    // Whether it takes time: notes, REST, and HOLD.
    [[nodiscard]] bool waits() const;

    bool operator==(const SoundCommand&) const = default;
};

struct SoundOpInfo {
    std::uint8_t op;  // 0 stands for all notes.
    const char* name; // As in JSON files.
    std::size_t arg_count; // In binaries.
};
inline constexpr std::array<SoundOpInfo, 10> kSoundOps = {{
    {0, "note", 0},
    {FES_SOUND_OP_REST, "rest", 0},
    {FES_SOUND_OP_LENGTH, "length", 1},
    {FES_SOUND_OP_VOLUME, "volume", 1},
    {FES_SOUND_OP_DUTY, "duty", 1},
    {FES_SOUND_OP_SWEEP, "sweep", 1},
    {FES_SOUND_OP_HOLD, "hold", 1},
    {FES_SOUND_OP_PERIOD, "period", 2},
    {FES_SOUND_OP_LOOP, "loop", 0},
    {FES_SOUND_OP_SAMPLE, "sample", 2},
}};
// nullptr if there is no such command.
[[nodiscard]] const SoundOpInfo* sound_op_info(std::uint8_t op);

using SoundStream = std::vector<SoundCommand>; // The end is implied.

inline constexpr std::array<const char*, FES_APU_CHANNEL_COUNT> kChannelKeys = {
    "pulse1", "pulse2", "triangle", "noise", "dmc",
};

inline constexpr std::size_t kMaxSoundName = 64; // Bytes.
inline constexpr int kDefaultFramesPerRow = 6;   // 150 beats per minute with 4 rows each.
inline constexpr int kMaxFramesPerRow = 255;

// A sound effect or a song.
struct Sound {
    std::string name; // UTF-8 on one line. Not in binaries.
    // The grid of the music editor. Only for songs, and not in binaries.
    int frames_per_row = kDefaultFramesPerRow;
    std::array<std::optional<SoundStream>, FES_APU_CHANNEL_COUNT> channels; // At least one.

    bool operator==(const Sound&) const = default;
};

struct SoundAsset {
    fes_sound_kind_t kind = FES_SOUND_SFX;
    std::vector<Sound> sounds; // 1..FES_SOUND_MAX_ENTRIES

    bool operator==(const SoundAsset&) const = default;
};

// Why a cartridge could not play this on the channel, or nothing.
[[nodiscard]] std::optional<std::string> sound_stream_problem(
    std::size_t channel,
    std::span<const SoundCommand> stream
);

// The largest number of frames per row that puts every command on the start of a row.
[[nodiscard]] int natural_frames_per_row(const Sound& sound);

/* ---- JSON ---- */

[[nodiscard]] json::Value to_json(const PaletteAsset& asset);
[[nodiscard]] json::Value to_json(const ChrAsset& asset);
[[nodiscard]] json::Value to_json(const TilemapAsset& asset);
[[nodiscard]] json::Value to_json(const SoundAsset& asset);

[[nodiscard]] IoResult from_json(const json::Value& value, PaletteAsset& out);
[[nodiscard]] IoResult from_json(const json::Value& value, ChrAsset& out);
[[nodiscard]] IoResult from_json(const json::Value& value, TilemapAsset& out);
// `out.kind` selects what to expect.
[[nodiscard]] IoResult from_json(const json::Value& value, SoundAsset& out);

/* ---- Binaries ---- */

// Fail only for sounds: a bank may be too large, or a sound may have no channel.
[[nodiscard]] IoResult to_binary(const PaletteAsset& asset, Bytes& out);
[[nodiscard]] IoResult to_binary(const ChrAsset& asset, Bytes& out);
[[nodiscard]] IoResult to_binary(const TilemapAsset& asset, Bytes& out);
[[nodiscard]] IoResult to_binary(const SoundAsset& asset, Bytes& out);

[[nodiscard]] IoResult from_binary(std::span<const std::uint8_t> data, PaletteAsset& out);
[[nodiscard]] IoResult from_binary(std::span<const std::uint8_t> data, ChrAsset& out);
[[nodiscard]] IoResult from_binary(std::span<const std::uint8_t> data, TilemapAsset& out);
// `out.kind` selects what to expect.
[[nodiscard]] IoResult from_binary(std::span<const std::uint8_t> data, SoundAsset& out);

/* ---- Files ---- */

template <typename Asset>
[[nodiscard]] IoResult asset_from_file(std::string_view path, const Bytes& data, Asset& out) {
    if (!is_json_path(path)) {
        return from_binary(data, out);
    }
    try {
        const json::ParseResult parsed = json::parse(
            std::string_view(reinterpret_cast<const char*>(data.data()), data.size())
        );
        return parsed.value ? from_json(*parsed.value, out) : IoResult::failure(parsed.error);
    } catch (const std::exception& error) {
        return IoResult::failure(error.what());
    }
}

} // namespace fes::host
