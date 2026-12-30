#include "debug_ui.hpp"

#include <imgui.h>

#include <algorithm>
#include <cinttypes>
#include <cstdarg>
#include <cstdio>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>

namespace fes::host {

namespace {

constexpr ImGuiTableFlags kTableFlags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                        ImGuiTableFlags_SizingFixedFit |
                                        ImGuiTableFlags_NoHostExtendX;
constexpr int kPcmFrames = 1470; // Two console frames.

void text(std::string_view value) {
    ImGui::TextUnformatted(value.data(), value.data() + value.size());
}

void cell_format(const char* format, ...) IM_FMTARGS(1);
void cell_format(const char* format, ...) {
    ImGui::TableNextColumn();
    va_list args;
    va_start(args, format);
    ImGui::TextV(format, args);
    va_end(args);
}

void cell(const char* value) {
    ImGui::TableNextColumn();
    ImGui::TextUnformatted(value);
}

const char* yes_no(bool value) {
    return value ? "yes" : "no";
}

void header(std::initializer_list<const char*> names) {
    for (const char* name : names) {
        ImGui::TableSetupColumn(name);
    }
    ImGui::TableHeadersRow();
}

ImVec4 master_color(std::uint8_t index) {
    const std::uint32_t rgb = fes_palette_rgb888[index % FES_PALETTE_SIZE];
    const auto channel = [rgb](unsigned shift) {
        return static_cast<float>((rgb >> shift) & 0xFFU) / 255.0F;
    };
    return {channel(16U), channel(8U), channel(0U), 1.0F};
}

void color_swatch(const char* id, std::uint8_t index, float size) {
    ImGui::ColorButton(
        id, master_color(index), ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop,
        ImVec2(size, size)
    );
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(
            "$%02X  #%06" PRIX32, index, fes_palette_rgb888[index % FES_PALETTE_SIZE]
        );
    }
}

// Shows a texture with exact pixels.
void pixel_image(const RgbaTexture& texture, ImVec2 size) {
    if (!texture.valid()) {
        ImGui::Dummy(size);
        return;
    }
    const ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
    ImDrawList* draw_list = ImGui::GetWindowDrawList();
    draw_list->AddCallback(platform.DrawCallback_SetSamplerNearest);
    ImGui::Image(texture.ref(), size);
    draw_list->AddCallback(platform.DrawCallback_SetSamplerLinear);
}

// The position of the mouse on the last item, in units of 1/columns and 1/rows of its size.
struct GridPosition {
    int column;
    int row;
};
GridPosition hovered_grid(int columns, int rows) {
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 size = ImGui::GetItemRectSize();
    const ImVec2 mouse = ImGui::GetMousePos();
    const auto position = [](float offset, float length, int count) {
        return std::clamp(static_cast<int>(offset / length * static_cast<float>(count)), 0, count - 1);
    };
    return {position(mouse.x - min.x, size.x, columns), position(mouse.y - min.y, size.y, rows)};
}

const char* mirroring_name(std::uint8_t mirroring) {
    switch (mirroring) {
    case FES_MIRROR_HORIZONTAL:
        return "horizontal";
    case FES_MIRROR_VERTICAL:
        return "vertical";
    default:
        return "single";
    }
}

const char* owner_name(fes_apu_owner_t owner) {
    switch (owner) {
    case FES_APU_OWNER_DIRECT:
        return "Direct";
    case FES_APU_OWNER_SFX:
        return "SFX";
    case FES_APU_OWNER_BGM:
        return "BGM";
    default:
        return "-";
    }
}

// The pitch of a channel in Hz. For noise and DMC, the rate of the shift register or sample bits.
double channel_frequency(std::size_t channel, std::uint32_t period) {
    constexpr double kClock = FES_AUDIO_CLOCK_HZ;
    switch (channel) {
    case FES_APU_PULSE1:
    case FES_APU_PULSE2:
        return kClock / (16.0 * (period + 1U));
    case FES_APU_TRIANGLE:
        return kClock / (32.0 * (period + 1U));
    default:
        return period == 0U ? 0.0 : kClock / period;
    }
}

std::string channel_details(std::size_t channel, const fes_debug_channel_t& state) {
    static constexpr std::array<const char*, 4> kDuties = {"12.5%", "25%", "50%", "75%"};
    std::array<char, 128> buffer{};
    const unsigned volume = state.vol_env & 0x0FU;
    const char* envelope = (state.vol_env & 0x10U) != 0U ? "volume" : "decay";
    switch (channel) {
    case FES_APU_PULSE1:
    case FES_APU_PULSE2:
        (void)std::snprintf(
            buffer.data(), buffer.size(), "duty %s, %s %u, sweep $%02X",
            kDuties[state.duty % kDuties.size()], envelope, volume, unsigned{state.sweep}
        );
        break;
    case FES_APU_TRIANGLE:
        (void)std::snprintf(
            buffer.data(), buffer.size(), "linear $%03X", unsigned{state.linear}
        );
        break;
    case FES_APU_NOISE:
        (void)std::snprintf(
            buffer.data(), buffer.size(), "%s mode, %s %u", state.duty != 0U ? "short" : "long",
            envelope, volume
        );
        break;
    default:
        (void)std::snprintf(
            buffer.data(), buffer.size(), "offset %u, %u bytes%s%s", unsigned{state.dmc_offset},
            unsigned{state.dmc_length}, (state.dmc_flags & 1U) != 0U ? ", loop" : "",
            (state.dmc_flags & 2U) != 0U ? ", irq" : ""
        );
        break;
    }
    return buffer.data();
}

std::string hex(std::span<const std::uint8_t> bytes) {
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string result;
    for (const std::uint8_t byte : bytes) {
        result += kDigits[byte >> 4U];
        result += kDigits[byte & 0x0FU];
    }
    return result;
}

void property(const char* name, std::string_view value) {
    cell(name);
    ImGui::TableNextColumn();
    text(value.empty() ? "-" : value);
}

void property_format(const char* name, const char* format, ...) IM_FMTARGS(2);
void property_format(const char* name, const char* format, ...) {
    cell(name);
    ImGui::TableNextColumn();
    va_list args;
    va_start(args, format);
    ImGui::TextV(format, args);
    va_end(args);
}

void draw_system(const Session& session) {
    const fes_console_t* console = session.console();
    fes_debug_system_t system{};
    (void)fes_debug_get_system(console, &system);
    ImGui::SeparatorText("Machine");
    if (ImGui::BeginTable("machine", 2, kTableFlags)) {
        property_format("Frames", "%" PRIu64, system.frame_count);
        property("Status", system.faulted ? "crashed" : "ok");
        property_format(
            "Linear memory", "%" PRIu32 " / %" PRIu32 " pages (%" PRIu32 " KiB)",
            system.memory_pages, system.memory_max_pages, system.memory_pages * 64U
        );
        property_format("Globals", "%" PRIu32 " bytes", system.globals_bytes);
        property_format("Save state", "%zu bytes", system.state_size);
        property_format("Save data (SRAM)", "%zu bytes", system.save_size);
        property("Save data unsaved", yes_no(fes_save_is_dirty(console)));
        property("Developer mode", yes_no(fes_is_dev_mode(console)));
        if (system.frame_instruction_budget == 0U) {
            property("Frame budget", "unlimited");
        } else {
            property_format(
                "Frame budget", "%" PRIu64 " instructions", system.frame_instruction_budget
            );
        }
        property_format("Random state", "%016" PRIx64, system.prng_state);
        property_format("Input 1P / 2P", "$%02X / $%02X", system.held[0], system.held[1]);
        ImGui::EndTable();
    }

    ImGui::SeparatorText("Cartridge");
    const fes_cart_info_t* cart = session.cartridge();
    if (cart == nullptr) {
        ImGui::TextDisabled("No cartridge");
        return;
    }
    if (ImGui::BeginTable("cartridge", 2, kTableFlags)) {
        property("ID", cart->id);
        property("Title", cart->title);
        property("Author", cart->author);
        property("Version", cart->version);
        property("Format", cart->format == FES_CART_FORMAT_PNG ? ".fes.png" : ".wasm / .fes");
        property_format("Size", "%zu bytes", cart->wasm_size);
        property("Save key", cart->key);
        // In two lines, because it is by far the longest value.
        const std::string sha256 = hex(cart->sha256);
        property("SHA-256", sha256.substr(0U, 32U) + "\n" + sha256.substr(32U));
        ImGui::EndTable();
    }
}

} // namespace

