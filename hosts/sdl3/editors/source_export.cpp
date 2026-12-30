#include "source_export.hpp"

#include <fes-pack/embed.h>

#include <cstdlib>
#include <exception>
#include <memory>

namespace fes::host {

IoResult to_source(
    std::span<const std::uint8_t> data,
    language_t language,
    const std::string& name,
    Bytes& out
) {
    try {
        struct Free {
            void operator()(std::uint8_t* memory) const { std::free(memory); }
        };
        // embed_source() does not write to its input.
        const buffer_t input = {const_cast<std::uint8_t*>(data.data()), data.size()};
        const char* problem = nullptr;
        const buffer_t source = embed_source(language, name.c_str(), input, &problem);
        const std::unique_ptr<std::uint8_t, Free> owner(source.data);
        if (!owner) {
            return IoResult::failure("the name \"" + name + "\" " + problem);
        }
        out = Bytes(source.data, source.data + source.size);
        return IoResult::success();
    } catch (const std::exception& error) {
        return IoResult::failure(error.what());
    }
}

} // namespace fes::host
