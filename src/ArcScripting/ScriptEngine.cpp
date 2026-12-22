#include <Arc/Scripting/ScriptEngine.h>
#include <Arc/Animation/AnimatorSystem.h>
#include <Arc/Animation/AnimationGraphSystem.h>
#include <Arc/Scripting/LogicGraph.h>
#include <Arc/Physics/ScenePhysics.h>
#include <Arc/Scene/ComponentRegistry.h>
#include "PhysicsLuaBindings.h"
#include "ScriptRegistration.h"
#include "ScriptRenderResources.h"
#include <Arc/Assets/BuiltinPrimitives.h>
#include "LogicGraphBindings.h"
#include <Arc/Scripting/ScriptParameterSchema.h>
#include <Arc/Scripting/ScriptComponents.h>
#include "LuaMemoryBudget.h"

#include <Arc/Runtime/Event.h>
#include <Arc/Runtime/InputState.h>
#include <Arc/Runtime/GameUi.h>
#include <Arc/Project/ProjectSaveStore.h>
#include <Arc/Scene/Components.h>
#include <Arc/Scene/Scene.h>
#include <Arc/Scene/SceneSystems.h>
#include <Arc/Core/DeterministicRandom.h>

#include <sol/sol.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <map>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

namespace Arc::Scripting
{
namespace
{
int replayRandom(lua_State* lua)
{
    auto& random = *static_cast<Core::DeterministicRandom*>(lua_touserdata(lua, lua_upvalueindex(1)));
    static_assert(sizeof(lua_Integer) == sizeof(std::uint64_t));
    const auto count = lua_gettop(lua);
    if (!count) { lua_pushnumber(lua, random.unit()); return 1; }
    if (count > 2) return luaL_error(lua, "math.random expects at most two bounds");
    const auto first = luaL_checkinteger(lua, 1);
    if (count == 1 && first == 0) {
        lua_pushinteger(lua, std::bit_cast<lua_Integer>(random.next()));
        return 1;
    }
    const auto low = count == 1 ? lua_Integer{1} : first;
    const auto high = count == 1 ? first : luaL_checkinteger(lua, 2);
    if (high < low) return luaL_error(lua, "math.random interval is empty");
    const auto start = static_cast<std::uint64_t>(low);
    const auto width = static_cast<std::uint64_t>(high) - start + 1;
    lua_pushinteger(lua, std::bit_cast<lua_Integer>(start + random.below(width)));
    return 1;
}

int replayRandomSeed(lua_State* lua)
{
    auto& random = *static_cast<Core::DeterministicRandom*>(lua_touserdata(lua, lua_upvalueindex(1)));
    const auto first = luaL_checkinteger(lua, 1);
    const auto second = luaL_optinteger(lua, 2, 0);
    random = Core::DeterministicRandom(static_cast<std::uint64_t>(first)
        ^ std::rotl(static_cast<std::uint64_t>(second), 32));
    lua_pushinteger(lua, first);
    lua_pushinteger(lua, second);
    return 2;
}

constexpr auto ReplayIteration = R"lua(
local raw_next, raw_get, sort, kind = next, rawget, table.sort, type
local rank = {boolean=1, number=2, string=3}
local function keys(source)
    local result = {}
    for key in raw_next, source do
        assert(rank[kind(key)], 'replay table keys must be boolean, numeric or string')
        result[#result+1] = key
    end
    sort(result, function(a,b)
        local ka,kb = kind(a),kind(b)
        if ka ~= kb then return rank[ka] < rank[kb] end
        if ka == 'boolean' then return a == false and b == true end
        return a < b
    end)
    return result
end
function __arc_replay_pairs(source)
    local ordered, i = keys(source), 0
    return function()
        i = i + 1
        local key = ordered[i]
        if key ~= nil then return key,raw_get(source,key) end
    end
end
function __arc_replay_next(source, previous)
    local ordered = keys(source)
    if previous == nil then
        local key = ordered[1]
        if key ~= nil then return key,raw_get(source,key) end
        return nil
    end
    for i,key in ipairs(ordered) do
        if key == previous then
            local found = ordered[i+1]
            if found ~= nil then return found,raw_get(source,found) end
            return nil
        end
    end
    error('invalid key to next')
end
)lua";

// These closures retain the trusted loader and coroutine library. Neither is
// exposed to scripts, so tasks cannot bypass the engine's resume budget.
constexpr auto RuntimeSupport = R"lua(
local env, readModule, prepareThread, maxTasks, maxResumes, maxDepth = ...
local cache, loading, depth = {}, {}, 0
env.require = function(name)
    assert(type(name) == 'string', 'module name must be a string')
    if cache[name] ~= nil then return cache[name] end
    assert(not loading[name], 'cyclic module dependency: ' .. name)
    assert(depth < maxDepth, 'module depth limit exceeded')
    loading[name], depth = true, depth + 1
    local ok, value = pcall(function()
        local text, source = readModule(name)
        local chunk, message = load(text, '@' .. source, 't', env)
        assert(chunk, message)
        local result = chunk()
        assert(type(result) == 'table', 'module must return a table')
        return result
    end)
    loading[name], depth = nil, depth - 1
    if not ok then error(value, 0) end
    cache[name] = value
    return value
end
local tasks, nextId, frame, clock, stopped, cursor = {}, 0, 0, 0, false, 0
local api = {}
api.spawn = function(fn)
    assert(not stopped, 'task scheduler is closed')
    assert(type(fn) == 'function', 'task requires a function')
    local count = 0
    for _ in pairs(tasks) do count = count + 1 end
    assert(count < maxTasks, 'task count limit exceeded')
    nextId = nextId + 1
    tasks[nextId] = {thread = coroutine.create(fn), frame = frame + 1, time = clock}
    return nextId
end
api.cancel = function(id)
    local exists = tasks[id] ~= nil
    tasks[id] = nil
    return exists
end
api.wait_frames = function(count)
    count = count or 1
    assert(type(count) == 'number' and count >= 1 and count % 1 == 0 and count < math.huge,
        'wait_frames requires a positive integer')
    return coroutine.yield('frames', count)
end
api.wait_seconds = function(seconds)
    assert(type(seconds) == 'number' and seconds >= 0 and seconds < math.huge,
        'wait_seconds requires finite nonnegative seconds')
    return coroutine.yield('seconds', seconds)
end
env.Task = api
return {
    tick = function(dt)
        frame, clock = frame + 1, clock + dt
        -- Keep time advancing, but do not allocate/sort an empty queue every frame.
        -- The expanded spatial API increases the live VM set and makes idle GC costly.
        if next(tasks) == nil then return end
        local resumed = 0
        local ids = {}
        for id in pairs(tasks) do ids[#ids + 1] = id end
        table.sort(ids, function(a, b)
            if (a > cursor) ~= (b > cursor) then return a > cursor end
            return a < b
        end)
        for _, id in ipairs(ids) do
            local task = tasks[id]
            if task and task.frame <= frame and task.time <= clock and resumed < maxResumes then
                resumed = resumed + 1
                cursor = id
                prepareThread(task.thread)
                local ok, kind, amount = coroutine.resume(task.thread)
                if not ok then
                    tasks[id] = nil
                    error(debug.traceback(task.thread, tostring(kind)), 0)
                elseif coroutine.status(task.thread) == 'dead' then
                    tasks[id] = nil
                elseif kind == 'frames' then
                    task.frame = frame + amount
                elseif kind == 'seconds' then
                    task.frame, task.time = frame + 1, clock + amount
                else
                    tasks[id] = nil
                    error('unsupported task yield')
                end
            end
        end
    end,
    close = function() tasks, stopped = {}, true end
}
)lua";

void instructionLimitHook(lua_State* state, lua_Debug*)
{
    // Once exhausted, remain trapped even if script pcall catches the error.
    lua_sethook(state, instructionLimitHook, LUA_MASKCOUNT, 1);
    luaL_error(state, "script instruction limit exceeded");
}

int scriptTraceback(lua_State* state)
{
    const char* message = lua_tostring(state, 1);
    luaL_traceback(state, state, message, 1);
    return 1;
}


std::optional<Runtime::MouseButton> mouseButton(const std::string_view name)
{
    static const std::map<std::string_view, Runtime::MouseButton, std::less<>> names{
        {"Left", Runtime::MouseButton::Left},
        {"Middle", Runtime::MouseButton::Middle},
        {"Right", Runtime::MouseButton::Right},
        {"Extra1", Runtime::MouseButton::Extra1},
        {"Extra2", Runtime::MouseButton::Extra2},
    };
    const auto found = names.find(name);
    return found == names.end() ? std::nullopt : std::optional(found->second);
}

std::size_t sourceLine(const std::string_view message)
{
    const std::size_t firstColon = message.find(':');
    if (firstColon == std::string_view::npos)
        return 0;
    const std::size_t secondColon = message.find(':', firstColon + 1);
    if (secondColon == std::string_view::npos || secondColon == firstColon + 1)
        return 0;
    std::size_t line = 0;
    for (std::size_t index = firstColon + 1; index < secondColon; ++index)
    {
        const char character = message[index];
        if (character < '0' || character > '9')
            return 0;
        line = line * 10U + static_cast<std::size_t>(character - '0');
    }
    return line;
}

ScriptDiagnosticKind executionErrorKind(const std::string_view message)
{
    return message.find("limit") != std::string_view::npos
        || message.find("memory") != std::string_view::npos
        ? ScriptDiagnosticKind::Limit : ScriptDiagnosticKind::Runtime;
}
}

class ScriptEngine::Impl final
{
public:
    struct Instance final
    {
        Scene::Entity entity;
        Core::Uuid asset;
        std::string sourceName;
        sol::environment environment;
        sol::table module;
        sol::table scheduler;
        std::shared_ptr<std::set<Core::Uuid>> dependencies;
        bool active = true;
        bool created = false;
        bool enabled = false;
        std::uint64_t generation = 0;
        bool closing = false;
        Core::Uuid scriptId;
        std::shared_ptr<const Scene::DataComponentCatalog> fields;
        std::set<std::string> subscriptions;
    };

