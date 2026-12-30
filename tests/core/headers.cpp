// The public headers must compile as C++20 on their own and link with C linkage.
#include <fes/assets.h>
#include <fes/console.h>
#include <fes/debug.h>
#include <fes/fes.h>
#include <fes/preview.h>
#include <fes/state.h>
#include <fes/types.h>

#include <cstdio>
#include <memory>

int main() {
    fes_console_t* raw = nullptr;
    if (fes_create(nullptr, &raw) != FES_OK) {
        return 1;
    }
    const std::unique_ptr<fes_console_t, decltype(&fes_destroy)> console{raw, &fes_destroy};
    fes_debug_system_t system{};
    const bool ok = fes_step_frame(console.get()) == FES_ERR_NO_CARTRIDGE &&
                    fes_debug_get_system(console.get(), &system) && system.memory_pages == 0U &&
                    fes_state_size(console.get()) == 0U && fes_palette_rgb888[0x0F] == 0U;
    std::puts(ok ? "ok" : "failed");
    return ok ? 0 : 1;
}
