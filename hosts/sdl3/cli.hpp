#pragma once

#include <optional>
#include <span>
#include <string>

namespace fes::host {

struct CliOptions {
    std::optional<std::string> cartridge;
    std::optional<std::string> data_dir;
    bool dev_mode = false;
    bool watch = false; // Reload the cartridge when its file changes.
    bool help = false;
    std::string error; // Not empty: the arguments are wrong.
};

// `args` is argv without the program name.
[[nodiscard]] CliOptions parse_command_line(std::span<const char* const> args);

// Null-terminated text for --help.
extern const char* const kUsage;

} // namespace fes::host
