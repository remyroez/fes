#include "sound_ui.hpp"

#include "user_files.hpp"

#include <algorithm>
#include <cstdio>

namespace fes::host {

namespace {

constexpr float kValueWidth = 7.0F; // In font sizes.

bool drag_byte(const char* label, std::uint8_t& value, int min, int max) {
    int edited = value;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * kValueWidth);
    if (!ImGui::SliderInt(label, &edited, min, max, "%d", ImGuiSliderFlags_AlwaysClamp)) {
        return false;
    }
    return std::exchange(value, static_cast<std::uint8_t>(edited)) != edited;
}

bool flag(const char* label, std::uint8_t& value, unsigned bit) {
    bool set = (value & bit) != 0U;
    if (!ImGui::Checkbox(label, &set)) {
        return false;
    }
    value = static_cast<std::uint8_t>(set ? value | bit : value & ~bit);
    return true;
}

bool field(const char* label, std::uint8_t& value, unsigned shift, unsigned max) {
    auto part = static_cast<std::uint8_t>((value >> shift) & max);
    if (!drag_byte(label, part, 0, static_cast<int>(max))) {
        return false;
    }
    value = static_cast<std::uint8_t>((value & ~(max << shift)) | (unsigned{part} << shift));
    return true;
}

bool can_use(std::size_t channel, std::uint8_t op) {
    switch (op) {
    case FES_SOUND_OP_PERIOD:
    case FES_SOUND_OP_VOLUME:
        return channel != FES_APU_DMC;
    case FES_SOUND_OP_DUTY:
        return channel != FES_APU_DMC && channel != FES_APU_TRIANGLE;
    case FES_SOUND_OP_SWEEP:
        return channel == FES_APU_PULSE1 || channel == FES_APU_PULSE2;
    case FES_SOUND_OP_SAMPLE:
        return channel == FES_APU_DMC;
    default:
        return true;
    }
}

SoundCommand default_command(std::size_t channel, std::uint8_t op) {
    switch (op) {
    case 0:
        return {default_note(channel)};
    case FES_SOUND_OP_LENGTH:
    case FES_SOUND_OP_HOLD:
        return {op, 8};
    case FES_SOUND_OP_VOLUME:
        return {op, 0x1F};
    case FES_SOUND_OP_DUTY:
        return {op, static_cast<std::uint8_t>(channel == FES_APU_NOISE ? 0 : 2)};
    case FES_SOUND_OP_PERIOD:
        return {op, 0xFD, 0};
    case FES_SOUND_OP_SAMPLE:
        return {op, 0, 0xFF};
    default:
        return {op};
    }
}

bool edit_operands(std::size_t channel, SoundCommand& command) {
    if (command.is_note()) {
        return edit_note(channel, command.op);
    }
    switch (command.op) {
    case FES_SOUND_OP_LENGTH:
    case FES_SOUND_OP_HOLD: {
        int frames = command.a;
        const bool changed = input_int("frames", frames, 1, 255);
        command.a = static_cast<std::uint8_t>(frames);
        return changed;
    }
    case FES_SOUND_OP_VOLUME:
        return edit_volume(command.a);
    case FES_SOUND_OP_DUTY:
        return edit_duty(channel, command.a);
    case FES_SOUND_OP_SWEEP:
        return edit_sweep(command.a);
    case FES_SOUND_OP_PERIOD: {
        auto period = static_cast<std::uint16_t>(command.a | (command.b << 8));
        const bool changed = edit_period(channel, period);
        command.a = static_cast<std::uint8_t>(period & 0xFFU);
        command.b = static_cast<std::uint8_t>(period >> 8U);
        return changed;
    }
    case FES_SOUND_OP_SAMPLE:
        return edit_sample(command.a, command.b);
    default:
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled(command.op == FES_SOUND_OP_LOOP ? "continue here" : "silence");
        return false;
    }
}

} // namespace

/* ---- Notes ---- */

