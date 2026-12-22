#pragma once

#include <Arc/Runtime/Event.h>
#include <Arc/Runtime/InputState.h>
#include <Arc/Core/FrameProfiler.h>

#include <chrono>
#include <cstddef>
#include <functional>

namespace Arc::Runtime
{
using Duration = std::chrono::duration<double>;

struct ApplicationConfig
{
    Duration fixedTimeStep{1.0 / 60.0};
    Duration maxFrameDelta{0.25};
    std::size_t maxFixedUpdatesPerFrame = 8;
};

class Application;

class ApplicationDelegate
{
public:
    virtual ~ApplicationDelegate() = default;

    [[nodiscard]] virtual bool initialize() = 0;
    virtual void processEvents(Application& application) = 0;
    virtual void onEvent(const Event& event) { static_cast<void>(event); }
    virtual void fixedUpdate(Duration timeStep) = 0;
    virtual void update(Duration frameDelta) = 0;
    virtual void render() = 0;
    virtual void shutdown() = 0;
};

class Application final
{
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;
    using TimeSource = std::function<TimePoint()>;

    explicit Application(
        ApplicationConfig config = {},
        TimeSource timeSource = Clock::now);

    [[nodiscard]] int run(ApplicationDelegate& delegate);
    void requestExit(int exitCode = 0) noexcept;
    void postEvent(Event event);
    void resetInput() noexcept { input_ = {}; eventQueue_.clear(); }

    [[nodiscard]] bool isRunning() const noexcept { return running_; }
    [[nodiscard]] const ApplicationConfig& config() const noexcept { return config_; }
    [[nodiscard]] const InputState& input() const noexcept { return input_; }
    [[nodiscard]] Core::FrameProfiler& frameProfiler() noexcept { return frameProfiler_; }
    [[nodiscard]] const Core::FrameProfiler& frameProfiler() const noexcept { return frameProfiler_; }

private:
    ApplicationConfig config_;
    TimeSource timeSource_;
    EventQueue eventQueue_;
    InputState input_;
    Core::FrameProfiler frameProfiler_;
    bool running_ = false;
    bool exitRequested_ = false;
    int exitCode_ = 0;
};
}
