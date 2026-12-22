#include <Arc/Runtime/InputMapping.h>

#include <nlohmann/json.hpp>

#include <fstream>
#include <stdexcept>
#include <utility>

namespace Arc::Runtime
{
std::optional<KeyCode> inputKeyFromName(const std::string_view name)
{
    if (name.size() == 1)
    {
        const char value = name.front();
        if (value >= 'A' && value <= 'Z')
            return static_cast<KeyCode>(
                static_cast<int>(KeyCode::A) + value - 'A');
        if (value >= 'a' && value <= 'z')
            return static_cast<KeyCode>(
                static_cast<int>(KeyCode::A) + value - 'a');
        if (value >= '0' && value <= '9')
            return static_cast<KeyCode>(
                static_cast<int>(KeyCode::Digit0) + value - '0');
    }
    static const std::map<std::string_view, KeyCode, std::less<>> names{
        {"Escape", KeyCode::Escape},
        {"Space", KeyCode::Space},
        {"Enter", KeyCode::Enter},
        {"Tab", KeyCode::Tab},
        {"Backspace", KeyCode::Backspace},
        {"Left", KeyCode::Left},
        {"Right", KeyCode::Right},
        {"Up", KeyCode::Up},
        {"Down", KeyCode::Down},
        {"LeftShift", KeyCode::LeftShift},
        {"RightShift", KeyCode::RightShift},
        {"LeftControl", KeyCode::LeftControl},
        {"RightControl", KeyCode::RightControl},
        {"LeftAlt", KeyCode::LeftAlt},
        {"RightAlt", KeyCode::RightAlt},
        {"F1", KeyCode::F1},
        {"F2", KeyCode::F2},
        {"F3", KeyCode::F3},
        {"F4", KeyCode::F4},
        {"F5", KeyCode::F5},
        {"F6", KeyCode::F6},
        {"F7", KeyCode::F7},
        {"F8", KeyCode::F8},
        {"F9", KeyCode::F9},
        {"F10", KeyCode::F10},
        {"F11", KeyCode::F11},
        {"F12", KeyCode::F12},
    };
    const auto found = names.find(name);
    return found == names.end() ? std::nullopt : std::optional(found->second);
}

namespace
{
InputBinding binding(const std::string& name)
{
    if (const auto key = inputKeyFromName(name)) return {*key, MouseButton::Unknown};
    static const std::map<std::string, MouseButton, std::less<>> buttons{
        {"MouseLeft", MouseButton::Left}, {"MouseRight", MouseButton::Right},
        {"MouseMiddle", MouseButton::Middle}, {"MouseExtra1", MouseButton::Extra1},
        {"MouseExtra2", MouseButton::Extra2}};
    const auto found = buttons.find(name);
    if (found == buttons.end()) throw std::runtime_error("Unknown input binding: " + name);
    return {KeyCode::Unknown, found->second};
}

bool validName(const std::string& name)
{
    if (name.empty() || name.size() > 64) return false;
    for (const char c : name)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
            || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}
}

InputMapping InputMapping::defaults()
{
    InputMapping result;
    result.actions_ = {
        {"MoveLeft", {binding("A"), binding("Left")}},
        {"MoveRight", {binding("D"), binding("Right")}},
        {"MoveUp", {binding("W"), binding("Up")}},
        {"MoveDown", {binding("S"), binding("Down")}},
        {"Pause", {binding("Escape")}}, {"Reset", {binding("Space")}},
        {"Turn", {binding("MouseLeft")}}, {"Diagnostic", {binding("E")}}};
    result.axes_ = {{"MoveX", {"MoveLeft", "MoveRight"}},
        {"MoveY", {"MoveDown", "MoveUp"}}};
    return result;
}

bool InputMapping::load(const std::filesystem::path& file, std::string& error)
{
    try
    {
        if (!std::filesystem::exists(file))
        {
            *this = defaults();
            error.clear();
            return true;
        }
        if (std::filesystem::file_size(file) > 64 * 1024)
            throw std::runtime_error("Input mapping exceeds 64 KiB");
        std::ifstream stream(file, std::ios::binary);
        if (!stream) throw std::runtime_error("Cannot open input mapping");
        // Reject duplicate object keys instead of silently accepting the last value.
        std::vector<std::vector<std::string>> keys;
        auto callback = [&keys](int, nlohmann::json::parse_event_t event, nlohmann::json& value) {
            if (event == nlohmann::json::parse_event_t::object_start) keys.emplace_back();
            if (event == nlohmann::json::parse_event_t::key)
            {
                const auto key = value.get<std::string>();
                for (const auto& existing : keys.back())
                    if (existing == key) throw std::runtime_error("Duplicate input mapping key: " + key);
                keys.back().push_back(key);
            }
            if (event == nlohmann::json::parse_event_t::object_end) keys.pop_back();
            return true;
        };
        const auto json = nlohmann::json::parse(stream, callback);
        if (!json.is_object() || json.size() != 3 || !json.contains("version")
            || !json.at("version").is_number_integer() || json.at("version") != 1
            || !json.contains("actions") || !json.at("actions").is_object()
            || !json.contains("axes") || !json.at("axes").is_object())
            throw std::runtime_error("Expected input mapping version 1 with actions and axes objects");
        InputMapping result;
        if (json.at("actions").size() > 128 || json.at("axes").size() > 64)
            throw std::runtime_error("Too many input actions or axes");
        for (const auto& [name, list] : json.at("actions").items())
        {
            if (!validName(name) || !list.is_array() || list.empty() || list.size() > 16)
                throw std::runtime_error("Invalid bindings for action: " + name);
            auto& bindings = result.actions_[name];
            for (const auto& entry : list) bindings.push_back(binding(entry.get<std::string>()));
        }
        for (const auto& [name, value] : json.at("axes").items())
        {
            if (!validName(name) || !value.is_object() || value.size() != 2)
                throw std::runtime_error("Invalid axis: " + name);
            Axis axis{value.at("negative").get<std::string>(), value.at("positive").get<std::string>()};
            if (!result.actions_.contains(axis.negative) || !result.actions_.contains(axis.positive)
                || axis.negative == axis.positive)
                throw std::runtime_error("Axis must reference two distinct existing actions: " + name);
            result.axes_.emplace(name, std::move(axis));
        }
        *this = std::move(result);
        error.clear();
        return true;
    }
    catch (const std::exception& exception)
    {
        error = file.generic_string() + ": " + exception.what();
        return false;
    }
}

InputActionState InputMapping::action(const std::string_view name, const InputState& input) const
{
    const auto found = actions_.find(name);
    if (found == actions_.end()) return {};
    bool down = false, previous = false, pressed = false;
    for (const auto& binding : found->second)
    {
        down = down || input.isKeyDown(binding.key) || input.isMouseButtonDown(binding.mouse);
        previous = previous || input.wasKeyDownAtFrameStart(binding.key)
            || input.wasMouseButtonDownAtFrameStart(binding.mouse);
        pressed = pressed || input.wasKeyPressed(binding.key) || input.wasMouseButtonPressed(binding.mouse);
    }
    return {down, !previous && (down || pressed), !down && (previous || pressed)};
}

float InputMapping::axis(const std::string_view name, const InputState& input) const
{
    const auto found = axes_.find(name);
    if (found == axes_.end()) return 0.0F;
    return static_cast<float>(action(found->second.positive, input).down)
        - static_cast<float>(action(found->second.negative, input).down);
}
}
