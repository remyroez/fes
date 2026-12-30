#pragma once

// Files that the user has chosen in a dialog.

#include "storage.hpp"

#include <initializer_list>
#include <span>
#include <string>

namespace fes::host {

/*
 * Replaces the file completely or not at all, but unlike write_file_atomic() treats it as the user's:
 * links stay links, permissions stay, and write protection counts. Refuses to overwrite one of the
 * `inputs`, which may be empty strings.
 */
[[nodiscard]] IoResult write_user_file(
    const std::string& path,
    std::span<const std::uint8_t> data,
    std::initializer_list<std::string> inputs = {}
);

// Also reports an existing file that cannot be read.
[[nodiscard]] IoResult read_user_file(const std::string& path, std::size_t max_bytes, Bytes& out);

} // namespace fes::host