DebugUi::DebugUi(SDL_Renderer* renderer)
    : pattern_textures_{{
          RgbaTexture(renderer, kPatternTableSize, kPatternTableSize),
          RgbaTexture(renderer, kPatternTableSize, kPatternTableSize),
      }},
      nametable_textures_{{
          RgbaTexture(renderer, FES_SCREEN_WIDTH, FES_SCREEN_HEIGHT),
          RgbaTexture(renderer, FES_SCREEN_WIDTH, FES_SCREEN_HEIGHT),
      }},
      pcm_(std::size_t{kPcmFrames} * FES_AUDIO_OUTPUT_CHANNELS),
      wave_(kPcmFrames) {}

void DebugUi::draw(const Session& session, Settings& settings) {
    const float unit = ImGui::GetFontSize();
    const auto window = [unit](const char* title, bool& show, ImVec2 size, auto&& contents) {
        if (!show) {
            return;
        }
        ImGui::SetNextWindowSize(ImVec2(size.x * unit, size.y * unit), ImGuiCond_FirstUseEver);
        if (ImGui::Begin(title, &show)) {
            contents();
        }
        ImGui::End();
    };
    const fes_console_t* console = session.console();
    window(kPpuWindow, settings.show_ppu, {44.0F, 40.0F}, [&] { draw_ppu(console); });
    window(kApuWindow, settings.show_apu, {44.0F, 24.0F}, [&] { draw_apu(console); });
    window(kSystemWindow, settings.show_system, {36.0F, 34.0F}, [&] { draw_system(session); });
    window(kLogWindow, settings.show_log, {50.0F, 16.0F}, [&] { draw_log(console); });
}

