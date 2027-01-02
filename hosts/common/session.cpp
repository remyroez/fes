#include "session.hpp"

#include "file_io.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <filesystem>
#include <limits>
#include <new>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace fes::host {

namespace {

/*
 * A slot holds a state of libfes, followed by the picture on the screen: this magic and one palette
 * index per pixel. A state has no picture, but a paused game must show something after loading it.
 * fes_state_load() ignores the additional bytes, so other hosts can load these files.
 */
constexpr std::string_view kPictureMagic = "FESPIC01";
constexpr std::size_t kPictureBytes = std::size_t{FES_SCREEN_WIDTH} * FES_SCREEN_HEIGHT;

/*
 * Size of a slot whose state has `state_size` bytes. 0 if libfes cannot represent the state, which it
 * reports as size 0, or if the slot itself would be too large.
 */
constexpr std::size_t slot_size(std::size_t state_size) {
    constexpr std::size_t kTrailer = kPictureMagic.size() + kPictureBytes;
    const bool fits = state_size <= std::numeric_limits<std::size_t>::max() - kTrailer;
    return state_size != 0 && fits ? state_size + kTrailer : 0;
}
static_assert(slot_size(0) == 0);
static_assert(slot_size(1) == 1 + kPictureMagic.size() + kPictureBytes);
static_assert(
    slot_size(std::numeric_limits<std::size_t>::max() - kPictureMagic.size() - kPictureBytes) ==
    std::numeric_limits<std::size_t>::max()
);
static_assert(
    slot_size(std::numeric_limits<std::size_t>::max() - kPictureMagic.size() - kPictureBytes + 1) ==
    0
);
static_assert(slot_size(std::numeric_limits<std::size_t>::max()) == 0);

constexpr std::uint64_t kCommitIntervalNs = 1'000'000'000;
constexpr std::uint64_t kCommitRetryNs = 10'000'000'000;

SessionResult failure(std::string message) {
    return {SessionResult::Status::failed, std::move(message)};
}

// Turns exceptions into failures.
template <typename Operation>
SessionResult guarded(Operation operation) {
    try {
        return operation();
    } catch (const std::bad_alloc&) {
        return failure(fes_status_string(FES_ERR_OUT_OF_MEMORY));
    } catch (const std::length_error&) {
        return failure(fes_status_string(FES_ERR_OUT_OF_MEMORY));
    } catch (const std::exception& error) {
        return failure(error.what());
    }
}

// Whether a file with this start can be a cartridge (docs/spec.md section 5.1).
bool has_cartridge_magic(std::span<const std::uint8_t> start) {
    constexpr std::array<std::uint8_t, 4> kWasm = {0x00, 0x61, 0x73, 0x6D};
    constexpr std::array<std::uint8_t, 8> kPng = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    const auto starts_with = [start](std::span<const std::uint8_t> magic) {
        return start.size() >= magic.size() &&
               std::ranges::equal(start.first(magic.size()), magic);
    };
    return starts_with(kWasm) || starts_with(kPng);
}

// The picture at the end of a slot's contents. Files from elsewhere have none: black.
Bytes picture_from_slot(std::span<const std::uint8_t> slot) {
    Bytes picture(kPictureBytes, 0x0FU);
    const std::size_t size = kPictureMagic.size() + kPictureBytes;
    if (slot.size() > size) {
        const auto trailer = slot.last(size);
        if (std::ranges::equal(trailer.first(kPictureMagic.size()), kPictureMagic, {}, {}, [](char c) {
                return static_cast<std::uint8_t>(c);
            })) {
            std::ranges::transform(
                trailer.last(kPictureBytes), picture.begin(),
                [](std::uint8_t index) { return static_cast<std::uint8_t>(index % FES_PALETTE_SIZE); }
            );
        }
    }
    return picture;
}

// "dir/Game.fes.png" -> "Game"
std::string name_from_path(const std::string& path) {
    std::filesystem::path name = path_from_utf8(path).filename();
    if (name.extension() == ".png") {
        name = name.stem();
    }
    return path_to_utf8(name.stem());
}

} // namespace

std::string single_line(std::string_view text) {
    std::string result(text);
    for (char& c : result) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte < 0x20U || byte == 0x7FU) {
            c = ' ';
        }
    }
    return result;
}

