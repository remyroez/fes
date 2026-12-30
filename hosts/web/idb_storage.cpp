#include "idb_storage.hpp"

#include "page.h"

#include <cstddef>

namespace fes::host {

namespace {

std::string save_name(std::string_view cart_key) {
    return "save/" + std::string(cart_key);
}

std::string state_name(std::string_view cart_key, int slot) {
    return "state/" + std::to_string(slot) + "/" + std::string(cart_key);
}

std::string config_name(std::string_view name) {
    return "config/" + std::string(name);
}

IoResult load(const std::string& name, Bytes& out) {
    out.clear();
    const int size = fes_store_size(name.c_str());
    if (size < 0) {
        return IoResult::missing();
    }
    out.resize(static_cast<std::size_t>(size));
    fes_store_read(name.c_str(), out.data(), out.size());
    return IoResult::success();
}

IoResult store(const std::string& name, std::span<const std::uint8_t> data) {
    return fes_store_write(name.c_str(), data.data(), data.size())
               ? IoResult::success()
               : IoResult::failure("the browser is out of memory");
}

} // namespace

IoResult IdbStorage::load_save(std::string_view cart_key, Bytes& out) {
    return load(save_name(cart_key), out);
}

IoResult IdbStorage::store_save(std::string_view cart_key, std::span<const std::uint8_t> data) {
    return store(save_name(cart_key), data);
}

IoResult IdbStorage::load_state(std::string_view cart_key, int slot, Bytes& out) {
    return load(state_name(cart_key, slot), out);
}

IoResult IdbStorage::store_state(
    std::string_view cart_key,
    int slot,
    std::span<const std::uint8_t> data
) {
    return store(state_name(cart_key, slot), data);
}

std::optional<std::int64_t> IdbStorage::state_time(std::string_view cart_key, int slot) {
    const double milliseconds = fes_store_time(state_name(cart_key, slot).c_str());
    if (milliseconds < 0.0) {
        return std::nullopt;
    }
    return static_cast<std::int64_t>(milliseconds) * 1'000'000;
}

IoResult IdbStorage::load_config(std::string_view name, Bytes& out) {
    return load(config_name(name), out);
}

IoResult IdbStorage::store_config(std::string_view name, std::span<const std::uint8_t> data) {
    return store(config_name(name), data);
}

} // namespace fes::host
