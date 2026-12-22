#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <utility>
#include <variant>

namespace Arc::Runtime
{
enum class KeyCode : std::uint16_t
{
    Unknown,
    A, B, C, D, E, F, G, H, I, J, K, L, M,
    N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
    Digit0, Digit1, Digit2, Digit3, Digit4,
    Digit5, Digit6, Digit7, Digit8, Digit9,
    Escape,
    Space,
    Enter,
    Tab,
    Backspace,
    Left,
    Right,
    Up,
    Down,
    LeftShift,
    RightShift,
    LeftControl,
    RightControl,
    LeftAlt,
    RightAlt,
    F1, F2, F3, F4, F5, F6,
    F7, F8, F9, F10, F11, F12,
    Count
};

enum class MouseButton : std::uint8_t
{
    Unknown,
    Left,
    Middle,
    Right,
    Extra1,
    Extra2,
    Count
};

struct QuitRequestedEvent final {};
struct WindowFocusLostEvent final {};

struct WindowResizedEvent final
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

struct KeyPressedEvent final
{
    KeyCode key = KeyCode::Unknown;
    bool repeat = false;
};

struct KeyReleasedEvent final
{
    KeyCode key = KeyCode::Unknown;
};

struct MouseButtonPressedEvent final
{
    MouseButton button = MouseButton::Unknown;
    float normalizedX = 0, normalizedY = 0;
    bool hasPosition = false;
};

struct MouseButtonReleasedEvent final
{
    MouseButton button = MouseButton::Unknown;
};

struct MouseMovedEvent final
{
    float x = 0.0F;
    float y = 0.0F;
    float deltaX = 0.0F;
    float deltaY = 0.0F;
    float normalizedX = 0, normalizedY = 0;
    bool hasPosition = false;
};

struct MouseWheelEvent final
{
    float x = 0.0F;
    float y = 0.0F;
};

using Event = std::variant<
    QuitRequestedEvent,
    WindowFocusLostEvent,
    WindowResizedEvent,
    KeyPressedEvent,
    KeyReleasedEvent,
    MouseButtonPressedEvent,
    MouseButtonReleasedEvent,
    MouseMovedEvent,
    MouseWheelEvent>;

class EventQueue final
{
public:
    void push(Event event);

    template<typename EventType, typename... Arguments>
    void emplace(Arguments&&... arguments)
    {
        events_.emplace_back(
            std::in_place_type<EventType>,
            std::forward<Arguments>(arguments)...);
    }

    [[nodiscard]] bool poll(Event& event);
    [[nodiscard]] bool empty() const noexcept { return events_.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return events_.size(); }
    void clear() noexcept;

private:
    std::deque<Event> events_;
};
}
