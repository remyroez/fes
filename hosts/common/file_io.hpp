#pragma once

#include "storage.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace fes::host {

// SDL and ImGui use UTF-8 for paths everywhere; std::filesystem::path(std::string) does not on
// Windows.
[[nodiscard]] std::filesystem::path path_from_utf8(std::string_view text);
[[nodiscard]] std::string path_to_utf8(const std::filesystem::path& path);

// These functions report every problem, including a lack of memory, as a failure. They do not throw.

// Reads a whole regular file of at most `max_bytes`. The size is checked before memory is reserved.
[[nodiscard]] IoResult read_file(
    const std::filesystem::path& path,
    std::uintmax_t max_bytes,
    Bytes& out
);

// Reads the first `count` bytes of a regular file, or all of a shorter one.
[[nodiscard]] IoResult read_file_start(
    const std::filesystem::path& path,
    std::size_t count,
    Bytes& out
);

// Creates missing directories, writes a temporary file next to `path`, and renames it over `path`,
// so that a crash or a full disk never damages the old contents.
[[nodiscard]] IoResult write_file_atomic(
    const std::filesystem::path& path,
    std::span<const std::uint8_t> data
);

} // namespace fes::host
