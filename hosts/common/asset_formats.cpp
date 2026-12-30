#include "asset_formats.hpp"

#include <algorithm>
#include <exception>
#include <initializer_list>
#include <map>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace fes::host {

namespace {

constexpr std::array<AssetKindInfo, kAssetKindCount> kKinds = {{
    {AssetKind::palette, "Palette", "fespal", "fes-palette"},
    {AssetKind::chr, "CHR", "feschr", "fes-chr"},
    {AssetKind::tilemap, "Tilemap", "fesmap", "fes-tilemap"},
    {AssetKind::sfx, "SFX", "fessfx", "fes-sfx"},
    {AssetKind::bgm, "BGM", "fesbgm", "fes-bgm"},
}};

constexpr std::string_view kPaletteMagic = "FPAL";
constexpr std::string_view kTilemapMagic = "FMAP";
constexpr std::uint8_t kVersion = 1;

// Entries may share streams, so a small bank can unfold to much more. No real one comes close.
constexpr std::size_t kMaxSoundCommands = 2U * std::size_t{FES_SOUND_BANK_MAX_BYTES};
constexpr const char* kTooManyCommands = "all sounds together have more than 131072 commands";

class FormatError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

[[noreturn]] void fail(const std::string& message) {
    throw FormatError(message);
}

void require(bool condition, const char* message) {
    if (!condition) {
        fail(message);
    }
}

// Runs `operation`, and turns its exceptions into failures.
template <typename Operation>
IoResult guarded(Operation operation) {
    try {
        operation();
        return IoResult::success();
    } catch (const std::exception& error) {
        return IoResult::failure(error.what());
    }
}

// Runs `operation` for a part of an asset, whose errors then begin with `where`.
template <typename Where, typename Operation>
void within(const Where& where, Operation operation) {
    try {
        operation();
    } catch (const FormatError& error) {
        fail(std::string(where()) + ": " + error.what());
    }
}

std::string numbered(const char* name, std::size_t index) {
    return std::string(name) + " " + std::to_string(index);
}

bool ends_with_ignoring_case(std::string_view text, std::string_view end) {
    const auto lower = [](char c) {
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    };
    return text.size() >= end.size() &&
           std::ranges::equal(text.substr(text.size() - end.size()), end, {}, lower, lower);
}

/* ---- Reading JSON ---- */

void check_members(
    const json::Value& value,
    std::initializer_list<std::string_view> allowed
) {
    const json::Object* object = value.object();
    if (object == nullptr) {
        fail("expected an object");
    }
    for (const json::Member& member : *object) {
        if (std::ranges::find(allowed, std::string_view(member.key)) == allowed.end()) {
            fail("unknown member \"" + member.key + "\"");
        }
    }
}

const json::Value& member(const json::Value& object, const char* key) {
    const json::Value* value = object.find(key);
    if (value == nullptr) {
        fail(std::string("\"") + key + "\" is missing");
    }
    return *value;
}

const json::Array& array_of(const json::Value& value, std::size_t min, std::size_t max) {
    const json::Array* array = value.array();
    if (array == nullptr || array->size() < min || array->size() > max) {
        fail(
            "expected an array of " + std::to_string(min) +
            (min == max ? "" : " to " + std::to_string(max)) + " elements"
        );
    }
    return *array;
}

int integer_in(const json::Value& value, int min, int max) {
    const std::int64_t* number = value.integer();
    if (number == nullptr || *number < min || *number > max) {
        fail("expected a whole number from " + std::to_string(min) + " to " + std::to_string(max));
    }
    return static_cast<int>(*number);
}

std::uint8_t byte_in(const json::Value& value, int max) {
    return static_cast<std::uint8_t>(integer_in(value, 0, max));
}

void check_header(const json::Value& value, AssetKind kind) {
    const std::string* format = value.find("format") ? value.find("format")->string() : nullptr;
    const char* expected = asset_kind_info(kind).format;
    if (format == nullptr || *format != expected) {
        fail(std::string("\"format\" is not \"") + expected + "\"");
    }
    const std::int64_t* version = member(value, "version").integer();
    require(version != nullptr && *version == kVersion, "unknown version");
}

json::Object header(AssetKind kind) {
    return {{"format", asset_kind_info(kind).format}, {"version", int{kVersion}}};
}

template <typename Range>
json::Array numbers(const Range& range) {
    return json::Array(range.begin(), range.end());
}

// Reads rows of numbers up to `max` into the bytes of `out`.
void read_rows(
    const json::Value& value,
    std::size_t columns,
    int max,
    std::span<std::uint8_t> out
) {
    const std::size_t row_count = out.size() / columns;
    const json::Array& rows = array_of(value, row_count, row_count);
    for (std::size_t y = 0; y < row_count; ++y) {
        within([y] { return numbered("row", y); }, [&] {
            const json::Array& row = array_of(rows[y], columns, columns);
            for (std::size_t x = 0; x < columns; ++x) {
                within([x] { return numbered("column", x); }, [&] {
                    out[y * columns + x] = byte_in(row[x], max);
                });
            }
        });
    }
}

json::Array to_rows(std::span<const std::uint8_t> data, std::size_t columns) {
    json::Array rows;
    for (std::size_t at = 0; at < data.size(); at += columns) {
        rows.emplace_back(numbers(data.subspan(at, columns)));
    }
    return rows;
}

/* ---- Reading binaries ---- */

void check_magic(std::span<const std::uint8_t> data, std::string_view magic, std::size_t size) {
    require(
        data.size() >= magic.size() && std::equal(magic.begin(), magic.end(), data.begin()),
        "not a file of this kind"
    );
    require(data.size() == size, "the file has the wrong size");
    require(data[4] == kVersion, "unknown version");
    require(data[5] == 0U, "unknown flags");
}

Bytes binary_header(std::string_view magic) {
    Bytes bytes(magic.begin(), magic.end());
    bytes.push_back(kVersion);
    bytes.push_back(0U);
    return bytes;
}

std::uint32_t read_u32(std::span<const std::uint8_t> data, std::size_t at) {
    return data[at] | (std::uint32_t{data[at + 1U]} << 8U) |
           (std::uint32_t{data[at + 2U]} << 16U) | (std::uint32_t{data[at + 3U]} << 24U);
}

void write_u32(Bytes& bytes, std::size_t at, std::size_t value) {
    for (std::size_t i = 0; i < 4U; ++i) {
        bytes[at + i] = static_cast<std::uint8_t>(value >> (8U * i));
    }
}

/* ---- Sounds ---- */

AssetKind asset_kind(fes_sound_kind_t kind) {
    return kind == FES_SOUND_SFX ? AssetKind::sfx : AssetKind::bgm;
}

const char* list_key(fes_sound_kind_t kind) {
    return kind == FES_SOUND_SFX ? "sounds" : "songs";
}

std::string sound_place(fes_sound_kind_t kind, std::size_t index, const Sound& sound) {
    std::string place = numbered(kind == FES_SOUND_SFX ? "sound" : "song", index);
    return sound.name.empty() ? place : place + " (" + sound.name + ")";
}

std::size_t frames_of(const SoundCommand& command, std::uint8_t& length) {
    if (command.op == FES_SOUND_OP_LENGTH) {
        length = command.a;
    }
    if (command.op == FES_SOUND_OP_HOLD) {
        return command.a;
    }
    return command.is_note() || command.op == FES_SOUND_OP_REST ? length : 0U;
}

Bytes encode_stream(std::span<const SoundCommand> stream) {
    Bytes bytes;
    for (const SoundCommand& command : stream) {
        const SoundOpInfo* info = sound_op_info(command.op);
        // What the validation of the core cannot see.
        require(
            info != nullptr && (info->arg_count > 0U || command.a == 0U) &&
                (info->arg_count > 1U || command.b == 0U),
            "unknown command"
        );
        bytes.push_back(command.op);
        if (info->arg_count > 0U) {
            bytes.push_back(command.a);
        }
        if (info->arg_count > 1U) {
            bytes.push_back(command.b);
        }
    }
    bytes.push_back(FES_SOUND_OP_END);
    return bytes;
}

// Whether the core accepts this stream, judged from a bank with nothing else in it.
fes_status_t check_stream(std::size_t channel, std::span<const std::uint8_t> stream) {
    constexpr std::size_t kStreamAt = 20;
    Bytes bank(kStreamAt);
    std::ranges::copy(std::string_view("FSFX"), bank.begin());
    bank[4] = FES_SOUND_VERSION;
    bank[6] = 1U; // One entry...
    bank[8] = 12U; // ...at this offset...
    bank[12] = static_cast<std::uint8_t>(1U << channel); // ...with one stream.
    bank[16] = kStreamAt;
    bank.insert(bank.end(), stream.begin(), stream.end());
    return fes_sound_bank_validate(FES_SOUND_SFX, bank.data(), bank.size(), nullptr);
}

void check_stream_commands(std::size_t channel, std::span<const SoundCommand> stream) {
    const fes_status_t status = check_stream(channel, encode_stream(stream));
    if (status == FES_ERR_LIMIT) {
        fail("too long for a bank of 64 KiB");
    }
    for (std::size_t i = 0; status != FES_OK && i < stream.size(); ++i) {
        if (check_stream(channel, encode_stream(stream.subspan(i, 1U))) != FES_OK) {
            const SoundOpInfo* info = sound_op_info(stream[i].op);
            fail(
                numbered("command", i) + " (" + info->name +
                ") has a value that this channel does not support"
            );
        }
    }
    require(status == FES_OK, fes_status_string(status));
}

void check_name(const std::string& name) {
    const bool printable = std::ranges::none_of(name, [](char c) {
        return static_cast<unsigned char>(c) < 0x20U || c == 0x7F;
    });
    if (name.size() > kMaxSoundName || !printable || !json::is_utf8(name)) {
        fail(
            "expected a name on one line of at most " + std::to_string(kMaxSoundName) + " bytes"
        );
    }
}

json::Value command_to_json(const SoundCommand& command) {
    const SoundOpInfo* info = sound_op_info(command.op);
    json::Array array;
    array.emplace_back(info == nullptr ? "?" : info->name);
    if (command.is_note()) {
        array.emplace_back(command.op);
    } else if (command.op == FES_SOUND_OP_PERIOD) {
        array.emplace_back(command.a | (command.b << 8));
    } else if (info != nullptr && info->arg_count > 0U) {
        array.emplace_back(command.a);
        if (info->arg_count > 1U) {
            array.emplace_back(command.b);
        }
    }
    return array;
}

SoundCommand command_from_json(const json::Value& value) {
    const json::Array& array = array_of(value, 1U, 3U);
    const std::string* name = array[0].string();
    const auto info = std::ranges::find_if(kSoundOps, [name](const SoundOpInfo& op) {
        return name != nullptr && *name == op.name;
    });
    if (info == kSoundOps.end()) {
        fail("unknown command" + (name == nullptr ? std::string() : " \"" + *name + "\""));
    }
    const bool one_number = info->op == 0U || info->op == FES_SOUND_OP_PERIOD;
    const std::size_t count = one_number ? 1U : info->arg_count;
    if (array.size() != 1U + count) {
        fail(std::string("\"") + info->name + "\" takes " + numbered("arguments:", count));
    }
    if (info->op == 0U) {
        return {.op = byte_in(array[1], 0x7F)};
    }
    if (info->op == FES_SOUND_OP_PERIOD) {
        const int period = integer_in(array[1], 0, 0xFFFF);
        return {
            info->op, static_cast<std::uint8_t>(period & 0xFF),
            static_cast<std::uint8_t>(period >> 8)
        };
    }
    return {
        info->op,
        count > 0U ? byte_in(array[1], 0xFF) : std::uint8_t{0},
        count > 1U ? byte_in(array[2], 0xFF) : std::uint8_t{0},
    };
}

Sound sound_from_json(const json::Value& value, fes_sound_kind_t kind) {
    Sound sound;
    if (kind == FES_SOUND_SFX) {
        check_members(value, {"name", "channels"});
    } else {
        check_members(value, {"name", "frames_per_row", "channels"});
        within([] { return "frames_per_row"; }, [&] {
            sound.frames_per_row = integer_in(member(value, "frames_per_row"), 1, kMaxFramesPerRow);
        });
    }
    const std::string* name = member(value, "name").string();
    require(name != nullptr, "\"name\" is not a string");
    check_name(*name);
    sound.name = *name;

    const json::Value& channels = member(value, "channels");
    check_members(
        channels,
        {kChannelKeys[0], kChannelKeys[1], kChannelKeys[2], kChannelKeys[3], kChannelKeys[4]}
    );
    require(!channels.object()->empty(), "at least one channel is necessary");
    for (std::size_t ch = 0; ch < kChannelKeys.size(); ++ch) {
        const json::Value* commands = channels.find(kChannelKeys[ch]);
        if (commands == nullptr) {
            continue;
        }
        within([ch] { return kChannelKeys[ch]; }, [&] {
            SoundStream& stream = sound.channels[ch].emplace();
            const json::Array& array = array_of(*commands, 0U, FES_SOUND_BANK_MAX_BYTES);
            for (std::size_t i = 0; i < array.size(); ++i) {
                within([i] { return numbered("command", i); }, [&] {
                    stream.push_back(command_from_json(array[i]));
                });
            }
            check_stream_commands(ch, stream);
        });
    }
    return sound;
}

SoundStream decode_stream(
    std::span<const std::uint8_t> bank,
    std::size_t at,
    std::size_t max_commands
) {
    SoundStream stream;
    while (bank[at] != FES_SOUND_OP_END) {
        const SoundOpInfo* info = sound_op_info(bank[at]);
        require(info != nullptr && at + info->arg_count + 1U < bank.size(), "unknown command");
        require(stream.size() < max_commands, kTooManyCommands);
        stream.push_back({
            bank[at],
            info->arg_count > 0U ? bank[at + 1U] : std::uint8_t{0},
            info->arg_count > 1U ? bank[at + 2U] : std::uint8_t{0},
        });
        at += 1U + info->arg_count;
    }
    return stream;
}

} // namespace

