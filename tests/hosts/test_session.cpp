#include "host_test.hpp"

#include "session.hpp"

#include <algorithm>
#include <cstdio>
#include <vector>

using namespace fes::host;
using fes::host::test::MemoryStorage;
using fes::host::test::TemporaryDirectory;
using fes::host::test::write_cart;

namespace {

using Status = SessionResult::Status;

constexpr const char* kCounterKey = "org.fes.counter";

struct Fixture {
    TemporaryDirectory directory;
    MemoryStorage storage;
    std::vector<SaveResizeRequest> prompts;
    bool allow = true;
    Session session{
        storage,
        [this](const SaveResizeRequest& request) {
            prompts.push_back(request);
            return allow;
        },
        false
    };

    std::string cart(const char* name, bytes_t bytes) {
        return write_cart(directory.path() / name, bytes);
    }
    void load(const std::string& path) {
        REQUIRE(session.load(path, UnsavedData::store).ok());
    }
    void step(int frames) {
        for (int i = 0; i < frames; ++i) {
            CHECK(session.step({}).ok());
        }
    }
};

Bytes u32(std::uint8_t value) {
    return {value, 0, 0, 0};
}

void test_save_data() {
    Fixture f;
    const std::string path = f.cart("counter.wasm", counter_cart(false));
    CHECK(!f.session.can_reload());
    f.load(path);
    CHECK(f.session.title() == "Counter Test"); // Without the line break.
    CHECK_INT(peek(f.session.console(), BOOT_SAVE_ADDRESS), 0);
    f.step(5);
    CHECK_INT(f.storage.save_stores, 0); // Only on request.

    // fes_init() of the reloaded cartridge already sees the data.
    CHECK(f.session.reload(UnsavedData::store).ok());
    CHECK(f.storage.saves[kCounterKey] == u32(5));
    CHECK_INT(peek(f.session.console(), BOOT_SAVE_ADDRESS), 5);

    f.step(2);
    CHECK(f.session.eject(UnsavedData::store).ok());
    CHECK(f.storage.saves[kCounterKey] == u32(2));
    CHECK(!f.session.has_cartridge() && !f.session.can_reload() && f.session.title().empty());

    // Nothing changed, so nothing is written.
    f.load(path);
    const int stores = f.storage.save_stores;
    CHECK(f.session.store_save_data().ok());
    CHECK_INT(f.storage.save_stores, stores);
}

void test_commit() {
    constexpr std::uint64_t kSecond = 1'000'000'000;
    Fixture f;
    f.load(f.cart("counter.wasm", counter_cart(true)));
    CHECK(f.session.store_committed_save_data(0).ok());
    CHECK_INT(f.storage.save_stores, 0);
    // The cartridge commits in every frame, which must not mean 60 files per second.
    for (std::uint64_t frame = 0; frame < 120; ++frame) {
        f.step(1);
        CHECK(f.session.store_committed_save_data(frame * kSecond / 60).ok());
    }
    CHECK_INT(f.storage.save_stores, 2);
    CHECK(f.session.store_committed_save_data(3 * kSecond).ok());
    CHECK(f.storage.saves[kCounterKey] == u32(120));

    // Failures are reported, but not in every frame, and tried again later.
    f.storage.fail_stores = true;
    f.step(1);
    CHECK(!f.session.store_committed_save_data(5 * kSecond).ok());
    CHECK(f.session.store_committed_save_data(6 * kSecond).ok());
    f.storage.fail_stores = false;
    CHECK(f.session.store_committed_save_data(60 * kSecond).ok());
    CHECK(f.storage.saves[kCounterKey] == u32(121));
}

// Nobody may ever call step() after booting: the player can pause at once.
void test_commit_while_booting() {
    constexpr std::uint64_t kSecond = 1'000'000'000;
    Fixture f;
    f.load(f.cart("boot.wasm", boot_commit_cart()));
    CHECK(f.session.store_committed_save_data(0).ok());
    REQUIRE(f.storage.saves.size() == 1U);
    CHECK(f.storage.saves.begin()->second == u32(1));
    CHECK(f.session.reset().ok());
    CHECK(f.session.store_committed_save_data(2 * kSecond).ok());
    CHECK(f.storage.saves.begin()->second == u32(2));
    CHECK(f.session.store_committed_save_data(9 * kSecond).ok());
    CHECK_INT(f.storage.save_stores, 2);
}

// Exceptions of the storage are errors like all others, and lose nothing.
void test_out_of_memory() {
    Fixture f;
    const std::string path = f.cart("counter.wasm", counter_cart(true));
    f.load(path);
    f.step(3);
    CHECK(f.session.save_state(1).ok());
    f.storage.out_of_memory = true;
    CHECK(!f.session.save_state(1).ok());
    CHECK(!f.session.load_state(1).ok());
    CHECK(!f.session.store_save_data().ok());
    CHECK(!f.session.store_committed_save_data(0).ok());
    CHECK(f.session.load(path, UnsavedData::store).status == Status::save_not_stored);
    CHECK(f.session.reload(UnsavedData::store).status == Status::save_not_stored);
    CHECK(f.session.eject(UnsavedData::store).status == Status::save_not_stored);
    CHECK(f.session.load(path, UnsavedData::discard).status == Status::failed);
    CHECK_INT(peek(f.session.console(), COUNTER_ADDRESS), 3);
    f.storage.out_of_memory = false;
    CHECK(f.session.eject(UnsavedData::store).ok());
    CHECK(f.storage.saves[kCounterKey] == u32(3));
}

// Cartridges are limited outside developer mode, and other files must never fill the memory.
void test_large_files() {
    Fixture f;
    const std::filesystem::path path = f.directory.path() / "large.fes";
    std::error_code error;
    // Longer than any memory, so this only passes if nothing tries to read it.
    REQUIRE(write_file_atomic(path, Bytes(16, 'x')).ok());
    std::filesystem::resize_file(path, std::uintmax_t{1} << 42U, error);
    if (error) {
        std::puts("skipped: no sparse files");
        return;
    }
    CHECK(f.session.load(path_to_utf8(path), UnsavedData::store).message == "not a FES cartridge");

    // A cartridge's start, and broken contents: whoever reads all of it leaves that to libfes.
    const auto resize = [&](std::uintmax_t size) {
        REQUIRE(write_file_atomic(path, Bytes{0x00, 0x61, 0x73, 0x6D, 1, 0, 0, 0}).ok());
        std::filesystem::resize_file(path, size);
    };
    const auto load = [&] { return f.session.load(path_to_utf8(path), UnsavedData::store); };
    const auto was_read = [](const std::string& message) {
        return message.starts_with("not a FES cartridge: ") || message == "out of memory";
    };

    f.load(f.cart("counter.wasm", counter_cart(false)));
    f.step(3);
    resize(kMaxCartridgeFileBytes);
    CHECK(was_read(load().message));

    // One byte more is refused before it is read, and the running cartridge stays.
    resize(kMaxCartridgeFileBytes + 1U);
    const int stores = f.storage.save_stores;
    f.step(1);
    const SessionResult refused = load();
    CHECK(refused.status == Status::failed);
    CHECK(refused.message.find("256 MiB") != std::string::npos);
    CHECK(f.session.title() == "Counter Test");
    CHECK_INT(peek(f.session.console(), COUNTER_ADDRESS), 4);
    CHECK_INT(f.storage.save_stores, stores); // Refused before anything is done about the old one.

    // The setting for the next cartridge counts, not how the running one runs.
    f.session.set_dev_mode(true);
    CHECK(was_read(load().message));
    f.session.set_dev_mode(false);
    CHECK(load().message.find("256 MiB") != std::string::npos);
}

void test_storage_failures() {
    Fixture f;
    const std::string path = f.cart("counter.wasm", counter_cart(false));
    f.load(path);
    f.step(3);
    f.storage.fail_stores = true;
    // Nothing that would lose the data happens without permission.
    CHECK(f.session.load(path, UnsavedData::store).status == Status::save_not_stored);
    CHECK(f.session.eject(UnsavedData::store).status == Status::save_not_stored);
    CHECK_INT(peek(f.session.console(), COUNTER_ADDRESS), 3);
    CHECK(f.session.eject(UnsavedData::discard).ok());
    CHECK(!f.session.has_cartridge());

    // Unreadable save data is not replaced with an empty one.
    f.storage.fail_stores = false;
    f.storage.fail_loads = true;
    CHECK(f.session.load(path, UnsavedData::store).status == Status::failed);
    CHECK(!f.session.has_cartridge());
}

void test_bad_cartridges() {
    Fixture f;
    f.load(f.cart("counter.wasm", counter_cart(false)));
    f.step(4);
    // The running cartridge survives files that are none.
    const std::string garbage = path_to_utf8(f.directory.path() / "garbage.fes");
    REQUIRE(write_file_atomic(path_from_utf8(garbage), Bytes{1, 2, 3}).ok());
    CHECK(f.session.load(garbage, UnsavedData::store).status == Status::failed);
    CHECK(f.session.load(garbage + ".missing", UnsavedData::store).status == Status::failed);
    CHECK(f.session.load(path_to_utf8(f.directory.path()), UnsavedData::store).status == Status::failed);
    CHECK_INT(peek(f.session.console(), COUNTER_ADDRESS), 4);
    CHECK(f.session.title() == "Counter Test");

    // One that crashes while booting replaces it, and can be reloaded once it is fixed.
    const std::string boot = f.cart("boot.fes.png.wasm", crashing_cart(true));
    const SessionResult crashed = f.session.load(boot, UnsavedData::store);
    CHECK(crashed.status == Status::failed && !crashed.message.empty());
    CHECK(!f.session.has_cartridge() && f.session.title().empty());
    CHECK(f.storage.saves[kCounterKey] == u32(4));
    CHECK(f.session.can_reload());
    (void)f.cart("boot.fes.png.wasm", counter_cart(false));
    CHECK(f.session.reload(UnsavedData::store).ok());
}

void test_crash() {
    Fixture f;
    f.load(f.cart("Crash.fes", crashing_cart(false)));
    CHECK(f.session.title() == "Crash"); // No metadata: the file name.
    f.step(2);
    const SessionResult crashed = f.session.step({});
    CHECK(!crashed.ok() && !crashed.message.empty());
    CHECK(!f.session.step({}).ok());
    CHECK(!f.session.save_state(0).ok());
    CHECK(f.session.reset().ok());
    f.step(2);
}

void test_states() {
    Fixture f;
    CHECK(!f.session.save_state(0).ok());
    CHECK(!f.session.load_state(0).ok());
    f.load(f.cart("counter.wasm", counter_cart(false)));
    f.step(10);
    CHECK(f.session.save_state(3).ok());
    f.step(5);
    CHECK(!f.session.load_state(4).ok()); // Empty.
    CHECK_INT(peek(f.session.console(), COUNTER_ADDRESS), 15);
    CHECK(f.session.load_state(3).ok());
    CHECK_INT(peek(f.session.console(), COUNTER_ADDRESS), 10);

    f.storage.states[{kCounterKey, 3}].at(200) ^= 1U;
    CHECK(!f.session.load_state(3).ok());
    CHECK_INT(peek(f.session.console(), COUNTER_ADDRESS), 10);
    f.storage.fail_stores = true;
    CHECK(!f.session.save_state(5).ok());
}

// A loaded state shows the picture that was on the screen when it was saved.
void test_state_picture() {
    Fixture f;
    f.load(f.cart("backdrop.wasm", backdrop_cart()));
    f.step(0x11);
    CHECK_INT(f.session.picture()[1000], 0x11);
    CHECK(f.session.save_state(0).ok());
    f.step(0x05);
    CHECK_INT(f.session.picture()[1000], 0x16);
    CHECK(f.session.load_state(0).ok());
    CHECK_INT(f.session.picture().size(), FES_SCREEN_WIDTH * FES_SCREEN_HEIGHT);
    CHECK_INT(f.session.picture()[1000], 0x11);
    CHECK(f.session.save_state(1).ok()); // The same picture again.
    f.step(1);
    CHECK_INT(f.session.picture()[1000], 0x12);
    CHECK(f.session.load_state(1).ok());
    CHECK_INT(f.session.picture()[1000], 0x11);

    // Files without a picture, such as those of other hosts, are black instead of outdated.
    REQUIRE(f.storage.states.size() == 2U);
    for (auto& entry : f.storage.states) {
        entry.second.resize(entry.second.size() - 61448U);
    }
    f.step(3);
    CHECK(f.session.load_state(0).ok());
    CHECK_INT(f.session.picture()[1000], 0x0F);
    CHECK_INT(peek(f.session.console(), COUNTER_ADDRESS), 0x11);

    CHECK(f.session.load_state(0).ok());
    CHECK(f.session.reset().ok());
    CHECK(std::equal(
        f.session.picture().begin(), f.session.picture().end(),
        fes_get_framebuffer_indices(f.session.console())
    ));
}

void test_save_prompt() {
    Fixture f;
    const std::string path = f.cart("Big.fes", big_save_cart(100000));
    f.allow = false;
    f.load(path);
    f.step(3);
    CHECK_INT(f.prompts.size(), 1); // Only once per cartridge.
    CHECK(f.prompts[0].cartridge == "Big");
    CHECK_INT(f.prompts[0].requested_bytes, 100001);
    CHECK_INT(f.prompts[0].current_bytes, 0);
    CHECK(f.session.reload(UnsavedData::store).ok());
    CHECK(f.storage.saves.empty());

    f.allow = true;
    f.step(3);
    CHECK_INT(f.prompts.size(), 2);
    CHECK(f.session.reload(UnsavedData::store).ok());
    REQUIRE(f.storage.saves.size() == 1U);
    CHECK_INT(f.storage.saves.begin()->second.size(), 100001);
    // What was granted before is not asked for again.
    f.step(1);
    CHECK_INT(f.prompts.size(), 2);

    // Beyond 1 MiB nobody is asked: refused normally, granted in developer mode.
    f.load(f.cart("Huge.fes", big_save_cart(2000000)));
    f.step(1);
    CHECK(f.session.store_save_data().ok());
    CHECK_INT(f.storage.saves.size(), 1);
    f.session.set_dev_mode(true);
    CHECK(f.session.reload(UnsavedData::store).ok());
    f.step(1);
    CHECK_INT(f.prompts.size(), 2);
    CHECK(f.session.eject(UnsavedData::store).ok());
    CHECK_INT(f.storage.saves.size(), 2);
}

void test_throwing_prompt() {
    // An exception must not travel through the C code of libfes.
    TemporaryDirectory directory;
    MemoryStorage storage;
    Session session(
        storage, [](const SaveResizeRequest&) -> bool { throw std::runtime_error("no"); }, false
    );
    const std::string path = write_cart(directory.path() / "big.fes", big_save_cart(70000));
    CHECK(session.load(path, UnsavedData::store).ok());
    CHECK(session.step({}).ok());
    CHECK(session.store_save_data().ok());
    CHECK(storage.saves.empty());
}

} // namespace

int main() {
    RUN(test_save_data);
    RUN(test_commit);
    RUN(test_commit_while_booting);
    RUN(test_out_of_memory);
    RUN(test_large_files);
    RUN(test_storage_failures);
    RUN(test_bad_cartridges);
    RUN(test_crash);
    RUN(test_states);
    RUN(test_state_picture);
    RUN(test_save_prompt);
    RUN(test_throwing_prompt);
    return test_finish();
}