void DebugUi::reset_textures() {
    for (RgbaTexture& texture : pattern_textures_) {
        texture.reset();
    }
    for (RgbaTexture& texture : nametable_textures_) {
        texture.reset();
    }
}

/* ---- PPU ---- */

void DebugUi::draw_ppu(const fes_console_t* console) {
    if (!fes_debug_get_video(console, &video_) || !ImGui::BeginTabBar("ppu")) {
        return;
    }
    if (ImGui::BeginTabItem("Patterns")) {
        draw_patterns(console);
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Nametables")) {
        draw_nametables(console);
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Palettes")) {
        draw_palettes();
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Sprites")) {
        draw_sprites();
        ImGui::EndTabItem();
    }
    if (ImGui::BeginTabItem("Registers")) {
        draw_registers();
        ImGui::EndTabItem();
    }
    ImGui::EndTabBar();
}

void DebugUi::draw_patterns(const fes_console_t* console) {
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0F);
    ImGui::Combo("Palette", &pattern_palette_, "BG 0\0BG 1\0BG 2\0BG 3\0OBJ 0\0OBJ 1\0OBJ 2\0OBJ 3\0");
    const bool sprites = pattern_palette_ >= 4;
    const SubPalette palette =
        effective_palette(video_, sprites, static_cast<std::size_t>(pattern_palette_ % 4));

    const float scale = ImGui::GetStyle().FontScaleDpi;
    const float size = 2.0F * scale * static_cast<float>(kPatternTableSize);
    rgba_.resize(kPatternRgbaBytes);
    for (std::uint32_t table = 0; table < FES_PATTERN_TABLE_COUNT; ++table) {
        (void)fes_debug_get_pattern_table(console, table, pattern_.data());
        draw_pattern_table(
            pattern_, palette, std::span<std::uint8_t, kPatternRgbaBytes>(rgba_)
        );
        pattern_textures_[table].update(rgba_);

        // Side by side if there is room.
        if (table > 0U && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + size <=
                              ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x) {
            ImGui::SameLine();
        }
        ImGui::BeginGroup();
        ImGui::Text(
            "Table %" PRIu32 "%s%s", table, video_.bg_table == table ? "  [BG]" : "",
            !video_.tall_sprites && video_.obj_table == table ? "  [OBJ]" : ""
        );
        pixel_image(pattern_textures_[table], ImVec2(size, size));
        if (ImGui::IsItemHovered()) {
            const GridPosition tile = hovered_grid(16, 16);
            const int index = tile.row * 16 + tile.column;
            const std::uint32_t slot = table * 4U + static_cast<std::uint32_t>(index) / 64U;
            ImGui::SetTooltip(
                "Tile $%02X\nCHR slot %" PRIu32 ", bank %" PRIu32, static_cast<unsigned>(index),
                slot, video_.chr_slots[slot]
            );
        }
        ImGui::EndGroup();
    }
}