/* ---- Kinds ---- */

const AssetKindInfo& asset_kind_info(AssetKind kind) {
    return kKinds.at(static_cast<std::size_t>(kind));
}

bool is_json_path(std::string_view path) {
    return ends_with_ignoring_case(path, ".json");
}

std::optional<AssetKind> asset_kind_of_path(std::string_view path) {
    if (is_json_path(path)) {
        path.remove_suffix(5U);
    }
    for (const AssetKindInfo& info : kKinds) {
        if (ends_with_ignoring_case(path, std::string(".") + info.extension)) {
            return info.kind;
        }
    }
    return std::nullopt;
}

/* ---- Palette ---- */

json::Value to_json(const PaletteAsset& asset) {
    json::Object object = header(AssetKind::palette);
    object.push_back({"backdrop", asset.backdrop});
    for (const auto& [key, palettes] : {std::pair("bg", &asset.bg), std::pair("obj", &asset.obj)}) {
        json::Array array;
        for (const PaletteColors& colors : *palettes) {
            array.emplace_back(numbers(colors));
        }
        object.push_back({key, std::move(array)});
    }
    return object;
}

IoResult from_json(const json::Value& value, PaletteAsset& out) {
    return guarded([&] {
        check_header(value, AssetKind::palette);
        check_members(value, {"format", "version", "backdrop", "bg", "obj"});
        PaletteAsset asset;
        within([] { return "backdrop"; }, [&] {
            asset.backdrop = byte_in(member(value, "backdrop"), FES_PALETTE_SIZE - 1);
        });
        for (const auto& [key, palettes] :
             {std::pair("bg", &asset.bg), std::pair("obj", &asset.obj)}) {
            std::array<std::uint8_t, FES_SUBPALETTE_COUNT * std::tuple_size_v<PaletteColors>> all{};
            within([key = key] { return key; }, [&, key = key] {
                read_rows(
                    member(value, key), std::tuple_size_v<PaletteColors>, FES_PALETTE_SIZE - 1, all
                );
            });
            for (std::size_t i = 0; i < all.size(); ++i) {
                (*palettes)[i / 3U][i % 3U] = all[i];
            }
        }
        out = asset;
    });
}

