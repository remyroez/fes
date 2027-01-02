#include "cli.hpp"

#include <cstddef>
#include <string_view>
#include <utility>

namespace fes::host {

const char* const kUsage =
    "Usage: fes [cartridge_path] [options]\n"
    "\n"
    "Plays FES cartridges (.wasm, .fes, .fes.png).\n"
    "\n"
    "Options:\n"
    "  --data-dir <dir>  Where to keep save data, save states, and settings\n"
    "                    (default: the application data directory of the system)\n"
    "  --dev             Load cartridges in developer mode, with raised limits\n"
    "  --watch           Reload the cartridge when its file changes\n"
    "  --help            Show this text\n"
    "\n"
    "Default keys (player 1): arrow keys or WASD, Z = B, X = A, Right Shift = Select,\n"
    "Enter = Start\n"
    "Hotkeys: F5 quick save, F7 quick load, Space or P pause, F10 step one frame,\n"
    "Ctrl+R reset, Ctrl+Shift+R reload, Ctrl+O open a cartridge\n";

CliOptions parse_command_line(std::span<const char* const> args) {
    constexpr std::string_view kDataDirAssign = "--data-dir=";
    CliOptions options;
    bool options_ended = false;
    const auto fail = [&options](std::string message) {
        if (options.error.empty()) {
            options.error = std::move(message);
        }
    };
    const auto set_data_dir = [&](std::string_view value) {
        if (value.empty()) {
            fail("--data-dir needs a directory");
        } else {
            options.data_dir = value;
        }
    };
    for (std::size_t i = 0; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        if (options_ended || !arg.starts_with('-')) {
            if (arg.empty()) {
                fail("the cartridge path is empty");
            } else if (options.cartridge) {
                fail("more than one cartridge: " + std::string(arg));
            } else {
                options.cartridge = arg;
            }
        } else if (arg == "--") {
            options_ended = true;
        } else if (arg == "--help" || arg == "-h") {
            options.help = true;
        } else if (arg == "--dev") {
            options.dev_mode = true;
        } else if (arg == "--watch") {
            options.watch = true;
        } else if (arg == "--data-dir") {
            ++i;
            set_data_dir(i < args.size() ? std::string_view(args[i]) : std::string_view());
        } else if (arg.starts_with(kDataDirAssign)) {
            set_data_dir(arg.substr(kDataDirAssign.size()));
        } else {
            fail("unknown option: " + std::string(arg));
        }
    }
    return options;
}

} // namespace fes::host
