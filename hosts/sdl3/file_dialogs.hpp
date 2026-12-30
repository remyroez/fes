#pragma once

// The native dialogs to choose a file.

#include <SDL3/SDL_video.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace fes::host {

struct FileFilter {
    std::string name;    // "Palettes (.fespal)"
    std::string pattern; // Extensions without periods, separated by semicolons; or "*".
};

struct FileRequest {
    bool save = false;
    std::vector<FileFilter> filters;
    std::string default_path; // May be empty, or only a name.
    // Called on the main thread, outside of ImGui frames, unless the user cancels.
    std::function<void(std::string path)> done;
};

class FileDialogs {
public:
    FileDialogs() = default;
    FileDialogs(const FileDialogs&) = delete;
    FileDialogs& operator=(const FileDialogs&) = delete;
    virtual ~FileDialogs() = default;

    // Returns at once.
    virtual void show(FileRequest request) = 0;
};

class SdlFileDialogs final : public FileDialogs {
public:
    explicit SdlFileDialogs(SDL_Window* window);
    ~SdlFileDialogs() override;

    void show(FileRequest request) override;
    // Delivers the answers that have arrived.
    void poll();
    // From show() until the user has cancelled, the dialog has failed, or poll() has delivered the
    // choice.
    [[nodiscard]] bool is_open() const;
    // How often show() was called.
    [[nodiscard]] std::uint64_t shown() const { return shown_; }

private:
    struct Inbox;
    struct Pending;

    SDL_Window* window_;
    std::shared_ptr<Inbox> inbox_;
    std::uint64_t shown_ = 0; // Only the main thread uses it.
};

} // namespace fes::host
