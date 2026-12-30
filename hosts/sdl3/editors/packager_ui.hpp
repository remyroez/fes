#pragma once

#include "editor_ui.hpp"
#include "shell_extension.hpp"

#include <optional>
#include <string>

namespace fes::host {

inline constexpr const char* kPackagerWindow = "Package .fes.png";

// Asks for the files of package_cartridge(), and shows what comes out.
class PackagerUi {
public:
    void draw(EditorContext& context, ShellRequests& requests, bool* open);

    void set_input(const std::string& path);
    void set_cover(const std::string& path) { cover_ = path; }
    void set_output(const std::string& path);
    [[nodiscard]] const std::string& output() const { return output_; }
    void package();
    [[nodiscard]] const StatusLine& status() const { return status_; }

private:
    void draw_metadata() const;

    std::string input_;
    std::string cover_;
    std::string inspected_; // What `info_` and `input_status_` are about.
    std::string output_;
    bool output_is_automatic_ = true; // It follows the input until the user changes it.
    std::optional<fes_cart_info_t> info_; // Of the input, or of the output once that exists.
    StatusLine input_status_;
    StatusLine status_;
    std::string packaged_; // The last file that was written.
};

} // namespace fes::host