std::string note_name(std::size_t channel, std::uint8_t note) {
    std::array<char, 16> text{};
    if (channel == FES_APU_NOISE || channel == FES_APU_DMC) {
        (void)std::snprintf(text.data(), text.size(), "$%02X", unsigned{note});
    } else {
        static constexpr std::array<const char*, 12> kNames = {
            "C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-",
        };
        // MIDI note 60 is C4. The lowest octave is -1.
        const int octave = note / 12 - 1;
        (void)std::snprintf(text.data(), text.size(), "%s%d", kNames[note % 12U], octave);
    }
    return text.data();
}

int max_note(std::size_t channel) {
    return channel == FES_APU_NOISE ? 0x1F : channel == FES_APU_DMC ? 0x0F : 0x7F;
}

std::uint8_t default_note(std::size_t channel) {
    return channel == FES_APU_NOISE ? 6 : channel == FES_APU_DMC ? 15 : 60;
}

/* ---- Values ---- */

bool edit_note(std::size_t channel, std::uint8_t& note) {
    int value = note;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * kValueWidth);
    bool changed = ImGui::SliderInt(
        "##note", &value, 0, max_note(channel), note_name(channel, note).c_str(),
        ImGuiSliderFlags_AlwaysClamp
    );
    for (const int step : {-1, 1}) {
        ImGui::SameLine(0.0F, ImGui::GetStyle().ItemInnerSpacing.x);
        if (ImGui::SmallButton(step < 0 ? "-" : "+")) {
            value = std::clamp(value + step, 0, max_note(channel));
            changed = true;
        }
    }
    return changed && std::exchange(note, static_cast<std::uint8_t>(value)) != value;
}

bool edit_volume(std::uint8_t& volume) {
    const bool constant = (volume & 0x10U) != 0U;
    bool changed = field(constant ? "volume" : "decay", volume, 0U, 0x0FU);
    ImGui::SameLine();
    changed = flag("const", volume, 0x10U) || changed;
    ImGui::SetItemTooltip("Constant volume instead of a decaying envelope");
    if (!constant) {
        ImGui::SameLine();
        changed = flag("loop", volume, 0x20U) || changed;
        ImGui::SetItemTooltip("The envelope starts again when it has decayed");
    }
    return changed;
}

bool edit_duty(std::size_t channel, std::uint8_t& duty) {
    int value = duty;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * kValueWidth);
    const bool changed = channel == FES_APU_NOISE
                             ? ImGui::Combo("##duty", &value, "long\0short\0")
                             : ImGui::Combo("##duty", &value, "12.5%\00025%\00050%\00075%\0");
    return changed && std::exchange(duty, static_cast<std::uint8_t>(value)) != value;
}

bool edit_sweep(std::uint8_t& sweep) {
    bool changed = flag("on", sweep, 0x80U);
    ImGui::SameLine();
    changed = flag("up", sweep, 0x08U) || changed;
    ImGui::SetItemTooltip("Towards higher notes");
    ImGui::SameLine();
    changed = field("shift", sweep, 0U, 7U) || changed;
    ImGui::SameLine();
    changed = field("period", sweep, 4U, 7U) || changed;
    return changed;
}

bool edit_period(std::size_t channel, std::uint16_t& period) {
    const bool noise = channel == FES_APU_NOISE;
    int value = period;
    if (!input_int("##period", value, noise ? 1 : 0, noise ? 0xFFFF : 0x7FF)) {
        return false;
    }
    period = static_cast<std::uint16_t>(value);
    return true;
}

std::uint8_t sample_length(int bytes, std::uint8_t offset) {
    constexpr int kMemory = static_cast<int>(FES_DMC_MEMORY_BYTES);
    const int available = std::clamp(kMemory - offset * 64, 1, kMemory);
    // First the limits: any number can be typed. Longer samples would not play at all.
    const int length = (std::clamp(bytes, 1, available) + 14) / 16;
    return static_cast<std::uint8_t>(std::min({length, (available - 1) / 16, 255}));
}

