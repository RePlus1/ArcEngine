#include <Arc/Runtime/Event.h>
#include <Arc/Runtime/InputState.h>

#include <catch2/catch_test_macros.hpp>

TEST_CASE("EventQueue preserves event order", "[events]")
{
    Arc::Runtime::EventQueue queue;
    queue.emplace<Arc::Runtime::KeyPressedEvent>(Arc::Runtime::KeyCode::A, false);
    queue.emplace<Arc::Runtime::WindowResizedEvent>(1280U, 720U);

    Arc::Runtime::Event event;
    REQUIRE(queue.size() == 2);
    REQUIRE(queue.poll(event));
    REQUIRE(std::holds_alternative<Arc::Runtime::KeyPressedEvent>(event));
    REQUIRE(queue.poll(event));
    REQUIRE(std::get<Arc::Runtime::WindowResizedEvent>(event).width == 1280U);
    REQUIRE_FALSE(queue.poll(event));
}

TEST_CASE("InputState distinguishes press hold and release", "[input]")
{
    Arc::Runtime::InputState input;
    input.beginFrame();
    input.handleEvent(Arc::Runtime::KeyPressedEvent{Arc::Runtime::KeyCode::W, false});

    REQUIRE(input.isKeyDown(Arc::Runtime::KeyCode::W));
    REQUIRE(input.wasKeyPressed(Arc::Runtime::KeyCode::W));
    REQUIRE_FALSE(input.wasKeyReleased(Arc::Runtime::KeyCode::W));

    input.beginFrame();
    REQUIRE(input.isKeyDown(Arc::Runtime::KeyCode::W));
    REQUIRE_FALSE(input.wasKeyPressed(Arc::Runtime::KeyCode::W));

    input.handleEvent(Arc::Runtime::KeyPressedEvent{Arc::Runtime::KeyCode::W, true});
    REQUIRE_FALSE(input.wasKeyPressed(Arc::Runtime::KeyCode::W));

    input.handleEvent(Arc::Runtime::KeyReleasedEvent{Arc::Runtime::KeyCode::W});
    REQUIRE_FALSE(input.isKeyDown(Arc::Runtime::KeyCode::W));
    REQUIRE(input.wasKeyReleased(Arc::Runtime::KeyCode::W));
}

TEST_CASE("InputState accumulates mouse motion and wheel per frame", "[input]")
{
    Arc::Runtime::InputState input;
    input.beginFrame();
    input.handleEvent(Arc::Runtime::MouseMovedEvent{10.0F, 20.0F, 3.0F, 4.0F});
    input.handleEvent(Arc::Runtime::MouseMovedEvent{12.0F, 18.0F, 2.0F, -2.0F});
    input.handleEvent(Arc::Runtime::MouseWheelEvent{1.0F, -1.0F});

    REQUIRE(input.mouseX() == 12.0F);
    REQUIRE(input.mouseY() == 18.0F);
    REQUIRE(input.mouseDeltaX() == 5.0F);
    REQUIRE(input.mouseDeltaY() == 2.0F);
    REQUIRE(input.wheelX() == 1.0F);
    REQUIRE(input.wheelY() == -1.0F);

    input.beginFrame();
    REQUIRE(input.mouseDeltaX() == 0.0F);
    REQUIRE(input.mouseDeltaY() == 0.0F);
    REQUIRE(input.wheelY() == 0.0F);
}

TEST_CASE("Losing focus releases held input", "[input]")
{
    Arc::Runtime::InputState input;
    input.beginFrame();
    input.handleEvent(Arc::Runtime::KeyPressedEvent{Arc::Runtime::KeyCode::A, false});
    input.handleEvent(Arc::Runtime::MouseButtonPressedEvent{Arc::Runtime::MouseButton::Left});
    input.handleEvent(Arc::Runtime::WindowFocusLostEvent{});

    REQUIRE_FALSE(input.isKeyDown(Arc::Runtime::KeyCode::A));
    REQUIRE(input.wasKeyReleased(Arc::Runtime::KeyCode::A));
    REQUIRE_FALSE(input.isMouseButtonDown(Arc::Runtime::MouseButton::Left));
    REQUIRE(input.wasMouseButtonReleased(Arc::Runtime::MouseButton::Left));
}
