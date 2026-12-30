#include "host_test.hpp"

#include "fs_storage.hpp"

#include <cstdint>
#include <cstdio>
#include <iterator>
#include <set>

using namespace fes::host;
using fes::host::test::TemporaryDirectory;
namespace fs = std::filesystem;

namespace {

std::size_t count_files(const fs::path& directory) {
    std::size_t count = 0;
    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(directory)) {
        count += entry.is_regular_file() ? 1U : 0U;
    }
    return count;
}

void test_round_trip() {
    const TemporaryDirectory directory;
    const fs::path root = directory.path() / "new" / "data";
    const Bytes first = {1, 2, 3};
    Bytes big(100000);
    std::uint32_t seed = 3;
    for (std::uint8_t& byte : big) {
        byte = static_cast<std::uint8_t>(test_random(&seed));
    }
    {
        FsStorage storage(root);
        CHECK(fs::is_directory(root));
        CHECK(storage.store_save("org.fes.game", first).ok());
        CHECK(storage.store_save("org.fes.game", big).ok()); // Replaces it.
        CHECK(storage.store_save("other", first).ok());
        CHECK(storage.store_state("org.fes.game", 0, first).ok());
        CHECK(storage.store_state("org.fes.game", 9, big).ok());
        CHECK(storage.store_save("empty", {}).ok());
    }
    FsStorage storage(root); // As after a restart.
    Bytes data;
    CHECK(storage.load_save("org.fes.game", data).ok());
    CHECK(data == big);
    CHECK(storage.load_save("other", data).ok());
    CHECK(data == first);
    CHECK(storage.load_state("org.fes.game", 0, data).ok());
    CHECK(data == first);
    CHECK(storage.load_state("org.fes.game", 9, data).ok());
    CHECK(data == big);
    CHECK(storage.load_save("empty", data).ok());
    CHECK(data.empty());
    CHECK(storage.state_time("org.fes.game", 9).value_or(0) > 0);
    CHECK_INT(count_files(root), 5); // No temporary files are left.
}

void test_missing() {
    const TemporaryDirectory directory;
    FsStorage storage(directory.path());
    Bytes data = {1};
    CHECK(storage.load_save("game", data).status == IoResult::Status::not_found);
    CHECK(data.empty());
    CHECK(storage.load_state("game", 3, data).status == IoResult::Status::not_found);
    CHECK(!storage.state_time("game", 3));
    CHECK_INT(count_files(directory.path()), 0); // Looking creates nothing.
}