IoResult to_binary(const PaletteAsset& asset, Bytes& out) {
    return guarded([&] {
        Bytes bytes = binary_header(kPaletteMagic);
        bytes.push_back(asset.backdrop);
        for (const auto* palettes : {&asset.bg, &asset.obj}) {
            for (const PaletteColors& colors : *palettes) {
                bytes.push_back(0U); // Color 0 is transparent.
                bytes.insert(bytes.end(), colors.begin(), colors.end());
            }
        }
        out = std::move(bytes);
    });
}

IoResult from_binary(std::span<const std::uint8_t> data, PaletteAsset& out) {
    return guarded([&] {
        check_magic(data, kPaletteMagic, kPaletteFileBytes);
        PaletteAsset asset;
        asset.backdrop = data[6];
        std::size_t at = 7;
        for (auto* palettes : {&asset.bg, &asset.obj}) {
            for (PaletteColors& colors : *palettes) {
                require(data[at] == 0U, "color 0 of a palette is not 0");
                std::ranges::copy(data.subspan(at + 1U, colors.size()), colors.begin());
                at += FES_SUBPALETTE_COLORS;
            }
        }
        require(
            std::ranges::all_of(data.subspan(6), [](int color) { return color < 64; }),
            "a color is not one of the 64"
        );
        out = asset;
    });
}