Session::Session(Storage& storage, SaveResizePrompt prompt, bool dev_mode)
    : storage_(storage), prompt_(std::move(prompt)), dev_mode_(dev_mode) {
    fes_config_t config{};
    config.dev_mode = dev_mode;
    config.callbacks.on_save_resize_request = on_save_resize;
    config.callbacks.user_data = this;
    fes_console_t* console = nullptr;
    const fes_status_t status = fes_create(&config, &console);
    if (status != FES_OK) {
        throw std::runtime_error(
            std::string("cannot create the console: ") + fes_status_string(status)
        );
    }
    console_.reset(console);
}

// Runs inside libfes, so it must neither throw nor use the console.
bool Session::on_save_resize(std::size_t requested, std::size_t current, void* user_data) {
    const auto* session = static_cast<const Session*>(user_data);
    try {
        return session->prompt_ && session->prompt_({session->title_, requested, current});
    } catch (...) {
        return false;
    }
}

const fes_cart_info_t* Session::cartridge() const {
    return fes_get_cart_info(console_.get());
}

SessionResult Session::result(fes_status_t status) const {
    if (status == FES_OK) {
        return {};
    }
    const std::string details = fes_get_last_error(console_.get());
    return failure(details.empty() ? fes_status_string(status) : details);
}

SessionResult Session::prepare_to_drop_cartridge(UnsavedData unsaved) {
    SessionResult stored = unsaved == UnsavedData::store ? store_save_data() : SessionResult{};
    if (!stored.ok()) {
        stored.status = SessionResult::Status::save_not_stored;
    }
    return stored;
}

SessionResult Session::load(const std::string& path, UnsavedData unsaved) {
    return guarded([&] { return load_file(path, unsaved); });
}

SessionResult Session::load_file(std::string path, UnsavedData unsaved) {
    // Cartridges may be large, so look before reading, say, a dropped video into memory.
    const std::filesystem::path file = path_from_utf8(path);
    Bytes image;
    IoResult read = read_file_start(file, 8U, image);
    if (!read.ok()) {
        return failure(read.message);
    }
    if (!has_cartridge_magic(image)) {
        return failure("not a FES cartridge");
    }
    // The setting for the next cartridge decides, which is this one.
    std::uintmax_t max_bytes = std::numeric_limits<std::ptrdiff_t>::max();
    if (!dev_mode_) {
        max_bytes = kMaxCartridgeFileBytes;
        // Before the save data is stored: a file that is refused anyway must not raise questions
        // about that. read_file() checks the size again.
        std::error_code error;
        const std::uintmax_t size = std::filesystem::file_size(file, error);
        if (!error && size > max_bytes) {
            return failure(
                "the file is larger than 256 MiB; only developer mode loads such cartridges"
            );
        }
    }
    // Store the old data before anything big happens, and before reading the new, which may be the
    // same.
    if (SessionResult ready = prepare_to_drop_cartridge(unsaved); !ready.ok()) {
        return ready;
    }
    read = read_file(file, max_bytes, image);
    if (!read.ok()) {
        return failure(read.message);
    }
    fes_cart_info_t info{};
    const fes_status_t inspected = fes_cart_inspect(image.data(), image.size(), &info);
    if (inspected != FES_OK) {
        return failure(std::string("not a FES cartridge: ") + fes_status_string(inspected));
    }
    Bytes save;
    const IoResult loaded = storage_.load_save(info.key, save);
    if (loaded.status == IoResult::Status::failed) {
        // Starting with empty save data would overwrite the unreadable file sooner or later.
        return failure("its save data cannot be read: " + loaded.message);
    }

    // The save dialog may already need the title while the cartridge boots.
    std::string title = single_line(info.title);
    if (title.empty()) {
        title = single_line(name_from_path(path));
    }
    std::string old_title = std::exchange(title_, std::move(title));
    const fes_status_t status = fes_load_cartridge_with_save(
        console_.get(), image.data(), image.size(), save.data(), save.size()
    );
    if (status == FES_OK || !has_cartridge()) {
        path_ = std::move(path); // Also after a crash, to try again once it is fixed.
        state_picture_.clear();
        commit_pending_ = false;
        next_commit_ns_ = 0;
    }
    if (status != FES_OK) {
        // The old cartridge survives unless the new one has already started.
        title_ = has_cartridge() ? std::move(old_title) : std::string();
    }
    return result(status);
}