    Impl(
        Scene::Scene& scene,
        ScriptSourceProvider sourceProvider,
        const Runtime::InputState* input,
        ScriptAudioApi* audio,
        ScriptEngineConfig config,
        ScriptModuleProvider moduleProvider)
        : scene_(scene)
        , sourceProvider_(std::move(sourceProvider))
        , input_(input)
        , audio_(audio)
        , config_(config)
        , animations_(scene, config.animations, [this](Scene::Entity entity) { return animationGraphs_.ownsSprite(entity); })
        , animationGraphs_(scene, &animations_)
        , moduleProvider_(std::move(moduleProvider))
        , memory_{0, config.maximumMemoryBytes, false}
        , lua_(sol::default_at_panic, budgetAllocate, &memory_)
    {
        lua_.open_libraries(
            sol::lib::base,
            sol::lib::math,
            sol::lib::string,
            sol::lib::table,
            sol::lib::coroutine,
            sol::lib::debug,
            sol::lib::utf8);
        if (config_.replayRandom) {
            auto* state = lua_.lua_state();
            lua_getglobal(state, "math");
            lua_pushlightuserdata(state, config_.replayRandom);
            lua_pushcclosure(state, replayRandom, 1);
            lua_setfield(state, -2, "random");
            lua_pushlightuserdata(state, config_.replayRandom);
            lua_pushcclosure(state, replayRandomSeed, 1);
            lua_setfield(state, -2, "randomseed");
            lua_pop(state, 1);
            sol::protected_function install = lua_.load(ReplayIteration, "ArcReplayIteration");
            install();
        }
        lua_["__arc_traceback"] = &scriptTraceback;
        sol::protected_function::set_default_handler(lua_["__arc_traceback"]);
        lua_.set_function("__arc_build_message", [this]() { return materializePayload(*payloadToBuild_); });
        lua_pushlightuserdata(lua_.lua_state(),this);lua_pushcclosure(lua_.lua_state(),componentAccess,1);lua_setglobal(lua_.lua_state(),"__arc_component_access");
        sol::protected_function support=lua_.load(ComponentSupport,"ArcComponentSupport");componentSupport_=support().get<sol::table>();
    }

    const Scene::ScriptInstance* instanceComponent(const Instance& instance) const
    {
        if (!scene_.hasComponent<Scene::ScriptComponent>(instance.entity)) return nullptr;
        return scene_.getComponent<Scene::ScriptComponent>(instance.entity).find(instance.scriptId);
    }
    std::vector<Instance*> orderedInstances()
    {
        std::vector<Instance*> result;
        result.reserve(instances_.size());
        // No callbacks run while building this order. Only visit script owners.
        for (auto entity : scene_.scriptEntities()) {
            const auto& scripts=scene_.getComponent<Scene::ScriptComponent>(entity);
            const auto append=[&](const Scene::ScriptInstance& script) {
                if(auto it=instances_.find(script.instanceId);it!=instances_.end())result.push_back(&it->second);
            };
            append(scripts);
            for(const auto& script:scripts.additional)append(script);
        }
        return result;
    }

    bool start()
    {
        if (running_)
            return false;
        if (config_.initializeAnimationGraphs) config_.initializeAnimationGraphs(scene_, animationGraphs_);
        running_ = true;
        bool success = true;
        static_cast<void>(animations_.advance(0));
        for (const auto entity : scene_.entities()) {
            if (!scene_.hasComponent<Scene::ScriptComponent>(entity)) continue;
            const auto snapshot = scriptComponentSnapshot(scene_,entity);
            for (const auto* component : snapshot->instances()) {
                if (!component->enabled || !component->scriptAsset.isValid()) continue;
                attemptedEntities_.insert(component->instanceId);
                auto instance = load(entity, *component);
                if (!instance) { success = false; continue; }
                instances_.emplace(component->instanceId, std::move(*instance));
            }
        }
        // Resolve all script targets before any on_create can send to them.
        for (auto* instance : orderedInstances()) activate(*instance);
        commitDestructions();
        return success;
    }

    void tick(const std::string_view callback, const double delta)
    {
        if (!running_ || !std::isfinite(delta) || delta < 0.0)
            return;
        // Prefabs are committed after callbacks return; activate their scripts on the next tick.
        // Keep this snapshot across source/activation callbacks that can change membership.
        std::vector<Core::Uuid> loadedEntities;
        std::set<Core::Uuid> enabledIds;
        auto candidates = scene_.scriptEntities();
        const auto needsLoad=[&](const Scene::ScriptInstance& script) {
            return script.enabled && script.scriptAsset.isValid()
                && !attemptedEntities_.contains(script.instanceId);
        };
        // A provider can add a ScriptComponent to an existing, later entity.
        // Preserve the original full membership snapshot on the loading path;
        // steady ticks have no provider callbacks and only need script owners.
        bool loadingPath=false;
        for (const auto entity : candidates) {
            const auto& live=scene_.getComponent<Scene::ScriptComponent>(entity);
            if(needsLoad(live)||std::ranges::any_of(live.additional,needsLoad)) {
                loadingPath=true;
                break;
            }
        }
        if(loadingPath)candidates=scene_.entities();
        for (const auto entity : candidates) {
            if (!scene_.hasComponent<Scene::ScriptComponent>(entity)) continue;
            const auto& live=scene_.getComponent<Scene::ScriptComponent>(entity);
            if (!needsLoad(live) && !std::ranges::any_of(live.additional,needsLoad)) {
                // Pure inspection: no source provider or Lua code can invalidate
                // these references. Do not deep-copy unchanged parameters/fields.
                if(live.enabled)enabledIds.insert(live.instanceId);
                for(const auto& script:live.additional)
                    if(script.enabled)enabledIds.insert(script.instanceId);
                continue;
            }
            const auto snapshot = scriptComponentSnapshot(scene_,entity);
            for (const auto* component : snapshot->instances()) {
                if(component->enabled)enabledIds.insert(component->instanceId);
                if (attemptedEntities_.contains(component->instanceId) || !component->enabled || !component->scriptAsset.isValid()) continue;
                attemptedEntities_.insert(component->instanceId);
                auto instance = load(entity, *component);
                if (!instance) continue;
                auto [found, inserted] = instances_.emplace(component->instanceId, std::move(*instance));
                if (inserted) loadedEntities.push_back(component->instanceId);
            }
        }
        for (const auto id : loadedEntities)
            if (const auto found = instances_.find(id); found != instances_.end()) activate(found->second);
        std::vector<Core::Uuid> dead;
        std::erase_if(attemptedEntities_, [&](auto id) { return !enabledIds.contains(id) && !instances_.contains(id); });
        for (auto& [id, instance] : instances_) if (!instanceComponent(instance)) { deactivate(instance); dead.push_back(id); }
        for (auto* instancePtr : orderedInstances())
        {
            auto& instance = *instancePtr; const auto id = instance.scriptId;
            if (!scene_.isAlive(instance.entity)
                || !scene_.hasComponent<Scene::ScriptComponent>(instance.entity))
            {
                dead.push_back(id);
                continue;
            }
            const auto* component = instanceComponent(instance);
            if (!component || !component->enabled || component->scriptAsset != instance.asset)
            {
                deactivate(instance);
                dead.push_back(id);
                continue;
            }
            if (instance.active)
                invoke(instance, callback, delta);
            if (instance.active && callback == "update")
            {
                DiagnosticScope scope(diagnosticInstance_,instance.scriptId);
                sol::protected_function tickTasks = instance.scheduler["tick"];
                auto result = callProtected(tickTasks, delta);
                if (!result.valid())
                {
                    const sol::error error = result;
                    diagnostic(ScriptDiagnosticSeverity::Error, executionErrorKind(error.what()),
                        instance.entity, instance.asset, instance.sourceName, "Task", error.what());
                    instance.active = false;
                    sol::protected_function close = instance.scheduler["close"];
                    static_cast<void>(callProtected(close));
                }
            }
            if (!instance.active) removeSubscriptions(instance);
        }
        for (const Core::Uuid id : dead)
        {
            removeSubscriptions(instances_.at(id));
            instances_.erase(id);
            attemptedEntities_.erase(id);
        }
        deliverMessages();
        commitDestructions();
    }

    void drawUi()
    {
        if (!running_ || !config_.ui) return;
        config_.ui->beginFrame(input_);
        inUiCallback_ = true;
        for (auto* instancePtr : orderedInstances())
        {
            auto& instance = *instancePtr;
            if (!instance.active || !scene_.isAlive(instance.entity)
                || !scene_.hasComponent<Scene::ScriptComponent>(instance.entity)) continue;
            const auto* component = instanceComponent(instance);
            if (component && component->enabled && component->scriptAsset == instance.asset) invoke(instance, "on_ui");
        }
        inUiCallback_ = false;
        commitDestructions();
    }

    void collision(Core::Uuid first, Core::Uuid second, bool trigger, bool began,
        Scene::PhysicsBackend backend, Core::Uuid worldSession, Core::Uuid firstCollider, Core::Uuid secondCollider)
    {
        if (!running_) return;
        const std::string_view callback = trigger
            ? (began ? "on_trigger_enter" : "on_trigger_exit")
            : (began ? "on_collision_enter" : "on_collision_exit");
        for (const auto& [self, other] : {std::pair{first, second}, std::pair{second, first}})
        {
            for (auto* instance : orderedInstances()) {
                if (instance->entity.id != self || !liveInstance(self, instance->generation)) continue;
                auto source = lua_.create_table();
                source["backend"] = backend == Scene::PhysicsBackend::Box2D ? "Box2D" : "Jolt";
                source["session"] = worldSession.isValid() ? worldSession.toString() : "";
                const auto selfCollider=self==first?firstCollider:secondCollider;
                const auto otherCollider=self==first?secondCollider:firstCollider;
                source["self_collider"]=(selfCollider.isValid()?selfCollider:self).toString();
                source["other_collider"]=(otherCollider.isValid()?otherCollider:other).toString();
                invoke(*instance, callback, other.toString(), source);
            }
        }
        if (!collisionBatch_) commitDestructions();
    }