/* ---- CHR ---- */

json::Value to_json(const ChrAsset& asset) {
    // {"banks": [[tile, ...], ...]}, where a tile is 8 strings of 8 digits, on one line.
    json::Array banks;
    for (std::size_t bank = 0; bank < asset.bank_count(); ++bank) {
        json::Array tiles;
        for (std::size_t tile = 0; tile < FES_CHR_BANK_TILES; ++tile) {
            std::array<std::uint8_t, FES_TILE_PIXELS> pixels{};
            fes_chr_unpack_tile(
                &asset.data[bank * FES_CHR_BANK_BYTES + tile * FES_TILE_BYTES], pixels.data()
            );
            json::Array rows;
            for (std::size_t y = 0; y < 8U; ++y) {
                std::string row;
                for (std::size_t x = 0; x < 8U; ++x) {
                    row += static_cast<char>('0' + pixels[8U * y + x]);
                }
                rows.emplace_back(std::move(row));
            }
            tiles.emplace_back(std::move(rows));
        }
        banks.emplace_back(std::move(tiles));
    }
    json::Object object = header(AssetKind::chr);
    object.push_back({"banks", std::move(banks)});
    return object;
}

IoResult from_json(const json::Value& value, ChrAsset& out) {
    return guarded([&] {
        check_header(value, AssetKind::chr);
        check_members(value, {"format", "version", "banks"});
        ChrAsset asset;
        asset.data.clear();
        const json::Array& banks = array_of(member(value, "banks"), 1U, FES_CHR_BANK_COUNT);
        for (std::size_t bank = 0; bank < banks.size(); ++bank) {
            within([bank] { return numbered("bank", bank); }, [&] {
                const json::Array& tiles =
                    array_of(banks[bank], FES_CHR_BANK_TILES, FES_CHR_BANK_TILES);
                for (std::size_t tile = 0; tile < tiles.size(); ++tile) {
                    within([tile] { return numbered("tile", tile); }, [&] {
                        std::string digits;
                        for (const json::Value& row : array_of(tiles[tile], 8U, 8U)) {
                            const std::string* text = row.string();
                            if (text == nullptr || text->size() != 8U ||
                                text->find_first_not_of("0123") != std::string::npos) {
                                fail("expected 8 strings of 8 digits from 0 to 3");
                            }
                            digits += *text;
                        }
                        std::array<std::uint8_t, FES_TILE_PIXELS> pixels{};
                        std::ranges::transform(digits, pixels.begin(), [](char digit) {
                            return static_cast<std::uint8_t>(digit - '0');
                        });
                        std::array<std::uint8_t, FES_TILE_BYTES> packed{};
                        fes_chr_pack_tile(pixels.data(), packed.data());
                        asset.data.insert(asset.data.end(), packed.begin(), packed.end());
                    });
                }
            });
        }
        out = std::move(asset);
    });
}

