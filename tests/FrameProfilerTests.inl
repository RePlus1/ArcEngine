#include <Arc/Core/FrameProfiler.h>
#include <Arc/Core/ParallelJobs.h>
#include <Arc/Runtime/Application.h>
#include <Arc/Editor/EditorServices.h>
#include <atomic>
#include <iostream>
#include <sstream>
#include <stdexcept>

TEST_CASE("Frame profiler validates settings and retains bounded chronological history", "[frame-profile]")
{
    using namespace Arc::Core;
    FrameProfiler profile;
    CHECK_FALSE(profile.record({}));
    profile.beginFrame(); profile.finishFrame();
    CHECK(profile.snapshot().frames.empty());
    CHECK_FALSE(profile.configure(true, 0));
    CHECK_FALSE(profile.enabled());
    REQUIRE(profile.configure(true, 10));
    const auto session = profile.snapshot().session;
    CHECK_FALSE(profile.configure(false, std::numeric_limits<double>::quiet_NaN()));
    CHECK(profile.enabled());
    FrameProfileSample invalid; invalid.wallMs = -1;
    CHECK_FALSE(profile.record(invalid));
    invalid.wallMs = 1; invalid.stages[0] = std::numeric_limits<double>::infinity();
    CHECK_FALSE(profile.record(invalid));
    for (std::uint64_t i = 0; i < 300; ++i) {
        FrameProfileSample sample; sample.wallMs = 10;
        sample.backend.gpuMs = 0; sample.backend.gpuFrame = i > 3 ? i - 3 : 0;
        REQUIRE(profile.record(sample));
    }
    const auto data = profile.snapshot();
    REQUIRE(data.frames.size() == 240); REQUIRE(data.hitches.size() == 32);
    CHECK(data.totalFrames == 300); CHECK(data.overwrittenFrames == 60); CHECK(data.overwrittenHitches == 268);
    CHECK(data.frames.front().sequence == 60); CHECK(data.frames.back().sequence == 299);
    CHECK(data.hitches.front().sequence == 268);
    CHECK(data.frames.back().session == session);
    CHECK(data.frames.back().backend.gpuFrame == 296);
    CHECK(data.frames.back().backend.gpuMs == 0);
    CHECK_FALSE(data.frames.back().backend.gpuBudgetBytes.has_value());
    REQUIRE(profile.configure(false));
    CHECK(profile.snapshot().frames.empty());
    REQUIRE(profile.configure(true));
    CHECK(profile.snapshot().session != session);
}

TEST_CASE("Frame profiler distinguishes scheduling hitches unknown timers and invalid GPU values", "[frame-profile]")
{
    using namespace Arc::Core;
    CHECK_FALSE(frameTimerMs(1, 2, 0));
    CHECK_FALSE(frameTimerMs(2, 1, 1000));
    CHECK(frameTimerMs(1, 1, 1000) == 0);
    CHECK(frameTimerMs(100, 1100, 1000000) == 1);
    FrameProfiler profile; REQUIRE(profile.configure(true, 20));
    FrameProfileSample sample; sample.wallMs = 1; sample.intervalMs = 25;
    REQUIRE(profile.record(sample));
    CHECK(profile.snapshot().hitches.size() == 1);
    sample.intervalMs.reset(); REQUIRE(profile.record(sample));
    CHECK_FALSE(profile.snapshot().frames.back().hitch);
    sample.backend.gpuMs = -1;
    CHECK_FALSE(profile.record(sample));
    CHECK(profile.snapshot().totalFrames == 2);
}

