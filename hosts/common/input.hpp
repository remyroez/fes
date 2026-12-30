#pragma once

// Keyboard and gamepads -> FES_BTN_* masks for two players.

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_scancode.h>
#include <fes/types.h>

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace fes::host {

inline constexpr std::size_t kPlayerCount = FES_PLAYER_COUNT;
inline constexpr std::size_t kButtonCount = 8;
inline constexpr std::size_t kKeysPerButton = 2;

// In the order of the FES_BTN_* bits.
inline constexpr std::array<const char*, kButtonCount> kButtonNames = {
    "A", "B", "Select", "Start", "Up", "Down", "Left", "Right",
};

struct KeyBindings {
    using ButtonKeys = std::array<SDL_Scancode, kKeysPerButton>;

    // Physical key positions, so that WASD stays a cross on every layout. SDL_SCANCODE_UNKNOWN: none.
    std::array<std::array<ButtonKeys, kButtonCount>, kPlayerCount> keys{};

    [[nodiscard]] static KeyBindings defaults();
    [[nodiscard]] bool uses(SDL_Scancode key) const;
    // Takes the key away from any other button.
    void assign(std::size_t player, std::size_t button, std::size_t index, SDL_Scancode key);

    bool operator==(const KeyBindings&) const = default;
};

using Buttons = std::array<std::uint8_t, kPlayerCount>;

// Like the D-pad of a real controller, never reports opposite directions at once.
[[nodiscard]] std::uint8_t without_opposites(std::uint8_t buttons);

class Input {
public:
    KeyBindings bindings = KeyBindings::defaults();

    // Tracks keys and connects gamepads: the first one plays as 1P, the second as 2P.
    void handle_event(const SDL_Event& event);

    // Buttons for the next console frame. A key counts even if it was released again since the last
    // call. Without `keyboard`, only gamepads count.
    [[nodiscard]] Buttons poll(bool keyboard);

    void release_keys();

    // nullptr if the player has no gamepad.
    [[nodiscard]] const char* gamepad_name(std::size_t player) const;

private:
    struct GamepadCloser {
        void operator()(SDL_Gamepad* gamepad) const { SDL_CloseGamepad(gamepad); }
    };
    using Gamepad = std::unique_ptr<SDL_Gamepad, GamepadCloser>;

    void add_gamepad(SDL_JoystickID id);
    void remove_gamepad(SDL_JoystickID id);

    std::bitset<SDL_SCANCODE_COUNT> held_;
    std::bitset<SDL_SCANCODE_COUNT> tapped_;
    std::array<Gamepad, kPlayerCount> players_;
    std::vector<Gamepad> waiting_; // More gamepads than players.
};

} // namespace fes::host
