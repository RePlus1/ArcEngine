#pragma once

#include <Arc/Runtime/Event.h>

#include <array>
#include <cstddef>

namespace Arc::Runtime
{
class InputState final
{
public:
    struct Snapshot final
    {
        // Down, down at frame start, pressed and released for keys then mouse.
        std::array<std::uint64_t, 8> digital{};
        std::array<float, 8> pointer{};
        bool hasUiPointer = false;
    };

    void beginFrame() noexcept;
    void handleEvent(const Event& event) noexcept;

    [[nodiscard]] bool isKeyDown(KeyCode key) const noexcept;
    [[nodiscard]] bool wasKeyPressed(KeyCode key) const noexcept;
    [[nodiscard]] bool wasKeyReleased(KeyCode key) const noexcept;
    [[nodiscard]] bool wasKeyDownAtFrameStart(KeyCode key) const noexcept;

    [[nodiscard]] bool isMouseButtonDown(MouseButton button) const noexcept;
    [[nodiscard]] bool wasMouseButtonPressed(MouseButton button) const noexcept;
    [[nodiscard]] bool wasMouseButtonReleased(MouseButton button) const noexcept;
    [[nodiscard]] bool wasMouseButtonDownAtFrameStart(MouseButton button) const noexcept;

    [[nodiscard]] bool hasUiPointer() const noexcept { return hasUiPointer_; }
    [[nodiscard]] float uiPointerX() const noexcept { return uiPointerX_; }
    [[nodiscard]] float uiPointerY() const noexcept { return uiPointerY_; }
    [[nodiscard]] float mouseX() const noexcept { return mouseX_; }
    [[nodiscard]] float mouseY() const noexcept { return mouseY_; }
    [[nodiscard]] float mouseDeltaX() const noexcept { return mouseDeltaX_; }
    [[nodiscard]] float mouseDeltaY() const noexcept { return mouseDeltaY_; }
    [[nodiscard]] float wheelX() const noexcept { return wheelX_; }
    [[nodiscard]] float wheelY() const noexcept { return wheelY_; }
    [[nodiscard]] Snapshot snapshot() const noexcept;
    [[nodiscard]] bool restore(const Snapshot& snapshot) noexcept;

private:
    static constexpr std::size_t keyCount = static_cast<std::size_t>(KeyCode::Count);
    static constexpr std::size_t mouseButtonCount = static_cast<std::size_t>(MouseButton::Count);

    void releaseAll() noexcept;

    std::array<bool, keyCount> keysDown_{};
    std::array<bool, keyCount> keysAtFrameStart_{};
    std::array<bool, keyCount> keysPressed_{};
    std::array<bool, keyCount> keysReleased_{};
    std::array<bool, mouseButtonCount> mouseButtonsDown_{};
    std::array<bool, mouseButtonCount> mouseButtonsAtFrameStart_{};
    std::array<bool, mouseButtonCount> mouseButtonsPressed_{};
    std::array<bool, mouseButtonCount> mouseButtonsReleased_{};
    bool hasUiPointer_ = false;
    float uiPointerX_ = 0, uiPointerY_ = 0;
    float mouseX_ = 0.0F;
    float mouseY_ = 0.0F;
    float mouseDeltaX_ = 0.0F;
    float mouseDeltaY_ = 0.0F;
    float wheelX_ = 0.0F;
    float wheelY_ = 0.0F;
};
}
