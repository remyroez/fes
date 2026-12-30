#include "file_dialogs.hpp"

#include <SDL3/SDL_dialog.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_log.h>

#include <mutex>
#include <utility>

namespace fes::host {

// Takes the answers, which may arrive on another thread, and even after the program has moved on: each
// open dialog shares the ownership.
struct SdlFileDialogs::Inbox {
    struct Answer {
        std::function<void(std::string)> done;
        std::string path;
    };
    std::mutex mutex;
    std::vector<Answer> answers;
    int open_dialogs = 0;
};

// Everything that SDL reads until the dialog is closed.
struct SdlFileDialogs::Pending {
    FileRequest request;
    std::vector<SDL_DialogFileFilter> filters;
    std::shared_ptr<Inbox> inbox;

    static void SDLCALL finish(void* user_data, const char* const* files, int /*filter*/) {
        const std::unique_ptr<Pending> pending(static_cast<Pending*>(user_data));
        if (files == nullptr) {
            SDL_Log("Cannot show the file dialog: %s", SDL_GetError());
        }
        // The dialog is gone, whatever the answer. Both change together, so that is_open() has no gap.
        const std::scoped_lock lock(pending->inbox->mutex);
        --pending->inbox->open_dialogs;
        if (files != nullptr && *files != nullptr) {
            pending->inbox->answers.push_back({std::move(pending->request.done), *files});
        }
    }
};

SdlFileDialogs::SdlFileDialogs(SDL_Window* window)
    : window_(window), inbox_(std::make_shared<Inbox>()) {}

SdlFileDialogs::~SdlFileDialogs() = default;

void SdlFileDialogs::show(FileRequest request) {
    ++shown_;
    auto pending = std::make_unique<Pending>();
    pending->request = std::move(request);
    pending->inbox = inbox_;
    for (const FileFilter& filter : pending->request.filters) {
        pending->filters.push_back({filter.name.c_str(), filter.pattern.c_str()});
    }
    {
        const std::scoped_lock lock(inbox_->mutex);
        ++inbox_->open_dialogs;
    }
    Pending* data = pending.release(); // finish() takes it back, always.
    const std::string& path = data->request.default_path;
    const char* default_path = path.empty() ? nullptr : path.c_str();
    const int filter_count = static_cast<int>(data->filters.size());
    if (data->request.save) {
        SDL_ShowSaveFileDialog(
            Pending::finish, data, window_, data->filters.data(), filter_count, default_path
        );
    } else {
        SDL_ShowOpenFileDialog(
            Pending::finish, data, window_, data->filters.data(), filter_count, default_path, false
        );
    }
}

void SdlFileDialogs::poll() {
    std::vector<Inbox::Answer> answers;
    {
        const std::scoped_lock lock(inbox_->mutex);
        answers.swap(inbox_->answers);
    }
    for (Inbox::Answer& answer : answers) {
        answer.done(std::move(answer.path));
    }
}

bool SdlFileDialogs::is_open() const {
    const std::scoped_lock lock(inbox_->mutex);
    return inbox_->open_dialogs > 0 || !inbox_->answers.empty();
}

} // namespace fes::host
