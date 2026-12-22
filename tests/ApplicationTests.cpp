#include <Arc/Runtime/Application.h>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <utility>
#include <vector>

namespace
{
using namespace std::chrono_literals;

class RecordingDelegate final : public Arc::Runtime::ApplicationDelegate
{
public:
    bool initialize() override
    {
        initialized = true;
        return initializeResult;
    }

    void processEvents(Arc::Runtime::Application& application) override
    {
        ++eventCount;
        if (postKeyEvent && eventCount == 1)
        {
            application.postEvent(Arc::Runtime::KeyPressedEvent{
                Arc::Runtime::KeyCode::W,
                false});
        }
        if (exitDuringEvents)
            application.requestExit(requestedExitCode);
    }

    void onEvent(const Arc::Runtime::Event& event) override
    {
        ++dispatchedEventCount;
        receivedKeyEvent = std::holds_alternative<Arc::Runtime::KeyPressedEvent>(event);
    }

    void fixedUpdate(const Arc::Runtime::Duration timeStep) override
    {
        ++fixedUpdateCount;
        fixedSteps.push_back(timeStep);
    }

    void update(const Arc::Runtime::Duration frameDelta) override
    {
        ++updateCount;
        frameDeltas.push_back(frameDelta);
        if (application != nullptr)
        {
            observedKeyPress = application->input().wasKeyPressed(
                Arc::Runtime::KeyCode::W);
        }
        if (updateCount >= updatesBeforeExit && application != nullptr)
            application->requestExit(requestedExitCode);
    }

    void render() override
    {
        ++renderCount;
    }

    void shutdown() override
    {
        shutDown = true;
    }

    Arc::Runtime::Application* application = nullptr;
    bool initializeResult = true;
    bool exitDuringEvents = false;
    bool postKeyEvent = false;
    bool initialized = false;
    bool shutDown = false;
    bool receivedKeyEvent = false;
    bool observedKeyPress = false;
    int requestedExitCode = 0;
    std::size_t updatesBeforeExit = 1;
    std::size_t eventCount = 0;
    std::size_t dispatchedEventCount = 0;
    std::size_t fixedUpdateCount = 0;
    std::size_t updateCount = 0;
    std::size_t renderCount = 0;
    std::vector<Arc::Runtime::Duration> fixedSteps;
    std::vector<Arc::Runtime::Duration> frameDeltas;
};

Arc::Runtime::Application::TimeSource timeline(
    std::vector<Arc::Runtime::Application::TimePoint> points)
{
    return [points = std::move(points), index = std::size_t{0}]() mutable {
        if (index >= points.size())
            return points.back();
        return points[index++];
    };
}
}

TEST_CASE("Application runs fixed updates from an injected clock", "[application]")
{
    using Clock = Arc::Runtime::Application::Clock;
    const Clock::time_point start{};
    Arc::Runtime::ApplicationConfig config;
    config.fixedTimeStep = 100ms;
    config.maxFrameDelta = 500ms;

    Arc::Runtime::Application application(
        config,
        timeline({start, start + 50ms, start + 110ms}));
    RecordingDelegate delegate;
    delegate.application = &application;
    delegate.updatesBeforeExit = 2;

    REQUIRE(application.run(delegate) == 0);
    REQUIRE(delegate.initialized);
    REQUIRE(delegate.shutDown);
    REQUIRE(delegate.eventCount == 2);
    REQUIRE(delegate.updateCount == 2);
    REQUIRE(delegate.renderCount == 1);
    REQUIRE(delegate.fixedUpdateCount == 1);
    REQUIRE(delegate.fixedSteps.front() == Arc::Runtime::Duration(100ms));
}

TEST_CASE("Application caps fixed catch-up work after a long frame", "[application]")
{
    using Clock = Arc::Runtime::Application::Clock;
    const Clock::time_point start{};
    Arc::Runtime::ApplicationConfig config;
    config.fixedTimeStep = 100ms;
    config.maxFrameDelta = 500ms;
    config.maxFixedUpdatesPerFrame = 3;

    Arc::Runtime::Application application(
        config,
        timeline({start, start + 2s}));
    RecordingDelegate delegate;
    delegate.application = &application;

    REQUIRE(application.run(delegate) == 0);
    REQUIRE(delegate.fixedUpdateCount == 3);
    REQUIRE(delegate.frameDeltas.front() == Arc::Runtime::Duration(500ms));
}

TEST_CASE("Application can exit from event processing with a status", "[application]")
{
    Arc::Runtime::Application application;
    RecordingDelegate delegate;
    delegate.exitDuringEvents = true;
    delegate.requestedExitCode = 7;

    REQUIRE(application.run(delegate) == 7);
    REQUIRE(delegate.shutDown);
    REQUIRE(delegate.updateCount == 0);
    REQUIRE(delegate.renderCount == 0);
}

TEST_CASE("Application reports initialization failure without entering the loop", "[application]")
{
    Arc::Runtime::Application application;
    RecordingDelegate delegate;
    delegate.initializeResult = false;

    REQUIRE(application.run(delegate) == 1);
    REQUIRE(delegate.initialized);
    REQUIRE_FALSE(delegate.shutDown);
    REQUIRE(delegate.eventCount == 0);
}

TEST_CASE("Application updates input before the frame update", "[application][input]")
{
    Arc::Runtime::Application application;
    RecordingDelegate delegate;
    delegate.application = &application;
    delegate.postKeyEvent = true;

    REQUIRE(application.run(delegate) == 0);
    REQUIRE(delegate.dispatchedEventCount == 1);
    REQUIRE(delegate.receivedKeyEvent);
    REQUIRE(delegate.observedKeyPress);
    REQUIRE(application.input().isKeyDown(Arc::Runtime::KeyCode::W));
}
