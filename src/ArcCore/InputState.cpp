#include <Arc/Runtime/InputState.h>

#include <algorithm>
#include <cmath>
#include <type_traits>
#include "ReplayTape.inl"

namespace Arc::Runtime
{
namespace
{
template<typename Value>
std::size_t indexOf(const Value value) noexcept
{
    return static_cast<std::size_t>(value);
}

template<typename Value, std::size_t Size>
bool readState(const std::array<bool, Size>& states, const Value value) noexcept
{
    const std::size_t index = indexOf(value);
    return index > 0 && index < states.size() && states[index];
}

template<std::size_t Size>
std::uint64_t pack(const std::array<bool, Size>& states) noexcept
{
    static_assert(Size <= 64);
    std::uint64_t bits = 0;
    for (std::size_t i = 1; i < Size; ++i)
        if (states[i]) bits |= std::uint64_t{1} << i;
    return bits;
}

template<std::size_t Size>
void unpack(std::array<bool, Size>& states, std::uint64_t bits) noexcept
{
    for (std::size_t i = 0; i < Size; ++i) states[i] = ((bits >> i) & 1) != 0;
}
}

InputState::Snapshot InputState::snapshot() const noexcept
{
    return {{pack(keysDown_), pack(keysAtFrameStart_), pack(keysPressed_), pack(keysReleased_),
                pack(mouseButtonsDown_), pack(mouseButtonsAtFrameStart_), pack(mouseButtonsPressed_), pack(mouseButtonsReleased_)},
        {mouseX_, mouseY_, mouseDeltaX_, mouseDeltaY_, wheelX_, wheelY_, uiPointerX_, uiPointerY_}, hasUiPointer_};
}

bool InputState::restore(const Snapshot& value) noexcept
{
    constexpr auto keyMask = (UINT64_MAX >> (64 - keyCount)) & ~std::uint64_t{1};
    constexpr auto mouseMask = (UINT64_MAX >> (64 - mouseButtonCount)) & ~std::uint64_t{1};
    for (std::size_t i = 0; i < value.digital.size(); ++i)
        if (value.digital[i] & ~(i < 4 ? keyMask : mouseMask)) return false;
    if (!std::ranges::all_of(value.pointer, [](float item) { return std::isfinite(item); })) return false;
    unpack(keysDown_, value.digital[0]);
    unpack(keysAtFrameStart_, value.digital[1]);
    unpack(keysPressed_, value.digital[2]);
    unpack(keysReleased_, value.digital[3]);
    unpack(mouseButtonsDown_, value.digital[4]);
    unpack(mouseButtonsAtFrameStart_, value.digital[5]);
    unpack(mouseButtonsPressed_, value.digital[6]);
    unpack(mouseButtonsReleased_, value.digital[7]);
    mouseX_ = value.pointer[0];
    mouseY_ = value.pointer[1];
    mouseDeltaX_ = value.pointer[2];
    mouseDeltaY_ = value.pointer[3];
    wheelX_ = value.pointer[4];
    wheelY_ = value.pointer[5];
    uiPointerX_ = value.pointer[6];
    uiPointerY_ = value.pointer[7];
    hasUiPointer_ = value.hasUiPointer;
    return true;
}

void InputState::beginFrame() noexcept
{
    keysAtFrameStart_ = keysDown_;
    mouseButtonsAtFrameStart_ = mouseButtonsDown_;
    keysPressed_.fill(false);
    keysReleased_.fill(false);
    mouseButtonsPressed_.fill(false);
    mouseButtonsReleased_.fill(false);
    mouseDeltaX_ = 0.0F;
    mouseDeltaY_ = 0.0F;
    wheelX_ = 0.0F;
    wheelY_ = 0.0F;
}

void InputState::handleEvent(const Event& event) noexcept
{
    std::visit([this](const auto& value) {
        using EventType = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<EventType, MouseMovedEvent> || std::is_same_v<EventType, MouseButtonPressedEvent>)
        {
            if (value.hasPosition)
            {
                hasUiPointer_ = std::isfinite(value.normalizedX) && std::isfinite(value.normalizedY);
                uiPointerX_ = value.normalizedX; uiPointerY_ = value.normalizedY;
            }
        }
        if constexpr (std::is_same_v<EventType, KeyPressedEvent>)
        {
            const std::size_t index = indexOf(value.key);
            if (index > 0 && index < keysDown_.size())
            {
                if (!keysDown_[index] && !value.repeat)
                    keysPressed_[index] = true;
                keysDown_[index] = true;
            }
        }
        else if constexpr (std::is_same_v<EventType, KeyReleasedEvent>)
        {
            const std::size_t index = indexOf(value.key);
            if (index > 0 && index < keysDown_.size())
            {
                keysReleased_[index] = keysDown_[index];
                keysDown_[index] = false;
            }
        }
        else if constexpr (std::is_same_v<EventType, MouseButtonPressedEvent>)
        {
            const std::size_t index = indexOf(value.button);
            if (index > 0 && index < mouseButtonsDown_.size())
            {
                if (!mouseButtonsDown_[index])
                    mouseButtonsPressed_[index] = true;
                mouseButtonsDown_[index] = true;
            }
        }
        else if constexpr (std::is_same_v<EventType, MouseButtonReleasedEvent>)
        {
            const std::size_t index = indexOf(value.button);
            if (index > 0 && index < mouseButtonsDown_.size())
            {
                mouseButtonsReleased_[index] = mouseButtonsDown_[index];
                mouseButtonsDown_[index] = false;
            }
        }
        else if constexpr (std::is_same_v<EventType, MouseMovedEvent>)
        {
            mouseX_ = value.x;
            mouseY_ = value.y;
            mouseDeltaX_ += value.deltaX;
            mouseDeltaY_ += value.deltaY;
        }
        else if constexpr (std::is_same_v<EventType, MouseWheelEvent>)
        {
            wheelX_ += value.x;
            wheelY_ += value.y;
        }
        else if constexpr (std::is_same_v<EventType, WindowFocusLostEvent>)
        {
            releaseAll();
        }
    }, event);
}

