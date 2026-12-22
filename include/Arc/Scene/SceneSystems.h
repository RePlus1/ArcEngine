#pragma once

#include <Arc/Scene/Scene.h>
#include <algorithm>
#include <functional>
#include <mutex>
#include <typeindex>

namespace Arc::Scene
{
struct SystemEvent final
{
    Core::Uuid source;
    std::string topic;
    std::string payload;
};

inline bool enqueueSystemEvent(std::vector<SystemEvent>& queue, SystemEvent event)
{
    if (event.topic.empty() || event.topic.size() > 64 || event.payload.size() > 4096 || queue.size() >= 256)
        return false;
    queue.push_back(std::move(event));
    return true;
}

class CommandBuffer final
{
public:
    static constexpr std::size_t capacity = 1024;
    using Operation = std::function<bool(Scene&, std::string&)>;

    bool enqueue(Operation operation)
    {
        if (!operation || pending_.size() >= capacity) return false;
        pending_.push_back(std::move(operation));
        return true;
    }
    Entity create(std::string name)
    {
        const Entity entity{Core::Uuid::generate()};
        return enqueue([entity, name = std::move(name)](Scene& candidate, std::string&) {
            return candidate.createEntityWithId(entity.id, name) == entity;
        }) ? entity : Entity{};
    }
    bool destroy(Entity entity)
    {
        return enqueue([entity](Scene& candidate, std::string&) { return candidate.destroyEntity(entity); });
    }
    template<class C> bool add(Entity entity, C value)
    {
        return enqueue([entity, value = std::move(value)](Scene& candidate, std::string&) {
            candidate.addComponent<C>(entity, value);
            return true;
        });
    }
    template<class C> bool remove(Entity entity)
    {
        return enqueue([entity](Scene& candidate, std::string&) { return candidate.removeComponent<C>(entity); });
    }

    [[nodiscard]] bool empty() const noexcept { return pending_.empty(); }
    [[nodiscard]] std::size_t size() const noexcept { return pending_.size(); }
    void reserve(std::size_t size) { pending_.reserve(size); }
    void clear() noexcept { pending_.clear(); }

    // Validate the candidate before publishing. A rejected batch is consumed so
    // gameplay code cannot replay stale entity IDs implicitly on the next frame.
    bool commit(Scene& scene, std::string& error, const Operation& validate = {})
    {
        error.clear();
        if (empty()) return true;
        auto operations = std::exchange(pending_, {});
        try {
            Scene candidate(scene);
            for (auto& operation : operations) {
                if (operation(candidate, error)) continue;
                if (error.empty()) error = "A queued Scene operation was rejected";
                return false;
            }
            if (validate && !validate(candidate, error)) return false;
            scene = std::move(candidate);
            return true;
        } catch (const std::exception& exception) { error = exception.what(); return false; }
    }

private:
    std::vector<Operation> pending_;
};

enum class SystemPhase { BeforePhysics, AfterPhysics, Frame };

// Producer tickets own no Scene data. Finish producers before the owner drains
// the frame, and give each source its own stable sequence across all result kinds.
class FrameWork final
{
public:
    struct Key final
    {
        SystemPhase phase;
        Core::Uuid source;
        std::uint64_t sequence;
        auto operator<=>(const Key&) const = default;
    };

private:
    using Result = std::variant<SystemEvent, CommandBuffer::Operation>;
    struct Entry { Key key; Result result; };
    struct State
    {
        std::mutex mutex;
        std::vector<Entry> entries;
        std::uint64_t epoch = 0;
        bool overflow = false;
        bool closed = false;
    };

public:
    class Ticket final
    {
    public:
        bool post(Key key, SystemEvent event) const
        {
            if (event.source != key.source || event.topic.empty() || event.topic.size() > 64
                || event.payload.size() > 4096) return false;
            return postResult(key, std::move(event));
        }
        bool post(Key key, CommandBuffer::Operation operation) const
        { return operation && postResult(key, std::move(operation)); }

    private:
        friend class FrameWork;
        Ticket(const std::shared_ptr<State>& state, std::uint64_t epoch) : state_(state), epoch_(epoch) {}
        bool postResult(Key key, Result result) const
        {
            const auto state = state_.lock();
            if (!state || !key.source.isValid()) return false;
            const std::lock_guard lock(state->mutex);
            if (state->closed || epoch_ != state->epoch || state->overflow) return false;
            if (state->entries.size() >= CommandBuffer::capacity + 256) {
                state->overflow = true;
                return false;
            }
            state->entries.push_back({key, std::move(result)});
            return true;
        }
        std::weak_ptr<State> state_;
        std::uint64_t epoch_;
    };