void DebugUi::draw_nametables(const fes_console_t* console) {
    ImGui::Text(
        "Scroll %d, %d   Mirroring: %s", video_.scroll_x, video_.scroll_y,
        mirroring_name(video_.mirroring)
    );
    ImGui::Checkbox("Show the visible area", &show_scroll_);

    (void)fes_debug_get_pattern_table(console, video_.bg_table, pattern_.data());
    const std::vector<NametableRect> visible =
        visible_nametable_rects(video_.mirroring, video_.scroll_x, video_.scroll_y);
    const float scale = ImGui::GetStyle().FontScaleDpi;
    const ImVec2 size(
        scale * static_cast<float>(FES_SCREEN_WIDTH), scale * static_cast<float>(FES_SCREEN_HEIGHT)
    );
    rgba_.resize(kScreenRgbaBytes);
    for (std::size_t table = 0; table < nametable_textures_.size(); ++table) {
        draw_nametable(
            video_, table, pattern_, std::span<std::uint8_t, kScreenRgbaBytes>(rgba_)
        );
        nametable_textures_[table].update(rgba_);

        if (table > 0U && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + size.x <=
                              ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x) {
            ImGui::SameLine();
        }
        ImGui::BeginGroup();
        ImGui::Text("Nametable %zu", table);
        pixel_image(nametable_textures_[table], size);
        const ImVec2 origin = ImGui::GetItemRectMin();
        if (ImGui::IsItemHovered()) {
            const GridPosition at = hovered_grid(FES_NAMETABLE_COLS, FES_NAMETABLE_ROWS);
            const auto column = static_cast<std::size_t>(at.column);
            const auto row = static_cast<std::size_t>(at.row);
            ImGui::SetTooltip(
                "(%d, %d)\nTile $%02X, palette %u", at.column, at.row,
                video_.tiles[table][row * FES_NAMETABLE_COLS + column],
                video_.attributes[table][row / 2U * FES_ATTRIBUTE_COLS + column / 2U]
            );
        }
        for (const NametableRect& rect : visible) {
            if (show_scroll_ && rect.table == static_cast<int>(table)) {
                const auto point = [&](int x, int y) {
                    return ImVec2(
                        origin.x + scale * static_cast<float>(x),
                        origin.y + scale * static_cast<float>(y)
                    );
                };
                ImGui::GetWindowDrawList()->AddRect(
                    point(rect.x, rect.y), point(rect.x + rect.width, rect.y + rect.height),
                    IM_COL32(255, 64, 64, 255)
                );
            }
        }
        ImGui::EndGroup();
    }
}

void DebugUi::draw_palettes() {
    const float size = ImGui::GetFontSize() * 1.5F;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2.0F, 2.0F));
    for (const bool sprites : {false, true}) {
        ImGui::SeparatorText(sprites ? "OBJ palettes" : "BG palettes");
        for (std::size_t i = 0; i < FES_SUBPALETTE_COUNT; ++i) {
            const SubPalette palette = effective_palette(video_, sprites, i);
            ImGui::PushID(static_cast<int>(i + (sprites ? FES_SUBPALETTE_COUNT : 0U)));
            for (std::size_t color = 0; color < palette.size(); ++color) {
                ImGui::PushID(static_cast<int>(color));
                color_swatch("##color", palette[color], size);
                ImGui::PopID();
                ImGui::SameLine();
            }
            ImGui::Text(
                " %zu: $%02X $%02X $%02X $%02X", i, palette[0], palette[1], palette[2], palette[3]
            );
            ImGui::PopID();
        }
    }
    ImGui::SeparatorText("Master palette");
    for (int i = 0; i < static_cast<int>(FES_PALETTE_SIZE); ++i) {
        if (i % 16 != 0) {
            ImGui::SameLine();
        }
        ImGui::PushID(1000 + i);
        color_swatch("##master", static_cast<std::uint8_t>(i), size);
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
}