void test_errors() {
    const TemporaryDirectory directory;
    FsStorage storage(directory.path());
    const Bytes bytes = {1};
    Bytes data;
    // A directory where the file should be: this is an error, not a missing file.
    fs::create_directories(directory.path() / "carts" / "game" / "save.srm" / "x");
    CHECK(storage.load_save("game", data).status == IoResult::Status::failed);
    CHECK(storage.store_save("game", bytes).status == IoResult::Status::failed);
    CHECK_INT(count_files(directory.path()), 0);
    // A file where the directory should be.
    REQUIRE(write_file_atomic(directory.path() / "carts" / "blocked", bytes).ok());
    CHECK(!storage.store_save("blocked", bytes).ok());

    for (const int slot : {-1, kStateSlotCount}) {
        CHECK(!storage.store_state("game", slot, bytes).ok());
        CHECK(storage.load_state("game", slot, data).status == IoResult::Status::failed);
        CHECK(!storage.state_time("game", slot));
    }

    const fs::path file = directory.path() / "file";
    REQUIRE(write_file_atomic(file, bytes).ok());
    CHECK(read_file(file, 0, data).status == IoResult::Status::failed); // Too large.
    bool thrown = false;
    try {
        const FsStorage impossible(file / "sub");
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    CHECK(thrown);
}

void test_directory_names() {
    CHECK(FsStorage::directory_name("org.fes.super-fes_bros2") == "org.fes.super-fes_bros2");
    CHECK(FsStorage::directory_name("Game") == "%47ame");
    CHECK(FsStorage::directory_name("..") == "%2e%2e");
    CHECK(FsStorage::directory_name(".hidden") == "%2ehidden");
    CHECK(FsStorage::directory_name("game.") == "game%2e");
    CHECK(FsStorage::directory_name("../x") == "%2e.%2fx");
    CHECK(FsStorage::directory_name("con") == "%63on");
    CHECK(FsStorage::directory_name("com1.game") == "%63om1.game");
    CHECK(FsStorage::directory_name("console") == "console");
    CHECK(!FsStorage::directory_name(""));
    CHECK(!FsStorage::directory_name(std::string(65, 'a')));
}

// Whatever the key, files stay inside carts/, and different keys never share a directory.
void test_traversal() {
    using namespace std::string_view_literals;
    constexpr std::array kKeys = {
        ".."sv, "."sv, "../../evil"sv, "/etc/passwd"sv, "a/b"sv, "a\\b"sv, "C:\\x"sv, "~"sv,
        "a"sv, "A"sv, "a."sv, "a "sv, "a\0b"sv, "%41"sv, "\xE3\x81\x82"sv, "nul"sv, "NUL"sv, "-rf"sv,
    };
    const TemporaryDirectory directory;
    const fs::path root = directory.path() / "data";
    FsStorage storage(root);
    std::set<std::string> names;
    for (const std::string_view key : kKeys) {
        const std::optional<std::string> name = FsStorage::directory_name(key);
        REQUIRE(name.has_value());
        std::string lower = *name;
        for (char& c : lower) {
            CHECK(c != '/' && c != '\\' && c != ':' && c != '\0');
            c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
        }
        CHECK(names.insert(lower).second);
        const Bytes data(key.begin(), key.end());
        CHECK(storage.store_save(key, data).ok());
    }
    for (const std::string_view key : kKeys) {
        Bytes data;
        CHECK(storage.load_save(key, data).ok());
        CHECK(data == Bytes(key.begin(), key.end()));
    }
    const auto entries = [](const fs::path& path) {
        return std::distance(fs::directory_iterator(path), fs::directory_iterator());
    };
    CHECK_INT(entries(directory.path()), 1);
    CHECK_INT(entries(root), 1);
    CHECK_INT(entries(root / "carts"), kKeys.size());
}

void test_paths() {
    const TemporaryDirectory directory;
    FsStorage storage(directory.path() / "x" / ".." / "データ");
    CHECK(storage.root() == (directory.path() / "データ").lexically_normal());

    const Bytes text = {'a', '='};
    Bytes data;
    CHECK(storage.load_config("imgui.ini", data).status == IoResult::Status::not_found);
    CHECK(storage.store_config("imgui.ini", text).ok());
    CHECK(fs::is_regular_file(storage.root() / "imgui.ini"));
    CHECK(storage.load_config("imgui.ini", data).ok());
    CHECK(data == text);
}

void test_read_file_start() {
    const TemporaryDirectory directory;
    const fs::path file = directory.path() / "file";
    REQUIRE(write_file_atomic(file, Bytes{1, 2, 3}).ok());
    Bytes data;
    CHECK(read_file_start(file, 2, data).ok());
    CHECK((data == Bytes{1, 2}));
    CHECK(read_file_start(file, 9, data).ok());
    CHECK((data == Bytes{1, 2, 3}));
    CHECK(!read_file_start(directory.path(), 2, data).ok());
    // Reading a device could go on forever.
    CHECK(!read_file("/dev/zero", 1000, data).ok());
    CHECK(!read_file_start("/dev/zero", 2, data).ok());

    // Too large for any memory: refused, without an exception.
    std::error_code error;
    fs::resize_file(file, std::uintmax_t{1} << 42U, error);
    if (!error) { // Not every file system has sparse files.
        CHECK(!read_file(file, std::uintmax_t{1} << 30U, data).ok());
        CHECK(data.empty());
    }
}

// Links may lead to the data directory, but not out of it.
void test_links() {
    const TemporaryDirectory directory;
    const fs::path outside = directory.path() / "outside";
    const fs::path root = directory.path() / "data";
    fs::create_directories(outside / "game");
    const Bytes secret = {42};
    REQUIRE(write_file_atomic(outside / "game" / "save.srm", secret).ok());
    REQUIRE(write_file_atomic(outside / "game" / "slot0.state", secret).ok());
    std::error_code error;
    fs::create_directory_symlink(root, directory.path() / "link", error);
    if (error) {
        std::puts("skipped: this system does not allow links");
        return;
    }
    fs::remove(directory.path() / "link");
    FsStorage storage(root);
    const Bytes bytes = {1, 2};

    const auto check_refused = [&] {
        Bytes data;
        CHECK(storage.load_save("game", data).status == IoResult::Status::failed);
        CHECK(data.empty());
        CHECK(storage.load_state("game", 0, data).status == IoResult::Status::failed);
        CHECK(!storage.state_time("game", 0));
        CHECK(!storage.store_save("game", bytes).ok());
        CHECK(!storage.store_state("game", 0, bytes).ok());
        CHECK(!storage.store_state("game", 1, bytes).ok()); // Does not exist yet.
        CHECK_INT(count_files(outside), 2);
        CHECK(read_file(outside / "game" / "save.srm", 10, data).ok());
        CHECK(data == secret);
    };
    fs::create_directory_symlink(outside, root / "carts");
    check_refused();
    fs::remove(root / "carts");
    fs::create_directories(root / "carts");
    fs::create_directory_symlink(outside / "game", root / "carts" / "game");
    check_refused();
    fs::remove(root / "carts" / "game");
    // Relative, and with a name that starts like the data directory.
    fs::rename(outside, directory.path() / "data-2");
    fs::create_directory_symlink("../../data-2/game", root / "carts" / "game");
    CHECK(!storage.store_save("game", bytes).ok());
    fs::rename(directory.path() / "data-2", outside);
    CHECK(!storage.store_save("game", bytes).ok()); // Now it leads nowhere.
    fs::remove(root / "carts" / "game");

    // The files themselves.
    fs::create_directories(root / "carts" / "game");
    fs::create_symlink(outside / "game" / "save.srm", root / "carts" / "game" / "save.srm");
    fs::create_symlink(outside / "game" / "slot0.state", root / "carts" / "game" / "slot0.state");
    fs::create_symlink(outside / "new", root / "carts" / "game" / "slot1.state");
    Bytes data;
    CHECK(storage.load_save("game", data).status == IoResult::Status::failed);
    CHECK(!storage.store_save("game", bytes).ok());
    CHECK(!storage.store_state("game", 0, bytes).ok());
    (void)storage.store_state("game", 1, bytes); // May replace the link, but not follow it.
    CHECK(!fs::exists(outside / "new"));
    fs::create_symlink(outside / "game" / "save.srm", root / "imgui.ini");
    CHECK(!storage.load_config("imgui.ini", data).ok());
    CHECK(!storage.store_config("imgui.ini", bytes).ok());
    CHECK_INT(count_files(outside), 2);
    CHECK(read_file(outside / "game" / "save.srm", 10, data).ok());
    CHECK(data == secret);

    // The data directory itself may be anywhere, such as on another disk.
    fs::create_directory_symlink(outside, directory.path() / "link");
    FsStorage linked(directory.path() / "link");
    CHECK(linked.store_save("game", bytes).ok());
    CHECK(linked.load_save("game", data).ok());
    CHECK(data == bytes);
    CHECK(fs::exists(outside / "carts" / "game" / "save.srm"));
}

} // namespace

int main() {
    RUN(test_round_trip);
    RUN(test_missing);
    RUN(test_errors);
    RUN(test_directory_names);
    RUN(test_traversal);
    RUN(test_paths);
    RUN(test_read_file_start);
    RUN(test_links);
    return test_finish();
}