bool edit_sample(std::uint8_t& offset, std::uint8_t& length) {
    int start = offset * 64;
    int bytes = length * 16 + 1;
    bool changed = false;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * kValueWidth);
    if (ImGui::InputInt("start", &start, 64, 512)) {
        offset = static_cast<std::uint8_t>(std::clamp(start / 64, 0, 63));
        changed = true;
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * kValueWidth);
    if (ImGui::InputInt("bytes", &bytes, 16, 256)) {
        changed = true;
    }
    if (changed) {
        length = sample_length(bytes, offset); // Also if only the start has moved.
    }
    return changed;
}

/* ---- Lists ---- */

void draw_sound_list(Document<SoundAsset>& document, std::size_t& selected) {
    const fes_sound_kind_t kind = document.value().kind;
    selected = std::min(selected, document.value().sounds.size() - 1U);
    const auto label = [&document](std::size_t i) {
        return std::to_string(i) + ": " + document.value().sounds[i].name;
    };
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14.0F);
    if (ImGui::BeginCombo("##sounds", label(selected).c_str())) {
        for (std::size_t i = 0; i < document.value().sounds.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable(label(i).c_str(), i == selected)) {
                selected = i;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SetItemTooltip("The number is the ID for the cartridge.");
    const std::size_t count = document.value().sounds.size();
    for (const bool copy : {false, true}) {
        ImGui::SameLine();
        if (button_if(count < FES_SOUND_MAX_ENTRIES, copy ? "Duplicate" : "Add")) {
            document.change([&](SoundAsset& asset) {
                Sound added = copy ? asset.sounds[selected] : new_sound(kind, count + 1U);
                // At the end: the IDs of the others must not change.
                asset.sounds.push_back(std::move(added));
            });
            selected = count;
        }
    }
    ImGui::SameLine();
    if (button_if(count > 1U, "Delete")) {
        document.change([&](SoundAsset& asset) {
            asset.sounds.erase(asset.sounds.begin() + static_cast<std::ptrdiff_t>(selected));
        });
        selected = std::min(selected, count - 2U);
    }
    ImGui::SetItemTooltip("Changes the IDs of the ones after it.");
    ImGui::SameLine();
    std::string name = document.value().sounds[selected].name;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0F);
    if (input_text("Name", name, kMaxSoundName)) {
        document.change([&](SoundAsset& asset) { asset.sounds[selected].name = name; });
    }
}

/* ---- StreamEditor ---- */