void DebugUi::draw_sprites() const {
    ImGui::Text(
        "%s sprites%s", video_.tall_sprites ? "8x16" : "8x8",
        video_.tall_sprites ? " (bit 0 of the tile selects the table)" : ""
    );
    if (!ImGui::BeginTable(
            "sprites", 6, kTableFlags | ImGuiTableFlags_ScrollY, ImGui::GetContentRegionAvail()
        )) {
        return;
    }
    ImGui::TableSetupScrollFreeze(0, 1);
    header({"#", "X", "Y", "Tile", "Palette", "Flags"});
    int index = 0;
    for (const fes_debug_sprite_t& sprite : video_.sprites) {
        const bool hidden = sprite.y == FES_SPRITE_HIDDEN_Y;
        ImGui::BeginDisabled(hidden);
        cell_format("%d", index++);
        cell_format("%u", unsigned{sprite.x});
        if (hidden) {
            cell("hidden");
        } else {
            cell_format("%u", unsigned{sprite.y});
        }
        cell_format("$%02X", unsigned{sprite.tile});
        cell_format("%u", unsigned{sprite.palette});
        cell_format(
            "%s%s%s", (sprite.flags & FES_SPRITE_BEHIND_BG) != 0U ? "behind " : "",
            (sprite.flags & FES_SPRITE_FLIP_H) != 0U ? "H " : "",
            (sprite.flags & FES_SPRITE_FLIP_V) != 0U ? "V" : ""
        );
        ImGui::EndDisabled();
    }
    ImGui::EndTable();
}

void DebugUi::draw_registers() const {
    ImGui::SeparatorText("Mask and status");
    if (ImGui::BeginTable("registers", 2, kTableFlags)) {
        const auto flag = [](const char* name, unsigned value, unsigned bit) {
            property(name, yes_no((value & bit) != 0U));
        };
        flag("Show background", video_.mask, FES_VIDEO_SHOW_BG);
        flag("Show sprites", video_.mask, FES_VIDEO_SHOW_SPRITES);
        flag("Clip background left", video_.mask, FES_VIDEO_CLIP_BG_LEFT);
        flag("Clip sprites left", video_.mask, FES_VIDEO_CLIP_SPRITES_LEFT);
        flag("Sprite 0 hit", video_.status, FES_VIDEO_STATUS_SPRITE0_HIT);
        flag("Sprite overflow", video_.status, FES_VIDEO_STATUS_SPRITE_OVERFLOW);
        property_format("Background table", "%u", unsigned{video_.bg_table});
        property_format("Sprite table", "%u", unsigned{video_.obj_table});
        property("Mirroring", mirroring_name(video_.mirroring));
        property_format("Scroll", "%u, %u", unsigned{video_.scroll_x}, unsigned{video_.scroll_y});
        property_format("Backdrop", "$%02X", unsigned{video_.backdrop});
        ImGui::EndTable();
    }
    ImGui::SeparatorText("CHR slots (1 KiB each)");
    ImGui::Text("%" PRIu32 " banks", video_.chr_bank_count);
    if (ImGui::BeginTable("chr", 3, kTableFlags)) {
        header({"Slot", "Table, tiles", "Bank"});
        for (unsigned slot = 0; slot < FES_CHR_SLOT_COUNT; ++slot) {
            const unsigned first = slot % 4U * FES_CHR_BANK_TILES;
            cell_format("%u", slot);
            cell_format("%u, $%02X-$%02X", slot / 4U, first, first + FES_CHR_BANK_TILES - 1U);
            cell_format("%" PRIu32, video_.chr_slots[slot]);
        }
        ImGui::EndTable();
    }
    ImGui::SeparatorText("Raster splits");
    if (ImGui::BeginTable("splits", 3, kTableFlags)) {
        header({"Slot", "Scanline", "Scroll"});
        int slot = 0;
        for (const fes_debug_split_t& split : video_.splits) {
            cell_format("%d", slot++);
            if (split.active) {
                cell_format("%u", unsigned{split.scanline});
                cell_format("%u, %u", unsigned{split.scroll_x}, unsigned{split.scroll_y});
            } else {
                cell("-");
                cell("-");
            }
        }
        ImGui::EndTable();
    }
}

/* ---- APU ---- */

