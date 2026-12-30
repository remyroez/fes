#pragma once

// Persistent storage, implemented by each host: files on desktops, IndexedDB in browsers.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fes::host {

using Bytes = std::vector<std::uint8_t>;

inline constexpr int kStateSlotCount = 10;

struct IoResult {
    enum class Status {
        ok,
        not_found, // Nothing was stored yet. Only returned by load functions.
        failed,    // `message` says why. Existing data may be there, but could not be read.
    };

    Status status = Status::ok;
    std::string message;

    [[nodiscard]] bool ok() const { return status == Status::ok; }
    [[nodiscard]] static IoResult success() { return {}; }
    [[nodiscard]] static IoResult missing() { return {Status::not_found, "not found"}; }
    [[nodiscard]] static IoResult failure(std::string text) {
        return {Status::failed, std::move(text)};
    }
};

/*
 * `cart_key` is fes_cart_info_t::key. Implementations must keep different keys apart, and must not
 * trust them: they come from the cartridge. Storing replaces old data completely or not at all.
 */
class Storage {
public:
    Storage() = default;
    Storage(const Storage&) = delete;
    Storage& operator=(const Storage&) = delete;
    virtual ~Storage() = default;

    [[nodiscard]] virtual IoResult load_save(std::string_view cart_key, Bytes& out) = 0;
    [[nodiscard]] virtual IoResult store_save(
        std::string_view cart_key,
        std::span<const std::uint8_t> data
    ) = 0;

    // `slot` is 0..kStateSlotCount-1.
    [[nodiscard]] virtual IoResult load_state(std::string_view cart_key, int slot, Bytes& out) = 0;
    [[nodiscard]] virtual IoResult store_state(
        std::string_view cart_key,
        int slot,
        std::span<const std::uint8_t> data
    ) = 0;
    // When the slot was stored, in nanoseconds since 1970 (SDL_Time). Empty if it is unused.
    [[nodiscard]] virtual std::optional<std::int64_t> state_time(
        std::string_view cart_key,
        int slot
    ) = 0;

    // Settings files such as "imgui.ini". `name` is a constant of the program.
    [[nodiscard]] virtual IoResult load_config(std::string_view name, Bytes& out) = 0;
    [[nodiscard]] virtual IoResult store_config(
        std::string_view name,
        std::span<const std::uint8_t> data
    ) = 0;
};

} // namespace fes::host