    [[nodiscard]] Ticket ticket() const
    {
        const std::lock_guard lock(state_->mutex);
        return Ticket(state_, state_->epoch);
    }
    void invalidate(bool close = false)
    {
        const std::lock_guard lock(state_->mutex);
        state_->entries.clear();
        state_->overflow = false;
        state_->closed = state_->closed || close;
        ++state_->epoch;
    }
    bool drain(CommandBuffer& commands, std::vector<SystemEvent>& events, std::string& error)
    {
        std::vector<Entry> entries;
        bool overflow = false;
        {
            const std::lock_guard lock(state_->mutex);
            entries.swap(state_->entries);
            overflow = std::exchange(state_->overflow, false);
            ++state_->epoch;
        }
        const auto fail = [&](const char* message) { error = message; return false; };
        error.clear();
        if (overflow) return fail("Worker frame result capacity exceeded");
        if (entries.empty()) return true;
        std::ranges::sort(entries, {}, &Entry::key);
        if (std::ranges::adjacent_find(entries, {}, &Entry::key) != entries.end())
            return fail("Duplicate worker frame key");
        const auto incomingEvents = static_cast<std::size_t>(std::ranges::count_if(entries, [](const Entry& entry) {
            return std::holds_alternative<SystemEvent>(entry.result);
        }));
        const auto incomingCommands = entries.size() - incomingEvents;
        if (events.size() + incomingEvents > 256 || commands.size() + incomingCommands > CommandBuffer::capacity)
            return fail("Worker frame results exceed commit capacity");
        events.reserve(events.size() + incomingEvents);
        commands.reserve(commands.size() + incomingCommands);
        for (auto& entry : entries) {
            if (auto* event = std::get_if<SystemEvent>(&entry.result)) events.push_back(std::move(*event));
            else commands.enqueue(std::move(std::get<CommandBuffer::Operation>(entry.result)));
        }
        return true;
    }

    FrameWork() = default;
    FrameWork(const FrameWork&) = delete;
    FrameWork& operator=(const FrameWork&) = delete;
    ~FrameWork() { invalidate(true); }

private:
    std::shared_ptr<State> state_ = std::make_shared<State>();
};

struct SystemAccess
{
    std::vector<std::type_index> reads;
    std::vector<std::type_index> writes;

    template<class C> bool canWrite() const { return std::ranges::find(writes, std::type_index(typeid(C))) != writes.end(); }
    template<class C> bool canRead() const
    {
        return canWrite<C>() || std::ranges::find(reads, std::type_index(typeid(C))) != reads.end();
    }
};

class SystemContext final
{
public:
    [[nodiscard]] double seconds() const noexcept { return seconds_; }
    [[nodiscard]] std::span<const SystemEvent> events() const noexcept { return inbox_; }
    [[nodiscard]] CommandBuffer& commands() noexcept { return commands_; }
    bool emit(SystemEvent event) { return enqueueSystemEvent(outbox_, std::move(event)); }

    template<class... Cs> auto query() const
    {
        if (!(access_.canRead<Cs>() && ...)) throw std::logic_error("Undeclared System component query");
        return scene_.query<Cs...>();
    }
    template<class C> const C& read(Entity entity) const
    {
        if (!access_.canRead<C>()) throw std::logic_error("Undeclared System component read");
        return std::as_const(scene_).getComponent<C>(entity);
    }
    template<class C> C& write(Entity entity)
    {
        if (!access_.canWrite<C>()) throw std::logic_error("Undeclared System component write");
        return scene_.getComponent<C>(entity);
    }

private:
    friend class SystemSchedule;
    SystemContext(Scene& scene, const SystemAccess& access, double seconds, CommandBuffer& commands,
        std::span<const SystemEvent> inbox, std::vector<SystemEvent>& outbox)
        : scene_(scene), access_(access), seconds_(seconds), commands_(commands), inbox_(inbox), outbox_(outbox) {}
    Scene& scene_;
    const SystemAccess& access_;
    double seconds_;
    CommandBuffer& commands_;
    std::span<const SystemEvent> inbox_;
    std::vector<SystemEvent>& outbox_;
};

class SystemSchedule final
{
public:
    using Callback = std::function<void(SystemContext&)>;

    bool add(std::string name, SystemPhase phase, SystemAccess access, Callback callback)
    {
        if (running_ || name.empty() || !callback || std::ranges::find(entries_, name, &Entry::name) != entries_.end())
            return false;
        entries_.push_back({std::move(name), phase, std::move(access), std::move(callback)});
        return true;
    }

    bool run(SystemPhase phase, Scene& scene, double seconds, CommandBuffer& commands,
        std::span<const SystemEvent> inbox, std::vector<SystemEvent>& outbox, std::string& error)
    {
        error.clear();
        if (running_ || !std::isfinite(seconds) || seconds < 0) {
            error = "System phase cannot run recursively or with an invalid time step";
            return false;
        }
        running_ = true;
        for (const auto& entry : entries_) {
            if (entry.phase != phase) continue;
            try {
                const auto structureGuard = scene.query<TransformComponent>();
                SystemContext context(scene, entry.access, seconds, commands, inbox, outbox);
                entry.callback(context);
            } catch (const std::exception& exception) {
                running_ = false;
                error = entry.name + ": " + exception.what();
                return false;
            } catch (...) {
                running_ = false;
                error = entry.name + ": System failed";
                return false;
            }
        }
        running_ = false;
        return true;
    }

private:
    struct Entry
    {
        std::string name;
        SystemPhase phase;
        SystemAccess access;
        Callback callback;
    };
    std::vector<Entry> entries_;
    bool running_ = false;
};
}
