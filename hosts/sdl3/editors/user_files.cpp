#include "user_files.hpp"

#include "file_io.hpp"

#include <fes-pack/output.h>

#include <cstdio>
#include <exception>
#include <vector>

namespace fes::host {

IoResult write_user_file(
    const std::string& path,
    std::span<const std::uint8_t> data,
    std::initializer_list<std::string> inputs
) {
    try {
        std::vector<const char*> names;
        for (const std::string& input : inputs) {
            if (!input.empty()) {
                names.push_back(input.c_str());
            }
        }
        output_t output;
        if (!output_open(&output, path.c_str(), names.data(), names.size())) {
            return IoResult::failure(output.error);
        }
        // output_close() finds out about errors.
        (void)std::fwrite(data.data(), 1U, data.size(), output.file);
        return output_close(&output, true) ? IoResult::success() : IoResult::failure(output.error);
    } catch (const std::exception& error) {
        return IoResult::failure(error.what());
    }
}

IoResult read_user_file(const std::string& path, std::size_t max_bytes, Bytes& out) {
    try {
        return read_file(path_from_utf8(path), max_bytes, out);
    } catch (const std::exception& error) {
        return IoResult::failure(error.what());
    }
}

} // namespace fes::host
