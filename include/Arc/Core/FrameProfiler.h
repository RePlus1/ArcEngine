#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <locale>
#include <memory>
#include <optional>
#include <ostream>
#include <thread>
#include <vector>

namespace Arc::Core
{
enum class FrameStage : std::size_t
{
    Events, FixedUpdate, Update, Snapshot, RenderSubmit, PresentWait, JobWait, Count
};
inline constexpr std::array frameStageNames{
    "events_ms", "fixed_update_ms", "update_ms", "snapshot_ms",
    "render_submit_ms", "present_wait_ms", "job_wait_ms"};

// Backend counters may refer to an older frame. Never join them to a CPU
// sample by array position, or interpret an unavailable counter as zero.
struct FrameBackendMetrics
{
    std::optional<std::uint64_t> gpuFrame;
    std::optional<double> cpuSubmitMs, gpuMs;
    std::optional<std::uint64_t> gpuMemoryBytes, gpuBudgetBytes;
    std::optional<std::uint64_t> textureEstimateBytes, renderTargetEstimateBytes;
    std::uint32_t drawCalls = 0;
    std::uint64_t triangles = 0;
};

inline std::optional<double> frameTimerMs(std::int64_t begin, std::int64_t end, std::int64_t frequency)
{
    if (frequency <= 0 || end < begin) return {};
    const double value = (static_cast<double>(end) - static_cast<double>(begin)) * 1000.0 / frequency;
    return std::isfinite(value) && value >= 0 ? std::optional{value} : std::nullopt;
}

struct FrameProfileSample
{
    std::uint64_t sequence = 0, session = 0;
    double wallMs = 0;
    std::optional<double> intervalMs;
    std::array<double, static_cast<std::size_t>(FrameStage::Count)> stages{};
    std::array<std::uint32_t, static_cast<std::size_t>(FrameStage::Count)> calls{};
    FrameBackendMetrics backend;
    std::uint64_t jobItems = 0, jobBatches = 0;
    std::size_t jobWorkers = 0, jobGrain = 0;
    bool hitch = false;
};

struct FrameProfileSnapshot
{
    bool enabled = false;
    double hitchThresholdMs = 33.333333;
    std::uint64_t session = 0, totalFrames = 0, overwrittenFrames = 0, overwrittenHitches = 0;
    unsigned hardwareThreads = 0;
    std::vector<FrameProfileSample> frames, hitches;
};

// Owner-thread only, for either a host loop or a renderer. No global Scene,
// Qt types, GPU handles or per-frame allocations. Snapshot copies are explicit.
class FrameProfiler final
{
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::size_t historyCapacity = 240, hitchCapacity = 32;
    FrameProfiler() = default;
    FrameProfiler(const FrameProfiler&) = delete;
    FrameProfiler& operator=(const FrameProfiler&) = delete;