IoResult to_binary(const ChrAsset& asset, Bytes& out) {
    return guarded([&] { out = Bytes(asset.data); });
}

IoResult from_binary(std::span<const std::uint8_t> data, ChrAsset& out) {
    return guarded([&] {
        require(
            !data.empty() && data.size() % FES_CHR_BANK_BYTES == 0U,
            "the size is not a multiple of 1024 bytes"
        );
        require(
            data.size() / FES_CHR_BANK_BYTES <= FES_CHR_BANK_COUNT, "there are more than 256 banks"
        );
        out.data = Bytes(data.begin(), data.end());
    });
}

/* ---- Tilemap ---- */

json::Value to_json(const TilemapAsset& asset) {
    json::Object object = header(AssetKind::tilemap);
    object.push_back({"width", int{FES_NAMETABLE_COLS}});
    object.push_back({"height", int{FES_NAMETABLE_ROWS}});
    object.push_back({"tiles", to_rows(asset.tiles, FES_NAMETABLE_COLS)});
    object.push_back({"attributes", to_rows(asset.attributes, FES_ATTRIBUTE_COLS)});
    return object;
}

IoResult from_json(const json::Value& value, TilemapAsset& out) {
    return guarded([&] {
        check_header(value, AssetKind::tilemap);
        check_members(value, {"format", "version", "width", "height", "tiles", "attributes"});
        const std::int64_t* width = member(value, "width").integer();
        const std::int64_t* height = member(value, "height").integer();
        require(
            width != nullptr && *width == FES_NAMETABLE_COLS && height != nullptr &&
                *height == FES_NAMETABLE_ROWS,
            "the size is not 32 x 30 tiles"
        );
        TilemapAsset asset;
        within([] { return "tiles"; }, [&] {
            read_rows(member(value, "tiles"), FES_NAMETABLE_COLS, 0xFF, asset.tiles);
        });
        within([] { return "attributes"; }, [&] {
            read_rows(
                member(value, "attributes"), FES_ATTRIBUTE_COLS, FES_SUBPALETTE_COUNT - 1,
                asset.attributes
            );
        });
        out = asset;
    });
}

