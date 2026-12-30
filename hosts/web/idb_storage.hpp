#pragma once

#include "storage.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace fes::host {

/*
 * Keeps everything in the browser's IndexedDB, under these names:
 *
 *   config/imgui.ini, config/settings.ini
 *   save/<cartridge key>
 *   state/<slot>/<cartridge key>
 *
 * Names are only compared as a whole, so a key cannot lead anywhere else. page.js holds a copy of all
 * items in memory, which makes loading synchronous. Storing succeeds as soon as that copy is changed;
 * if the database then fails, page.js keeps trying, and fes_page_take_error() reports it.
 *
 * Create it after fes_store_open() has finished.
 */
class IdbStorage final : public Storage {
public:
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
};

} // namespace fes::host
