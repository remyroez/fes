#include "fs_storage.hpp"

#include "file_io.hpp"

#include <SDL3/SDL_filesystem.h>
#include <fes/types.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <stdexcept>
#include <system_error>

namespace fes::host {

namespace fs = std::filesystem;

namespace {

constexpr std::uintmax_t kMaxFileBytes = std::uintmax_t{INT32_MAX};
constexpr std::uintmax_t kMaxConfigBytes = std::uintmax_t{1} << 20U;
// States contain up to 4 GiB of linear memory in developer mode.
constexpr std::uintmax_t kMaxStateBytes = std::uintmax_t{5} << 30U;

bool is_reserved_on_windows(std::string_view name) {
    const std::string_view stem = name.substr(0, name.find('.'));
    static constexpr std::array<std::string_view, 4> kDevices = {"con", "prn", "aux", "nul"};
    if (std::ranges::find(kDevices, stem) != kDevices.end()) {
        return true;
    }
    return stem.size() == 4U && (stem.starts_with("com") || stem.starts_with("lpt")) &&
           stem[3] >= '0' && stem[3] <= '9';
}

IoResult invalid_key() {
    return IoResult::failure("invalid cartridge key or slot");
}

} // namespace

FsStorage::FsStorage(const fs::path& root) {
    std::error_code error;
    root_ = fs::absolute(root, error).lexically_normal();
    if (!error) {
        fs::create_directories(root_, error);
    }
    if (!error) {
        real_root_ = fs::canonical(root_, error);
    }
    if (error) {
        throw std::runtime_error(
            "cannot create the data directory " + path_to_utf8(root) + ": " + error.message()
        );
    }
}

std::optional<std::string> FsStorage::directory_name(std::string_view cart_key) {
    if (cart_key.empty() || cart_key.size() > FES_CART_ID_MAX) {
        return std::nullopt;
    }
    std::string name;
    const bool reserved = is_reserved_on_windows(cart_key);
    for (std::size_t i = 0; i < cart_key.size(); ++i) {
        const char c = cart_key[i];
        const bool inner = i > 0U && i + 1U < cart_key.size();
        const bool plain = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
                           c == '_' || (c == '.' && inner);
        if (plain && !(reserved && i == 0U)) {
            name += c;
        } else {
            constexpr std::string_view kHex = "0123456789abcdef";
            const auto byte = static_cast<unsigned char>(c);
            name += '%';
            name += kHex[byte >> 4U];
            name += kHex[byte & 0x0FU];
        }
    }
    return name;
}

std::optional<fs::path> FsStorage::save_path(std::string_view cart_key) const {
    const std::optional<std::string> name = directory_name(cart_key);
    if (!name) {
        return std::nullopt;
    }
    return root_ / "carts" / *name / "save.srm";
}

std::optional<fs::path> FsStorage::state_path(std::string_view cart_key, int slot) const {
    const std::optional<std::string> name = directory_name(cart_key);
    if (!name || slot < 0 || slot >= kStateSlotCount) {
        return std::nullopt;
    }
    return root_ / "carts" / *name / ("slot" + std::to_string(slot) + ".state");
}

IoResult FsStorage::check_inside(const fs::path& path) const {
    std::error_code error;
    // Resolves the part that exists, following links; the rest cannot contain any.
    const fs::path real = fs::weakly_canonical(path, error);
    if (error) {
        return IoResult::failure("cannot access " + path_to_utf8(path) + ": " + error.message());
    }
    const auto [root_end, end] =
        std::mismatch(real_root_.begin(), real_root_.end(), real.begin(), real.end());
    if (root_end != real_root_.end() || end == real.end()) {
        return IoResult::failure(
            path_to_utf8(path) + " is a link that leads out of the data directory"
        );
    }
    return IoResult::success();
}

IoResult FsStorage::load(
    const std::optional<fs::path>& path,
    std::uintmax_t max_bytes,
    Bytes& out
) const {
    out.clear();
    if (!path) {
        return invalid_key();
    }
    IoResult inside = check_inside(*path);
    return inside.ok() ? read_file(*path, max_bytes, out) : inside;
}

IoResult FsStorage::store(
    const std::optional<fs::path>& path,
    std::span<const std::uint8_t> data
) const {
    if (!path) {
        return invalid_key();
    }
    IoResult inside = check_inside(*path);
    return inside.ok() ? write_file_atomic(*path, data) : inside;
}

IoResult FsStorage::load_save(std::string_view cart_key, Bytes& out) {
    return load(save_path(cart_key), kMaxFileBytes, out);
}

IoResult FsStorage::store_save(std::string_view cart_key, std::span<const std::uint8_t> data) {
    return store(save_path(cart_key), data);
}

IoResult FsStorage::load_state(std::string_view cart_key, int slot, Bytes& out) {
    return load(state_path(cart_key, slot), kMaxStateBytes, out);
}

IoResult FsStorage::store_state(
    std::string_view cart_key,
    int slot,
    std::span<const std::uint8_t> data
) {
    return store(state_path(cart_key, slot), data);
}

std::optional<std::int64_t> FsStorage::state_time(std::string_view cart_key, int slot) {
    const std::optional<fs::path> path = state_path(cart_key, slot);
    SDL_PathInfo info{};
    if (!path || !check_inside(*path).ok() || !SDL_GetPathInfo(path_to_utf8(*path).c_str(), &info) ||
        info.type != SDL_PATHTYPE_FILE) {
        return std::nullopt;
    }
    return info.modify_time;
}

IoResult FsStorage::load_config(std::string_view name, Bytes& out) {
    return load(root_ / path_from_utf8(name), kMaxConfigBytes, out);
}

IoResult FsStorage::store_config(std::string_view name, std::span<const std::uint8_t> data) {
    return store(root_ / path_from_utf8(name), data);
}

} // namespace fes::host
