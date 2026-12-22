#pragma once

#include <Arc/Core/FrameProfiler.h>

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace Arc::Core
{
// One synchronous batch in flight, shared by CPU rendering and animation.
// Callers own distinct output slots and publish their results after the join.
class ParallelJobs final
{
public:
    static ParallelJobs& shared()
    {
        static ParallelJobs pool;
        return pool;
    }

    [[nodiscard]] std::size_t workerCount() const noexcept { return workers_.size(); }

    template<class Job>
    void run(std::size_t count, std::size_t grain, const Job& job)
    {
        grain = std::max(grain, std::size_t{1});
        if (activeFrameProfiler) activeFrameProfiler->addJobBatch(count, grain,
            count > grain && !inJob_ ? workers_.size() : 0);
        if (workers_.empty() || count <= grain || inJob_) {
            for (std::size_t i = 0; i < count; ++i) job(i);
            return;
        }

        std::unique_lock batch(batchMutex_, std::defer_lock);
        {
            FrameStageScope wait(activeFrameProfiler, FrameStage::JobWait);
            batch.lock();
        }
        {
            const std::lock_guard lock(mutex_);
            job_ = &job;
            invoke_ = [](const void* input, std::size_t index) {
                (*static_cast<const Job*>(input))(index);
            };
            count_ = count;
            grain_ = grain;
            next_ = 0;
            error_ = {};
            pendingWorkers_ = workers_.size();
            ++generation_;
        }
        available_.notify_all();
        work();
        std::unique_lock lock(mutex_);
        {
            FrameStageScope wait(activeFrameProfiler, FrameStage::JobWait);
            done_.wait(lock, [&] { return pendingWorkers_ == 0; });
        }
        job_ = nullptr;
        if (error_) std::rethrow_exception(error_);
    }

    ~ParallelJobs() { stop(); }
    ParallelJobs(const ParallelJobs&) = delete;
    ParallelJobs& operator=(const ParallelJobs&) = delete;

private:
    ParallelJobs()
    {
        // Leave capacity for the caller, bgfx, and up to four Jolt workers.
        const unsigned cores = std::thread::hardware_concurrency();
        const unsigned target = cores > 6 ? std::min(cores - 6, 2U) : 0U;
        try {
            for (unsigned i = 0; i < target; ++i)
                workers_.emplace_back([this] { worker(); });
        } catch (...) {
            stop();
        }
    }

    void stop()
    {
        {
            const std::lock_guard lock(mutex_);
            stopping_ = true;
        }
        available_.notify_all();
        for (auto& thread : workers_) thread.join();
        workers_.clear();
    }

    void work()
    {
        inJob_ = true;
        for (;;) {
            std::size_t begin, end;
            {
                const std::lock_guard lock(mutex_);
                if (next_ == count_) break;
                begin = next_;
                next_ += std::min(grain_, count_ - next_);
                end = next_;
            }
            try {
                for (std::size_t i = begin; i < end; ++i) invoke_(job_, i);
            } catch (...) {
                const std::lock_guard lock(mutex_);
                if (!error_) error_ = std::current_exception();
                next_ = count_;
            }
        }
        inJob_ = false;
    }

    void worker()
    {
        std::size_t seen = 0;
        std::unique_lock lock(mutex_);
        for (;;) {
            available_.wait(lock, [&] { return stopping_ || seen != generation_; });
            if (stopping_) return;
            seen = generation_;
            lock.unlock();
            work();
            lock.lock();
            if (--pendingWorkers_ == 0) done_.notify_one();
        }
    }

    inline static thread_local bool inJob_ = false;
    std::mutex batchMutex_;
    std::mutex mutex_;
    std::condition_variable available_, done_;
    std::vector<std::thread> workers_;
    const void* job_ = nullptr;
    void (*invoke_)(const void*, std::size_t) = nullptr;
    std::size_t count_ = 0, next_ = 0, grain_ = 1, generation_ = 0, pendingWorkers_ = 0;
    std::exception_ptr error_;
    bool stopping_ = false;
};
}