    bool configure(bool enabled, double hitchThresholdMs = 33.333333)
    {
        if (!std::isfinite(hitchThresholdMs) || hitchThresholdMs <= 0) return false;
        if (enabled && !storage_) storage_ = std::make_unique<Storage>();
        if (enabled_ != enabled) clear();
        enabled_ = enabled;
        threshold_ = hitchThresholdMs;
        return true;
    }
    [[nodiscard]] bool enabled() const noexcept { return enabled_; }
    [[nodiscard]] bool active() const noexcept { return enabled_ && active_; }
    [[nodiscard]] std::uint64_t token() const noexcept { return token_; }
    void clear() noexcept
    {
        ++session_; ++token_; active_ = false; previousStart_.reset();
        total_ = hitchTotal_ = 0;
    }
    void cancelFrame() noexcept { active_ = false; previousStart_.reset(); ++token_; }
    void beginFrame()
    {
        if (!enabled_ || active_) return;
        start_ = Clock::now();
        current_ = {};
        if (previousStart_) current_.intervalMs = milliseconds(start_ - *previousStart_);
        previousStart_ = start_;
        ++token_; active_ = true;
    }
    void addStage(FrameStage stage, double ms) noexcept
    {
        const auto index = static_cast<std::size_t>(stage);
        if (!active() || index >= current_.stages.size() || !std::isfinite(ms) || ms < 0) return;
        current_.stages[index] += ms; ++current_.calls[index];
    }
    void addJobBatch(std::size_t items, std::size_t grain, std::size_t workers) noexcept
    {
        if (!active()) return;
        current_.jobItems += items; ++current_.jobBatches;
        current_.jobGrain = grain;
        current_.jobWorkers = std::max(current_.jobWorkers, workers);
    }
    void finishFrame(FrameBackendMetrics backend = {})
    {
        if (!active()) return;
        current_.wallMs = milliseconds(Clock::now() - start_);
        current_.backend = std::move(backend);
        active_ = false; ++token_;
        record(current_);
    }
    // Also accepts host-provided durations, allowing deterministic replay of
    // measurements and testing retention without sleeping or a graphics device.
    bool record(FrameProfileSample sample)
    {
        if (!enabled_ || !valid(sample)) return false;
        sample.sequence = total_;
        sample.session = session_;
        sample.hitch = sample.wallMs >= threshold_ || sample.intervalMs.value_or(0) >= threshold_;
        storage_->frames[total_++ % historyCapacity] = sample;
        if (sample.hitch) storage_->hitches[hitchTotal_++ % hitchCapacity] = sample;
        return true;
    }
    [[nodiscard]] FrameProfileSnapshot snapshot() const
    {
        FrameProfileSnapshot result;
        result.enabled = enabled_; result.hitchThresholdMs = threshold_; result.session = session_;
        result.totalFrames = total_; result.hardwareThreads = std::thread::hardware_concurrency();
        result.overwrittenFrames = total_ > historyCapacity ? total_ - historyCapacity : 0;
        result.overwrittenHitches = hitchTotal_ > hitchCapacity ? hitchTotal_ - hitchCapacity : 0;
        if (storage_) {
            copy(storage_->frames, total_, result.frames);
            copy(storage_->hitches, hitchTotal_, result.hitches);
        }
        return result;
    }
    // Numeric, stable columns; absent GPU values remain empty. I/O occurs only
    // on explicit export. The caller selects the path and handles stream errors.
    bool writeCsv(std::ostream& out) const
    {
        const auto locale = out.getloc(); out.imbue(std::locale::classic());
        out << "session,sequence,wall_ms,interval_ms,hitch";
        for (const auto* name : frameStageNames) out << ',' << name;
        out << ",job_items,job_batches,job_workers,job_grain,gpu_frame,cpu_submit_ms,gpu_ms,gpu_memory_bytes,gpu_budget_bytes,texture_estimate_bytes,render_target_estimate_bytes,draw_calls,triangles\n";
        const auto optional = [&out](const auto& value) { out << ','; if (value) out << *value; };
        const auto data = snapshot();
        for (const auto& frame : data.frames) {
            out << frame.session << ',' << frame.sequence << ',' << frame.wallMs;
            optional(frame.intervalMs); out << ',' << frame.hitch;
            for (const auto ms : frame.stages) out << ',' << ms;
            out << ',' << frame.jobItems << ',' << frame.jobBatches << ',' << frame.jobWorkers << ',' << frame.jobGrain;
            optional(frame.backend.gpuFrame); optional(frame.backend.cpuSubmitMs); optional(frame.backend.gpuMs);
            optional(frame.backend.gpuMemoryBytes); optional(frame.backend.gpuBudgetBytes);
            optional(frame.backend.textureEstimateBytes); optional(frame.backend.renderTargetEstimateBytes);
            out << ',' << frame.backend.drawCalls << ',' << frame.backend.triangles << '\n';
        }
        out.imbue(locale);
        return static_cast<bool>(out);
    }
    template<class Duration> static double milliseconds(Duration value)
    { return std::chrono::duration<double, std::milli>(value).count(); }

private:
    struct Storage { std::array<FrameProfileSample, historyCapacity> frames; std::array<FrameProfileSample, hitchCapacity> hitches; };
    template<std::size_t N> static void copy(const std::array<FrameProfileSample, N>& source,
        std::uint64_t count, std::vector<FrameProfileSample>& target)
    {
        const auto begin = count > N ? count - N : 0;
        target.reserve(static_cast<std::size_t>(count - begin));
        for (auto i = begin; i < count; ++i) target.push_back(source[i % N]);
    }
    static bool valid(const FrameProfileSample& sample)
    {
        const auto duration = [](double ms) { return std::isfinite(ms) && ms >= 0; };
        return duration(sample.wallMs) && (!sample.intervalMs || duration(*sample.intervalMs))
            && std::all_of(sample.stages.begin(), sample.stages.end(), duration)
            && (!sample.backend.cpuSubmitMs || duration(*sample.backend.cpuSubmitMs))
            && (!sample.backend.gpuMs || duration(*sample.backend.gpuMs));
    }
    std::unique_ptr<Storage> storage_;
    bool enabled_ = false, active_ = false;
    double threshold_ = 33.333333;
    std::uint64_t session_ = 0, token_ = 0, total_ = 0, hitchTotal_ = 0;
    Clock::time_point start_{};
    std::optional<Clock::time_point> previousStart_;
    FrameProfileSample current_;
};

inline thread_local FrameProfiler* activeFrameProfiler = nullptr;

class FrameProfileBinding final
{
public:
    explicit FrameProfileBinding(FrameProfiler& profiler) : previous_(activeFrameProfiler)
    { activeFrameProfiler = profiler.active() ? &profiler : previous_; }
    ~FrameProfileBinding() { activeFrameProfiler = previous_; }
    FrameProfileBinding(const FrameProfileBinding&) = delete;
    FrameProfileBinding& operator=(const FrameProfileBinding&) = delete;
private:
    FrameProfiler* previous_;
};

class FrameStageScope final
{
public:
    FrameStageScope(FrameProfiler* profiler, FrameStage stage) : profiler_(profiler), stage_(stage)
    {
        if (profiler_ && profiler_->active()) { token_ = profiler_->token(); start_ = FrameProfiler::Clock::now(); }
        else profiler_ = nullptr;
    }
    ~FrameStageScope()
    {
        if (profiler_ && token_ == profiler_->token())
            profiler_->addStage(stage_, FrameProfiler::milliseconds(FrameProfiler::Clock::now() - start_));
    }
    FrameStageScope(const FrameStageScope&) = delete;
    FrameStageScope& operator=(const FrameStageScope&) = delete;
private:
    FrameProfiler* profiler_;
    FrameStage stage_;
    std::uint64_t token_ = 0;
    FrameProfiler::Clock::time_point start_{};
};

// Use for a complete synchronous host tick. Nested ticks don't finish an
// outer capture; exception paths discard only the unfinished frame.
class FrameCaptureScope final
{
public:
    explicit FrameCaptureScope(FrameProfiler& profiler)
        : profiler_(profiler), owns_(!profiler.active()), exceptions_(std::uncaught_exceptions())
    { profiler_.beginFrame(); token_ = profiler_.token(); }
    ~FrameCaptureScope()
    {
        if (!owns_ || token_ != profiler_.token()) return;
        if (std::uncaught_exceptions() > exceptions_) profiler_.cancelFrame();
        else profiler_.finishFrame();
    }
    FrameCaptureScope(const FrameCaptureScope&) = delete;
    FrameCaptureScope& operator=(const FrameCaptureScope&) = delete;
private:
    FrameProfiler& profiler_;
    bool owns_;
    int exceptions_;
    std::uint64_t token_ = 0;
};
}
