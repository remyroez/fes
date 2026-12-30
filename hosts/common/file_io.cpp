#include "file_io.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <exception>
#include <fstream>
#include <memory>
#include <system_error>
#include <utility>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace fes::host {

namespace fs = std::filesystem;

namespace {

struct FileCloser {
    void operator()(std::FILE* file) const { (void)std::fclose(file); }
};
using File = std::unique_ptr<std::FILE, FileCloser>;

// Fails if the file exists already.
File create_file(const fs::path& path) {
#ifdef _WIN32
    return File(::_wfopen(path.c_str(), L"wbx"));
#else
    return File(std::fopen(path.c_str(), "wbx"));
#endif
}

bool sync_file(std::FILE* file) {
#ifdef _WIN32
    return ::_commit(::_fileno(file)) == 0;
#else
    // Some file systems cannot sync, which is no reason to refuse to save.
    return ::fsync(::fileno(file)) == 0 || errno == EINVAL || errno == ENOTSUP;
#endif
}

IoResult errno_failure(const char* action, const fs::path& path) {
    const std::string reason = std::generic_category().message(errno);
    return IoResult::failure(std::string(action) + " " + path_to_utf8(path) + ": " + reason);
}

IoResult code_failure(const char* action, const fs::path& path, const std::error_code& error) {
    return IoResult::failure(
        std::string(action) + " " + path_to_utf8(path) + ": " + error.message()
    );
}

// Does not need to be secret, only unlikely to exist: create_file() never opens an existing file.
std::string temporary_suffix() {
    static std::atomic<std::uint32_t> counter{0};
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    std::array<char, 48> text{};
    (void)std::snprintf(
        text.data(), text.size(), ".%016llx-%08x.tmp", static_cast<unsigned long long>(now),
        static_cast<unsigned>(counter.fetch_add(1U))
    );
    return text.data();
}

// Turns exceptions, such as std::bad_alloc, into failures.
template <typename Operation>
IoResult guarded(const fs::path& path, Operation operation) {
    try {
        return operation();
    } catch (const std::exception& error) {
        return IoResult::failure(
            "cannot access " + path_to_utf8(path) + ": " + std::string(error.what())
        );
    }
}

IoResult write_and_close(File file, const fs::path& path, std::span<const std::uint8_t> data) {
    if (std::fwrite(data.data(), 1U, data.size(), file.get()) != data.size() ||
        std::fflush(file.get()) != 0 || !sync_file(file.get())) {
        return errno_failure("cannot write", path);
    }
    if (std::fclose(file.release()) != 0) {
        return errno_failure("cannot write", path);
    }
    return IoResult::success();
}

IoResult read_regular_file(
    const fs::path& path,
    std::uintmax_t max_bytes,
    bool only_start,
    Bytes& out
) {
    std::error_code error;
    const fs::file_status status = fs::status(path, error);
    if (status.type() == fs::file_type::not_found) {
        return IoResult::missing();
    }
    if (error) {
        return code_failure("cannot read", path, error);
    }
    if (!fs::is_regular_file(status)) {
        return IoResult::failure("not a regular file: " + path_to_utf8(path));
    }
    std::uintmax_t size = fs::file_size(path, error);
    if (error) {
        return code_failure("cannot read", path, error);
    }
    if (only_start) {
        size = std::min(size, max_bytes);
    }
    if (size > max_bytes || size > out.max_size()) {
        return IoResult::failure("file is too large: " + path_to_utf8(path));
    }
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return IoResult::failure("cannot open " + path_to_utf8(path));
    }
    Bytes data(static_cast<std::size_t>(size));
    if (size > 0U &&
        !file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(size))) {
        return IoResult::failure("cannot read " + path_to_utf8(path));
    }
    out = std::move(data);
    return IoResult::success();
}

IoResult replace_file(const fs::path& path, std::span<const std::uint8_t> data) {
    std::error_code error;
    if (path.has_parent_path()) {
        fs::create_directories(path.parent_path(), error);
        if (error) {
            return code_failure("cannot create", path.parent_path(), error);
        }
    }
    fs::path temporary = path;
    temporary += temporary_suffix();
    File file = create_file(temporary);
    if (!file) {
        return errno_failure("cannot create", temporary);
    }
    IoResult result = guarded(path, [&] {
        IoResult written = write_and_close(std::move(file), temporary, data);
        if (written.ok()) {
            fs::rename(temporary, path, error);
            if (error) {
                return code_failure("cannot replace", path, error);
            }
        }
        return written;
    });
    if (!result.ok()) {
        fs::remove(temporary, error);
    }
    return result;
}

} // namespace

fs::path path_from_utf8(std::string_view text) {
    return fs::path(std::u8string(text.begin(), text.end()));
}

std::string path_to_utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

IoResult read_file(const fs::path& path, std::uintmax_t max_bytes, Bytes& out) {
    out.clear();
    return guarded(path, [&] { return read_regular_file(path, max_bytes, false, out); });
}

IoResult read_file_start(const fs::path& path, std::size_t count, Bytes& out) {
    out.clear();
    return guarded(path, [&] { return read_regular_file(path, count, true, out); });
}

IoResult write_file_atomic(const fs::path& path, std::span<const std::uint8_t> data) {
    return guarded(path, [&] { return replace_file(path, data); });
}

} // namespace fes::host