IoResult to_binary(const TilemapAsset& asset, Bytes& out) {
    return guarded([&] {
        Bytes bytes = binary_header(kTilemapMagic);
        bytes.push_back(FES_NAMETABLE_COLS);
        bytes.push_back(FES_NAMETABLE_ROWS);
        bytes.insert(bytes.end(), asset.tiles.begin(), asset.tiles.end());
        bytes.insert(bytes.end(), asset.attributes.begin(), asset.attributes.end());
        out = std::move(bytes);
    });
}

IoResult from_binary(std::span<const std::uint8_t> data, TilemapAsset& out) {
    return guarded([&] {
        check_magic(data, kTilemapMagic, kTilemapFileBytes);
        require(
            data[6] == FES_NAMETABLE_COLS && data[7] == FES_NAMETABLE_ROWS,
            "the size is not 32 x 30 tiles"
        );
        TilemapAsset asset;
        const auto tiles = data.subspan(kTilemapHeaderBytes, asset.tiles.size());
        const auto attributes = data.last(asset.attributes.size());
        require(
            std::ranges::all_of(attributes, [](int palette) { return palette < 4; }),
            "an attribute is not a palette from 0 to 3"
        );
        std::ranges::copy(tiles, asset.tiles.begin());
        std::ranges::copy(attributes, asset.attributes.begin());
        out = asset;
    });
}

