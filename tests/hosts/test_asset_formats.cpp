#include "host_test.hpp"

#include "asset_formats.hpp"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

using namespace fes::host;

namespace {

std::uint32_t random_state = 1;

std::uint8_t random_below(std::uint32_t limit) {
    return static_cast<std::uint8_t>(test_random(&random_state) % limit);
}

PaletteAsset test_palette() {
    PaletteAsset asset;
    asset.backdrop = 0x21;
    std::uint8_t color = 1;
    for (auto* palettes : {&asset.bg, &asset.obj}) {
        for (PaletteColors& colors : *palettes) {
            for (std::uint8_t& c : colors) {
                c = color;
                color = static_cast<std::uint8_t>((color + 5U) % FES_PALETTE_SIZE);
            }
        }
    }
    return asset;
}

ChrAsset test_chr() {
    ChrAsset asset;
    asset.data.resize(std::size_t{3} * FES_CHR_BANK_BYTES);
    std::ranges::generate(asset.data, [] { return random_below(256); });
    return asset;
}

TilemapAsset test_tilemap() {
    TilemapAsset asset;
    std::ranges::generate(asset.tiles, [] { return random_below(256); });
    std::ranges::generate(asset.attributes, [] { return random_below(4); });
    return asset;
}

// Two entries that use every command and every channel, one of them with an empty stream.
SoundAsset test_sounds(fes_sound_kind_t kind) {
    const SoundStream tone = {
        {FES_SOUND_OP_VOLUME, 0x34}, {FES_SOUND_OP_DUTY, 1},
        {FES_SOUND_OP_SWEEP, 0x9A},  {FES_SOUND_OP_LENGTH, 12},
        {FES_SOUND_OP_LOOP},         {60},
        {FES_SOUND_OP_REST},         {FES_SOUND_OP_PERIOD, 0xFF, 0x07},
        {FES_SOUND_OP_HOLD, 24},
    };
    Sound first{.name = "Fanfare \"\xE3\x81\x82\"", .channels = {}};
    first.channels[FES_APU_PULSE1] = tone;
    first.channels[FES_APU_TRIANGLE] = tone; // The same bytes, stored once.
    first.channels[FES_APU_NOISE] = SoundStream{{FES_SOUND_OP_PERIOD, 1, 0x80}, {0x1F}};
    first.channels[FES_APU_DMC] = SoundStream{{FES_SOUND_OP_SAMPLE, 63, 3}, {0x0F}};
    Sound second{.name = "", .channels = {}};
    second.channels[FES_APU_PULSE2] = SoundStream{};
    if (kind == FES_SOUND_BGM) {
        first.frames_per_row = 12;
    }
    return {kind, {first, second}};
}

template <typename Asset>
Asset without_file_only_parts(Asset asset) {
    if constexpr (std::is_same_v<Asset, SoundAsset>) {
        for (Sound& sound : asset.sounds) {
            sound.name.clear();
            sound.frames_per_row = asset.kind == FES_SOUND_BGM ? natural_frames_per_row(sound)
                                                               : kDefaultFramesPerRow;
        }
    }
    return asset;
}

template <typename Asset>
Asset blank_like(const Asset& asset) {
    if constexpr (std::is_same_v<Asset, SoundAsset>) {
        return SoundAsset{asset.kind, {}};
    } else {
        return Asset();
    }
}

template <typename Asset>
Bytes binary_of(const Asset& asset) {
    Bytes bytes;
    const IoResult result = to_binary(asset, bytes);
    if (!result.ok()) {
        (void)std::fprintf(stderr, "%s\n", result.message.c_str());
    }
    CHECK(result.ok());
    return bytes;
}

// asset -> JSON text -> asset -> binary -> asset -> the same binary
template <typename Asset>
void check_round_trip(const Asset& asset) {
    const std::string text = json::write(to_json(asset));
    Asset from_text = blank_like(asset);
    const IoResult read = asset_from_file("x.json", Bytes(text.begin(), text.end()), from_text);
    if (!read.ok()) {
        (void)std::fprintf(stderr, "%s\n", read.message.c_str());
    }
    CHECK(read.ok());
    CHECK(from_text == asset);
    CHECK(json::write(to_json(from_text)) == text);

    const Bytes bytes = binary_of(from_text);
    Asset from_bytes = blank_like(asset);
    CHECK(asset_from_file("x.bin", bytes, from_bytes).ok());
    CHECK(from_bytes == without_file_only_parts(asset));
    CHECK(binary_of(from_bytes) == bytes);
}

// Damaged files are refused without touching the output; what is accepted can be written again.
template <typename Asset>
void check_damage(const Asset& asset, bool any_content_is_valid = false) {
    const Bytes bytes = binary_of(asset);
    const Asset before = blank_like(asset);
    for (std::size_t size = 0; size < bytes.size(); size += size < 64U ? 1U : 61U) {
        Asset out = before;
        const Bytes cut(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(size));
        const bool whole_banks =
            any_content_is_valid && size > 0U && size % FES_CHR_BANK_BYTES == 0U;
        CHECK(from_binary(cut, out).ok() == whole_banks);
        CHECK(whole_banks || out == before);
    }
    for (int i = 0; i < 3000; ++i) {
        Bytes damaged = bytes;
        damaged[test_random(&random_state) % damaged.size()] = random_below(256);
        Asset out = before;
        if (from_binary(damaged, out).ok()) {
            Bytes again;
            const IoResult written = to_binary(out, again);
            Asset reread = before;
            CHECK(!written.ok() || (from_binary(again, reread).ok() && reread == out));
        } else {
            CHECK(out == before);
        }
    }
    const std::string text = json::write(to_json(asset));
    for (int i = 0; i < 300; ++i) {
        std::string damaged = text;
        damaged[test_random(&random_state) % damaged.size()] =
            static_cast<char>(random_below(128));
        Asset out = before;
        const IoResult read =
            asset_from_file("x.JSON", Bytes(damaged.begin(), damaged.end()), out);
        CHECK(read.ok() || (out == before && !read.message.empty()));
    }
}

template <typename Asset>
bool json_fails(std::string_view text, std::string_view message, Asset out = {}) {
    const IoResult result = asset_from_file("x.json", Bytes(text.begin(), text.end()), out);
    if (result.ok() || result.message.find(message) == std::string::npos) {
        (void)std::fprintf(stderr, "unexpected message: %s\n", result.message.c_str());
        return false;
    }
    return true;
}

// Replaces the first `from` of the JSON text.
template <typename Asset>
std::string edited(const Asset& asset, std::string_view from, std::string_view to) {
    std::string text = json::write(to_json(asset));
    const std::size_t at = text.find(from);
    REQUIRE(at != std::string::npos);
    return text.replace(at, from.size(), to);
}

void test_kinds() {
    CHECK(asset_kind_of_path("a/b.fespal") == AssetKind::palette);
    CHECK(asset_kind_of_path("b.FesChr") == AssetKind::chr);
    CHECK(asset_kind_of_path("b.fesmap.json") == AssetKind::tilemap);
    CHECK(asset_kind_of_path(".fessfx.JSON") == AssetKind::sfx);
    CHECK(asset_kind_of_path("x.fesbgm") == AssetKind::bgm);
    for (const char* path : {"", "x", "x.json", "fespal", "x.fespal.png", "x.fes", "x.fespal.json.json"}) {
        CHECK(!asset_kind_of_path(path));
    }
    CHECK(is_json_path("x.Json") && !is_json_path("json") && !is_json_path("x.fespal"));
    for (std::size_t i = 0; i < kAssetKindCount; ++i) {
        CHECK(asset_kind_info(static_cast<AssetKind>(i)).kind == static_cast<AssetKind>(i));
    }
}

void test_palette_format() {
    const PaletteAsset asset = test_palette();
    check_round_trip(asset);
    check_round_trip(PaletteAsset());
    check_damage(asset);
    const Bytes bytes = binary_of(asset);
    CHECK_INT(bytes.size(), 39);
    CHECK(std::string(bytes.begin(), bytes.begin() + 4) == "FPAL");
    CHECK_INT(bytes[4], 1);
    CHECK_INT(bytes[6], asset.backdrop);
    // Color c of background palette p is at 7 + 4p + c, and sprite palettes follow.
    CHECK_INT(bytes[7 + 4 * 2 + 3], asset.bg[2][2]);
    CHECK_INT(bytes[23 + 4 * 3 + 1], asset.obj[3][0]);
    for (const auto& [at, value] : {std::pair(0, 'X'), {4, 2}, {5, 1}, {6, 64}, {7, 1}, {8, 64}}) {
        Bytes bad = bytes;
        bad[static_cast<std::size_t>(at)] = static_cast<std::uint8_t>(value);
        PaletteAsset out;
        CHECK(!from_binary(bad, out).ok());
    }
    CHECK(json_fails<PaletteAsset>(edited(asset, "33", "64"), "backdrop: expected a whole number"));
    CHECK(json_fails<PaletteAsset>(edited(asset, "33", "3.0"), "backdrop"));
    CHECK(json_fails<PaletteAsset>(edited(asset, "[1,", "[-1,"), "bg: row 0: column 0"));
    CHECK(json_fails<PaletteAsset>(edited(asset, "[1,", "[1, 1,"), "array of 3 elements"));
    CHECK(json_fails<PaletteAsset>(edited(asset, "\"obj\"", "\"object\""), "unknown member"));
    CHECK(json_fails<PaletteAsset>(edited(asset, "\"version\": 1", "\"version\": 2"), "version"));
    CHECK(json_fails<PaletteAsset>(edited(asset, "fes-palette", "fes-chr"), "format"));
    CHECK(json_fails<PaletteAsset>("[]", "format"));
    CHECK(json_fails<PaletteAsset>("{\"format\":\"fes-palette\"}", "version"));
    CHECK(json_fails<PaletteAsset>("{", "line 1"));
}

void test_chr_format() {
    const ChrAsset asset = test_chr();
    check_round_trip(asset);
    check_round_trip(ChrAsset());
    check_damage(asset, true);
    CHECK(binary_of(asset) == asset.data); // The raw NES format.
    CHECK_INT(asset.bank_count(), 3);
    ChrAsset out;
    CHECK(from_binary(Bytes(std::size_t{256} * 1024U), out).ok());
    CHECK(!from_binary(Bytes(std::size_t{257} * 1024U), out).ok());
    CHECK_INT(out.bank_count(), 256);

    ChrAsset one;
    one.data[0] = 0x80; // The low bit of the pixel at the top left.
    one.data[8] = 0xC0; // The high bits of the first two.
    CHECK(json::write(to_json(one)).find("[\"32000000\", \"00000000\"") != std::string::npos);
    CHECK(json_fails<ChrAsset>(edited(one, "32000000", "42000000"), "bank 0: tile 0: expected 8"));
    CHECK(json_fails<ChrAsset>(edited(one, "32000000", "3200000"), "bank 0: tile 0"));
    CHECK(json_fails<ChrAsset>(edited(one, "\"32000000\"", "32000000"), "bank 0: tile 0"));
    CHECK(json_fails<ChrAsset>("{\"format\":\"fes-chr\",\"version\":1,\"banks\":[]}", "1 to 256"));
    CHECK(json_fails<ChrAsset>("{\"format\":\"fes-chr\",\"version\":1,\"banks\":[[]]}", "bank 0"));
}

void test_tilemap_format() {
    const TilemapAsset asset = test_tilemap();
    check_round_trip(asset);
    check_round_trip(TilemapAsset());
    check_damage(asset);
    const Bytes bytes = binary_of(asset);
    CHECK_INT(bytes.size(), 1208);
    CHECK(std::string(bytes.begin(), bytes.begin() + 4) == "FMAP");
    CHECK_INT(bytes[6], 32);
    CHECK_INT(bytes[7], 30);
    CHECK(std::ranges::equal(std::span(bytes).subspan(8, 960), asset.tiles));
    CHECK(std::ranges::equal(std::span(bytes).subspan(968, 240), asset.attributes));
    for (const std::size_t at : {std::size_t{6}, std::size_t{7}}) {
        Bytes bad = bytes;
        ++bad[at];
        TilemapAsset out;
        CHECK(!from_binary(bad, out).ok());
    }
    Bytes bad = bytes;
    bad.back() = 4;
    TilemapAsset out;
    CHECK(!from_binary(bad, out).ok());
    CHECK(json_fails<TilemapAsset>(edited(asset, "\"width\": 32", "\"width\": 64"), "32 x 30"));
    CHECK(json_fails<TilemapAsset>(edited(TilemapAsset(), "[0,", "[256,"), "tiles: row 0"));
}

void test_sound_formats() {
    for (const fes_sound_kind_t kind : {FES_SOUND_SFX, FES_SOUND_BGM}) {
        const SoundAsset asset = test_sounds(kind);
        check_round_trip(asset);
        check_damage(asset);
        const Bytes bytes = binary_of(asset);
        std::uint32_t count = 0;
        CHECK_INT(fes_sound_bank_validate(kind, bytes.data(), bytes.size(), &count), FES_OK);
        CHECK_INT(count, 2);
        // Header, 2 offsets, entries with 4 and 1 streams, and the streams with their ends.
        CHECK_INT(bytes.size(), 8 + 8 + 20 + 8 + (4 * 2 + 1 + 1 + 1 + 3 + 2 + 1) + (3 + 1 + 1) + 5 + 1);

        // The kinds do not mix.
        const fes_sound_kind_t other = kind == FES_SOUND_SFX ? FES_SOUND_BGM : FES_SOUND_SFX;
        SoundAsset out{other, {}};
        CHECK(!from_binary(bytes, out).ok());
        CHECK(!from_json(to_json(asset), out).ok());
        CHECK(out == (SoundAsset{other, {}}));
    }
    const SoundAsset sfx = test_sounds(FES_SOUND_SFX);
    const auto fails = [&sfx](std::string_view from, std::string_view to, std::string_view message) {
        return json_fails(edited(sfx, from, to), message, SoundAsset{FES_SOUND_SFX, {}});
    };
    CHECK(fails("[\"duty\", 1]", "[\"duty\", 4]", "sound 0: pulse1: command 1 (duty) has a value"));
    CHECK(fails("[\"duty\", 1]", "[\"duty\"]", "\"duty\" takes arguments: 1"));
    CHECK(fails("[\"duty\", 1]", "[\"duty\", 1, 1]", "takes"));
    CHECK(fails("[\"duty\", 1]", "[\"end\"]", "unknown command \"end\""));
    CHECK(fails("[\"duty\", 1]", "[1]", "unknown command"));
    CHECK(fails("[\"duty\", 1]", "[]", "command 1: expected an array"));
    CHECK(fails("[\"note\", 60]", "[\"note\", 128]", "from 0 to 127"));
    CHECK(fails("[\"note\", 31]", "[\"note\", 32]", "noise: command 1 (note)"));
    CHECK(fails("[\"note\", 15]", "[\"note\", 16]", "dmc: command 1 (note)"));
    CHECK(fails("[\"length\", 12]", "[\"length\", 0]", "command 3 (length)"));
    CHECK(fails("[\"period\", 2047]", "[\"period\", 2048]", "(period)"));
    CHECK(fails("[\"sample\", 63, 3]", "[\"sample\", 63, 4]", "(sample)"));
    CHECK(fails("\"pulse1\"", "\"pulse3\"", "unknown member \"pulse3\""));
    CHECK(fails("\"Fanfare", "\"\\nFanfare", "a name on one line"));
    CHECK(fails("\"name\"", "\"nam\"", "unknown member"));
    CHECK(json_fails(
        R"({"format":"fes-sfx","version":1,"sounds":[{"name":"","channels":{}}]})",
        "sound 0: at least one channel", SoundAsset{FES_SOUND_SFX, {}}
    ));
    CHECK(json_fails(
        R"({"format":"fes-bgm","version":1,"songs":[{"name":"","frames_per_row":0,"channels":{}}]})",
        "song 0: frames_per_row", SoundAsset{FES_SOUND_BGM, {}}
    ));
}

void test_sound_limits() {
    Bytes bytes = {1, 2, 3};
    const auto fails = [&bytes](const SoundAsset& asset, std::string_view message) {
        const IoResult result = to_binary(asset, bytes);
        return !result.ok() && result.message.find(message) != std::string::npos &&
               bytes == Bytes{1, 2, 3};
    };
    CHECK(fails({FES_SOUND_SFX, {}}, "no sound"));
    CHECK(fails({FES_SOUND_SFX, {Sound{.name = "Beep", .channels = {}}}}, "sound 0 (Beep) has no channel"));
    Sound sound;
    sound.channels[0] = SoundStream{{69}};
    CHECK(fails({FES_SOUND_SFX, std::vector<Sound>(257, sound)}, "256"));
    SoundAsset most{FES_SOUND_SFX, std::vector<Sound>(256, sound)};
    check_round_trip(most);

    sound.channels[0] = SoundStream(65536U, {69});
    CHECK(fails({FES_SOUND_BGM, {sound}}, "too long"));
    sound.channels[0] = SoundStream(40000U, {69});
    sound.channels[1] = SoundStream(40000U, {70});
    CHECK(fails({FES_SOUND_BGM, {sound}}, "more than 65536"));
    sound.channels[1] = sound.channels[0]; // Shared.
    check_round_trip(SoundAsset{FES_SOUND_BGM, {sound}});
    // Nothing that the core would misread as another command.
    for (const SoundCommand bad :
         {SoundCommand{FES_SOUND_OP_END}, {0x8A}, {0xFF}, {69, 1}, {FES_SOUND_OP_DUTY, 1, 1}}) {
        CHECK(sound_stream_problem(0, std::vector{bad}).has_value());
    }
    CHECK(!sound_stream_problem(0, {}).has_value());

    // Shared streams make a small bank out of a lot. What is written can be read again: both have the
    // same limit of 131072 commands.
    SoundAsset shared{FES_SOUND_SFX, std::vector<Sound>(4)};
    for (Sound& entry : shared.sounds) {
        entry.channels[0] = entry.channels[1] = SoundStream(16384U, {5});
    }
    check_round_trip(shared);
    CHECK(binary_of(shared).size() < 20000U);
    shared.sounds[3].channels[2] = SoundStream{{5}};
    CHECK(fails(shared, "sound 3, triangle: all sounds together have more than 131072 commands"));

    // Another program can write such a bank: 256 sounds with one stream of 10000 notes.
    Bytes bank = {'F', 'S', 'F', 'X', 1, 0, 0, 1};
    const auto add_u32 = [&bank](std::size_t value) {
        for (unsigned shift = 0; shift < 32U; shift += 8U) {
            bank.push_back(static_cast<std::uint8_t>(value >> shift));
        }
    };
    constexpr std::size_t kEntries = 8U + 4U * 256U;
    for (std::size_t i = 0; i < 256U; ++i) {
        add_u32(kEntries + 8U * i);
    }
    for (std::size_t i = 0; i < 256U; ++i) {
        add_u32(1);
        add_u32(kEntries + 8U * 256U);
    }
    bank.insert(bank.end(), 10000U, 5);
    bank.push_back(FES_SOUND_OP_END);
    CHECK_INT(fes_sound_bank_validate(FES_SOUND_SFX, bank.data(), bank.size(), nullptr), FES_OK);
    SoundAsset out{FES_SOUND_SFX, {}};
    const IoResult read = from_binary(bank, out);
    CHECK(!read.ok() && read.message.find("131072") != std::string::npos && out.sounds.empty());
}

void test_frames_per_row() {
    Sound sound;
    CHECK_INT(natural_frames_per_row(sound), kDefaultFramesPerRow);
    sound.channels[0] = SoundStream{{FES_SOUND_OP_LENGTH, 12}, {60}, {FES_SOUND_OP_HOLD, 24}};
    CHECK_INT(natural_frames_per_row(sound), 12);
    sound.channels[2] = SoundStream{{FES_SOUND_OP_LENGTH, 8}, {60}, {FES_SOUND_OP_REST}};
    CHECK_INT(natural_frames_per_row(sound), 4);
    sound.channels[3] = SoundStream{{5}}; // The initial length is 1.
    CHECK_INT(natural_frames_per_row(sound), 1);
}

} // namespace

int main() {
    RUN(test_kinds);
    RUN(test_palette_format);
    RUN(test_chr_format);
    RUN(test_tilemap_format);
    RUN(test_sound_formats);
    RUN(test_sound_limits);
    RUN(test_frames_per_row);
    return test_finish();
}
