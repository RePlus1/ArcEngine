#include "SdlEventTranslator.h"

#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_video.h>
#include <SDL3/SDL_scancode.h>

#include <cstdint>

namespace Arc::Player
{
namespace
{
Runtime::KeyCode translateKey(const SDL_Scancode key) noexcept
{
    using enum Runtime::KeyCode;
    switch (key)
    {
    case SDL_SCANCODE_A: return A;
    case SDL_SCANCODE_B: return B;
    case SDL_SCANCODE_C: return C;
    case SDL_SCANCODE_D: return D;
    case SDL_SCANCODE_E: return E;
    case SDL_SCANCODE_F: return F;
    case SDL_SCANCODE_G: return G;
    case SDL_SCANCODE_H: return H;
    case SDL_SCANCODE_I: return I;
    case SDL_SCANCODE_J: return J;
    case SDL_SCANCODE_K: return K;
    case SDL_SCANCODE_L: return L;
    case SDL_SCANCODE_M: return M;
    case SDL_SCANCODE_N: return N;
    case SDL_SCANCODE_O: return O;
    case SDL_SCANCODE_P: return P;
    case SDL_SCANCODE_Q: return Q;
    case SDL_SCANCODE_R: return R;
    case SDL_SCANCODE_S: return S;
    case SDL_SCANCODE_T: return T;
    case SDL_SCANCODE_U: return U;
    case SDL_SCANCODE_V: return V;
    case SDL_SCANCODE_W: return W;
    case SDL_SCANCODE_X: return X;
    case SDL_SCANCODE_Y: return Y;
    case SDL_SCANCODE_Z: return Z;
    case SDL_SCANCODE_0: return Digit0;
    case SDL_SCANCODE_1: return Digit1;
    case SDL_SCANCODE_2: return Digit2;
    case SDL_SCANCODE_3: return Digit3;
    case SDL_SCANCODE_4: return Digit4;
    case SDL_SCANCODE_5: return Digit5;
    case SDL_SCANCODE_6: return Digit6;
    case SDL_SCANCODE_7: return Digit7;
    case SDL_SCANCODE_8: return Digit8;
    case SDL_SCANCODE_9: return Digit9;
    case SDL_SCANCODE_ESCAPE: return Escape;
    case SDL_SCANCODE_SPACE: return Space;
    case SDL_SCANCODE_RETURN: return Enter;
    case SDL_SCANCODE_TAB: return Tab;
    case SDL_SCANCODE_BACKSPACE: return Backspace;
    case SDL_SCANCODE_LEFT: return Left;
    case SDL_SCANCODE_RIGHT: return Right;
    case SDL_SCANCODE_UP: return Up;
    case SDL_SCANCODE_DOWN: return Down;
    case SDL_SCANCODE_LSHIFT: return LeftShift;
    case SDL_SCANCODE_RSHIFT: return RightShift;
    case SDL_SCANCODE_LCTRL: return LeftControl;
    case SDL_SCANCODE_RCTRL: return RightControl;
    case SDL_SCANCODE_LALT: return LeftAlt;
    case SDL_SCANCODE_RALT: return RightAlt;
    case SDL_SCANCODE_F1: return F1;
    case SDL_SCANCODE_F2: return F2;
    case SDL_SCANCODE_F3: return F3;
    case SDL_SCANCODE_F4: return F4;
    case SDL_SCANCODE_F5: return F5;
    case SDL_SCANCODE_F6: return F6;
    case SDL_SCANCODE_F7: return F7;
    case SDL_SCANCODE_F8: return F8;
    case SDL_SCANCODE_F9: return F9;
    case SDL_SCANCODE_F10: return F10;
    case SDL_SCANCODE_F11: return F11;
    case SDL_SCANCODE_F12: return F12;
    default: return Unknown;
    }
}

Runtime::MouseButton translateMouseButton(const std::uint8_t button) noexcept
{
    switch (button)
    {
    case SDL_BUTTON_LEFT: return Runtime::MouseButton::Left;
    case SDL_BUTTON_MIDDLE: return Runtime::MouseButton::Middle;
    case SDL_BUTTON_RIGHT: return Runtime::MouseButton::Right;
    case SDL_BUTTON_X1: return Runtime::MouseButton::Extra1;
    case SDL_BUTTON_X2: return Runtime::MouseButton::Extra2;
    default: return Runtime::MouseButton::Unknown;
    }
}
}

std::optional<Runtime::Event> translateSdlEvent(
    const SDL_Event& event,
    const SDL_WindowID windowId)
{
    switch (event.type)
    {
    case SDL_EVENT_QUIT:
        return Runtime::QuitRequestedEvent{};
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        if (event.window.windowID == windowId)
            return Runtime::QuitRequestedEvent{};
        break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        if (event.window.windowID == windowId && event.window.data1 > 0 && event.window.data2 > 0)
        {
            return Runtime::WindowResizedEvent{
                static_cast<std::uint32_t>(event.window.data1),
                static_cast<std::uint32_t>(event.window.data2)};
        }
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        if (event.window.windowID == windowId)
            return Runtime::WindowFocusLostEvent{};
        break;
    case SDL_EVENT_KEY_DOWN:
        if (event.key.windowID == windowId)
        {
            const Runtime::KeyCode key = translateKey(event.key.scancode);
            if (key != Runtime::KeyCode::Unknown)
                return Runtime::KeyPressedEvent{key, event.key.repeat};
        }
        break;
    case SDL_EVENT_KEY_UP:
        if (event.key.windowID == windowId)
        {
            const Runtime::KeyCode key = translateKey(event.key.scancode);
            if (key != Runtime::KeyCode::Unknown)
                return Runtime::KeyReleasedEvent{key};
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.windowID == windowId)
        {
            const Runtime::MouseButton button = translateMouseButton(event.button.button);
            if (button != Runtime::MouseButton::Unknown)
            {
                if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
                {
                    int width = 0, height = 0;
                    auto* window = SDL_GetWindowFromID(windowId);
                    const bool positioned = window && SDL_GetWindowSize(window, &width, &height) && width > 0 && height > 0;
                    return Runtime::MouseButtonPressedEvent{button,
                        positioned ? event.button.x / width : 0.0F,
                        positioned ? event.button.y / height : 0.0F, positioned};
                }
                return Runtime::MouseButtonReleasedEvent{button};
            }
        }
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (event.motion.windowID == windowId)
        {
            int width = 0, height = 0;
            auto* window = SDL_GetWindowFromID(windowId);
            const bool positioned = window && SDL_GetWindowSize(window, &width, &height) && width > 0 && height > 0;
            return Runtime::MouseMovedEvent{event.motion.x, event.motion.y, event.motion.xrel, event.motion.yrel,
                positioned ? event.motion.x / width : 0.0F, positioned ? event.motion.y / height : 0.0F, positioned};
        }
        break;
    case SDL_EVENT_MOUSE_WHEEL:
        if (event.wheel.windowID == windowId)
        {
            const float direction = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0F : 1.0F;
            return Runtime::MouseWheelEvent{
                event.wheel.x * direction,
                event.wheel.y * direction};
        }
        break;
    default:
        break;
    }
    return std::nullopt;
}
}