/* ---- Sounds ---- */

bool SoundCommand::waits() const {
    return is_note() || op == FES_SOUND_OP_REST || op == FES_SOUND_OP_HOLD;
}

const SoundOpInfo* sound_op_info(std::uint8_t op) {
    const auto found =
        std::ranges::find(kSoundOps, op < 0x80U ? std::uint8_t{0} : op, &SoundOpInfo::op);
    return found == kSoundOps.end() ? nullptr : &*found;
}

std::optional<std::string> sound_stream_problem(
    std::size_t channel,
    std::span<const SoundCommand> stream
) {
    const IoResult result = guarded([&] { check_stream_commands(channel, stream); });
    return result.ok() ? std::nullopt : std::optional(result.message);
}

int natural_frames_per_row(const Sound& sound) {
    std::size_t divisor = 0;
    for (const auto& stream : sound.channels) {
        std::uint8_t length = 1;
        for (const SoundCommand& command : stream ? *stream : SoundStream()) {
            divisor = std::gcd(divisor, frames_of(command, length));
        }
    }
    return divisor == 0U ? kDefaultFramesPerRow : static_cast<int>(divisor);
}

json::Value to_json(const SoundAsset& asset) {
    json::Array sounds;
    for (const Sound& sound : asset.sounds) {
        json::Object channels;
        for (std::size_t ch = 0; ch < kChannelKeys.size(); ++ch) {
            if (const auto& stream = sound.channels[ch]) {
                json::Array commands;
                std::ranges::transform(*stream, std::back_inserter(commands), command_to_json);
                channels.push_back({kChannelKeys[ch], std::move(commands)});
            }
        }
        json::Object object = {{"name", sound.name}};
        if (asset.kind == FES_SOUND_BGM) {
            object.push_back({"frames_per_row", sound.frames_per_row});
        }
        object.push_back({"channels", std::move(channels)});
        sounds.emplace_back(std::move(object));
    }
    json::Object object = header(asset_kind(asset.kind));
    object.push_back({list_key(asset.kind), std::move(sounds)});
    return object;
}

IoResult from_json(const json::Value& value, SoundAsset& out) {
    return guarded([&] {
        const char* key = list_key(out.kind);
        check_header(value, asset_kind(out.kind));
        check_members(value, {"format", "version", key});
        SoundAsset asset{out.kind, {}};
        const json::Array& sounds = array_of(member(value, key), 1U, FES_SOUND_MAX_ENTRIES);
        for (std::size_t i = 0; i < sounds.size(); ++i) {
            within([&] { return numbered(out.kind == FES_SOUND_SFX ? "sound" : "song", i); }, [&] {
                asset.sounds.push_back(sound_from_json(sounds[i], out.kind));
            });
        }
        out = std::move(asset);
    });
}