    template<class EventType, class System>
    void deliverAnimationEvents(const std::vector<EventType>& events, const System& system)
    {
        for(const auto& event:events) {
            if(!system.current(event))continue;
            if(config_.animationEvent)config_.animationEvent(event.entity.id,event.event);
            for(auto* instance:orderedInstances()) {
                if(!system.current(event))break;
                if(instance->entity!=event.entity||!instance->active||!liveInstance(event.entity.id,instance->generation))continue;
                auto data=lua_.create_table();data["name"]=event.event.name;data["payload"]=event.event.payload;data["state"]=event.event.state;
                data["frame"]=event.event.frame;data["cycle"]=event.event.cycle;
                invoke(*instance,"on_animation_event",data);
            }
        }
        commitDestructions();
    }

    void advanceAnimations(double dt)
    {
        if (!running_ || (config_.gamePaused && config_.gamePaused())) return;
        deliverAnimationEvents(animations_.advance(dt, animationTimeScale_), animations_);
    }

    void deliverSystemEvents(std::span<const Scene::SystemEvent> events)
    {
        const auto instances = orderedInstances();
        for (const auto& event : events) {
            for (auto* instance : instances) {
                const auto* component = instanceComponent(*instance);
                if (!component || !component->enabled || component->scriptAsset != instance->asset
                    || !instance->active || !liveInstance(instance->entity.id, instance->generation)) continue;
                invoke(*instance, "on_system_event", event.topic,
                    event.source.isValid() ? event.source.toString() : std::string{}, event.payload);
            }
        }
        commitDestructions();
    }

    void advanceAnimationGraphs(double dt)
    {
        if (!running_ || (config_.gamePaused && config_.gamePaused())) return;
        const auto character = [this](Scene::Entity entity) -> std::optional<Physics::CharacterState> {
            if (config_.physics && config_.physics->running()
                && scene_.hasComponent<Scene::CharacterControllerComponent>(entity))
                return config_.physics->characterState(entity);
            return std::nullopt;
        };
        const auto events = animationGraphs_.advance(dt, character, animationTimeScale_);
        if (!events.empty()) deliverAnimationEvents(events, animationGraphs_);
    }
    void characterEvents()
    {
        if(!running_||!config_.physics||!config_.physics->running())return;
        for(auto* instancePtr:orderedInstances()) {
            auto& instance=*instancePtr;
            if(!instance.active||!scene_.isAlive(instance.entity)||!scene_.hasComponent<Scene::CharacterControllerComponent>(instance.entity)
                ||!scene_.hasComponent<Scene::ScriptComponent>(instance.entity))continue;
            const auto* script=instanceComponent(instance);
            if(!script||!script->enabled||script->scriptAsset!=instance.asset)continue;
            const auto state=config_.physics->characterState(instance.entity);
            auto vector=[this](glm::vec3 v){auto t=lua_.create_table();t["x"]=v.x;t["y"]=v.y;t["z"]=v.z;return t;};
            auto t=lua_.create_table();t["grounded"]=state.ground==Physics::CharacterGroundState::Grounded;
            t["ground_state"]=static_cast<int>(state.ground);t["velocity"]=vector(state.velocity);
            t["ground_normal"]=vector(state.groundNormal);t["ground_velocity"]=vector(state.groundVelocity);
            t["ground_entity"]=state.groundEntity.isValid()?state.groundEntity.toString():"";
            t["mode"]=state.mode==1?"planar":"spatial";t["jumped"]=state.jumped;t["landed"]=state.landed;
            t["backend"]="Jolt";t["session"]=config_.physics->session().toString();
            invoke(instance,"on_character_state",t);
            if(state.jumped)invoke(instance,"on_character_jump",t);
            if(state.landed)invoke(instance,"on_character_land",t);
        }
        if(!collisionBatch_)commitDestructions();
    }

    void endCollisionEvents()
    {
        collisionBatch_ = false;
        commitDestructions();
    }

    void stop()
    {
        if (!running_)
            return;
        stopping_ = true;
        messages_.clear();
        destructionRequests_.clear();
        auto ordered=orderedInstances();
        for(auto& [id,instance]:instances_)if(std::find(ordered.begin(),ordered.end(),&instance)==ordered.end())ordered.push_back(&instance);
        for(auto* instance:ordered)deactivate(*instance);
        instances_.clear();
        animations_.clear();
        animationGraphs_.clear();
        animationTimeScale_=1;
        generationIds_.clear();
        attemptedEntities_.clear();
        eventSubscriptions_.clear();
        subscriptionCount_ = 0;
        running_ = false;
        stopping_ = false;
    }

    bool reload(const Core::Uuid asset)
    {
        bool found = false;
        bool success = true;
        for (auto* instancePtr : orderedInstances())
        {
            auto& oldInstance = *instancePtr; const auto id = oldInstance.scriptId;
            static_cast<void>(id);
            if ((oldInstance.scriptId != asset && oldInstance.asset != asset && !oldInstance.dependencies->contains(asset))
                || !scene_.isAlive(oldInstance.entity))
                continue;
            found = true;
            const auto* component = instanceComponent(oldInstance);
            if (!component) { success=false; continue; }
            // Source and module providers can change the Scene during load.
            const auto snapshot = *component;
            auto replacement = load(oldInstance.entity, snapshot);
            if (!replacement.has_value())
            {
                success = false;
                continue;
            }
            deactivate(oldInstance);
            for(auto& d:diagnostics_)if(d.scriptInstance==oldInstance.scriptId)d.resolved=true;
            oldInstance = std::move(*replacement);
            activate(oldInstance);
        }
        for(auto entity:scene_.entities()) {
            if(!scene_.hasComponent<Scene::ScriptComponent>(entity))continue;
            const auto scripts=scriptComponentSnapshot(scene_,entity);
            for(const auto* component:scripts->instances()) {
                if(instances_.contains(component->instanceId)||!component->enabled||(component->scriptAsset!=asset&&component->instanceId!=asset))continue;
                found=true;attemptedEntities_.insert(component->instanceId);auto instance=load(entity,*component);
                if(!instance){success=false;continue;}
                for(auto& d:diagnostics_)if(d.scriptInstance==component->instanceId)d.resolved=true;
                auto [it,inserted]=instances_.emplace(component->instanceId,std::move(*instance));if(inserted)activate(it->second);
            }
        }
        commitDestructions();
        return found && success;
    }

    Core::Uuid diagnosticInstance_;
    struct DiagnosticScope { Core::Uuid& slot; Core::Uuid old; DiagnosticScope(Core::Uuid& slot,Core::Uuid id):slot(slot),old(slot){slot=id;} ~DiagnosticScope(){slot=old;} };

    void diagnostic(
        const ScriptDiagnosticSeverity severity,
        const ScriptDiagnosticKind kind,
        const Scene::Entity entity,
        const Core::Uuid asset,
        std::string source,
        std::string callback,
        std::string message)
    {
        const std::size_t line = sourceLine(message);
        if(kind==ScriptDiagnosticKind::GraphObservation && message.size()>65536){++droppedDiagnostics_;return;}
        if(kind!=ScriptDiagnosticKind::GraphObservation)message.resize(std::min<std::size_t>(message.size(),4096));
        source.resize(std::min<std::size_t>(source.size(),1024));callback.resize(std::min<std::size_t>(callback.size(),128));
        const auto observations=std::count_if(diagnostics_.begin(),diagnostics_.end(),[](const auto& d){return d.kind==ScriptDiagnosticKind::GraphObservation && d.repeatCount!=0;});
        ScriptDiagnostic* retiredObservation=nullptr;
        for (auto& existing : diagnostics_)
        {
            if(existing.kind==ScriptDiagnosticKind::GraphObservation && existing.repeatCount==0)retiredObservation=&existing;
            if(kind==ScriptDiagnosticKind::GraphObservation && existing.kind==kind && existing.entity==entity.id
                && existing.scriptAsset==asset && existing.scriptInstance==diagnosticInstance_ && existing.callback==callback) {
                if(existing.repeatCount==0 && observations>=128){++droppedDiagnostics_;return;}
                existing.message=std::move(message);existing.stackTrace=existing.message;existing.resolved=false;++existing.repeatCount;return;
            }
            if (existing.severity == severity && existing.kind == kind
                && existing.entity == entity.id && existing.scriptAsset == asset && existing.scriptInstance == diagnosticInstance_
                && existing.sourceName == source && existing.callback == callback
                && existing.message == message)
            {
                existing.resolved=false;++existing.repeatCount;
                return;
            }
        }
        if(kind==ScriptDiagnosticKind::GraphObservation && observations>=128){++droppedDiagnostics_;return;}
        ScriptDiagnostic entry{
            severity,
            kind,
            asset,
            entity.id,
            std::move(source),
            std::move(callback),
            message,
            line,
            std::move(message)};
        entry.scriptInstance = diagnosticInstance_;
        if(kind==ScriptDiagnosticKind::GraphObservation && retiredObservation)*retiredObservation=std::move(entry);
        else {
            if(diagnostics_.size()>=1024) {
                const auto victim=std::find_if(diagnostics_.begin(),diagnostics_.end(),[](const auto& d){return d.kind!=ScriptDiagnosticKind::GraphObservation;});
                ++droppedDiagnostics_;if(victim==diagnostics_.end())return;diagnostics_.erase(victim);
            }
            diagnostics_.push_back(std::move(entry));
        }
    }

private:
    void activate(Instance& instance)
    {
        if (!liveInstance(instance.entity.id, instance.generation)) return;
        invoke(instance, "on_create");
        if (!instance.active)
        {
            removeSubscriptions(instance);
            return;
        }
        instance.created = true;
        invoke(instance, "on_enable");
        if (instance.active)
            instance.enabled = true;
        else removeSubscriptions(instance);
    }