TEST_CASE("Frame profiler scopes discard unfinished captures and reject stale scopes", "[frame-profile]")
{
    using namespace Arc::Core;
    FrameProfiler profile; REQUIRE(profile.configure(true));
    {
        FrameCaptureScope frame(profile);
        FrameStageScope stage(&profile, FrameStage::Update);
        profile.clear();
        profile.beginFrame();
    }
    CHECK(profile.active());
    profile.finishFrame();
    REQUIRE(profile.snapshot().frames.size() == 1);
    CHECK(profile.snapshot().frames[0].calls[static_cast<std::size_t>(FrameStage::Update)] == 0);
    CHECK_THROWS_AS(([&] {
        FrameCaptureScope frame(profile);
        throw std::runtime_error("cancel");
    }()), std::runtime_error);
    CHECK_FALSE(profile.active());
    CHECK(profile.snapshot().totalFrames == 1);
    {
        FrameCaptureScope frame(profile);
        FrameCaptureScope nested(profile);
        FrameStageScope update(&profile, FrameStage::Update);
    }
    CHECK(profile.snapshot().totalFrames == 2);
    CHECK(profile.snapshot().frames.back().calls[static_cast<std::size_t>(FrameStage::Update)] == 1);
}

TEST_CASE("Frame profiler observes synchronous job batches without changing completion or errors", "[frame-profile]")
{
    using namespace Arc::Core;
    FrameProfiler first, nested;
    REQUIRE(first.configure(true)); REQUIRE(nested.configure(true));
    std::atomic<unsigned> count{0};
    {
        FrameCaptureScope frame(first); FrameProfileBinding binding(first);
        ParallelJobs::shared().run(1024, 32, [&](std::size_t) { ++count; });
        {
            FrameCaptureScope other(nested); FrameProfileBinding bindOther(nested);
            ParallelJobs::shared().run(1, 32, [&](std::size_t) { ++count; });
        }
        CHECK(activeFrameProfiler == &first);
        CHECK_THROWS(ParallelJobs::shared().run(1024, 32, [](std::size_t i) {
            if (i == 7) throw std::runtime_error("job failure");
        }));
    }
    CHECK(count == 1025); CHECK(activeFrameProfiler == nullptr);
    const auto sample = first.snapshot().frames.back();
    CHECK(sample.jobItems == 2048); CHECK(sample.jobBatches == 2); CHECK(sample.jobGrain == 32);
    CHECK(sample.jobWorkers == ParallelJobs::shared().workerCount());
    if (sample.jobWorkers) CHECK(sample.calls[static_cast<std::size_t>(FrameStage::JobWait)] == 4);
    CHECK(nested.snapshot().frames.back().jobBatches == 1);
}

TEST_CASE("Frame profiler exports numeric CSV with absent GPU columns and restores locale", "[frame-profile]")
{
    using namespace Arc::Core;
    struct Comma final : std::numpunct<char> { char do_decimal_point() const override { return ','; } };
    FrameProfiler profile; REQUIRE(profile.configure(true));
    FrameProfileSample sample; sample.wallMs = 1.5;
    REQUIRE(profile.record(sample));
    std::ostringstream out; const auto locale = std::locale(std::locale::classic(), new Comma);
    out.imbue(locale); REQUIRE(profile.writeCsv(out)); CHECK(out.getloc() == locale);
    CHECK(out.str().find(",1.5,,0,") != std::string::npos);
    CHECK(out.str().find("gpu_frame,cpu_submit_ms,gpu_ms,gpu_memory_bytes,gpu_budget_bytes") != std::string::npos);
    CHECK(out.str().find("nan") == std::string::npos);
    std::ostringstream failed; failed.setstate(std::ios::badbit); CHECK_FALSE(profile.writeCsv(failed));
}