IoResult to_binary(const SoundAsset& asset, Bytes& out) {
    return guarded([&] {
        const std::size_t count = asset.sounds.size();
        require(count > 0U, "there is no sound");
        require(count <= FES_SOUND_MAX_ENTRIES, "there are more than 256 sounds");
        // All headers first, then the streams. Equal streams are stored once.
        Bytes bank(8U + 4U * count);
        std::ranges::copy(
            std::string_view(asset.kind == FES_SOUND_SFX ? "FSFX" : "FBGM"), bank.begin()
        );
        bank[4] = FES_SOUND_VERSION;
        bank[6] = static_cast<std::uint8_t>(count);
        bank[7] = static_cast<std::uint8_t>(count >> 8U);
        std::vector<std::size_t> fields; // Where the offsets of the streams go, in order.
        for (std::size_t i = 0; i < count; ++i) {
            write_u32(bank, 8U + 4U * i, bank.size());
            const std::size_t entry = bank.size();
            bank.resize(entry + 4U);
            for (std::size_t ch = 0; ch < asset.sounds[i].channels.size(); ++ch) {
                if (asset.sounds[i].channels[ch]) {
                    bank[entry] = static_cast<std::uint8_t>(bank[entry] | (1U << ch));
                    fields.push_back(bank.size());
                    bank.resize(bank.size() + 4U);
                }
            }
            if (bank[entry] == 0U) {
                fail(sound_place(asset.kind, i, asset.sounds[i]) + " has no channel");
            }
        }
        std::map<Bytes, std::size_t> offsets;
        std::size_t field = 0;
        std::size_t commands = 0;
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t ch = 0; ch < asset.sounds[i].channels.size(); ++ch) {
                const auto& stream = asset.sounds[i].channels[ch];
                if (!stream) {
                    continue;
                }
                within([&] {
                    return sound_place(asset.kind, i, asset.sounds[i]) + ", " + kChannelKeys[ch];
                }, [&] {
                    check_stream_commands(ch, *stream);
                    // from_binary() unfolds shared streams, and has the same limit.
                    commands += stream->size();
                    require(commands <= kMaxSoundCommands, kTooManyCommands);
                    const auto [found, is_new] =
                        offsets.try_emplace(encode_stream(*stream), bank.size());
                    if (is_new) {
                        bank.insert(bank.end(), found->first.begin(), found->first.end());
                    }
                    write_u32(bank, fields[field++], found->second);
                });
            }
        }
        if (bank.size() > FES_SOUND_BANK_MAX_BYTES) {
            fail("the bank has " + std::to_string(bank.size()) + " bytes, more than 65536");
        }
        const fes_status_t status =
            fes_sound_bank_validate(asset.kind, bank.data(), bank.size(), nullptr);
        require(status == FES_OK, fes_status_string(status));
        out = std::move(bank);
    });
}

IoResult from_binary(std::span<const std::uint8_t> data, SoundAsset& out) {
    return guarded([&] {
        std::uint32_t count = 0;
        require(!data.empty(), "the file is empty");
        const fes_status_t status =
            fes_sound_bank_validate(out.kind, data.data(), data.size(), &count);
        if (status != FES_OK) {
            fail(std::string("not a valid sound bank: ") + fes_status_string(status));
        }
        SoundAsset asset{out.kind, std::vector<Sound>(count)};
        std::size_t commands_left = kMaxSoundCommands;
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t entry = read_u32(data, 8U + 4U * i);
            std::size_t field = entry + 4U;
            for (std::size_t ch = 0; ch < FES_APU_CHANNEL_COUNT; ++ch) {
                if ((data[entry] & (1U << ch)) != 0U) {
                    asset.sounds[i].channels[ch] =
                        decode_stream(data, read_u32(data, field), commands_left);
                    commands_left -= asset.sounds[i].channels[ch]->size();
                    field += 4U;
                }
            }
            if (out.kind == FES_SOUND_BGM) {
                asset.sounds[i].frames_per_row = natural_frames_per_row(asset.sounds[i]);
            }
        }
        out = std::move(asset);
    });
}

} // namespace fes::host
