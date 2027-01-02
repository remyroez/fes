#pragma once

// Decides when --watch reloads the cartridge. The caller looks at the file and tells the time, so that
// tests need neither.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace fes::host {

// What changes when a file is written.
struct FileSnapshot {
    std::filesystem::file_time_type modified;
    std::uintmax_t size = 0;

    bool operator==(const FileSnapshot&) const = default;
};

// Nothing if there is no regular file at the UTF-8 `path`, or if it cannot be examined.
[[nodiscard]] std::optional<FileSnapshot> file_snapshot(const std::string& path);

class CartWatcher {
public:
    // A file must stay the same for this long before it is read, so that it is not half written.
    static constexpr std::uint64_t kSettleNs = 200'000'000;

    /*
     * Call it regularly with the file that File > Reload reads (empty: none) and what that looks like
     * now. Returns true if it should be reloaded, once for each change. While `may_reload` is false,
     * the change is kept for later.
     *
     * A file that is new to the watcher counts as loaded as it is. A missing or empty one is taken to
     * be in the middle of being replaced.
     */
    [[nodiscard]] bool update(
        std::string_view path,
        const std::optional<FileSnapshot>& now,
        std::uint64_t now_ns,
        bool may_reload
    );

private:
    std::string path_;
    std::optional<FileSnapshot> loaded_; // The version that has been loaded, as far as known.
    std::optional<FileSnapshot> latest_;
    std::uint64_t latest_since_ns_ = 0;
};

} // namespace fes::host