    void deactivate(Instance& instance)
    {
        instance.closing = true;
        if(instance.generation && instance.generation<=generationIds_.size())generationIds_[instance.generation-1]={};
        removeSubscriptions(instance);
        sol::protected_function close = instance.scheduler["close"];
        static_cast<void>(callProtected(close));
        if (instance.enabled)
        {
            invoke(instance, "on_disable");
            instance.enabled = false;
        }
        if (instance.created)
        {
            invoke(instance, "on_destroy");
            instance.created = false;
        }
        instance.active = false;
        // Retired observation slots remain index-stable for log publishers and
        // are reused by new instances. Zero repeatCount marks an inactive watch.
        for(auto& d:diagnostics_)if(d.kind==ScriptDiagnosticKind::GraphObservation && d.scriptInstance==instance.scriptId)d.repeatCount=0;
    }

#include "ScriptRenderApi.inl"
#include "ScriptEntityApi.inl"
#include "ScriptGraphApi.inl"

    sol::environment makeEnvironment(
        const Scene::Entity entity,
        const Scene::ScriptInstance& component,
        const ScriptSource& source,
        const std::vector<ScriptParameterDeclaration>& declarations,
        sol::table& scheduler,
        const std::shared_ptr<std::set<Core::Uuid>>& dependencies,
        const std::uint64_t generation)
    {
        sol::environment environment(lua_, sol::create);
        environment["script_instance_id"] = component.instanceId.toString();
        const sol::table globals = lua_.globals();
        for (const char* name : {
                 "assert", "error", "ipairs", "next", "pairs", "pcall",
                 "select", "tonumber", "tostring", "type", "xpcall"})
        {
            environment[name] = globals[name];
        }
        for (const char* name : {"math", "string", "table", "utf8"})
        {
            sol::table copy = lua_.create_table();
            for (const auto& pair : globals[name].get<sol::table>())
                copy.set(pair.first, pair.second);
            environment[name] = copy;
        }
        if (config_.replayRandom) {
            environment["pairs"] = globals["__arc_replay_pairs"];
            environment["next"] = globals["__arc_replay_next"];
            sol::table replay = lua_.create_table();
            registerMethod(replay, "external", [this, entity, generation](std::string_view key) -> std::optional<std::string> {
                if (!validScriptCapability(entity, generation) || !config_.replayExternal) return {};
                return config_.replayExternal(key);
            });
            environment["Replay"] = std::move(replay);
        }

        sol::protected_function support = lua_.load(RuntimeSupport, "ArcRuntimeSupport");
        auto readModule = [this, dependencies](const std::string& name) {
            ScriptSource module;
            std::string error;
            if (!moduleProvider_ || !moduleProvider_(name, module, error))
                throw sol::error(error.empty() ? "Project modules are unavailable" : error);
            if (module.text.size() > config_.maximumSourceBytes)
                throw sol::error("Module source size limit exceeded");
            dependencies->insert(module.id);
            return std::make_tuple(module.text, module.name);
        };
        auto prepareThread = [this](sol::stack_object thread) {
            lua_sethook(lua_tothread(thread.lua_state(), thread.stack_index()),
                instructionLimitHook, LUA_MASKCOUNT,
                static_cast<int>(std::clamp<std::size_t>(config_.instructionLimitPerCallback,
                    1, static_cast<std::size_t>(std::numeric_limits<int>::max()))));
        };
        scheduler = support(environment, sol::as_function(std::move(readModule)),
            sol::as_function(std::move(prepareThread)),
            config_.maximumTasksPerInstance, config_.maximumTaskResumesPerFrame,
            config_.maximumModuleDepth).get<sol::table>();

        sol::table entityApi = lua_.create_table();
        entityApi["id"] = entity.id.toString();
        installEntityApi(entityApi, entity, generation);
        environment["Entity"] = std::move(entityApi);
        environment["Events"] = makeEventApi(entity, generation);

        sol::table transformApi = lua_.create_table();
        const auto vectorValue=[this](glm::vec3 p) {
            auto value=lua_.create_table(); value["x"]=p.x;value["y"]=p.y;value["z"]=p.z;return value;
        };
        const auto quaternionValue=[this](glm::quat q) {
            auto value=lua_.create_table();value["x"]=q.x;value["y"]=q.y;value["z"]=q.z;value["w"]=q.w;return value;
        };
        const auto readVector=[](sol::table value) {
            const sol::optional<float> x=value["x"],y=value["y"],z=value["z"];
            if(!x||!y||!z||!std::isfinite(*x)||!std::isfinite(*y)||!std::isfinite(*z)) throw sol::error("Expected finite Vec3 x/y/z");
            return glm::vec3(*x,*y,*z);
        };
        const auto readQuaternion=[](sol::table value) {
            const sol::optional<float> x=value["x"],y=value["y"],z=value["z"],w=value["w"];
            if(!x||!y||!z||!w) throw sol::error("Expected Quaternion x/y/z/w");
            Scene::TransformComponent candidate;candidate.rotation=glm::quat(*w,*x,*y,*z);
            if(!Scene::validTransform(candidate)) throw sol::error("Invalid Quaternion");
            return Scene::canonicalRotation(candidate.rotation);
        };
        environment["Vec3"]=[vectorValue](float x,float y,float z){return vectorValue({x,y,z});};
        environment["Quaternion"]=[quaternionValue](float x,float y,float z,float w){return quaternionValue({w,x,y,z});};
        const auto requireTransform=[this,entity,generation]() {
            if(!validScriptCapability(entity,generation)) throw sol::error("Transform entity is no longer alive");
            return scene_.getComponent<Scene::TransformComponent>(entity);
        };
        for(bool world:{false,true}) {
            const std::string prefix=world ? "world" : "local";
            registerMethod(transformApi, "get_"+prefix+"_position",[this,entity,world,requireTransform,vectorValue]() {
                auto t=requireTransform();return vectorValue(world ? glm::vec3(scene_.worldTransform(entity)[3]) : t.translation);
            });
            registerMethod(transformApi, "get_"+prefix+"_scale",[this,entity,world,requireTransform,vectorValue]() {
                auto t=requireTransform();if(world)t=scene_.worldTransformComponents(entity);return vectorValue(t.scale);
            });
            registerMethod(transformApi, "get_"+prefix+"_rotation",[this,entity,world,requireTransform,quaternionValue]() {
                auto t=requireTransform();if(world)t=scene_.worldTransformComponents(entity);return quaternionValue(t.rotation);
            });
            registerMethod(transformApi, "get_"+prefix+"_euler",[this,entity,world,requireTransform,vectorValue]() {
                auto t=requireTransform();if(world)t=scene_.worldTransformComponents(entity);return vectorValue(glm::eulerAngles(t.rotation));
            });
            for(const std::string field:{"position","scale","rotation","euler"}) {
                registerMethod(transformApi, "set_"+prefix+"_"+field,[this,entity,world,field,requireTransform,readVector,readQuaternion](sol::table value) {
                    auto t=requireTransform();
                    if(world && field!="position") t=scene_.worldTransformComponents(entity);
                    if(field=="position") {
                        auto p=readVector(value);
                        if(world && t.parent) {
                            const auto parent=scene_.worldTransform({*t.parent});
                            if(glm::determinant(parent)==0) throw sol::error("Singular parent Transform");
                            p=glm::vec3(glm::inverse(parent)*glm::vec4(p,1));
                        }
                        t.translation=p;
                    } else if(field=="scale") t.scale=readVector(value);
                    else if(field=="rotation") t.rotation=readQuaternion(value);
                    else {const auto a=readVector(value);t.rotation=glm::angleAxis(a.z,glm::vec3(0,0,1))*glm::angleAxis(a.y,glm::vec3(0,1,0))*glm::angleAxis(a.x,glm::vec3(1,0,0));}
                    std::string error;
                    const bool ok=world && field!="position" ? scene_.setWorldTransform(entity,t,&error) : scene_.setTransform(entity,t,&error);
                    if(!ok) throw sol::error(error);return true;
                });
            }
        }
        environment["Transform"] = std::move(transformApi);

        sol::table inputApi = lua_.create_table();
        registerMethod(inputApi, "is_action_down", [this](const std::string& name) {
            return input_ != nullptr && config_.inputMapping.action(name, *input_).down;
        });
        registerMethod(inputApi, "was_action_pressed", [this](const std::string& name) {
            return input_ != nullptr && config_.inputMapping.action(name, *input_).pressed;
        });
        registerMethod(inputApi, "was_action_released", [this](const std::string& name) {
            return input_ != nullptr && config_.inputMapping.action(name, *input_).released;
        });
        registerMethod(inputApi, "get_axis", [this](const std::string& name) {
            return input_ == nullptr ? 0.0F : config_.inputMapping.axis(name, *input_);
        });
        registerMethod(inputApi, "is_key_down", [this](const std::string& name) {
            const auto key = Runtime::inputKeyFromName(name);
            return input_ != nullptr && key.has_value() && input_->isKeyDown(*key);
        });
        registerMethod(inputApi, "was_key_pressed", [this](const std::string& name) {
            const auto key = Runtime::inputKeyFromName(name);
            return input_ != nullptr && key.has_value() && input_->wasKeyPressed(*key);
        });
        registerMethod(inputApi, "was_key_released", [this](const std::string& name) {
            const auto key = Runtime::inputKeyFromName(name);
            return input_ != nullptr && key.has_value() && input_->wasKeyReleased(*key);
        });
        registerMethod(inputApi, "mouse_position", [this]() {
            return input_ == nullptr
                ? std::make_tuple(0.0F, 0.0F)
                : std::make_tuple(input_->mouseX(), input_->mouseY());
        });
        registerMethod(inputApi, "mouse_delta", [this]() {
            return input_ == nullptr
                ? std::make_tuple(0.0F, 0.0F)
                : std::make_tuple(input_->mouseDeltaX(), input_->mouseDeltaY());
        });
        registerMethod(inputApi, "mouse_wheel", [this]() {
            return input_ == nullptr
                ? std::make_tuple(0.0F, 0.0F)
                : std::make_tuple(input_->wheelX(), input_->wheelY());
        });
        registerMethod(inputApi, "is_mouse_button_down", [this](const std::string& name) {
            const auto button = mouseButton(name);
            return input_ != nullptr && button.has_value()
                && input_->isMouseButtonDown(*button);
        });
        registerMethod(inputApi, "was_mouse_button_pressed", [this](const std::string& name) {
            const auto button = mouseButton(name);
            return input_ != nullptr && button.has_value()
                && input_->wasMouseButtonPressed(*button);
        });
        registerMethod(inputApi, "was_mouse_button_released", [this](const std::string& name) {
            const auto button = mouseButton(name);
            return input_ != nullptr && button.has_value()
                && input_->wasMouseButtonReleased(*button);
        });
        environment["Input"] = std::move(inputApi);

        auto ui = [this, entity, generation]() -> Runtime::GameUi& {
            if (!inUiCallback_ || !config_.ui || !validScriptCapability(entity,generation))
                throw sol::error("UI widgets can only be declared in on_ui");
            return *config_.ui;
        };
        sol::table uiApi = lua_.create_table();
        registerMethod(uiApi, "panel", [ui](float x, float y, float w, float h) {
            auto& canvas = ui();
            if (!canvas.panel(x,y,w,h)) throw sol::error(canvas.error());
        });
        registerMethod(uiApi, "label", [ui](const std::string& text, float x, float y, sol::optional<float> scale) {
            auto& canvas = ui();
            if (!canvas.label(text,x,y,scale.value_or(3))) throw sol::error(canvas.error());
        });
        registerMethod(uiApi, "button", [ui, entity](const std::string& id, const std::string& text,
            float x, float y, float w, float h, sol::optional<bool> enabled) {
            auto& canvas = ui();
            const bool clicked = canvas.button(entity.id.toString() + ":" + id, text, x,y,w,h, enabled.value_or(true));
            if (!canvas.error().empty()) throw sol::error(canvas.error());
            return clicked;
        });
        environment["UI"] = std::move(uiApi);
        sol::table gameApi = lua_.create_table();
        registerMethod(gameApi, "pause", [this, entity, generation](bool paused) {
            return validScriptCapability(entity,generation) && config_.pauseGame && config_.pauseGame(paused);
        });
        registerMethod(gameApi, "is_paused", [this]() { return config_.gamePaused && config_.gamePaused(); });
        environment["Game"] = std::move(gameApi);
        sol::table saveApi = lua_.create_table();
        registerMethod(saveApi, "exists", [this, entity, generation](const std::string& slot) {
            return validScriptCapability(entity,generation) && config_.saves && config_.saves->exists(slot);
        });
        registerMethod(saveApi, "load", [this, entity, generation](const std::string& slot) -> std::tuple<sol::object, std::string> {
            if (!validScriptCapability(entity,generation) || !config_.saves)
                return {sol::make_object(lua_, sol::nil), "Project save storage unavailable"};
            Project::SaveValues values;
            std::string error;
            if (!config_.saves->load(slot, values, error,Physics::ScenePhysics::saveContract(scene_),
                !Physics::ScenePhysics::usedWorlds(scene_).jolt)) return {sol::make_object(lua_, sol::nil), error};
            sol::table result = lua_.create_table();
            for (const auto& [key, value] : values)
                std::visit([&](const auto& v) { result[key] = v; }, value);
            return {result, {}};
        });
        registerMethod(saveApi, "write", [this, entity, generation](const std::string& slot, sol::table values) -> std::tuple<bool, std::string> {
            if (!validScriptCapability(entity,generation) || !config_.saves) return {false, "Project save storage unavailable"};
            Project::SaveValues data;
            for (const auto& pair : values)
            {
                if (data.size() >= 64 || pair.first.get_type() != sol::type::string)
                    return {false, "Save tables require at most 64 string keys"};
                const auto key = pair.first.as<std::string>();
                const auto& value = pair.second;
                if (value.get_type() == sol::type::boolean) data[key] = value.as<bool>();
                else if (value.get_type() == sol::type::string) data[key] = value.as<std::string>();
                else if (value.get_type() == sol::type::number)
                {
                    auto* state = value.lua_state();
                    const int top = lua_gettop(state);
                    value.push(state);
                    const bool integer = lua_isinteger(state, -1) != 0;
                    lua_settop(state, top);
                    if (integer) data[key] = value.as<std::int64_t>();
                    else data[key] = value.as<double>();
                }
                else return {false, "Save values must be scalar booleans, numbers or strings"};
            }
            std::string error;
            const bool saved = config_.saves->save(slot, data, error,Physics::ScenePhysics::saveContract(scene_));
            return {saved, error};
        });
        environment["Save"] = std::move(saveApi);

        sol::table sceneApi = lua_.create_table();
        sol::table ambientApi = lua_.create_table();
        const auto readEnvironment = [this,entity,generation]() {
            if (!validScriptCapability(entity,generation)) throw sol::error("Scene environment is no longer available");
            return scene_.environmentSettings();
        };
        registerMethod(ambientApi, "get_ambient_color", [this,readEnvironment]() {
            const auto color = readEnvironment().ambientColor;
            return lua_.create_table_with("r",color.r,"g",color.g,"b",color.b);
        });
        registerMethod(ambientApi, "get_ambient_intensity", [readEnvironment]() {
            return readEnvironment().ambientIntensity;
        });
        registerMethod(ambientApi, "is_enabled", [readEnvironment]() { return readEnvironment().enabled; });
        registerMethod(ambientApi, "get_background_color", [this,readEnvironment]() {
            const auto c = readEnvironment().display.backgroundColor;
            return lua_.create_table_with("r",c.r,"g",c.g,"b",c.b);
        });
        registerMethod(ambientApi, "is_background_overridden", [readEnvironment]() {
            return readEnvironment().display.overrideBackground;
        });
        registerMethod(ambientApi, "set_background_override", [this,readEnvironment](sol::object enabled) {
            auto value = readEnvironment();
            if (enabled.get_type() != sol::type::boolean) return false;
            value.display.overrideBackground = enabled.as<bool>();
            return scene_.setEnvironmentSettings(value);
        });
        registerMethod(ambientApi, "set_background_color", [this,readEnvironment](sol::variadic_args args) {
            auto value = readEnvironment();
            if (args.size() != 3) return false;
            for (int i = 0; i < 3; ++i) {
                if (args[i].get_type() != sol::type::number) return false;
                const auto channel = args[i].as<double>();
                if (!(channel >= 0 && channel <= 1)) return false;
                value.display.backgroundColor[i] = static_cast<float>(channel);
            }
            value.display.overrideBackground = true;
            return scene_.setEnvironmentSettings(value);
        });
        // Only the texture already resolved by the project may be enabled at runtime.
        registerMethod(ambientApi, "get_skybox_texture", [readEnvironment]() {
            const auto id = readEnvironment().sky.texture;
            return id.isValid() ? id.toString() : std::string{};
        });
        registerMethod(ambientApi, "is_skybox_enabled", [readEnvironment]() { return readEnvironment().sky.enabled; });
        registerMethod(ambientApi, "is_shadow_enabled", [readEnvironment]() { return readEnvironment().shadows.enabled; });
        const auto toggleOutdoor = [this,readEnvironment](sol::object arg, bool sky) {
            auto value = readEnvironment();
            if (arg.get_type() != sol::type::boolean) return false;
            (sky ? value.sky.enabled : value.shadows.enabled) = arg.as<bool>();
            return scene_.setEnvironmentSettings(value);
        };
        registerMethod(ambientApi, "set_skybox_enabled", [toggleOutdoor](sol::object arg) { return toggleOutdoor(arg,true); });
        registerMethod(ambientApi, "set_shadow_enabled", [toggleOutdoor](sol::object arg) { return toggleOutdoor(arg,false); });
        registerMethod(ambientApi, "get_skybox_rotation", [readEnvironment]() { return readEnvironment().sky.rotationDegrees; });
        registerMethod(ambientApi, "get_shadow_distance", [readEnvironment]() { return readEnvironment().shadows.distance; });
        registerMethod(ambientApi, "get_shadow_bias", [readEnvironment]() { return readEnvironment().shadows.bias; });
        const auto setOutdoor = [this,readEnvironment](sol::object arg, double low, double high, auto field) {
            auto value = readEnvironment();
            if (arg.get_type() != sol::type::number) return false;
            const double number = arg.as<double>();
            if (!(number >= low && number <= high)) return false;
            field(value) = static_cast<float>(number);
            return scene_.setEnvironmentSettings(value);
        };
        registerMethod(ambientApi, "set_skybox_rotation", [setOutdoor](sol::object arg) {
            return setOutdoor(arg,-360,360,[](auto& env) -> float& { return env.sky.rotationDegrees; });
        });
        registerMethod(ambientApi, "set_shadow_distance", [setOutdoor](sol::object arg) {
            return setOutdoor(arg,1,1000,[](auto& env) -> float& { return env.shadows.distance; });
        });
        registerMethod(ambientApi, "set_shadow_bias", [setOutdoor](sol::object arg) {
            return setOutdoor(arg,0,8,[](auto& env) -> float& { return env.shadows.bias; });
        });
        registerMethod(ambientApi, "get_source", [readEnvironment]() {
            constexpr const char* names[]={"none","solid","sky","texture"};
            return names[static_cast<int>(readEnvironment().source())];
        });
        registerMethod(ambientApi, "set_source", [this,readEnvironment](sol::object arg) {
            auto value=readEnvironment();
            if (arg.get_type()!=sol::type::string) return false;
            const auto name=arg.as<std::string>();
            if (name=="none") value.setSource(Scene::EnvironmentSource::None);
            else if (name=="solid") value.setSource(Scene::EnvironmentSource::Solid);
            else if (name=="sky") value.setSource(Scene::EnvironmentSource::Sky);
            else if (name=="texture") value.setSource(Scene::EnvironmentSource::Texture);
            else return false;
            return scene_.setEnvironmentSettings(value);
        });
        registerMethod(ambientApi, "get_ibl_texture", [readEnvironment]() {
            auto id=readEnvironment().ibl.texture;
            return id.isValid()?id.toString():std::string{};
        });
        registerMethod(ambientApi, "get_ibl_intensity", [readEnvironment]() { return readEnvironment().ibl.intensity; });
        registerMethod(ambientApi, "get_ibl_rotation", [readEnvironment]() { return readEnvironment().ibl.rotationDegrees; });
        registerMethod(ambientApi, "get_ibl_sync", [readEnvironment]() { return readEnvironment().ibl.syncSkyRotation; });
        registerMethod(ambientApi, "set_ibl_intensity", [setOutdoor](sol::object arg) {
            return setOutdoor(arg,0,1000,[](auto& env) -> float& { return env.ibl.intensity; });
        });
        registerMethod(ambientApi, "set_ibl_rotation", [setOutdoor](sol::object arg) {
            return setOutdoor(arg,-360,360,[](auto& env) -> float& { return env.ibl.rotationDegrees; });
        });
        registerMethod(ambientApi, "set_ibl_sync", [this,readEnvironment](sol::object arg) {
            auto value=readEnvironment();
            if (arg.get_type()!=sol::type::boolean) return false;
            value.ibl.syncSkyRotation=arg.as<bool>();
            return scene_.setEnvironmentSettings(value);
        });
        registerMethod(ambientApi, "get_exposure_ev", [readEnvironment]() {
            return readEnvironment().display.exposureEV;
        });
        registerMethod(ambientApi, "set_exposure_ev", [this,readEnvironment](sol::object ev) {
            auto value = readEnvironment();
            if (ev.get_type() != sol::type::number) return false;
            const auto stops = ev.as<double>();
            if (!(stops >= -10 && stops <= 10)) return false;
            value.display.exposureEV = static_cast<float>(stops);
            return scene_.setEnvironmentSettings(value);
        });
        registerMethod(ambientApi, "get_tone_mapping", [readEnvironment]() {
            return readEnvironment().display.toneMapping == Scene::ToneMapping::Reinhard ? "reinhard" : "none";
        });
        registerMethod(ambientApi, "set_tone_mapping", [this,readEnvironment](sol::object mode) {
            auto value = readEnvironment();
            if (mode.get_type() != sol::type::string) return false;
            const auto name = mode.as<std::string>();
            if (name == "none") value.display.toneMapping = Scene::ToneMapping::None;
            else if (name == "reinhard") value.display.toneMapping = Scene::ToneMapping::Reinhard;
            else return false;
            return scene_.setEnvironmentSettings(value);
        });
        const auto updateEnvironment = [this,readEnvironment](sol::variadic_args args, bool color)
            -> std::tuple<bool,std::string> {
            auto value = readEnvironment();
            if (args.size() != (color ? 3u : 1u)) return {false,"Expected RGB or one intensity"};
            for (std::size_t i=0; i<args.size(); ++i) {
                if (args[i].get_type() != sol::type::number) return {false,"Expected numeric ambient value"};
                const auto number = args[i].as<double>();
                if (!std::isfinite(number) || number < 0 || number > 1000)
                    return {false,"Ambient value outside [0,1000]"};
                if (color) value.ambientColor[static_cast<int>(i)] = static_cast<float>(number);
                else value.ambientIntensity = static_cast<float>(number);
            }
            value.setSource(Scene::EnvironmentSource::Solid);
            if (!scene_.setEnvironmentSettings(value)) return {false,"Invalid environment settings"};
            return {true,""};
        };
        registerMethod(ambientApi, "set_ambient_color", [updateEnvironment](sol::variadic_args args) {
            return updateEnvironment(args,true);
        });
        registerMethod(ambientApi, "set_ambient_intensity", [updateEnvironment](sol::variadic_args args) {
            return updateEnvironment(args,false);
        });
        registerMethod(ambientApi, "set_enabled", [this,readEnvironment](sol::object enabled) {
            auto value = readEnvironment();
            if (enabled.get_type() != sol::type::boolean) return false;
            value.setSource(enabled.as<bool>()?Scene::EnvironmentSource::Solid:Scene::EnvironmentSource::None);
            return scene_.setEnvironmentSettings(value);
        });
        sceneApi["environment"] = ambientApi;
        registerMethod(sceneApi, "get_camera_projection",[this,entity,generation](const std::string& text) {
            const auto id=Core::Uuid::parse(text);
            if(!validScriptCapability(entity,generation)||!id||!scene_.hasComponent<Scene::CameraComponent>({*id}))return -1;
            return scene_.getComponent<Scene::CameraComponent>({*id}).projectionMode;
        });
        registerMethod(sceneApi, "set_camera_projection",[this,entity,generation](const std::string& text,int mode) {
            const auto id=Core::Uuid::parse(text);
            if(!validScriptCapability(entity,generation)||!id||!scene_.hasComponent<Scene::CameraComponent>({*id}))return false;
            auto candidate=scene_.getComponent<Scene::CameraComponent>({*id});candidate.projectionMode=mode;
            if(!Scene::validCamera(candidate))return false;
            scene_.getComponent<Scene::CameraComponent>({*id})=candidate;return true;
        });
        registerMethod(sceneApi, "set_sprite_tint", [this, entity, generation](const std::string& text,
            float r, float g, float b, float a) {
            const auto id = Core::Uuid::parse(text);
            if (!validScriptCapability(entity,generation) || !id) return false;
            const Scene::Entity target{*id};
            if (!scene_.isAlive(target) || !scene_.hasComponent<Scene::SpriteComponent>(target)) return false;
            for (const auto value : {r,g,b,a})
                if (!std::isfinite(value) || value < 0 || value > 1) return false;
            scene_.getComponent<Scene::SpriteComponent>(target).tint = {r,g,b,a};
            return true;
        });
        registerMethod(sceneApi, "load", [this, entity, generation](const std::string& text) {
            const auto id = Core::Uuid::parse(text);
            return validScriptCapability(entity,generation) && id && config_.requestScene && config_.requestScene(*id);
        });
        registerMethod(sceneApi, "emit_system_event", [this, entity, generation](std::string topic, std::string payload) {
            return validScriptCapability(entity, generation) && config_.emitSystemEvent
                && config_.emitSystemEvent(entity.id, std::move(topic), std::move(payload));
        });
        environment["Scene"] = std::move(sceneApi);
        sol::table animationApi=lua_.create_table();
        registerMethod(animationApi, "set_bool", [this, entity, generation](const std::string& name, bool value) {
            return validScriptCapability(entity, generation) && animationGraphs_.setBoolean(entity, name, value);
        });
        registerMethod(animationApi, "set_number", [this, entity, generation](const std::string& name, double value) {
            return validScriptCapability(entity, generation) && animationGraphs_.setNumber(entity, name, value);
        });
        registerMethod(animationApi, "trigger", [this, entity, generation](const std::string& name) {
            return validScriptCapability(entity, generation) && animationGraphs_.trigger(entity, name);
        });
        registerMethod(animationApi, "reset_trigger", [this, entity, generation](const std::string& name) {
            return validScriptCapability(entity, generation) && animationGraphs_.resetTrigger(entity, name);
        });
        registerMethod(animationApi, "_dispatch",[this,entity,generation](const std::string& command,
            sol::optional<sol::object> argument,sol::optional<bool> restart)->sol::object {
            const auto boolean=[&](bool value){return sol::make_object(lua_,value);};
            if(!validScriptCapability(entity,generation))return boolean(false);
            if (const auto* player = animationGraphs_.player(entity); player && command != "scale") {
                if (command == "sample") {
                    const auto sample = player->sprite();
                    const auto playback = player->playback();
                    auto t = lua_.create_table();
                    t["state"] = playback.name;
                    t["state_id"] = playback.state.toString();
                    t["frame"] = sample.frame;
                    t["time"] = playback.time;
                    t["finished"] = playback.finished;
                    t["texture"] = sample.texture.isValid() ? sample.texture.toString() : "";
                    t["fade_weight"] = playback.fadeWeight;
                    return sol::make_object(lua_, t);
                }
                if (!argument) return boolean(false);
                const auto& value = *argument;
                if (command == "play" && value.is<std::string>()) {
                    const auto state = Core::Uuid::parse(value.as<std::string>());
                    return boolean(state && animationGraphs_.play(entity, *state, restart.value_or(false)));
                }
                if (command == "seek" && value.is<double>()) return boolean(animationGraphs_.seek(entity, value.as<double>()));
                if (command == "speed" && value.is<double>()) return boolean(animationGraphs_.setSpeed(entity, value.as<double>()));
                if (command == "paused" && value.is<bool>()) return boolean(animationGraphs_.setPaused(entity, value.as<bool>()));
                return boolean(false);
            }
            if(command=="sample") {const auto sample=animations_.sample(entity);auto t=lua_.create_table();t["state"]=sample.state;t["frame"]=sample.frame;t["time"]=sample.time;t["finished"]=sample.finished;t["texture"]=sample.texture.isValid()?sample.texture.toString():"";return sol::make_object(lua_,t);}
            if(!argument)return boolean(false);
            const auto& value=*argument;
            if(command=="play")return boolean(value.is<std::string>()&&animations_.play(entity,value.as<std::string>(),restart.value_or(false)));
            if(command=="seek")return boolean(value.is<double>()&&animations_.seek(entity,value.as<double>()));
            if(command=="paused") {if(!value.is<bool>()||!scene_.hasComponent<Scene::AnimatorComponent>(entity))return boolean(false);scene_.getComponent<Scene::AnimatorComponent>(entity).paused=value.as<bool>();return boolean(true);}
            if(!value.is<double>())return boolean(false);const double number=value.as<double>();
            if(!std::isfinite(number)||number<0||number>100)return boolean(false);
            if(command=="scale"){animationTimeScale_=number;return boolean(true);}
            if(command=="speed"&&scene_.hasComponent<Scene::AnimatorComponent>(entity)){scene_.getComponent<Scene::AnimatorComponent>(entity).speed=float(number);return boolean(true);}
            return boolean(false);
        });
        sol::protected_function animationFacade=lua_.script(R"lua(return function(api)
            local dispatch=api._dispatch
            api.play=function(state,restart) return dispatch('play',state,restart) end
            api.seek=function(time) return dispatch('seek',time) end
            api.set_paused=function(paused) return dispatch('paused',paused) end
            api.set_speed=function(speed) return dispatch('speed',speed) end
            api.set_time_scale=function(scale) return dispatch('scale',scale) end
            api.sample=function() return dispatch('sample') end
            api._dispatch=nil
            return api
        end)lua",sol::script_pass_on_error);
        environment["Animation"]=animationFacade(animationApi);
        sol::table prefabApi = lua_.create_table();
        registerMethod(prefabApi, "spawn", [this, entity, generation](const std::string& text, float x, float y) {
            const auto id = Core::Uuid::parse(text);
            if (!validScriptCapability(entity,generation) || !id || !config_.spawnPrefab
                || !std::isfinite(x) || !std::isfinite(y)) return std::string{};
            const auto root = config_.spawnPrefab(*id, x, y);
            return root.isValid() ? root.toString() : std::string{};
        });
        environment["Prefab"] = std::move(prefabApi);

        sol::table physicsApi = lua_.create_table();
        registerMethod(physicsApi, "set_velocity", [this, entity, generation](float x, float y) {
            if (!validScriptCapability(entity,generation) || !scene_.hasComponent<Scene::RigidBody2DComponent>(entity)
                || !std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 1000 || std::abs(y) > 1000)
                return false;
            auto& body = scene_.getComponent<Scene::RigidBody2DComponent>(entity);
            if (body.bodyType == 0) return false;
            body.linearVelocity = {x, y};
            return true;
        });
        registerMethod(physicsApi, "get_velocity", [this, entity, generation]() {
            if (!validScriptCapability(entity,generation) || !scene_.hasComponent<Scene::RigidBody2DComponent>(entity))
                return std::make_tuple(0.0F, 0.0F);
            const auto v = scene_.getComponent<Scene::RigidBody2DComponent>(entity).linearVelocity;
            return std::make_tuple(v.x, v.y);
        });
        installPhysicsBindings(lua_,environment,physicsApi,scene_,entity,config_.physics);
        environment["Physics"] = std::move(physicsApi);

        sol::table audioApi = lua_.create_table();
        auto audioFailure = [this, entity, generation, source](const std::string& callback) {
            std::string message = "Audio request rejected: invalid entity, asset, volume or unavailable backend";
            if (audio_ != nullptr && !audio_->lastError().empty()) message = std::string(audio_->lastError());
            diagnostic(ScriptDiagnosticSeverity::Warning, ScriptDiagnosticKind::AudioUnavailable,
                entity, source.id, source.name, callback, std::move(message));
            return false;
        };
        registerMethod(audioApi, "play", [this, entity, generation, audioFailure](const std::string& id,
            float volume, sol::optional<bool> loop) {
            const auto asset = Core::Uuid::parse(id);
            if (validScriptCapability(entity,generation) && audio_ && asset && std::isfinite(volume)
                && audio_->playLooped(*asset, std::clamp(volume, 0.0F, 1.0F), loop.value_or(false))) return true;
            return audioFailure("Audio.play");
        });
        registerMethod(audioApi, "stop", [this, entity, generation, audioFailure](const std::string& id) {
            const auto asset = Core::Uuid::parse(id);
            if (validScriptCapability(entity,generation) && audio_ && asset && audio_->validAsset(*asset))
            { audio_->stop(*asset); return true; }
            return audioFailure("Audio.stop");
        });
        registerMethod(audioApi, "set_volume", [this, entity, generation, audioFailure](const std::string& id, float volume) {
            const auto asset = Core::Uuid::parse(id);
            if (validScriptCapability(entity,generation) && audio_ && asset && std::isfinite(volume)
                && audio_->setVolume(*asset, std::clamp(volume, 0.0F, 1.0F))) return true;
            return audioFailure("Audio.set_volume");
        });
        registerMethod(audioApi, "set_looping", [this, entity, generation, audioFailure](const std::string& id, bool loop) {
            const auto asset = Core::Uuid::parse(id);
            if (validScriptCapability(entity,generation) && audio_ && asset && audio_->setLooping(*asset, loop)) return true;
            return audioFailure("Audio.set_looping");
        });
        environment["Audio"] = std::move(audioApi);

        sol::table parameters = lua_.create_table();
        std::map<std::string, Scene::ScriptParameterValue, std::less<>> effective;
        if (declarations.empty())
            effective = component.parameters;
        else
        {
            for (const auto& declaration : declarations)
            {
                const auto override = component.parameters.find(declaration.name);
                effective[declaration.name] = override != component.parameters.end()
                    && isValidScriptParameterValue(declaration, override->second)
                    ? override->second
                    : declaration.defaultValue;
            }
        }
        for (const auto& [name, value] : effective)
        {
            std::visit(
                [this, &parameters, &name](const auto& typedValue) {
                    using Value = std::decay_t<decltype(typedValue)>;
                    if constexpr (std::is_same_v<Value, glm::vec2> || std::is_same_v<Value, glm::vec3>)
                    {
                        sol::table vector = lua_.create_table();
                        vector[1] = typedValue.x;
                        vector[2] = typedValue.y;
                        vector["x"] = typedValue.x;
                        vector["y"] = typedValue.y;
                        if constexpr (std::is_same_v<Value, glm::vec3>) {vector[3]=typedValue.z;vector["z"]=typedValue.z;}
                        parameters[name] = std::move(vector);
                    }
                    else if constexpr (std::is_same_v<Value, Core::Uuid>)
                    {
                        parameters[name] = typedValue.toString();
                    }
                    else if constexpr (std::is_same_v<Value, Scene::EntityReference>)
                    {
                        parameters[name] = typedValue.id.isValid() ? typedValue.id.toString() : std::string{};
                    }
                    else
                    {
                        parameters[name] = typedValue;
                    }
                },
                value);
        }
        environment["params"] = std::move(parameters);
        environment["print"] = [this, entity, generation, source](sol::variadic_args arguments) {
            std::string message;
            for (const auto argument : arguments)
            {
                if (!message.empty())
                    message += '\t';
                const sol::protected_function toString = sol::state_view(arguments.lua_state())["tostring"];
                const sol::protected_function_result converted = toString(argument);
                if (converted.valid())
                    message += converted.get<std::string>();
                else
                    message += "<value>";
            }
            diagnostic(
                ScriptDiagnosticSeverity::Info,
                ScriptDiagnosticKind::Output,
                entity,
                source.id,
                source.name,
                "print",
                std::move(message));
        };
        return environment;
    }

