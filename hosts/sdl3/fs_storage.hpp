#pragma once

#include "storage.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace fes::host {

/*
 * Keeps everything in one directory:
 *
 *   imgui.ini, settings.ini
 *   carts/<cartridge key>/save.srm
 *   carts/<cartridge key>/slot0.state ... slot9.state
 *
 * The directory itself may be reached through symbolic links, but links inside it that lead out of
 * it are refused.
 */
class FsStorage final : public Storage {
public:
    // Creates `root` if necessary. Throws std::runtime_error if that is impossible.
    explicit FsStorage(const std::filesystem::path& root);

    [[nodiscard]] const std::filesystem::path& root() const { return root_; }

    [[nodiscard]] IoResult load_save(std::string_view cart_key, Bytes& out) override;
    [[nodiscard]] IoResult store_save(
        std::string_view cart_key,
        std::span<const std::uint8_t> data
    ) override;
    [[nodiscard]] IoResult load_state(std::string_view cart_key, int slot, Bytes& out) override;
    [[nodiscard]] IoResult store_state(
        std::string_view cart_key,
        int slot,
        std::span<const std::uint8_t> data
    ) override;
    [[nodiscard]] std::optional<std::int64_t> state_time(
        std::string_view cart_key,
        int slot
    ) override;
    [[nodiscard]] IoResult load_config(std::string_view name, Bytes& out) override;
    [[nodiscard]] IoResult store_config(
        std::string_view name,
        std::span<const std::uint8_t> data
    ) override;

    /*
     * The directory name for a key, or nothing if the key is empty or absurdly long. Every other key
     * gets a different, harmless name, even on file systems that ignore case: anything but
     * lower-case letters, digits, '-', '_', and inner dots becomes %XX, and so does the first letter
     * of names that Windows reserves.
     */
    [[nodiscard]] static std::optional<std::string> directory_name(std::string_view cart_key);

private:
    [[nodiscard]] std::optional<std::filesystem::path> save_path(std::string_view cart_key) const;
    [[nodiscard]] std::optional<std::filesystem::path> state_path(
        std::string_view cart_key,
        int slot
    ) const;

    // Fails if `path` really is somewhere outside the root.
    [[nodiscard]] IoResult check_inside(const std::filesystem::path& path) const;
    [[nodiscard]] IoResult load(
        const std::optional<std::filesystem::path>& path,
        std::uintmax_t max_bytes,
        Bytes& out
    ) const;
    [[nodiscard]] IoResult store(
        const std::optional<std::filesystem::path>& path,
        std::span<const std::uint8_t> data
    ) const;

    std::filesystem::path root_;
    std::filesystem::path real_root_; // Without symbolic links.
};

} // namespace fes::host
