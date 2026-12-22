#pragma once
#include <Arc/Runtime/InputState.h>
#include <glm/vec4.hpp>
#include <string>
#include <string_view>
#include <vector>

namespace Arc::Runtime
{
struct UiQuad final { float x, y, width, height; glm::vec4 color; };
struct UiButton final { std::string id; bool enabled = true; };

// Immediate-mode, screen-space UI in a 1280x720 reference canvas.
class GameUi final
{
public:
    void beginFrame(const InputState* input);
    void clear();
    [[nodiscard]] bool panel(float x, float y, float width, float height);
    [[nodiscard]] bool label(std::string_view text, float x, float y, float scale = 3);
    [[nodiscard]] bool button(std::string id, std::string_view text,
        float x, float y, float width, float height, bool enabled = true);
    [[nodiscard]] const std::vector<UiQuad>& quads() const noexcept { return quads_; }
    [[nodiscard]] const std::vector<std::string>& labels() const noexcept { return labels_; }
    [[nodiscard]] const std::string& focusedId() const noexcept { return focused_; }
    [[nodiscard]] const std::string& error() const noexcept { return error_; }
private:
    bool rectangle(float x, float y, float width, float height, glm::vec4 color);
    bool text(std::string_view text, float x, float y, float scale, glm::vec4 color);
    bool fail(const char* message);
    std::vector<UiQuad> quads_;
    std::vector<std::string> labels_;
    std::vector<UiButton> buttons_;
    const InputState* input_ = nullptr;
    std::string focused_, error_;
    bool consumed_ = false;
};
}