    std::optional<Instance> load(
        const Scene::Entity entity,
        const Scene::ScriptInstance& component)
    {
        DiagnosticScope scope(diagnosticInstance_,component.instanceId);
        ScriptSource source;
        std::string error;
        if (!sourceProvider_ || !sourceProvider_(component.scriptAsset, source, error))
        {
            diagnostic(
                ScriptDiagnosticSeverity::Error,
                ScriptDiagnosticKind::Source,
                entity,
                component.scriptAsset,
                source.name,
                "load",
                error.empty() ? "Script source is unavailable" : std::move(error));
            return std::nullopt;
        }
        if (source.text.size() > config_.maximumSourceBytes)
        {
            diagnostic(
                ScriptDiagnosticSeverity::Error,
                ScriptDiagnosticKind::Limit,
                entity,
                component.scriptAsset,
                source.name,
                "load",
                "Script source exceeds the configured size limit");
            return std::nullopt;
        }

        if (source.text.starts_with(LogicGraphSourceMarker))
        {
            auto graph = compileLogicGraph(logicGraphDocument(source.text));
            if (!graph) {
                diagnostic(ScriptDiagnosticSeverity::Error, ScriptDiagnosticKind::Compile,
                    entity, component.scriptAsset, source.name, "graph", graph.error);
                return std::nullopt;
            }
            if(graph.source.size()>config_.maximumSourceBytes) {
                diagnostic(ScriptDiagnosticSeverity::Error,ScriptDiagnosticKind::Limit,
                    entity,component.scriptAsset,source.name,"graph","Compiled graph exceeds source size limit");return std::nullopt;
            }
            source.text = std::move(graph.source);
        }
        const ScriptParameterSchemaResult schema =
            parseScriptParameterSchema(source.text, source.name, moduleProvider_);
        if (!schema)
        {
            diagnostic(
                ScriptDiagnosticSeverity::Error,
                ScriptDiagnosticKind::Compile,
                entity,
                component.scriptAsset,
                source.name,
                "parameters",
                schema.error);
            return std::nullopt;
        }
        const auto prepared=prepareScriptComponentCopy(component,schema,error);
        if(!prepared.instance) {diagnostic(ScriptDiagnosticSeverity::Error,ScriptDiagnosticKind::Source,entity,component.scriptAsset,source.name,"component",error);return {};}
        if(!schema.componentJson.empty()&&config_.components&&!config_.components->find(prepared.instance->fields->type)) {diagnostic(ScriptDiagnosticSeverity::Error,ScriptDiagnosticKind::Source,entity,component.scriptAsset,source.name,"component","Component definition is unavailable or ambiguous");return {};}
        sol::table scheduler;
        const auto generation = ++nextInstanceGeneration_;
        auto dependencies = std::make_shared<std::set<Core::Uuid>>();
        sol::environment environment = makeEnvironment(
            entity, *prepared.instance, source, schema.declarations, scheduler, dependencies, generation);
        sol::load_result loaded = lua_.load(source.text, source.name, sol::load_mode::text);
        if (!loaded.valid())
        {
            const sol::error luaError = loaded;
            diagnostic(
                ScriptDiagnosticSeverity::Error,
                ScriptDiagnosticKind::Compile,
                entity,
                component.scriptAsset,
                source.name,
                "load",
                luaError.what());
            return std::nullopt;
        }
        sol::protected_function chunk = loaded;
        sol::set_environment(environment, chunk);
        sol::protected_function_result result = callProtected(chunk);
        if (!result.valid())
        {
            const sol::error luaError = result;
            diagnostic(
                ScriptDiagnosticSeverity::Error,
                ScriptDiagnosticKind::Runtime,
                entity,
                component.scriptAsset,
                source.name,
                "load",
                luaError.what());
            return std::nullopt;
        }
        const sol::optional<sol::table> module = result;
        if (!module.has_value())
        {
            diagnostic(
                ScriptDiagnosticSeverity::Error,
                ScriptDiagnosticKind::Compile,
                entity,
                component.scriptAsset,
                source.name,
                "load",
                "Script must return a module table");
            return std::nullopt;
        }
        Instance instance{
            entity,
            component.scriptAsset,
            std::move(source.name),
            std::move(environment),
            *module,
            std::move(scheduler),
            std::move(dependencies),
            true,
            false,
            false,
            generation};
        instance.scriptId = component.instanceId;
        if(!schema.componentJson.empty()) {
            instance.fields=prepared.fields;
            if(!prepared.commit(scene_,entity))return {};
            sol::protected_function bind=componentSupport_["bind"];
            auto bound=bind(instance.module,component.instanceId.toString(),generation);
            if(!bound.valid())return {};
            instance.environment["params"]=bound.get<sol::object>();
        }
        generationIds_.resize(static_cast<std::size_t>(generation));
        generationIds_[generation-1] = component.instanceId;
        return instance;
    }