bool InputState::isKeyDown(const KeyCode key) const noexcept
{
    return readState(keysDown_, key);
}

bool InputState::wasKeyPressed(const KeyCode key) const noexcept
{
    return readState(keysPressed_, key);
}

bool InputState::wasKeyReleased(const KeyCode key) const noexcept
{
    return readState(keysReleased_, key);
}

bool InputState::wasKeyDownAtFrameStart(const KeyCode key) const noexcept
{
    return readState(keysAtFrameStart_, key);
}

bool InputState::wasMouseButtonDownAtFrameStart(const MouseButton button) const noexcept
{
    return readState(mouseButtonsAtFrameStart_, button);
}

bool InputState::isMouseButtonDown(const MouseButton button) const noexcept
{
    return readState(mouseButtonsDown_, button);
}

bool InputState::wasMouseButtonPressed(const MouseButton button) const noexcept
{
    return readState(mouseButtonsPressed_, button);
}

bool InputState::wasMouseButtonReleased(const MouseButton button) const noexcept
{
    return readState(mouseButtonsReleased_, button);
}

void InputState::releaseAll() noexcept
{
    hasUiPointer_ = false;
    keysPressed_.fill(false);
    mouseButtonsPressed_.fill(false);
    for (std::size_t index = 1; index < keysDown_.size(); ++index)
    {
        if (keysDown_[index])
            keysReleased_[index] = true;
        keysDown_[index] = false;
    }
    for (std::size_t index = 1; index < mouseButtonsDown_.size(); ++index)
    {
        if (mouseButtonsDown_[index])
            mouseButtonsReleased_[index] = true;
        mouseButtonsDown_[index] = false;
    }
}
}
