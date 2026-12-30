#include "packager.hpp"

#include "user_files.hpp"

#include <fes-pack/png.h>

#include <cstdlib>
#include <exception>
#include <memory>
#include <span>

namespace fes::host {

namespace {

// More than any cartridge that a console accepts.
constexpr std::size_t kMaxFileBytes = std::size_t{128} << 20U;

IoResult read_cartridge(const std::string& path, Bytes& data, fes_cart_info_t& info) {
    if (IoResult result = read_user_file(path, kMaxFileBytes, data); !result.ok()) {
        return IoResult::failure("Cannot read the cartridge: " + result.message);
    }
    const fes_status_t status = fes_cart_inspect(data.data(), data.size(), &info);
    return status == FES_OK
               ? IoResult::success()
               : IoResult::failure(std::string("Not a cartridge: ") + fes_status_string(status));
}

struct Free {
    void operator()(std::uint8_t* data) const { std::free(data); }
};

} // namespace

IoResult inspect_cartridge(const std::string& path, fes_cart_info_t& out) {
    try {
        Bytes data;
        return read_cartridge(path, data, out);
    } catch (const std::exception& error) {
        return IoResult::failure(error.what());
    }
}

IoResult package_cartridge(
    const std::string& input,
    const std::string& cover,
    const std::string& output,
    fes_cart_info_t& out_info
) {
    try {
        Bytes wasm;
        fes_cart_info_t info{};
        if (IoResult result = read_cartridge(input, wasm, info); !result.ok()) {
            return result;
        }
        if (info.format != FES_CART_FORMAT_WASM) {
            return IoResult::failure("The cartridge is already a PNG image.");
        }
        Bytes picture;
        if (!cover.empty()) {
            if (IoResult result = read_user_file(cover, kMaxFileBytes, picture); !result.ok()) {
                return IoResult::failure("Cannot read the cover: " + result.message);
            }
            if (picture.empty()) {
                return IoResult::failure("The cover is empty.");
            }
        }
        const char* error = nullptr;
        const buffer_t packed = pack_png(
            {wasm.data(), wasm.size()}, {picture.empty() ? nullptr : picture.data(), picture.size()},
            &error
        );
        const std::unique_ptr<std::uint8_t, Free> owner(packed.data);
        if (!owner) {
            return IoResult::failure(error);
        }
        // Whatever went wrong, a file that no console accepts must not be left behind.
        if (const fes_status_t status = fes_cart_inspect(packed.data, packed.size, &info);
            status != FES_OK) {
            return IoResult::failure(
                std::string("The result is not a valid cartridge: ") + fes_status_string(status)
            );
        }
        IoResult result =
            write_user_file(output, std::span(packed.data, packed.size), {input, cover});
        if (result.ok()) {
            out_info = info;
        }
        return result;
    } catch (const std::exception& error) {
        return IoResult::failure(error.what());
    }
}

} // namespace fes::host
