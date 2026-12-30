#pragma once

#include "storage.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace fes::host {

/*
 * A text file for settings. It is replaced atomically, and only when the text has changed. After a
 * failure it waits before it tries again, and it reports the first failure only. Never throws.
 */
class ConfigFile {
public:
    // Both must outlive the object. `name` is, for example, "settings.ini".
    ConfigFile(Storage& storage, const char* name) : storage_(storage), name_(name) {}

    // The stored text, or "" if there is none.
    [[nodiscard]] std::string load() noexcept;

    // Call it as often as convenient.
    void store(std::string_view text, std::uint64_t now_ns) noexcept;
    // Tries even if the last attempt has just failed: for the end of the program.
    void store_now(std::string_view text) noexcept;

private:
    [[nodiscard]] bool try_store(std::string_view text) noexcept;

    Storage& storage_;
    const char* name_;
    std::string stored_;
    bool failing_ = false;
    std::uint64_t retry_ns_ = 0;
};

} // namespace fes::host
