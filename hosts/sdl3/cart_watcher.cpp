#include "cart_watcher.hpp"

#include "file_io.hpp"

#include <system_error>

namespace fes::host {

std::optional<FileSnapshot> file_snapshot(const std::string& path) {
    if (path.empty()) {
        return std::nullopt;
    }
    const std::filesystem::path file = path_from_utf8(path);
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error)) {
        return std::nullopt;
    }
    FileSnapshot snapshot;
    snapshot.size = std::filesystem::file_size(file, error);
    if (error) {
        return std::nullopt;
    }
    snapshot.modified = std::filesystem::last_write_time(file, error);
    if (error) {
        return std::nullopt;
    }
    return snapshot;
}

bool CartWatcher::update(
    std::string_view path,
    const std::optional<FileSnapshot>& now,
    std::uint64_t now_ns,
    bool may_reload
) {
    if (path != path_) {
        path_ = path;
        loaded_ = latest_ = now;
        latest_since_ns_ = now_ns;
        return false;
    }
    if (now != latest_) {
        latest_ = now;
        latest_since_ns_ = now_ns;
        return false;
    }
    if (!may_reload || !now || now->size == 0 || now == loaded_ ||
        now_ns - latest_since_ns_ < kSettleNs) {
        return false;
    }
    loaded_ = now;
    return true;
}

} // namespace fes::host
