#include "config_file.hpp"

#include <SDL3/SDL_log.h>

#include <exception>
#include <span>
#include <utility>

namespace fes::host {

namespace {
constexpr std::uint64_t kRetryNs = 30'000'000'000;
} // namespace

std::string ConfigFile::load() noexcept {
    try {
        Bytes bytes;
        const IoResult read = storage_.load_config(name_, bytes);
        if (read.status == IoResult::Status::failed) {
            SDL_Log("Using defaults instead of %s: %s", name_, read.message.c_str());
        }
        stored_.assign(bytes.begin(), bytes.end());
        return stored_;
    } catch (const std::exception& error) {
        SDL_Log("Using defaults instead of %s: %s", name_, error.what());
        return {};
    }
}

void ConfigFile::store(std::string_view text, std::uint64_t now_ns) noexcept {
    if (text == stored_ || (failing_ && now_ns < retry_ns_)) {
        return;
    }
    failing_ = !try_store(text);
    retry_ns_ = now_ns + kRetryNs;
}

void ConfigFile::store_now(std::string_view text) noexcept {
    if (text != stored_) {
        failing_ = !try_store(text);
    }
}

bool ConfigFile::try_store(std::string_view text) noexcept {
    try {
        std::string copy(text);
        const auto* data = reinterpret_cast<const std::uint8_t*>(copy.data());
        const IoResult written = storage_.store_config(name_, std::span(data, copy.size()));
        if (written.ok()) {
            stored_ = std::move(copy);
            return true;
        }
        if (!failing_) {
            SDL_Log("Cannot store %s: %s", name_, written.message.c_str());
        }
    } catch (const std::exception& error) {
        if (!failing_) {
            SDL_Log("Cannot store %s: %s", name_, error.what());
        }
    }
    return false;
}

} // namespace fes::host