    template<typename... Arguments>
    void invoke(Instance& instance, const std::string_view callback, Arguments&&... arguments)
    {
        DiagnosticScope scope(diagnosticInstance_,instance.scriptId);
        sol::object object = instance.module[std::string(callback)];
        if (!object.valid() || object.get_type() == sol::type::nil)
            return;
        if (object.get_type() != sol::type::function)
        {
            diagnostic(
                ScriptDiagnosticSeverity::Error,
                ScriptDiagnosticKind::Compile,
                instance.entity,
                instance.asset,
                instance.sourceName,
                std::string(callback),
                "Lifecycle member is not a function");
            instance.active = false;
            removeSubscriptions(instance);
            return;
        }
        sol::protected_function function = object.as<sol::protected_function>();
        sol::protected_function_result result = callProtected(
            function,
            instance.module,
            std::forward<Arguments>(arguments)...);
        if (result.valid())
            return;
        const sol::error luaError = result;
        const std::string message = luaError.what();
        diagnostic(
            ScriptDiagnosticSeverity::Error,
            executionErrorKind(message),
            instance.entity,
            instance.asset,
            instance.sourceName,
            std::string(callback),
            message);
        instance.active = false;
        removeSubscriptions(instance);
    }

    template<typename Function, typename... Arguments>
    sol::protected_function_result callProtected(Function& function, Arguments&&... arguments)
    {
        if (config_.instructionLimitPerCallback > 0)
        {
            lua_sethook(
                lua_.lua_state(),
                instructionLimitHook,
                LUA_MASKCOUNT,
                static_cast<int>(std::min<std::size_t>(
                    config_.instructionLimitPerCallback,
                    static_cast<std::size_t>(std::numeric_limits<int>::max()))));
        }
        memory_.enforcing = config_.maximumMemoryBytes > 0;
        sol::protected_function_result result = function(std::forward<Arguments>(arguments)...);
        memory_.enforcing = false;
        lua_sethook(lua_.lua_state(), nullptr, 0, 0);
        return result;
    }

public:
    Scene::Scene& scene_;
    ScriptSourceProvider sourceProvider_;
    const Runtime::InputState* input_ = nullptr;
    ScriptAudioApi* audio_ = nullptr;
    ScriptEngineConfig config_;
    Animation::AnimatorSystem animations_;
    Animation::AnimationGraphSystem animationGraphs_;
    double animationTimeScale_=1;
    ScriptModuleProvider moduleProvider_;
    LuaMemoryBudget memory_;
    sol::state lua_;
    sol::table componentSupport_;
    std::map<Core::Uuid, Instance> instances_;
    std::vector<Core::Uuid> generationIds_;
    std::set<Core::Uuid> attemptedEntities_;
    std::vector<ScriptDiagnostic> diagnostics_;
    std::uint64_t droppedDiagnostics_=0;
    bool running_ = false;
    bool inUiCallback_ = false;
    bool collisionBatch_ = false;
};

ScriptEngine::ScriptEngine(
    Scene::Scene& scene,
    ScriptSourceProvider sourceProvider,
    const Runtime::InputState* input,
    ScriptAudioApi* audio,
    ScriptEngineConfig config,
    ScriptModuleProvider moduleProvider)
    : impl_(std::make_unique<Impl>(
          scene,
          std::move(sourceProvider),
          input,
          audio,
          config,
          std::move(moduleProvider)))
{
}

ScriptEngine::~ScriptEngine()
{
    if (impl_)
        impl_->stop();
}

ScriptEngine::ScriptEngine(ScriptEngine&&) noexcept = default;
ScriptEngine& ScriptEngine::operator=(ScriptEngine&&) noexcept = default;

bool ScriptEngine::start()
{
    return impl_->start();
}

void ScriptEngine::fixedUpdate(const double timeStepSeconds)
{
    impl_->tick("fixed_update", timeStepSeconds);
    impl_->advanceAnimations(timeStepSeconds);
}

void ScriptEngine::update(const double frameDeltaSeconds)
{
    impl_->tick("update", frameDeltaSeconds);
    impl_->advanceAnimationGraphs(frameDeltaSeconds);
}

void ScriptEngine::deliverSystemEvents(std::span<const Scene::SystemEvent> events)
{
    if (!impl_->running_ || events.empty()) return;
    impl_->deliverSystemEvents(events);
}

Animation::AnimationGraphSystem& ScriptEngine::animationGraphs() noexcept
{ return impl_->animationGraphs_; }

const Animation::AnimationGraphSystem& ScriptEngine::animationGraphs() const noexcept
{ return impl_->animationGraphs_; }

void ScriptEngine::stop()
{
    impl_->stop();
}

bool ScriptEngine::reload(const Core::Uuid scriptAsset)
{
    return impl_->reload(scriptAsset);
}

bool ScriptEngine::running() const noexcept
{
    return impl_->running_;
}

std::size_t ScriptEngine::instanceCount() const noexcept
{
    return impl_->instances_.size();
}

const std::vector<ScriptDiagnostic>& ScriptEngine::diagnostics() const noexcept
{
    return impl_->diagnostics_;
}

void ScriptEngine::clearDiagnostics()
{
    impl_->diagnostics_.clear();
}
std::uint64_t ScriptEngine::droppedDiagnostics()const noexcept{return impl_->droppedDiagnostics_;}
}

void Arc::Scripting::ScriptEngine::collision(Core::Uuid first, Core::Uuid second, bool trigger, bool began,
    Scene::PhysicsBackend backend, Core::Uuid worldSession, Core::Uuid firstCollider, Core::Uuid secondCollider)
{
    impl_->collision(first, second, trigger, began, backend, worldSession,firstCollider,secondCollider);
}

void Arc::Scripting::ScriptEngine::beginCollisionEvents() { impl_->collisionBatch_ = true; }
void Arc::Scripting::ScriptEngine::endCollisionEvents()
{
    impl_->endCollisionEvents();
}

void Arc::Scripting::ScriptEngine::drawUi()
{
    impl_->drawUi();
}

void Arc::Scripting::ScriptEngine::characterEvents() { impl_->characterEvents(); }

bool Arc::Scripting::validateScriptSyntax(std::string_view source)
{
    if (source.size() > 32768 || source.find('\0') != std::string_view::npos) return false;
    LuaMemoryBudget memory{0, 8 * 1024 * 1024, false};
    sol::state lua(sol::default_at_panic, budgetAllocate, &memory);
    memory.enforcing = true;
    const auto result = lua.load(source, "AI candidate", sol::load_mode::text);
    return result.valid();
}
