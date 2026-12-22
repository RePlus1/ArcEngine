#include <Arc/Core/Uuid.h>
#include <Arc/Runtime/InputMapping.h>

#include <catch2/catch_test_macros.hpp>

#include <fstream>

namespace
{
struct MappingFile
{
    std::filesystem::path path = std::filesystem::temp_directory_path()
        / ("arc-input-" + Arc::Core::Uuid::generate().toString() + ".json");
    ~MappingFile() { std::error_code ec; std::filesystem::remove(path, ec); }
    void write(const std::string& text) const { std::ofstream(path) << text; }
};
}

TEST_CASE("Mapped actions aggregate bindings and release on focus loss", "[input][mapping]")
{
    using namespace Arc::Runtime;
    auto mapping = InputMapping::defaults();
    InputState input;
    input.beginFrame();
    input.handleEvent(KeyPressedEvent{KeyCode::D});
    REQUIRE(mapping.action("MoveRight", input).pressed);
    REQUIRE(mapping.axis("MoveX", input) == 1);
    input.beginFrame();
    input.handleEvent(KeyPressedEvent{KeyCode::Right});
    REQUIRE_FALSE(mapping.action("MoveRight", input).pressed);
    input.handleEvent(KeyReleasedEvent{KeyCode::D});
    REQUIRE(mapping.action("MoveRight", input).down);
    REQUIRE_FALSE(mapping.action("MoveRight", input).released);
    input.beginFrame();
    input.handleEvent(KeyPressedEvent{KeyCode::A});
    REQUIRE(mapping.axis("MoveX", input) == 0);
    input.handleEvent(WindowFocusLostEvent{});
    REQUIRE_FALSE(mapping.action("MoveRight", input).down);
    REQUIRE(mapping.action("MoveRight", input).released);
    input.beginFrame();
    REQUIRE_FALSE(mapping.action("MoveRight", input).released);
    REQUIRE_FALSE(mapping.action("unknown", input).down);
    REQUIRE(mapping.axis("unknown", input) == 0);
}

TEST_CASE("Mapped actions retain same-frame taps and mouse transitions", "[input][mapping]")
{
    using namespace Arc::Runtime;
    const auto mapping = InputMapping::defaults();
    InputState input;
    input.beginFrame();
    input.handleEvent(KeyPressedEvent{KeyCode::Space});
    input.handleEvent(KeyReleasedEvent{KeyCode::Space});
    REQUIRE(mapping.action("Reset", input).pressed);
    REQUIRE(mapping.action("Reset", input).released);
    REQUIRE_FALSE(mapping.action("Reset", input).down);
    input.handleEvent(MouseButtonPressedEvent{MouseButton::Left});
    REQUIRE(mapping.action("Turn", input).pressed);
    input.beginFrame();
    REQUIRE(mapping.action("Turn", input).down);
    REQUIRE_FALSE(mapping.action("Turn", input).pressed);
    input.handleEvent(WindowFocusLostEvent{});
    REQUIRE(mapping.action("Turn", input).released);
}

TEST_CASE("Input mapping validates project files transactionally", "[input][mapping]")
{
    using namespace Arc::Runtime;
    MappingFile file;
    auto mapping = InputMapping::defaults();
    std::string error;
    REQUIRE(mapping.load(file.path, error));
    file.write(R"({"version":1,"actions":{"Go":["J","MouseRight"],"Back":["K"]},
        "axes":{"Horizontal":{"negative":"Back","positive":"Go"}}})");
    REQUIRE(mapping.load(file.path, error));
    InputState input;
    input.handleEvent(KeyPressedEvent{KeyCode::J});
    REQUIRE(mapping.action("Go", input).down);
    REQUIRE(mapping.axis("Horizontal", input) == 1);
    for (const auto* invalid : {
        R"({"version":2,"actions":{},"axes":{}})",
        R"({"version":1,"actions":{"Go":["Bogus"]},"axes":{}})",
        R"({"version":1,"actions":{"Go":[]},"axes":{}})",
        R"({"version":1,"actions":{"Go":["J"]},"axes":{"X":{"negative":"Missing","positive":"Go"}}})",
        R"({"version":1,"actions":{"Go":["J"],"Go":["K"]},"axes":{}})",
        R"({"version":1.5,"actions":{},"axes":{}})",
        "{"})
    {
        file.write(invalid);
        REQUIRE_FALSE(mapping.load(file.path, error));
        REQUIRE_FALSE(error.empty());
        REQUIRE(mapping.action("Go", input).down);
    }
    file.write(std::string(65537, ' '));
    REQUIRE_FALSE(mapping.load(file.path, error));
}
