#pragma once

// The console, its cartridge, and their files. No user interface, so tests can run it directly.

#include "input.hpp"
#include "storage.hpp"

#include <fes/fes.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace fes::host {

// Largest cartridge file that is read outside developer mode, which has no such limit. The browser
// version accepts no larger one either.
inline constexpr std::uintmax_t kMaxCartridgeFileBytes = std::uintmax_t{256} << 20U;

struct SaveResizeRequest {
    std::string cartridge; // A name for the user, on one line.
    std::size_t requested_bytes = 0;
    std::size_t current_bytes = 0;
};

/*
 * Asks the user whether a cartridge may keep more than 64 KiB of save data, and returns the answer
 * (docs/spec.md section 6.2). It is called from inside a WebAssembly call, which cannot be suspended,
 * so it has to block, and must not touch the session or draw ImGui windows.
 */
using SaveResizePrompt = std::function<bool(const SaveResizeRequest&)>;

struct SessionResult {
    enum class Status {
        ok,
        failed,
        // Nothing was changed, because it would have lost save data that cannot be stored.
        save_not_stored,
    };

    Status status = Status::ok;
    std::string message; // Why it failed, for the user.

    [[nodiscard]] bool ok() const { return status == Status::ok; }
};

enum class UnsavedData {
    store,   // Store it first, and fail with save_not_stored if that is impossible.
    discard, // The user has decided to lose it.
};

/*
 * Functions that return a SessionResult do not throw: they report a lack of memory, for example, like
 * any other failure, so that the caller can still store the save data.
 */
class Session {
public:
    // Both references must outlive the session. Throws std::runtime_error if there is no memory.
    Session(Storage& storage, SaveResizePrompt prompt, bool dev_mode);
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    // Does not store save data, because it could not report errors: call store_save_data() first.
    ~Session() = default;

    [[nodiscard]] const fes_console_t* console() const { return console_.get(); }
    [[nodiscard]] const fes_cart_info_t* cartridge() const;
    [[nodiscard]] bool has_cartridge() const { return cartridge() != nullptr; }
    // Title or file name of the cartridge, on one line. Empty without one.
    [[nodiscard]] const std::string& title() const { return title_; }

    // Loads a .wasm, .fes, or .fes.png file (UTF-8 path) together with its save data. Refuses one
    // larger than kMaxCartridgeFileBytes unless dev_mode_setting() is on.
    [[nodiscard]] SessionResult load(const std::string& path, UnsavedData unsaved);
    // Reads the last file again, even if it crashed while booting.
    [[nodiscard]] SessionResult reload(UnsavedData unsaved);
    [[nodiscard]] bool can_reload() const { return !path_.empty(); }
    // The file that reload() reads, or empty.
    [[nodiscard]] const std::string& path() const { return path_; }
    [[nodiscard]] SessionResult eject(UnsavedData unsaved);

    [[nodiscard]] SessionResult reset();
    [[nodiscard]] SessionResult save_state(int slot);
    [[nodiscard]] SessionResult load_state(int slot);

    // Applies to the next cartridge.
    void set_dev_mode(bool dev_mode);
    [[nodiscard]] bool dev_mode_setting() const { return dev_mode_; }

    // FES_SCREEN_WIDTH * FES_SCREEN_HEIGHT master palette indices: the last frame, or the picture that
    // was stored with the state that has just been loaded.
    [[nodiscard]] std::span<const std::uint8_t> picture() const;

    // Runs one frame. Fails when the cartridge crashes, and then until it is reset.
    [[nodiscard]] SessionResult step(const Buttons& buttons);

    // Writes the save data to the storage if it has changed.
    [[nodiscard]] SessionResult store_save_data();
    // Follows up on fes_save_commit(), at most once per second. Call it regularly, even while the
    // console is paused: cartridges also commit while they boot.
    [[nodiscard]] SessionResult store_committed_save_data(std::uint64_t now_ns);

private:
    struct ConsoleDestroyer {
        void operator()(fes_console_t* console) const { fes_destroy(console); }
    };

    static bool on_save_resize(std::size_t requested, std::size_t current, void* user_data);

    [[nodiscard]] SessionResult result(fes_status_t status) const;
    [[nodiscard]] SessionResult load_file(std::string path, UnsavedData unsaved);
    [[nodiscard]] SessionResult prepare_to_drop_cartridge(UnsavedData unsaved);

    Storage& storage_;
    SaveResizePrompt prompt_;
    std::unique_ptr<fes_console_t, ConsoleDestroyer> console_;
    bool dev_mode_;
    std::string path_;
    std::string title_;
    Bytes state_picture_; // Empty: show the console's own picture.
    bool commit_pending_ = false;
    std::uint64_t next_commit_ns_ = 0;
};

// Replaces control characters, so that a cartridge's title cannot fake lines in a dialog.
[[nodiscard]] std::string single_line(std::string_view text);

} // namespace fes::host
