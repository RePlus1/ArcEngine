#include <Arc/Runtime/Application.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace Arc::Runtime
{
Application::Application(ApplicationConfig config, TimeSource timeSource)
    : config_(config), timeSource_(std::move(timeSource))
{
    if (config_.fixedTimeStep <= Duration::zero())
        throw std::invalid_argument("Application fixed time step must be positive");
    if (config_.maxFrameDelta < Duration::zero())
        throw std::invalid_argument("Application maximum frame delta cannot be negative");
    if (config_.maxFixedUpdatesPerFrame == 0)
        throw std::invalid_argument("Application must allow at least one fixed update per frame");
    if (!timeSource_)
        throw std::invalid_argument("Application requires a time source");
}

int Application::run(ApplicationDelegate& delegate)
{
    if (running_)
        throw std::logic_error("Application is already running");

    exitRequested_ = false;
    exitCode_ = 0;
    frameProfiler_.clear();
    if (!delegate.initialize())
        return 1;

    running_ = true;
    Duration accumulator = Duration::zero();
    TimePoint previousTime = timeSource_();

    try
    {
        while (!exitRequested_)
        {
            frameProfiler_.beginFrame();
            Core::FrameProfileBinding profileBinding(frameProfiler_);
            {
                Core::FrameStageScope events(&frameProfiler_, Core::FrameStage::Events);
                input_.beginFrame();
                delegate.processEvents(*this);

                Event event;
                while (eventQueue_.poll(event))
                {
                    input_.handleEvent(event);
                    if (std::holds_alternative<QuitRequestedEvent>(event))
                        requestExit();
                    delegate.onEvent(event);
                }
            }
            if (exitRequested_) {
                frameProfiler_.finishFrame();
                break;
            }

            const TimePoint currentTime = timeSource_();
            Duration frameDelta = currentTime >= previousTime
                ? currentTime - previousTime
                : Duration::zero();
            previousTime = currentTime;
            frameDelta = std::min(frameDelta, config_.maxFrameDelta);
            accumulator += frameDelta;

            std::size_t fixedUpdateCount = 0;
            while (accumulator >= config_.fixedTimeStep
                && fixedUpdateCount < config_.maxFixedUpdatesPerFrame)
            {
                Core::FrameStageScope fixed(&frameProfiler_, Core::FrameStage::FixedUpdate);
                delegate.fixedUpdate(config_.fixedTimeStep);
                accumulator -= config_.fixedTimeStep;
                ++fixedUpdateCount;
            }

            if (accumulator >= config_.fixedTimeStep)
                accumulator = Duration(std::fmod(
                    accumulator.count(),
                    config_.fixedTimeStep.count()));

            {
                Core::FrameStageScope update(&frameProfiler_, Core::FrameStage::Update);
                delegate.update(frameDelta);
            }
            if (!exitRequested_) {
                Core::FrameStageScope render(&frameProfiler_, Core::FrameStage::RenderSubmit);
                delegate.render();
            }
            frameProfiler_.finishFrame();
        }
    }
    catch (...)
    {
        frameProfiler_.cancelFrame();
        running_ = false;
        delegate.shutdown();
        throw;
    }

    running_ = false;
    delegate.shutdown();
    return exitCode_;
}

void Application::postEvent(Event event)
{
    eventQueue_.push(std::move(event));
}

void Application::requestExit(const int exitCode) noexcept
{
    exitRequested_ = true;
    exitCode_ = exitCode;
}
}