SessionResult Session::reload(UnsavedData unsaved) {
    return can_reload() ? load(path_, unsaved) : failure("no cartridge to reload");
}

SessionResult Session::eject(UnsavedData unsaved) {
    if (SessionResult ready = prepare_to_drop_cartridge(unsaved); !ready.ok()) {
        return ready;
    }
    fes_unload_cartridge(console_.get());
    path_.clear();
    title_.clear();
    state_picture_.clear();
    commit_pending_ = false;
    return {};
}

SessionResult Session::reset() {
    state_picture_.clear();
    return result(fes_reset(console_.get()));
}

SessionResult Session::save_state(int slot) {
    return guarded([&]() -> SessionResult {
        const fes_cart_info_t* info = cartridge();
        if (info == nullptr) {
            return failure(fes_status_string(FES_ERR_NO_CARTRIDGE));
        }
        Bytes state;
        const std::size_t size = fes_state_size(console_.get());
        const std::size_t capacity = slot_size(size);
        if (capacity == 0) {
            return failure("the state is too large to be saved on this platform");
        }
        state.reserve(capacity);
        state.resize(size);
        std::size_t written = 0;
        const fes_status_t status =
            fes_state_save(console_.get(), state.data(), state.size(), &written);
        if (status != FES_OK) {
            return result(status);
        }
        state.resize(written);
        const std::span<const std::uint8_t> shown = picture();
        state.insert(state.end(), kPictureMagic.begin(), kPictureMagic.end());
        state.insert(state.end(), shown.begin(), shown.end());
        const IoResult stored = storage_.store_state(info->key, slot, state);
        return stored.ok() ? SessionResult{} : failure(stored.message);
    });
}

SessionResult Session::load_state(int slot) {
    return guarded([&]() -> SessionResult {
        const fes_cart_info_t* info = cartridge();
        if (info == nullptr) {
            return failure(fes_status_string(FES_ERR_NO_CARTRIDGE));
        }
        Bytes state;
        const IoResult loaded = storage_.load_state(info->key, slot, state);
        if (!loaded.ok()) {
            return failure(
                loaded.status == IoResult::Status::not_found ? "the slot is empty" : loaded.message
            );
        }
        Bytes loaded_picture = picture_from_slot(state);
        const fes_status_t status = fes_state_load(console_.get(), state.data(), state.size());
        if (status == FES_OK) {
            state_picture_ = std::move(loaded_picture);
        }
        return result(status);
    });
}

std::span<const std::uint8_t> Session::picture() const {
    if (!state_picture_.empty()) {
        return state_picture_;
    }
    return {fes_get_framebuffer_indices(console_.get()), kPictureBytes};
}

void Session::set_dev_mode(bool dev_mode) {
    dev_mode_ = dev_mode;
    fes_set_dev_mode(console_.get(), dev_mode);
}

SessionResult Session::step(const Buttons& buttons) {
    for (std::size_t player = 0; player < buttons.size(); ++player) {
        (void)fes_set_input(
            console_.get(), static_cast<std::uint32_t>(player), buttons[player]
        );
    }
    state_picture_.clear();
    return result(fes_step_frame(console_.get()));
}

SessionResult Session::store_save_data() {
    return guarded([&]() -> SessionResult {
        const fes_cart_info_t* info = cartridge();
        if (info == nullptr || !fes_save_is_dirty(console_.get())) {
            return {};
        }
        std::size_t size = 0;
        const std::uint8_t* data = fes_save_data(console_.get(), &size);
        const IoResult stored = storage_.store_save(info->key, std::span(data, size));
        if (!stored.ok()) {
            return failure(stored.message);
        }
        fes_save_clear_dirty(console_.get());
        return {};
    });
}

SessionResult Session::store_committed_save_data(std::uint64_t now_ns) {
    commit_pending_ = fes_save_take_commit_request(console_.get()) || commit_pending_;
    if (!commit_pending_ || now_ns < next_commit_ns_) {
        return {};
    }
    SessionResult stored = store_save_data();
    commit_pending_ = !stored.ok();
    next_commit_ns_ = now_ns + (stored.ok() ? kCommitIntervalNs : kCommitRetryNs);
    return stored;
}

} // namespace fes::host
