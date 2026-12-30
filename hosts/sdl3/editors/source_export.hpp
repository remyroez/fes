#pragma once

// Arrays in source code, for cartridges that cannot embed files. The same as `fes-pack embed`.

#include "storage.hpp"

#include <fes-pack/names.h>

#include <array>
#include <span>
#include <string>

namespace fes::host {

// In the order of language_t.
inline constexpr std::array<const char*, 4> kSourceLanguageNames = {"C", "C++", "Rust", "Zig"};
inline constexpr std::array<const char*, 4> kSourceExtensions = {"h", "hpp", "rs", "zig"};

// Fails if the language does not allow the name, and leaves `out` alone then. Does not throw.
[[nodiscard]] IoResult to_source(
    std::span<const std::uint8_t> data,
    language_t language,
    const std::string& name,
    Bytes& out
);

} // namespace fes::host
