#pragma once

#include <Arc/Runtime/InputState.h>

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Arc::Runtime
{
[[nodiscard]] std::optional<KeyCode> inputKeyFromName(std::string_view name);

struct InputBinding final
{
    KeyCode key = KeyCode::Unknown;
    MouseButton mouse = MouseButton::Unknown;
};

struct InputActionState final
{
    bool down = false;
    bool pressed = false;
    bool released = false;
};

// Immutable during a play session; each project runtime owns its own copy.
class InputMapping final
{
public:
    [[nodiscard]] static InputMapping defaults();
    // Missing files use defaults; malformed files fail without changing this mapping.
    [[nodiscard]] bool load(const std::filesystem::path& file, std::string& error);
    [[nodiscard]] InputActionState action(std::string_view name, const InputState& input) const;
    [[nodiscard]] float axis(std::string_view name, const InputState& input) const;

private:
    struct Axis final { std::string negative; std::string positive; };
    std::map<std::string, std::vector<InputBinding>, std::less<>> actions_;
    std::map<std::string, Axis, std::less<>> axes_;
};
}
