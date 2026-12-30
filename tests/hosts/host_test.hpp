#pragma once

#include "host_carts.h"

#include "file_io.hpp"
#include "storage.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <new>
#include <random>
#include <span>
#include <string>
#include <string_view>

namespace fes::host::test {

// An empty directory that is deleted at the end.
class TemporaryDirectory {
public:
    TemporaryDirectory() {
        std::random_device random;
        path_ = std::filesystem::temp_directory_path() /
                ("fes-test-" + std::to_string(random()) + "-" + std::to_string(random()));
        REQUIRE(std::filesystem::create_directory(path_));
    }
    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;
    ~TemporaryDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    [[nodiscard]] const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

// Writes a cartridge, frees it, and returns its path as UTF-8.
inline std::string write_cart(const std::filesystem::path& path, bytes_t cart) {
    REQUIRE(write_file_atomic(path, std::span(cart.data, cart.size)).ok());
    bytes_free(&cart);
    return path_to_utf8(path);
}

// Keeps everything in memory, and fails on request.
class MemoryStorage final : public Storage {
public:
    std::map<std::string, Bytes, std::less<>> saves;
    std::map<std::pair<std::string, int>, Bytes> states;
    std::map<std::string, Bytes, std::less<>> configs;
    bool fail_loads = false;
    bool fail_stores = false;
    bool out_of_memory = false; // Every function throws.
    int save_stores = 0;
    int config_attempts = 0;

    IoResult load_save(std::string_view cart_key, Bytes& out) override {
        return load(saves, cart_key, out);
    }
    IoResult store_save(std::string_view cart_key, std::span<const std::uint8_t> data) override {
        IoResult result = store(saves, std::string(cart_key), data);
        save_stores += result.ok() ? 1 : 0;
        return result;
    }
    IoResult load_state(std::string_view cart_key, int slot, Bytes& out) override {
        return load(states, std::pair(std::string(cart_key), slot), out);
    }
    IoResult store_state(
        std::string_view cart_key,
        int slot,
        std::span<const std::uint8_t> data
    ) override {
        return store(states, std::pair(std::string(cart_key), slot), data);
    }
    std::optional<std::int64_t> state_time(std::string_view cart_key, int slot) override {
        return states.contains({std::string(cart_key), slot}) ? std::optional<std::int64_t>(1)
                                                              : std::nullopt;
    }
    IoResult load_config(std::string_view name, Bytes& out) override {
        return load(configs, name, out);
    }
    IoResult store_config(std::string_view name, std::span<const std::uint8_t> data) override {
        ++config_attempts;
        return store(configs, std::string(name), data);
    }

private:
    template <typename Map, typename Key>
    IoResult load(const Map& map, const Key& key, Bytes& out) const {
        if (out_of_memory) {
            throw std::bad_alloc();
        }
        if (fail_loads) {
            return IoResult::failure("load failed");
        }
        const auto found = map.find(key);
        if (found == map.end()) {
            return IoResult::missing();
        }
        out = found->second;
        return IoResult::success();
    }
    template <typename Map, typename Key>
    IoResult store(Map& map, const Key& key, std::span<const std::uint8_t> data) const {
        if (out_of_memory) {
            throw std::bad_alloc();
        }
        if (fail_stores) {
            return IoResult::failure("store failed");
        }
        map[key] = Bytes(data.begin(), data.end());
        return IoResult::success();
    }
};

} // namespace fes::host::test