TEST_CASE("Application frame profiling preserves updates renders and shutdown semantics", "[frame-profile]")
{
    struct Delegate final : Arc::Runtime::ApplicationDelegate {
        Arc::Runtime::Application* app = nullptr;
        int fixed = 0, updates = 0, renders = 0, stops = 0;
        bool fail = false;
        bool initialize() override { return true; }
        void processEvents(Arc::Runtime::Application&) override {}
        void fixedUpdate(Arc::Runtime::Duration) override { ++fixed; }
        void update(Arc::Runtime::Duration) override {
            if (fail) throw std::runtime_error("update failed");
            if (++updates == 3) app->requestExit();
        }
        void render() override { ++renders; }
        void shutdown() override { ++stops; }
    };
    using App = Arc::Runtime::Application;
    auto time = App::TimePoint{};
    App app({}, [&] { const auto now = time; time += std::chrono::milliseconds(20); return now; });
    REQUIRE(app.frameProfiler().configure(true));
    Delegate delegate; delegate.app = &app;
    REQUIRE(app.run(delegate) == 0);
    CHECK(delegate.fixed == 3); CHECK(delegate.updates == 3); CHECK(delegate.renders == 2); CHECK(delegate.stops == 1);
    const auto data = app.frameProfiler().snapshot(); REQUIRE(data.frames.size() == 3);
    CHECK_FALSE(data.frames[0].intervalMs.has_value());
    CHECK(data.frames[0].calls[static_cast<std::size_t>(Arc::Core::FrameStage::Events)] == 1);
    CHECK(data.frames[2].calls[static_cast<std::size_t>(Arc::Core::FrameStage::RenderSubmit)] == 0);
    Delegate failure; failure.app = &app; failure.fail = true;
    CHECK_THROWS(app.run(failure)); CHECK(failure.stops == 1); CHECK_FALSE(app.frameProfiler().active());
    CHECK(app.frameProfiler().snapshot().frames.empty());
}

TEST_CASE("Editor runtime profiling isolates play sessions and paused steps", "[frame-profile]")
{
    Arc::Editor::EditorServices services;
    auto& profiler = services.runtimeFrameProfiler(); REQUIRE(profiler.configure(true));
    CHECK_FALSE(services.tickRuntime());
    REQUIRE(services.enterPlayMode());
    REQUIRE(services.tickRuntime());
    REQUIRE(profiler.snapshot().frames.size() == 1);
    const auto session = profiler.snapshot().session;
    REQUIRE(services.pausePlayMode());
    CHECK_FALSE(services.tickRuntime());
    REQUIRE(services.stepPlayMode());
    CHECK(profiler.snapshot().frames.size() == 2);
    REQUIRE(services.stopPlayMode()); CHECK(profiler.snapshot().frames.empty());
    REQUIRE(services.enterPlayMode()); REQUIRE(services.tickRuntime());
    CHECK(profiler.snapshot().session != session);
    services.closeProject(); CHECK(profiler.snapshot().frames.empty());
}

TEST_CASE("Frame profiling collection overhead stays within the declared per-frame budget", "[.frame-profile-performance]")
{
    using namespace Arc::Core;
    FrameProfiler profile;
    std::vector<double> off, on;
    off.reserve(50); on.reserve(50);
    for (int round = 0; round < 50; ++round) {
        for (bool enabled : {false, true}) {
            REQUIRE(profile.configure(enabled));
            const auto start = FrameProfiler::Clock::now();
            for (int i = 0; i < 1000; ++i) {
                FrameCaptureScope frame(profile); FrameProfileBinding binding(profile);
                for (const auto stage : {FrameStage::Events, FrameStage::FixedUpdate, FrameStage::Update,
                    FrameStage::Snapshot, FrameStage::RenderSubmit, FrameStage::PresentWait}) {
                    FrameStageScope scope(&profile, stage);
                }
            }
            (enabled ? on : off).push_back(FrameProfiler::milliseconds(FrameProfiler::Clock::now() - start) / 1000);
        }
    }
    std::ranges::sort(off); std::ranges::sort(on);
    std::cout << "frame-profile overhead off_p95_ms=" << off[47] << " on_p95_ms=" << on[47]
        << " extra_p95_ms=" << on[47] - off[47] << '\n';
#ifdef NDEBUG
    CHECK(on[47] - off[47] < 0.020);
#else
    CHECK(on[47] - off[47] < 0.250);
#endif
    CHECK(profile.snapshot().frames.size() == FrameProfiler::historyCapacity);
}