void DebugUi::draw_apu(const fes_console_t* console) {
    static constexpr std::array<const char*, FES_APU_CHANNEL_COUNT> kNames = {
        "Pulse 1", "Pulse 2", "Triangle", "Noise", "DMC",
    };
    fes_debug_audio_t audio{};
    if (!fes_debug_get_audio(console, &audio)) {
        return;
    }
    // Unlike the other tables, this one fills the window, and wraps the settings if it is narrow.
    if (ImGui::BeginTable("channels", 6, kTableFlags & ~ImGuiTableFlags_NoHostExtendX)) {
        for (const char* name : {"Channel", "Owner", "On", "Period", "Frequency"}) {
            ImGui::TableSetupColumn(name);
        }
        ImGui::TableSetupColumn("Settings", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();
        for (std::size_t i = 0; i < kNames.size(); ++i) {
            const fes_debug_channel_t& channel = audio.channels[i];
            cell(kNames[i]);
            cell(owner_name(channel.owner));
            cell(yes_no(channel.enabled));
            if (channel.owner == FES_APU_OWNER_NONE) {
                for (int column = 0; column < 3; ++column) {
                    cell("-");
                }
                continue;
            }
            cell_format("%u", unsigned{channel.period});
            cell_format("%.1f Hz", channel_frequency(i, channel.period));
            ImGui::TableNextColumn();
            ImGui::PushTextWrapPos(0.0F);
            text(channel_details(i, channel));
            ImGui::PopTextWrapPos();
        }
        ImGui::EndTable();
    }
    ImGui::Text(
        "DMC: %s, DAC level %u", audio.dmc_active ? "playing" : "stopped",
        unsigned{audio.dmc_level}
    );
    if (audio.bgm_playing) {
        ImGui::Text(
            "BGM: song %" PRIu32 "%s", audio.bgm_song, audio.bgm_paused ? " (paused)" : ""
        );
    } else {
        ImGui::TextUnformatted("BGM: stopped");
    }
    ImGui::Text("SFX: %" PRIu32 " active", audio.sfx_active_count);
    ImGui::Text(
        "Banks: SFX %" PRIu32 " bytes, BGM %" PRIu32 " bytes", audio.sfx_bank_bytes,
        audio.bgm_bank_bytes
    );
    ImGui::SeparatorText("Output (33 ms)");
    draw_waveform(console);
}

void DebugUi::draw_waveform(const fes_console_t* console) {
    const std::size_t frames =
        fes_debug_get_pcm_history(console, pcm_.data(), static_cast<std::size_t>(kPcmFrames));
    std::ranges::fill(wave_, 0.0F);
    for (std::size_t i = 0; i < frames; ++i) {
        const int sum = pcm_[2U * i] + pcm_[2U * i + 1U];
        wave_[wave_.size() - frames + i] = static_cast<float>(sum) / 65536.0F;
    }
    const float height = std::max(ImGui::GetContentRegionAvail().y, ImGui::GetFontSize() * 8.0F);
    ImGui::PlotLines(
        "##wave", wave_.data(), kPcmFrames, 0, nullptr, -1.0F, 1.0F, ImVec2(-1.0F, height)
    );
}

/* ---- Log ---- */

void DebugUi::draw_log(const fes_console_t* console) {
    const std::size_t count = fes_debug_get_log_count(console);
    if (ImGui::Button("Clear") && count > 0U) {
        // The console keeps its log; this view just starts later.
        log_cleared_before_ = fes_debug_get_log(console, count - 1U)->sequence + 1U;
    }
    ImGui::SameLine();
    ImGui::Checkbox("Follow", &log_follow_);
    ImGui::Separator();
    if (ImGui::BeginChild("messages", ImVec2(0.0F, 0.0F), 0, ImGuiWindowFlags_HorizontalScrollbar)) {
        for (std::size_t i = 0; i < count; ++i) {
            const fes_debug_log_entry_t* entry = fes_debug_get_log(console, i);
            if (entry == nullptr || entry->sequence < log_cleared_before_) {
                continue;
            }
            ImGui::TextDisabled("%6" PRIu64, entry->frame);
            ImGui::SameLine();
            if (entry->from_console) {
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0F, 0.6F, 0.4F, 1.0F));
            }
            text({entry->text, entry->length});
            if (entry->from_console) {
                ImGui::PopStyleColor();
            }
        }
        // Scrolling up suspends following until the end is visible again.
        if (log_follow_ && ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
            ImGui::SetScrollHereY(1.0F);
        }
    }
    ImGui::EndChild();
}

} // namespace fes::host
