#pragma once

// The native dialogs to choose a file.

#include <SDL3/SDL_video.h>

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

private:
    struct Inbox;
    struct Pending;

    SDL_Window* window_;
    std::shared_ptr<Inbox> inbox_;
};

} // namespace fes::host
