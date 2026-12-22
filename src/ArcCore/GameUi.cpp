#include <Arc/Runtime/GameUi.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace Arc::Runtime
{
namespace
{
using Glyph = std::array<unsigned char, 7>;
Glyph glyph(char c)
{
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    static const std::map<char, Glyph> glyphs{
        {' ',{0,0,0,0,0,0,0}}, {'A',{14,17,17,31,17,17,17}},
        {'B',{30,17,17,30,17,17,30}}, {'C',{14,17,16,16,16,17,14}},
        {'D',{30,17,17,17,17,17,30}}, {'E',{31,16,16,30,16,16,31}},
        {'F',{31,16,16,30,16,16,16}}, {'G',{14,17,16,23,17,17,15}},
        {'H',{17,17,17,31,17,17,17}}, {'I',{14,4,4,4,4,4,14}},
        {'J',{7,2,2,2,18,18,12}}, {'K',{17,18,20,24,20,18,17}},
        {'L',{16,16,16,16,16,16,31}}, {'M',{17,27,21,21,17,17,17}},
        {'N',{17,25,21,19,17,17,17}}, {'O',{14,17,17,17,17,17,14}},
        {'P',{30,17,17,30,16,16,16}}, {'Q',{14,17,17,17,21,18,13}},
        {'R',{30,17,17,30,20,18,17}}, {'S',{15,16,16,14,1,1,30}},
        {'T',{31,4,4,4,4,4,4}}, {'U',{17,17,17,17,17,17,14}},
        {'V',{17,17,17,17,17,10,4}}, {'W',{17,17,17,21,21,21,10}},
        {'X',{17,17,10,4,10,17,17}}, {'Y',{17,17,10,4,4,4,4}},
        {'Z',{31,1,2,4,8,16,31}}, {'0',{14,17,19,21,25,17,14}},
        {'1',{4,12,4,4,4,4,14}}, {'2',{14,17,1,2,4,8,31}},
        {'3',{30,1,1,14,1,1,30}}, {'4',{2,6,10,18,31,2,2}},
        {'5',{31,16,16,30,1,1,30}}, {'6',{14,16,16,30,17,17,14}},
        {'7',{31,1,2,4,8,8,8}}, {'8',{14,17,17,14,17,17,14}},
        {'9',{14,17,17,15,1,1,14}}, {':',{0,4,4,0,4,4,0}},
        {'.',{0,0,0,0,0,4,4}}, {'/',{1,2,2,4,8,8,16}},
        {'-',{0,0,0,31,0,0,0}}, {'+',{0,4,4,31,4,4,0}},
        {'!',{4,4,4,4,4,0,4}}, {'?',{14,17,1,2,4,0,4}},
        {'(',{2,4,8,8,8,4,2}}, {')',{8,4,2,2,2,4,8}},
        {'=',{0,0,31,0,31,0,0}}, {'_',{0,0,0,0,0,0,31}},
    };
    const auto found = glyphs.find(c);
    return found == glyphs.end() ? glyphs.at('?') : found->second;
}
}
void GameUi::clear()
{
    quads_.clear(); labels_.clear(); buttons_.clear(); focused_.clear();
    error_.clear(); input_ = nullptr; consumed_ = false;
}
void GameUi::beginFrame(const InputState* input)
{
    input_ = input;
    error_.clear(); quads_.clear(); labels_.clear(); consumed_ = false;
    std::vector<std::string> enabled;
    for (const auto& button : buttons_) if (button.enabled) enabled.push_back(button.id);
    if (!enabled.empty())
    {
        auto found = std::find(enabled.begin(), enabled.end(), focused_);
        int index = found == enabled.end() ? 0 : static_cast<int>(found - enabled.begin());
        if (input && (input->wasKeyPressed(KeyCode::Down) || input->wasKeyPressed(KeyCode::Tab)))
            index = (index + 1) % static_cast<int>(enabled.size());
        if (input && input->wasKeyPressed(KeyCode::Up))
            index = (index + static_cast<int>(enabled.size()) - 1) % static_cast<int>(enabled.size());
        focused_ = enabled[index];
    }
    else focused_.clear();
    buttons_.clear();
}
bool GameUi::fail(const char* message) { error_ = message; return false; }
bool GameUi::rectangle(float x, float y, float width, float height, glm::vec4 color)
{
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(width) || !std::isfinite(height)
        || x < 0 || y < 0 || width <= 0 || height <= 0 || x + width > 1280 || y + height > 720)
        return fail("UI rectangle must fit the 1280x720 reference canvas");
    if (quads_.size() >= 16384) return fail("UI frame geometry limit exceeded");
    quads_.push_back({x, y, width, height, color});
    return true;
}
bool GameUi::panel(float x, float y, float width, float height)
{
    error_.clear();
    return rectangle(x, y, width, height, {0.035F, 0.05F, 0.08F, 0.96F});
}
bool GameUi::text(std::string_view value, float x, float y, float scale, glm::vec4 color)
{
    if (value.size() > 128 || !std::isfinite(scale) || scale < 1 || scale > 6
        || !std::isfinite(x) || !std::isfinite(y) || x < 0 || y < 0 || y + 7 * scale > 720)
        return fail("Invalid UI label (128 characters, scale 1 to 6)");
    const float end = x + (value.empty() ? 0.0F : (static_cast<float>(value.size()) * 6 - 1) * scale);
    if (end > 1280) return fail("UI label exceeds the reference canvas");
    for (char c : value)
    {
        const auto rows = glyph(c);
        for (int row = 0; row < 7; ++row)
            for (int column = 0; column < 5;)
            {
                if ((rows[row] & (16 >> column)) == 0) { ++column; continue; }
                const auto first = column;
                while (column < 5 && (rows[row] & (16 >> column))) ++column;
                if (!rectangle(x + first * scale, y + row * scale,
                    (column - first) * scale, scale, color)) return false;
            }
        x += 6 * scale;
    }
    return true;
}
bool GameUi::label(std::string_view value, float x, float y, float scale)
{
    error_.clear();
    if (labels_.size() >= 128) return fail("UI frame label limit exceeded");
    if (!text(value, x, y, scale, {0.92F, 0.95F, 1, 1})) return false;
    labels_.emplace_back(value);
    return true;
}
bool GameUi::button(std::string id, std::string_view value, float x, float y, float width, float height, bool enabled)
{
    error_.clear();
    if (id.empty() || id.size() > 128 || buttons_.size() >= 64)
        return fail("Invalid UI button ID or button limit exceeded");
    for (const auto& item : buttons_) if (item.id == id) return fail("Duplicate UI button ID in a frame");
    const float scale = 3;
    if (value.size() > 64 || width < 24 || height < 32 || value.size() * 6 * scale > width - 16)
        return fail("UI button label does not fit");
    const bool hover = input_ && input_->hasUiPointer()
        && input_->uiPointerX() * 1280 >= x && input_->uiPointerX() * 1280 < x + width
        && input_->uiPointerY() * 720 >= y && input_->uiPointerY() * 720 < y + height;
    if (enabled && focused_.empty()) focused_ = id;
    if (enabled && hover && input_->wasMouseButtonPressed(MouseButton::Left)) focused_ = id;
    const bool focus = focused_ == id;
    const glm::vec4 border = !enabled ? glm::vec4{0.18F,0.21F,0.26F,1}
        : focus ? glm::vec4{0.24F,0.65F,1,1} : glm::vec4{0.29F,0.36F,0.46F,1};
    if (!rectangle(x, y, width, height, border)
        || !rectangle(x + 2, y + 2, width - 4, height - 4,
            hover && enabled ? glm::vec4{0.17F,0.29F,0.43F,1} : glm::vec4{0.09F,0.14F,0.21F,1})
        || !text(value, x + 12, y + (height - 21) / 2, scale,
            enabled ? glm::vec4{1,1,1,1} : glm::vec4{0.4F,0.44F,0.5F,1})) return false;
    labels_.emplace_back(value);
    buttons_.push_back({id, enabled});
    const bool activated = enabled && input_ && !consumed_
        && ((hover && input_->wasMouseButtonPressed(MouseButton::Left))
            || (focus && input_->wasKeyPressed(KeyCode::Enter)));
    if (activated) consumed_ = true;
    return activated;
}
}
