#pragma once

// Makes .fes.png cartridges, like `fes-pack pack`.

#include "storage.hpp"

#include <fes/console.h>

#include <string>

namespace fes::host {

// What a cartridge file says about itself. Nothing in it runs. Fails if it is not a valid cartridge.
[[nodiscard]] IoResult inspect_cartridge(const std::string& path, fes_cart_info_t& out);

/*
 * Packs the WebAssembly module `input` (.wasm or .fes) into a PNG image. `cover` is the path of a
 * PNG, or empty for the built-in label. Replaces `output` completely or not at all, and never if it is
 * one of the other two. On success, `out_info` describes the new cartridge.
 */
[[nodiscard]] IoResult package_cartridge(
    const std::string& input,
    const std::string& cover,
    const std::string& output,
    fes_cart_info_t& out_info
);

} // namespace fes::host