bool StreamEditor::draw(std::size_t channel, SoundStream& stream, ImVec2 size) {
    if (!problem_.empty()) {
        ImGui::TextColored(ImVec4(1.0F, 0.5F, 0.5F, 1.0F), "%s", problem_.c_str());
    }
    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
                                       ImGuiTableFlags_BordersInnerV |
                                       ImGuiTableFlags_SizingFixedFit;
    std::optional<SoundStream> edited;
    if (ImGui::BeginTable("commands", 4, kFlags, size)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Frame");
        ImGui::TableSetupColumn("Command", 0, ImGui::GetFontSize() * 6.0F);
        ImGui::TableSetupColumn("Order", 0);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();

        std::vector<int> frames; // When each command runs.
        int frame = 0;
        int length = 1;
        for (const SoundCommand& command : stream) {
            frames.push_back(frame);
            length = command.op == FES_SOUND_OP_LENGTH ? command.a : length;
            frame += !command.waits() ? 0 : command.op == FES_SOUND_OP_HOLD ? command.a : length;
        }
        const auto count = static_cast<int>(stream.size());
        ImGuiListClipper clipper;
        clipper.Begin(count + 1);
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const auto i = static_cast<std::size_t>(row);
                const auto at = static_cast<std::ptrdiff_t>(row);
                ImGui::PushID(row);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%d", row < count ? frames[i] : frame);
                ImGui::TableNextColumn();
                const bool is_end = row == count;
                const SoundOpInfo* info = is_end ? nullptr : sound_op_info(stream[i].op);
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::BeginCombo("##op", is_end ? "(add)" : info->name)) {
                    for (const SoundOpInfo& choice : kSoundOps) {
                        if (can_use(channel, choice.op) &&
                            ImGui::Selectable(choice.name, &choice == info) && &choice != info) {
                            edited = stream;
                            const SoundCommand command = default_command(channel, choice.op);
                            if (is_end) {
                                edited->push_back(command);
                            } else {
                                (*edited)[i] = command;
                            }
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::TableNextColumn();
                if (!is_end) {
                    if (ImGui::SmallButton("+")) {
                        edited = stream;
                        edited->insert(edited->begin() + at + 1, stream[i]);
                    }
                    ImGui::SetItemTooltip("Repeat this command");
                    ImGui::SameLine();
                    if (ImGui::SmallButton("x")) {
                        edited = stream;
                        edited->erase(edited->begin() + at);
                    }
                    ImGui::SetItemTooltip("Delete this command");
                    for (const int step : {-1, 1}) {
                        ImGui::SameLine();
                        const int other = row + step;
                        ImGui::BeginDisabled(other < 0 || other >= count);
                        if (ImGui::ArrowButton(
                                step < 0 ? "up" : "down", step < 0 ? ImGuiDir_Up : ImGuiDir_Down
                            )) {
                            edited = stream;
                            std::swap((*edited)[i], (*edited)[static_cast<std::size_t>(other)]);
                        }
                        ImGui::EndDisabled();
                    }
                }
                ImGui::TableNextColumn();
                if (!is_end) {
                    SoundCommand command = stream[i];
                    ImGui::PushID("value"); // Its buttons have the same names as those before.
                    const bool changed = edit_operands(channel, command);
                    ImGui::PopID();
                    if (changed) {
                        edited = stream;
                        (*edited)[i] = command;
                    }
                } else {
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextDisabled("end");
                }
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
    if (!edited) {
        return false;
    }
    problem_ = sound_stream_problem(channel, *edited).value_or("");
    if (!problem_.empty()) {
        return false;
    }
    stream = *std::move(edited);
    return true;
}

/* ---- SampleSource ---- */

void SampleSource::open(EditorContext& context, const std::string& path) {
    Bytes data;
    IoResult result = read_user_file(path, FES_DMC_MEMORY_BYTES, data);
    if (result.ok()) {
        result = context.preview.set_samples(data);
    }
    if (result.ok()) {
        name_ = file_name(path);
    }
    status_.show(result, "");
}

void SampleSource::draw(EditorContext& context, const Session& session) {
    ImGui::AlignTextToFramePadding();
    ImGui::Text("Samples: %s", name_.c_str());
    help_marker(
        "DMC samples belong to the cartridge, not to sound files. These are only for\n"
        "listening here: up to 4096 bytes, as for fes_apu_write_dmc_memory()."
    );
    ImGui::SameLine();
    if (ImGui::Button("Load...")) {
        context.dialogs.show({
            .save = false,
            .filters = {{"DMC samples (.dmc, .bin)", "dmc;bin"}, {"All files", "*"}},
            .default_path = {},
            .done = [this, &context](const std::string& path) { open(context, path); },
        });
    }
    ImGui::SameLine();
    if (button_if(session.has_cartridge(), "From Cartridge")) {
        Bytes data(FES_DMC_MEMORY_BYTES);
        if (fes_debug_get_dmc_memory(session.console(), data.data())) {
            status_.show(context.preview.set_samples(data), "");
            name_ = session.title();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Test Tone")) {
        status_.show(context.preview.set_samples(test_samples()), "");
        name_ = "test tone";
    }
    status_.draw();
}

} // namespace fes::host
