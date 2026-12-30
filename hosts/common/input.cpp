#include "input.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_log.h>

#include <algorithm>
#include <iterator>
#include <utility>

namespace fes::host {

namespace {

constexpr Sint16 kStickThreshold = 16384;

std::uint8_t read_gamepad(SDL_Gamepad* gamepad) {
    struct Mapping {
        SDL_GamepadButton from;
        unsigned to;
    };
    // By position, like NES games on later consoles: A is right of (or above) B.
    static constexpr std::array<Mapping, 10> kMappings = {{
        {SDL_GAMEPAD_BUTTON_EAST, FES_BTN_A},
        {SDL_GAMEPAD_BUTTON_NORTH, FES_BTN_A},
        {SDL_GAMEPAD_BUTTON_SOUTH, FES_BTN_B},
        {SDL_GAMEPAD_BUTTON_WEST, FES_BTN_B},
        {SDL_GAMEPAD_BUTTON_BACK, FES_BTN_SELECT},
        {SDL_GAMEPAD_BUTTON_START, FES_BTN_START},
        {SDL_GAMEPAD_BUTTON_DPAD_UP, FES_BTN_UP},
        {SDL_GAMEPAD_BUTTON_DPAD_DOWN, FES_BTN_DOWN},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, FES_BTN_LEFT},
        {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, FES_BTN_RIGHT},
    }};
    unsigned buttons = 0U;
    for (const Mapping& mapping : kMappings) {
        if (SDL_GetGamepadButton(gamepad, mapping.from)) {
            buttons |= mapping.to;
        }
    }
    const Sint16 x = SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX);
    const Sint16 y = SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTY);
    buttons |= x <= -kStickThreshold ? FES_BTN_LEFT : 0U;
    buttons |= x >= kStickThreshold ? FES_BTN_RIGHT : 0U;
    buttons |= y <= -kStickThreshold ? FES_BTN_UP : 0U;
    buttons |= y >= kStickThreshold ? FES_BTN_DOWN : 0U;
    return static_cast<std::uint8_t>(buttons);
}

} // namespace

KeyBindings KeyBindings::defaults() {
    constexpr SDL_Scancode kNone = SDL_SCANCODE_UNKNOWN;
    KeyBindings bindings;
    bindings.keys[0] = {{
        {SDL_SCANCODE_X, kNone},
        {SDL_SCANCODE_Z, kNone},
        {SDL_SCANCODE_RSHIFT, kNone},
        {SDL_SCANCODE_RETURN, kNone},
        {SDL_SCANCODE_UP, SDL_SCANCODE_W},
        {SDL_SCANCODE_DOWN, SDL_SCANCODE_S},
        {SDL_SCANCODE_LEFT, SDL_SCANCODE_A},
        {SDL_SCANCODE_RIGHT, SDL_SCANCODE_D},
    }};
    bindings.keys[1] = {{
        {SDL_SCANCODE_M, kNone},
        {SDL_SCANCODE_N, kNone},
        {SDL_SCANCODE_9, kNone},
        {SDL_SCANCODE_0, kNone},
        {SDL_SCANCODE_I, kNone},
        {SDL_SCANCODE_K, kNone},
        {SDL_SCANCODE_J, kNone},
        {SDL_SCANCODE_L, kNone},
    }};
    return bindings;
}

bool KeyBindings::uses(SDL_Scancode key) const {
    return std::ranges::any_of(keys, [key](const auto& buttons) {
        return std::ranges::any_of(buttons, [key](const ButtonKeys& button) {
            return std::ranges::find(button, key) != button.end();
        });
    });
}

void KeyBindings::assign(
    std::size_t player,
    std::size_t button,
    std::size_t index,
    SDL_Scancode key
) {
    for (auto& buttons : keys) {
        for (ButtonKeys& button_keys : buttons) {
            std::ranges::replace(button_keys, key, SDL_SCANCODE_UNKNOWN);
        }
    }
    keys.at(player).at(button).at(index) = key;
}

std::uint8_t without_opposites(std::uint8_t buttons) {
    unsigned result = buttons;
    for (const unsigned pair : {FES_BTN_UP | FES_BTN_DOWN, FES_BTN_LEFT | FES_BTN_RIGHT}) {
        if ((result & pair) == pair) {
            result &= ~pair;
        }
    }
    return static_cast<std::uint8_t>(result);
}

void Input::handle_event(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        const auto key = static_cast<std::size_t>(event.key.scancode);
        if (key < held_.size()) {
            held_[key] = event.key.down;
            if (event.key.down && !event.key.repeat) {
                tapped_.set(key);
            }
        }
        break;
    }
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        release_keys();
        break;
    case SDL_EVENT_GAMEPAD_ADDED:
        add_gamepad(event.gdevice.which);
        break;
    case SDL_EVENT_GAMEPAD_REMOVED:
        remove_gamepad(event.gdevice.which);
        break;
    default:
        break;
    }
}

Buttons Input::poll(bool keyboard) {
    const auto keys = held_ | tapped_;
    tapped_.reset();
    Buttons result{};
    for (std::size_t player = 0; player < kPlayerCount; ++player) {
        unsigned buttons = players_[player] ? read_gamepad(players_[player].get()) : 0U;
        for (std::size_t button = 0; keyboard && button < kButtonCount; ++button) {
            for (const SDL_Scancode key : bindings.keys[player][button]) {
                if (key != SDL_SCANCODE_UNKNOWN && keys[static_cast<std::size_t>(key)]) {
                    buttons |= 1U << button;
                }
            }
        }
        result[player] = without_opposites(static_cast<std::uint8_t>(buttons));
    }
    return result;
}

void Input::release_keys() {
    held_.reset();
    tapped_.reset();
}

const char* Input::gamepad_name(std::size_t player) const {
    if (!players_.at(player)) {
        return nullptr;
    }
    const char* name = SDL_GetGamepadName(players_[player].get());
    return name == nullptr ? "Gamepad" : name;
}

void Input::add_gamepad(SDL_JoystickID id) {
    Gamepad gamepad(SDL_OpenGamepad(id));
    if (!gamepad) {
        SDL_Log("Cannot open gamepad: %s", SDL_GetError());
        return;
    }
    const auto free = std::ranges::find(players_, nullptr);
    if (free != players_.end()) {
        *free = std::move(gamepad);
    } else {
        waiting_.push_back(std::move(gamepad));
    }
}

void Input::remove_gamepad(SDL_JoystickID id) {
    const auto has_id = [id](const Gamepad& gamepad) {
        return gamepad && SDL_GetGamepadID(gamepad.get()) == id;
    };
    std::erase_if(waiting_, has_id);
    const auto player = std::ranges::find_if(players_, has_id);
    if (player != players_.end()) {
        player->reset();
        if (!waiting_.empty()) {
            *player = std::move(waiting_.front());
            waiting_.erase(waiting_.begin());
        }
    }
}

} // namespace fes::host
