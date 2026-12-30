#include "workspace.hpp"

#include "edit_ops.hpp"
#include "user_files.hpp"

#include <cctype>
#include <exception>
#include <type_traits>

namespace fes::host {

namespace {

constexpr const char* kFormat = "fes-workspace";
constexpr int kVersion = 1;
constexpr std::array<const char*, kAssetKindCount> kMembers = {
    "palette", "chr", "tilemap", "sfx", "bgm",
};
constexpr std::size_t kNewSongRows = 32;

PaletteAsset starting_palette() {
    PaletteAsset palette;
    palette.backdrop = 0x0F;
    palette.bg = {{{0x00, 0x10, 0x30}, {0x01, 0x21, 0x31}, {0x09, 0x19, 0x29}, {0x07, 0x17, 0x27}}};
    palette.obj = {{{0x16, 0x27, 0x36}, {0x12, 0x22, 0x32}, {0x1A, 0x2A, 0x3A}, {0x14, 0x24, 0x34}}};
    return palette;
}

std::span<const std::uint8_t> bytes_of(const std::string& text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

IoResult write_limited(
    const std::string& path,
    std::span<const std::uint8_t> data,
    std::size_t max_bytes
) {
    if (data.size() > max_bytes) {
        return IoResult::failure(
            "The file would have " + std::to_string(data.size()) + " bytes. With more than " +
            std::to_string(max_bytes) + ", it could not be opened again."
        );
    }
    return write_user_file(path, data);
}

template <typename Asset>
Asset empty_like(const Asset& asset) {
    Asset result;
    if constexpr (std::is_same_v<Asset, SoundAsset>) {
        result.kind = asset.kind;
    }
    return result;
}

} // namespace

AssetWorkspace::AssetWorkspace()
    : palette(starting_palette()),
      sfx(SoundAsset{FES_SOUND_SFX, {new_sound(FES_SOUND_SFX, 1)}}),
      bgm(SoundAsset{FES_SOUND_BGM, {new_sound(FES_SOUND_BGM, 1)}}) {}

bool AssetWorkspace::is_dirty() const {
    const auto changed = [this](const auto& document) {
        return document.is_dirty() || (!path.empty() && !document.is_in_workspace_file());
    };
    return changed(palette) || changed(chr) || changed(tilemap) || changed(sfx) || changed(bgm);
}

void AssetWorkspace::end_strokes() {
    for_each([](auto& document) { document.end_stroke(); });
}

void AssetWorkspace::clamp_selection() {
    selection.bank = std::min(selection.bank, chr.value().bank_count() - 1U);
    selection.tile = std::min(selection.tile, kTilesPerBank - 1U);
}

std::array<std::uint8_t, FES_SUBPALETTE_COLORS> AssetWorkspace::colors(
    bool sprites,
    std::size_t sub_palette
) const {
    const PaletteColors& from =
        (sprites ? palette.value().obj : palette.value().bg)[sub_palette % FES_SUBPALETTE_COUNT];
    return {palette.value().backdrop, from[0], from[1], from[2]};
}

IoResult AssetWorkspace::save(const std::string& to) {
    try {
        json::Object root = {{"format", kFormat}, {"version", kVersion}};
        std::size_t kind = 0;
        for_each([&](const auto& document) {
            root.push_back({kMembers[kind++], to_json(document.value())});
        });
        IoResult result = write_limited(to, bytes_of(json::write(root)), max_file_bytes);
        if (result.ok()) {
            path = to;
            for_each([](auto& document) { document.mark_saved_in_workspace(); });
        }
        return result;
    } catch (const std::exception& error) {
        return IoResult::failure(error.what());
    }
}

IoResult AssetWorkspace::load(const std::string& from) {
    try {
        Bytes data;
        if (IoResult read = read_user_file(from, max_file_bytes, data); !read.ok()) {
            return read;
        }
        const json::ParseResult parsed = json::parse(
            std::string_view(reinterpret_cast<const char*>(data.data()), data.size())
        );
        if (!parsed.value) {
            return IoResult::failure(parsed.error);
        }
        const json::Value& root = *parsed.value;
        const json::Value* format = root.find("format");
        const json::Value* version = root.find("version");
        if (format == nullptr || *format != json::Value(kFormat) || version == nullptr) {
            return IoResult::failure("This is not a FES workspace.");
        }
        if (*version != json::Value(kVersion)) {
            return IoResult::failure("This workspace has an unknown version.");
        }
        if (root.object()->size() != 2U + kMembers.size()) {
            return IoResult::failure("The workspace does not consist of five assets.");
        }
        AssetWorkspace loaded;
        IoResult result;
        std::size_t kind = 0;
        loaded.for_each([&](auto& document) {
            const char* name = kMembers[kind++];
            const json::Value* member = root.find(name);
            if (!result.ok()) {
                return;
            }
            if (member == nullptr) {
                result = IoResult::failure(std::string("\"") + name + "\" is missing.");
                return;
            }
            auto asset = empty_like(document.value());
            result = from_json(*member, asset);
            if (!result.ok()) {
                result.message = std::string(name) + ": " + result.message;
                return;
            }
            document = std::remove_reference_t<decltype(document)>(std::move(asset));
        });
        if (result.ok()) {
            loaded.for_each([](auto& document) { document.mark_saved_in_workspace(); });
            loaded.path = from;
            loaded.max_file_bytes = max_file_bytes;
            loaded.selection = selection;
            loaded.clamp_selection();
            *this = std::move(loaded);
        }
        return result;
    } catch (const std::exception& error) {
        return IoResult::failure(error.what());
    }
}

IoResult AssetWorkspace::load_asset(AssetKind kind, const std::string& from) {
    try {
        Bytes data;
        if (IoResult read = read_user_file(from, max_file_bytes, data); !read.ok()) {
            return read;
        }
        IoResult result = with(kind, [&](auto& document) {
            auto asset = empty_like(document.value());
            IoResult parsed = asset_from_file(from, data, asset);
            if (parsed.ok()) {
                document.end_stroke();
                document.change([&](auto& value) { value = std::move(asset); });
                document.end_stroke();
                document.mark_saved_in_file();
                document.path = from;
            }
            return parsed;
        });
        clamp_selection();
        return result;
    } catch (const std::exception& error) {
        return IoResult::failure(error.what());
    }
}

IoResult AssetWorkspace::save_asset(AssetKind kind, const std::string& to) {
    try {
        return with(kind, [&](auto& document) {
            Bytes data;
            const bool is_json = is_json_path(to);
            if (is_json) {
                const std::string text = json::write(to_json(document.value()));
                data.assign(text.begin(), text.end());
            } else if (IoResult result = to_binary(document.value(), data); !result.ok()) {
                return result;
            }
            IoResult result = write_limited(to, data, max_file_bytes);
            if (result.ok() && (is_json || (kind != AssetKind::sfx && kind != AssetKind::bgm))) {
                document.mark_saved_in_file();
                document.path = to;
            }
            return result;
        });
    } catch (const std::exception& error) {
        return IoResult::failure(error.what());
    }
}

IoResult AssetWorkspace::export_source(
    AssetKind kind,
    language_t language,
    const std::string& name,
    const std::string& to
) {
    try {
        return with(kind, [&](const auto& document) {
            Bytes data;
            Bytes source;
            if (IoResult result = to_binary(document.value(), data); !result.ok()) {
                return result;
            }
            if (IoResult result = to_source(data, language, name, source); !result.ok()) {
                return result;
            }
            return write_user_file(to, source, {document.path, path});
        });
    } catch (const std::exception& error) {
        return IoResult::failure(error.what());
    }
}

bool is_workspace_path(std::string_view path) {
    const std::string_view extension = kWorkspaceExtension;
    return path.size() > extension.size() && path[path.size() - extension.size() - 1U] == '.' &&
           std::ranges::equal(path.substr(path.size() - extension.size()), extension, [](char a, char b) {
               return std::tolower(static_cast<unsigned char>(a)) == b;
           });
}

SoundStream silent_stream(const Sound& sound, std::size_t rows) {
    // One command per row at most, which is what the grid writes, too.
    SoundStream stream;
    std::size_t frames = rows * static_cast<std::size_t>(sound.frames_per_row);
    if (frames == 0U) {
        return stream;
    }
    const std::size_t row_frames = static_cast<std::size_t>(sound.frames_per_row);
    const std::size_t max_wait = 255U - 255U % row_frames;
    const auto take = [&frames, max_wait] {
        const std::size_t wait = std::min(frames, max_wait);
        frames -= wait;
        return static_cast<std::uint8_t>(wait);
    };
    stream.push_back({FES_SOUND_OP_LENGTH, take()});
    stream.push_back({FES_SOUND_OP_REST});
    while (frames > 0U) {
        stream.push_back({FES_SOUND_OP_HOLD, take()});
    }
    return stream;
}

Sound new_sound(fes_sound_kind_t kind, std::size_t number) {
    Sound sound;
    sound.name = (kind == FES_SOUND_SFX ? "Sound " : "Song ") + std::to_string(number);
    if (kind == FES_SOUND_SFX) {
        sound.channels[FES_APU_PULSE1] = SoundStream{
            {FES_SOUND_OP_LENGTH, 8}, {FES_SOUND_OP_VOLUME, 0x04}, {72},
        };
        return sound;
    }
    for (std::size_t channel = FES_APU_PULSE1; channel <= FES_APU_NOISE; ++channel) {
        sound.channels[channel] = silent_stream(sound, kNewSongRows);
    }
    return sound;
}

} // namespace fes::host
