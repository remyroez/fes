// What is behind the editor windows: drawing operations, the workspace with its files, and packaging.

#include "host_test.hpp"

#include "editors/edit_ops.hpp"
#include "editors/editor_ui.hpp"
#include "editors/packager.hpp"
#include "editors/sound_ui.hpp"
#include "editors/source_export.hpp"
#include "editors/user_files.hpp"
#include "editors/workspace.hpp"

#include <algorithm>

using namespace fes::host;
using fes::host::test::TemporaryDirectory;
using fes::host::test::write_cart;

namespace {

std::string path_in(const TemporaryDirectory& directory, const char* name) {
    return path_to_utf8(directory.path() / name);
}

Bytes contents(const std::string& path) {
    Bytes data;
    CHECK(read_user_file(path, 1U << 24U, data).ok());
    return data;
}

void test_tile_operations() {
    ChrAsset chr;
    TilePixels pixels{};
    pixels[0] = 1; // (0, 0)
    pixels[8] = 2; // (0, 1)
    set_tile_pixels(chr, 63, pixels);
    CHECK(tile_pixels(chr, 63) == pixels && tile_pixels(chr, 62) == TilePixels{});
    set_tile_pixels(chr, 64, pixels); // Out of range.
    CHECK(chr.bank_count() == 1U && tile_pixels(chr, 64) == TilePixels{});

    CHECK_INT(flipped_horizontally(pixels)[7], 1);
    CHECK_INT(flipped_vertically(pixels)[7U * 8U], 1);
    CHECK(flipped_horizontally(flipped_horizontally(pixels)) == pixels);
    CHECK(flipped_vertically(flipped_vertically(pixels)) == pixels);

    // A diagonal separates two areas for a fill that does not go around corners.
    TilePixels diagonal{};
    for (std::size_t i = 0; i < 8U; ++i) {
        diagonal[i * 9U] = 3;
    }
    flood_fill(diagonal, 7, 0, 1);
    CHECK_INT(std::ranges::count(diagonal, 1), 28);
    CHECK_INT(std::ranges::count(diagonal, 0), 28);
    const TilePixels before = diagonal;
    flood_fill(diagonal, 7, 0, 1);
    flood_fill(diagonal, -1, 8, 2);
    CHECK(diagonal == before);
}

void test_banks() {
    ChrAsset chr;
    chr.data[0] = 7;
    add_bank(chr, 0, true);
    add_bank(chr, 0, false);
    CHECK_INT(chr.bank_count(), 3);
    CHECK(chr.data[0] == 7 && chr.data[1024] == 0 && chr.data[2048] == 7);
    delete_bank(chr, 1);
    CHECK(chr.bank_count() == 2U && chr.data[1024] == 7);
    delete_bank(chr, 2);
    delete_bank(chr, 0);
    delete_bank(chr, 0);
    CHECK_INT(chr.bank_count(), 1);
    for (int i = 0; i < 300; ++i) {
        add_bank(chr, 0, false);
    }
    CHECK_INT(chr.bank_count(), FES_CHR_BANK_COUNT);
}

void test_lines() {
    std::vector<GridPoint> points;
    const auto collect = [&](GridPoint from, GridPoint to) {
        points.clear();
        for_each_on_line(from, to, [&](GridPoint p) { points.push_back(p); });
    };
    collect({3, 3}, {3, 3});
    CHECK_INT(points.size(), 1);
    collect({0, 0}, {-7, 3});
    CHECK_INT(points.size(), 8);
    CHECK((points.front() == GridPoint{0, 0}) && (points.back() == GridPoint{-7, 3}));
    for (std::size_t i = 1; i < points.size(); ++i) {
        CHECK(std::abs(points[i].x - points[i - 1U].x) <= 1);
        CHECK(std::abs(points[i].y - points[i - 1U].y) <= 1);
    }
}

void test_undo() {
    Document<int> document(5);
    CHECK(!document.is_dirty() && !document.can_undo());
    CHECK(document.revision() != Document<int>(5).revision());
    const auto set = [&](int to) { document.change([to](int& value) { value = to; }); };
    set(5); // Nothing.
    CHECK(!document.is_dirty() && !document.can_undo());
    set(6);
    set(7); // The same stroke.
    document.end_stroke();
    set(8);
    document.end_stroke();
    document.undo();
    CHECK_INT(document.value(), 7);
    document.mark_saved_in_file();
    document.undo();
    CHECK(document.value() == 5 && !document.can_undo() && document.is_dirty());
    document.undo();
    document.redo();
    CHECK(document.value() == 7 && !document.is_dirty() && document.can_redo());
    set(9);
    CHECK(!document.can_redo() && document.is_dirty());
    document.mark_saved_in_workspace();
    CHECK(!document.is_dirty());
    document.undo();
    CHECK(document.value() == 7 && document.is_dirty()); // The last file has 9.
    for (int i = 0; i < 200; ++i) {
        set(100 + i);
        document.end_stroke();
    }
    int steps = 0;
    for (; document.can_undo(); ++steps) {
        document.undo();
    }
    CHECK_INT(steps, Document<int>::kMaxUndo);
}

void fill(AssetWorkspace& workspace) {
    workspace.palette.change([](PaletteAsset& palette) { palette.bg[2][1] = 0x2A; });
    workspace.chr.change([](ChrAsset& chr) {
        add_bank(chr, 0, false);
        chr.data[1030] = 0x5A;
    });
    workspace.tilemap.change([](TilemapAsset& map) {
        map.tiles[959] = 200;
        map.attributes[239] = 3;
    });
    workspace.sfx.change([](SoundAsset& asset) { asset.sounds[0].name = "Größe \"1\""; });
    workspace.bgm.change([](SoundAsset& asset) { asset.sounds[0].frames_per_row = 7; });
}

// Loading a workspace says nothing about files of single assets, and the other way around.
void test_saved_states() {
    const TemporaryDirectory directory;
    const std::string workspace_path = path_in(directory, "a.fesws.json");
    const std::string asset_path = path_in(directory, "a.fespal.json");
    CHECK(AssetWorkspace().save(workspace_path).ok());
    const auto edit = [](AssetWorkspace& workspace, std::uint8_t color) {
        workspace.palette.change([color](PaletteAsset& palette) { palette.backdrop = color; });
        workspace.end_strokes();
    };
    AssetWorkspace workspace;
    CHECK(workspace.load(workspace_path).ok());
    CHECK(!workspace.is_dirty() && !workspace.palette.is_dirty());

    edit(workspace, 1);
    CHECK(workspace.save_asset(AssetKind::palette, asset_path).ok());
    CHECK(!workspace.palette.is_dirty());
    CHECK(workspace.is_dirty()); // Its file still has the old color.
    workspace.palette.undo();
    CHECK(workspace.palette.is_dirty() && workspace.is_dirty());
    workspace.palette.redo();
    CHECK(!workspace.palette.is_dirty() && workspace.is_dirty());

    CHECK(workspace.save(workspace_path).ok());
    CHECK(!workspace.palette.is_dirty() && !workspace.is_dirty());
    edit(workspace, 2);
    CHECK(workspace.save(workspace_path).ok());
    workspace.palette.undo(); // To what only the asset's own file has.
    CHECK(workspace.palette.is_dirty() && workspace.is_dirty());

    // The same without a file for the workspace.
    AssetWorkspace unnamed;
    edit(unnamed, 1);
    CHECK(unnamed.save_asset(AssetKind::palette, asset_path).ok());
    CHECK(!unnamed.is_dirty());
    unnamed.palette.undo();
    CHECK(unnamed.is_dirty());
}

// A file that could not be opened again must not replace one that can.
void test_file_size_limit() {
    const TemporaryDirectory directory;
    const std::string workspace_path = path_in(directory, "a.fesws.json");
    const std::string asset_path = path_in(directory, "a.fesmap.json");
    AssetWorkspace workspace;
    CHECK_INT(workspace.max_file_bytes, 64 * 1024 * 1024);
    CHECK(workspace.save(workspace_path).ok());
    CHECK(workspace.save_asset(AssetKind::tilemap, asset_path).ok());
    const Bytes workspace_file = contents(workspace_path);
    const Bytes asset_file = contents(asset_path);

    // Exactly the limit is fine, both ways.
    workspace.max_file_bytes = workspace_file.size();
    CHECK(workspace.save(workspace_path).ok() && workspace.load(workspace_path).ok());
    CHECK_INT(workspace.max_file_bytes, workspace_file.size());
    workspace.max_file_bytes = asset_file.size();
    CHECK(workspace.save_asset(AssetKind::tilemap, asset_path).ok());
    CHECK(workspace.load_asset(AssetKind::tilemap, asset_path).ok());

    workspace.tilemap.change([](TilemapAsset& map) { map.tiles.fill(200); }); // More digits.
    for (const IoResult& result :
         {workspace.save(workspace_path), workspace.save_asset(AssetKind::tilemap, asset_path),
          workspace.load(workspace_path)}) {
        CHECK(!result.ok() && !result.message.empty());
    }
    CHECK(workspace.is_dirty() && workspace.tilemap.is_dirty());
    CHECK(contents(workspace_path) == workspace_file && contents(asset_path) == asset_file);
}

void test_sample_length() {
    for (const auto& [bytes, offset, length] :
         {std::array{1, 0, 0}, {2, 0, 1}, {17, 0, 1}, {18, 0, 2}, {4081, 0, 255}, {4096, 0, 255},
          {INT32_MAX, 0, 255}, {INT32_MIN, 0, 0}, {0, 5, 0}, {INT32_MAX, 63, 3}, {49, 63, 3},
          {INT32_MAX, 32, 127}}) {
        CHECK_INT(sample_length(bytes, static_cast<std::uint8_t>(offset)), length);
    }
    for (int offset = 0; offset < 64; ++offset) { // Always playable.
        const SoundCommand command = {
            FES_SOUND_OP_SAMPLE, static_cast<std::uint8_t>(offset),
            sample_length(INT32_MAX, static_cast<std::uint8_t>(offset))
        };
        CHECK(!sound_stream_problem(FES_APU_DMC, std::vector{command}));
    }
}

void test_source() {
    const Bytes data = {0x00, 0x7F, 0xFF};
    Bytes out;
    const auto text = [&](language_t language, const std::string& name) {
        CHECK(to_source(data, language, name, out).ok());
        return std::string(out.begin(), out.end());
    };
    CHECK(text(LANG_C, "Tiles").find(
              "static const uint8_t Tiles[] = {\n    0x00, 0x7f, 0xff,\n};\n"
              "static const size_t Tiles_size = 3;\n"
          ) != std::string::npos);
    CHECK(text(LANG_CPP, "Tiles").find("inline constexpr std::array<std::uint8_t, 3> Tiles = {") !=
          std::string::npos);
    CHECK(text(LANG_RUST, "Tiles") == "pub const TILES: &[u8] = &[\n    0x00, 0x7f, 0xff,\n];\n");
    CHECK(text(LANG_ZIG, "Tiles") == "pub const Tiles = [_]u8{\n    0x00, 0x7f, 0xff,\n};\n");

    const Bytes before = out;
    const auto refused = [&](language_t language, const std::string& name) {
        const IoResult result = to_source(data, language, name, out);
        return !result.ok() && result.message.find(name) != std::string::npos && out == before;
    };
    CHECK(refused(LANG_C, "int") && refused(LANG_C, "uint8_t") && refused(LANG_C, "_x"));
    CHECK(refused(LANG_CPP, "class") && refused(LANG_CPP, "a__b"));
    CHECK(refused(LANG_RUST, "fn") && refused(LANG_ZIG, "u8") && refused(LANG_ZIG, "fn"));
    for (const language_t language : {LANG_C, LANG_CPP, LANG_RUST, LANG_ZIG}) {
        CHECK(refused(language, "") && refused(language, "9a") && refused(language, "a b"));
        CHECK(refused(language, "x; int y") && refused(language, "\xE3\x81\x82"));
    }
}

bool same_assets(AssetWorkspace& a, AssetWorkspace& b) {
    return a.palette.value() == b.palette.value() && a.chr.value() == b.chr.value() &&
           a.tilemap.value() == b.tilemap.value() && a.sfx.value() == b.sfx.value() &&
           a.bgm.value() == b.bgm.value();
}

void test_workspace_files() {
    const TemporaryDirectory directory;
    const std::string path = path_in(directory, "game.fesws.json");
    CHECK(is_workspace_path(path) && is_workspace_path("A.FESWS.JSON"));
    CHECK(!is_workspace_path("fesws.json") && !is_workspace_path("a.json"));

    AssetWorkspace workspace;
    CHECK(!workspace.is_dirty());
    fill(workspace);
    CHECK(workspace.is_dirty());
    CHECK(workspace.save(path).ok());
    CHECK(!workspace.is_dirty() && workspace.path == path);

    AssetWorkspace loaded;
    loaded.selection.bank = 9;
    CHECK(loaded.load(path).ok());
    CHECK(same_assets(workspace, loaded));
    CHECK(!loaded.is_dirty() && !loaded.palette.can_undo() && loaded.selection.bank == 1U);

    // A bad file changes nothing.
    const Bytes good = contents(path);
    const std::string text(good.begin(), good.end());
    const std::string bad_path = path_in(directory, "bad.fesws.json");
    const auto refuses = [&](std::string bad) {
        CHECK(write_user_file(bad_path, Bytes(bad.begin(), bad.end())).ok());
        AssetWorkspace target;
        fill(target);
        const IoResult result = target.load(bad_path);
        AssetWorkspace expected;
        fill(expected);
        return !result.ok() && !result.message.empty() && same_assets(target, expected) &&
               target.path.empty() && target.is_dirty();
    };
    const auto replaced = [&](const std::string& from, const std::string& to) {
        std::string changed = text;
        const std::size_t at = changed.find(from);
        REQUIRE(at != std::string::npos);
        return changed.replace(at, from.size(), to);
    };
    CHECK(refuses(""));
    CHECK(refuses("[]"));
    CHECK(refuses("{}"));
    CHECK(refuses(text.substr(0, text.size() / 2U)));
    CHECK(refuses(replaced("fes-workspace", "fes-palette")));
    CHECK(refuses(replaced("\"version\": 1", "\"version\": 2")));
    CHECK(refuses(replaced("\"tilemap\"", "\"tilemop\"")));
    CHECK(refuses(replaced("\"fes-bgm\"", "\"fes-sfx\""))); // The last asset.
    CHECK(refuses(replaced("{", "{\"more\": 1,")));
    CHECK(!workspace.load(path_in(directory, "missing.fesws.json")).ok());
    // A directory cannot be replaced by a file.
    CHECK(!workspace.save(path_to_utf8(directory.path())).ok());
    CHECK(workspace.path == path);
}

void test_asset_files() {
    const TemporaryDirectory directory;
    AssetWorkspace workspace;
    fill(workspace);
    for (std::size_t i = 0; i < kAssetKindCount; ++i) {
        const auto kind = static_cast<AssetKind>(i);
        const bool is_sound = kind == AssetKind::sfx || kind == AssetKind::bgm;
        const std::string base = path_in(directory, "asset.") + asset_kind_info(kind).extension;
        const auto is_dirty = [&](AssetWorkspace& in) {
            return in.with(kind, [](const auto& document) { return document.is_dirty(); });
        };
        // Binaries of sounds have no names: that is not saved.
        CHECK(workspace.save_asset(kind, base).ok());
        CHECK(is_dirty(workspace) == is_sound);
        CHECK(workspace.save_asset(kind, base + ".json").ok());
        CHECK(!is_dirty(workspace));

        for (const std::string& path : {base, base + ".json"}) {
            AssetWorkspace loaded;
            CHECK(loaded.load_asset(kind, path).ok());
            CHECK(!is_dirty(loaded));
            loaded.with(kind, [&](auto& document) {
                CHECK(document.path == path);
                document.undo(); // Loading can be undone.
                CHECK(!document.can_undo());
                document.redo();
            });
            Bytes from_original;
            Bytes from_loaded;
            workspace.with(kind, [&](const auto& document) {
                CHECK(to_binary(document.value(), from_original).ok());
            });
            loaded.with(kind, [&](const auto& document) {
                CHECK(to_binary(document.value(), from_loaded).ok());
            });
            CHECK(from_original == from_loaded);
        }
        CHECK(!workspace.load_asset(kind, path_in(directory, "missing")).ok());

        const std::string source = path_in(directory, "asset.h");
        CHECK(workspace.export_source(kind, LANG_C, "data", source).ok());
        const Bytes code = contents(source);
        CHECK(std::string(code.begin(), code.end()).find("data[") != std::string::npos);
        CHECK(!workspace.export_source(kind, LANG_C, "int", source).ok());
        CHECK(contents(source) == code);
        // Not over the asset itself.
        CHECK(!workspace.export_source(kind, LANG_C, "data", base + ".json").ok());
    }
    // Another kind of file.
    CHECK(!workspace.load_asset(AssetKind::sfx, path_in(directory, "asset.fesbgm")).ok());
    CHECK(!workspace.load_asset(AssetKind::chr, path_in(directory, "asset.fesmap.json")).ok());
}

void test_new_sounds() {
    AssetWorkspace workspace;
    Bytes data;
    CHECK(to_binary(workspace.sfx.value(), data).ok());
    CHECK(to_binary(workspace.bgm.value(), data).ok());
    Sound sound;
    for (const int frames : {1, 6, 200, 255}) {
        sound.frames_per_row = frames;
        const SoundStream stream = silent_stream(sound, 32);
        CHECK(!sound_stream_problem(0, stream));
        int total = 0;
        int length = 0;
        for (const SoundCommand& command : stream) {
            length = command.op == FES_SOUND_OP_LENGTH ? command.a : length;
            total += command.op == FES_SOUND_OP_HOLD ? command.a : command.waits() ? length : 0;
        }
        CHECK_INT(total, 32 * frames);
    }
}

void test_complete_path() {
    const TemporaryDirectory directory;
    const std::array<std::string, 2> accepted = {"fespal.json", "json"};
    std::string problem;
    CHECK(complete_path("a.FESPAL.json", accepted, problem) == "a.FESPAL.json");
    CHECK(complete_path("a.json", accepted, problem) == "a.json");
    const std::string base = path_in(directory, "a");
    CHECK(complete_path(base, accepted, problem) == base + ".fespal.json" && problem.empty());
    CHECK(write_user_file(base + ".fespal.json", Bytes{1}).ok());
    CHECK(complete_path(base, accepted, problem) == base + ".fespal.json" && !problem.empty());
}

void test_packager() {
    const TemporaryDirectory directory;
    const std::string input =
        write_cart(directory.path() / "game.fes", background_cart(FES_MIRROR_VERTICAL, 0, 0));
    const std::string output = path_in(directory, "game.fes.png");
    const std::string again = path_in(directory, "again.fes.png");
    fes_cart_info_t source{};
    fes_cart_info_t info{};
    CHECK(inspect_cartridge(input, source).ok());
    CHECK_INT(source.format, FES_CART_FORMAT_WASM);
    CHECK(package_cartridge(input, "", output, info).ok());
    CHECK_INT(info.format, FES_CART_FORMAT_PNG);
    CHECK(std::ranges::equal(info.sha256, source.sha256) && info.wasm_size == source.wasm_size);
    CHECK(inspect_cartridge(output, info).ok());

    // Without the cartridge, the image is a cover for another one.
    const std::string cover = path_in(directory, "cover.png");
    Bytes picture = contents(output);
    const auto chunk = std::ranges::search(picture, std::string_view("feSC")).begin() - 4;
    const std::ptrdiff_t length = (chunk[0] << 24) | (chunk[1] << 16) | (chunk[2] << 8) | chunk[3];
    picture.erase(chunk, chunk + length + 12);
    CHECK(write_user_file(cover, picture).ok());
    CHECK(package_cartridge(input, cover, again, info).ok());
    CHECK(inspect_cartridge(again, info).ok());

    const Bytes before = contents(output);
    const Bytes wasm = contents(input);
    const auto refuses = [&](const std::string& in, const std::string& cover, const std::string& out) {
        fes_cart_info_t unchanged = source;
        const IoResult result = package_cartridge(in, cover, out, unchanged);
        return !result.ok() && !result.message.empty() && unchanged.format == source.format;
    };
    CHECK(refuses(output, "", again));      // Already packed.
    CHECK(refuses(input, input, again));    // Not an image.
    CHECK(refuses(input, "", input));       // Over the input.
    CHECK(refuses(input, cover, cover));    // Over the cover.
    CHECK(refuses(input, output, again));   // An image with a cartridge already.
    CHECK(refuses(path_in(directory, "missing.wasm"), "", again));
    CHECK(refuses(input, path_in(directory, "missing.png"), again));
    CHECK(refuses(input, "", path_in(directory, "missing/x.fes.png")));
    CHECK(write_user_file(path_in(directory, "empty.png"), {}).ok());
    CHECK(refuses(input, path_in(directory, "empty.png"), again));
    CHECK(refuses(path_in(directory, "empty.png"), "", again));
    CHECK(contents(output) == before && contents(input) == wasm);
    // No temporary files are left.
    CHECK_INT(std::distance(std::filesystem::directory_iterator(directory.path()), {}), 5);
}

} // namespace

int main() {
    RUN(test_tile_operations);
    RUN(test_banks);
    RUN(test_lines);
    RUN(test_undo);
    RUN(test_saved_states);
    RUN(test_file_size_limit);
    RUN(test_sample_length);
    RUN(test_source);
    RUN(test_workspace_files);
    RUN(test_asset_files);
    RUN(test_new_sounds);
    RUN(test_complete_path);
    RUN(test_packager);
    return test_finish();
}
