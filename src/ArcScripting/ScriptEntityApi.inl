// Private ScriptEngine::Impl implementation; all handles resolve in this scene.
struct MessageValue final
{
    using Key = std::variant<std::int64_t, std::string>;
    using Table = std::map<Key, MessageValue>;
    std::variant<bool, std::int64_t, double, std::string, Table> value = Table{};
};
struct PendingMessage final
{
    Core::Uuid sender, target;
    std::uint64_t generation;
    std::string name;
    std::shared_ptr<const MessageValue> payload;
    bool event = false;
};
std::deque<PendingMessage> messages_;
std::map<std::string, std::map<Core::Uuid, std::uint64_t>, std::less<>> eventSubscriptions_;
std::size_t subscriptionCount_ = 0;
std::uint64_t nextInstanceGeneration_ = 0;
bool stopping_ = false;
std::set<Core::Uuid> destructionRequests_;
bool committingDestructions_ = false;
const MessageValue* payloadToBuild_ = nullptr;

Instance* liveInstance(Core::Uuid id, std::uint64_t generation = 0)
{
    if (!running_ || stopping_) return nullptr;
    auto key=id;
    if(generation) {
        if(generation>generationIds_.size())return nullptr;
        key=generationIds_[generation-1];
    }
    const auto found=instances_.find(key);if(found==instances_.end())return nullptr;
    auto& instance=found->second;
    if((instance.entity.id!=id&&instance.scriptId!=id)||!instance.active||instance.closing
        ||(generation&&instance.generation!=generation))return nullptr;
    const auto* script=instanceComponent(instance);
    return script&&script->enabled&&script->scriptAsset==instance.asset?&instance:nullptr;
}

bool validScriptCapability(Scene::Entity entity,std::uint64_t generation)
{
    if(liveInstance(entity.id,generation))return true;
    if(const auto found=instances_.find(diagnosticInstance_);found!=instances_.end()) {
        const auto& instance=found->second;
        return instance.closing&&instance.entity==entity&&instance.generation==generation&&scene_.isAlive(entity);
    }
    return false;
}

bool hasComponent(Scene::Entity target, const std::string& name) const
{
    if (!scene_.isAlive(target)) return false;
    if (name == "Transform") return scene_.hasComponent<Scene::TransformComponent>(target);
    if (name == "Sprite") return scene_.hasComponent<Scene::SpriteComponent>(target);
    if (name == "Camera") return scene_.hasComponent<Scene::CameraComponent>(target);
    if (name == "RigidBody2D") return scene_.hasComponent<Scene::RigidBody2DComponent>(target);
    if (name == "BoxCollider2D") return scene_.hasComponent<Scene::BoxCollider2DComponent>(target);
    if (name == "Script") return scene_.hasComponent<Scene::ScriptComponent>(target);
    if (name.starts_with("project.")) {
        if(scene_.hasComponent<Scene::ScriptComponent>(target))for(const auto* script:scene_.getComponent<Scene::ScriptComponent>(target).instances())if(script->fields&&script->fields->type==name)return true;
        return false;
    }
    if (const auto* descriptor=Scene::ComponentRegistry::builtin(name)) return descriptor->contains(scene_,target);
    return false;
}

std::optional<Scene::Entity> resolveTarget(Scene::Entity owner, std::uint64_t generation,
    const std::string& text)
{
    if (!liveInstance(owner.id, generation)) return {};
    const auto id = Core::Uuid::parse(text);
    return id && scene_.isAlive({*id}) ? std::optional(Scene::Entity{*id}) : std::nullopt;
}

bool rejectCommunication(Scene::Entity owner, const std::string& api, const std::string& reason)
{
    if (const auto found = instances_.find(diagnosticInstance_); found != instances_.end())
        diagnostic(ScriptDiagnosticSeverity::Warning, ScriptDiagnosticKind::Runtime,
            owner, found->second.asset, found->second.sourceName, api, reason);
    return false;
}

static bool validMessageName(const std::string& name)
{
    return !name.empty() && name.size() <= 64 && std::all_of(name.begin(), name.end(),
        [](unsigned char c) { return c >= 32 && c < 127; });
}

MessageValue copyMessageValue(const sol::object& object, std::size_t& bytes,
    std::size_t& entries, unsigned depth = 0)
{
    if (depth > 8 || bytes > 16384 || entries > 256)
        throw std::runtime_error("Message payload exceeds depth, entry or byte limit");
    MessageValue result;
    switch (object.get_type())
    {
    case sol::type::boolean: result.value = object.as<bool>(); bytes += 1; break;
    case sol::type::number:
    {
        auto* state = object.lua_state();
        sol::stack::push(state, object);
        const bool integer = lua_isinteger(state, -1);
        const auto intValue = lua_tointeger(state, -1);
        const auto number = lua_tonumber(state, -1);
        lua_pop(state, 1);
        if (!std::isfinite(number)) throw std::runtime_error("Message numbers must be finite");
        if (integer) result.value = static_cast<std::int64_t>(intValue);
        else result.value = static_cast<double>(number);
        bytes += 8;
        break;
    }
    case sol::type::string:
    {
        const auto text = object.as<std::string_view>();
        if (text.size() > 4096) throw std::runtime_error("Message string exceeds 4096 bytes");
        bytes += text.size(); result.value = std::string(text); break;
    }
    case sol::type::table:
    {
        MessageValue::Table table;
        bytes += 8;
        for (const auto& pair : object.as<sol::table>())
        {
            if (++entries > 256) throw std::runtime_error("Message payload exceeds 256 entries");
            MessageValue::Key key;
            if (pair.first.get_type() == sol::type::string)
            {
                const auto text = pair.first.as<std::string_view>();
                if (text.size() > 4096) throw std::runtime_error("Message key exceeds 4096 bytes");
                bytes += text.size(); key = std::string(text);
            }
            else if (pair.first.get_type() == sol::type::number)
            {
                auto* state = pair.first.lua_state();
                sol::stack::push(state, pair.first);
                const bool integer = lua_isinteger(state, -1);
                const auto value = lua_tointeger(state, -1);
                lua_pop(state, 1);
                if (!integer) throw std::runtime_error("Message keys must be strings or integers");
                bytes += 8; key = static_cast<std::int64_t>(value);
            }
            else throw std::runtime_error("Message keys must be strings or integers");
            table.emplace(std::move(key), copyMessageValue(pair.second, bytes, entries, depth + 1));
        }
        result.value = std::move(table); break;
    }
    default: throw std::runtime_error("Message payload contains an unsupported value");
    }
    if (bytes > 16384) throw std::runtime_error("Message payload exceeds 16384 bytes");
    return result;
}

sol::object materializePayload(const MessageValue& value)
{
    return std::visit([this](const auto& item) -> sol::object {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, MessageValue::Table>)
        {
            auto table = lua_.create_table();
            for (const auto& [key, child] : item)
                std::visit([&](const auto& k) { table.set(k, materializePayload(child)); }, key);
            return sol::make_object(lua_, table);
        }
        else return sol::make_object(lua_, item);
    }, value.value);
}

void removeSubscriptions(Instance& instance)
{
    std::erase_if(messages_, [&](const PendingMessage& message) {
        return message.target == instance.scriptId && message.generation == instance.generation;
    });
    for (const auto& name : instance.subscriptions)
    {
        auto found = eventSubscriptions_.find(name);
        if (found == eventSubscriptions_.end()) continue;
        auto subscriber = found->second.find(instance.scriptId);
        if (subscriber != found->second.end() && subscriber->second == instance.generation)
        { found->second.erase(subscriber); --subscriptionCount_; }
        if (found->second.empty()) eventSubscriptions_.erase(found);
    }
    instance.subscriptions.clear();
}

bool queueMessage(Scene::Entity owner, std::uint64_t generation, const std::string& target,
    const std::string& name, sol::object data, bool event)
{
    if (!liveInstance(owner.id, generation)) return false;
    const auto api = event ? "Events.publish" : "Entity.send";
    if (!validMessageName(name)) return rejectCommunication(owner, api, "Message name must be 1-64 printable ASCII bytes");
    std::vector<std::pair<Core::Uuid, std::uint64_t>> recipients;
    if (event)
    {
        if (const auto found = eventSubscriptions_.find(name); found != eventSubscriptions_.end())
            for (const auto& [id, token] : found->second)
                if (liveInstance(id, token)) recipients.emplace_back(id, token);
    }
    else
    {
        const auto id = Core::Uuid::parse(target);
        if (!id) return rejectCommunication(owner, api, "Invalid target");
        for (auto* instance : orderedInstances())
            if ((instance->entity.id == *id || instance->scriptId == *id) && liveInstance(instance->scriptId, instance->generation))
                recipients.emplace_back(instance->scriptId, instance->generation);
        if (recipients.empty()) return rejectCommunication(owner, api, "Target must have an active enabled script in this scene");
    }
    if (recipients.size() > config_.maximumPendingMessages - std::min(messages_.size(), config_.maximumPendingMessages))
        return rejectCommunication(owner, api, "Scene message queue is full");
    std::shared_ptr<MessageValue> payload;
    try
    {
        if (data.valid() && data.get_type() != sol::type::nil && data.get_type() != sol::type::table)
            return rejectCommunication(owner, api, "Message payload must be a table or nil");
        std::size_t bytes = 0, entries = 0;
        payload = std::make_shared<MessageValue>();
        if (data.valid() && data.get_type() == sol::type::table)
            *payload = copyMessageValue(data, bytes, entries);
    }
    catch (const std::exception& error) { return rejectCommunication(owner, api, error.what()); }
    for (const auto& [id, token] : recipients)
        messages_.push_back({owner.id, id, token, name, payload, event});
    return true;
}

void deliverMessages()
{
    if (messages_.empty()) return;
    auto batch = std::move(messages_);
    messages_.clear();
    for (const auto& message : batch)
    {
        auto* instance = liveInstance(message.target, message.generation);
        if (!instance) continue;
        if (message.event && !instance->subscriptions.contains(message.name)) continue;
        // Build each recipient's copy inside a protected Lua call and its memory budget.
        payloadToBuild_ = message.payload.get();
        sol::protected_function build = lua_["__arc_build_message"];
        auto result = callProtected(build);
        payloadToBuild_ = nullptr;
        if (!result.valid())
        {
            const sol::error error = result;
            diagnostic(ScriptDiagnosticSeverity::Error, ScriptDiagnosticKind::Limit,
                instance->entity, instance->asset, instance->sourceName, "Message payload", error.what());
            instance->active = false;
        }
        else invoke(*instance, message.event ? "on_event" : "on_message",
            message.name, result.get<sol::object>(), message.sender.toString());
        if (!instance->active) removeSubscriptions(*instance);
    }
}

sol::table makeEventApi(Scene::Entity owner, std::uint64_t generation)
{
    auto api = lua_.create_table();
    registerMethod(api, "subscribe", [this, owner, generation](const std::string& name) {
        auto* instance = liveInstance(owner.id, generation);
        if (!instance) return false;
        if (!validMessageName(name)) return rejectCommunication(owner, "Events.subscribe", "Invalid event name");
        if (instance->subscriptions.contains(name)) return true;
        if (instance->subscriptions.size() >= 64 || subscriptionCount_ >= config_.maximumEventSubscriptions)
            return rejectCommunication(owner, "Events.subscribe", "Event subscription limit exceeded");
        instance->subscriptions.insert(name);
        eventSubscriptions_[name][instance->scriptId] = generation;
        ++subscriptionCount_;
        return true;
    });
    registerMethod(api, "unsubscribe", [this, owner, generation](const std::string& name) {
        auto* instance = liveInstance(owner.id, generation);
        if (!instance || !instance->subscriptions.erase(name)) return false;
        auto found = eventSubscriptions_.find(name);
        if (found != eventSubscriptions_.end())
        {
            subscriptionCount_ -= found->second.erase(instance->scriptId);
            if (found->second.empty()) eventSubscriptions_.erase(found);
        }
        return true;
    });
    registerMethod(api, "publish", [this, owner, generation](const std::string& name, sol::optional<sol::object> data) {
        return queueMessage(owner, generation, {}, name, data.value_or(sol::make_object(lua_, sol::nil)), true);
    });
    return api;
}

sol::object vectorObject(glm::vec3 v)
{
    auto table = lua_.create_table(); table["x"] = v.x; table["y"] = v.y; table["z"] = v.z;
    return sol::make_object(lua_, table);
}

sol::object targetTransform(Scene::Entity target, const std::string& field, bool world)
{
    try
    {
        if (field == "position") return vectorObject(world ? glm::vec3(scene_.worldTransform(target)[3])
            : scene_.getComponent<Scene::TransformComponent>(target).translation);
        const auto t = world ? scene_.worldTransformComponents(target) : scene_.getComponent<Scene::TransformComponent>(target);
        if (field == "scale") return vectorObject(t.scale);
        if (field == "euler") return vectorObject(glm::eulerAngles(t.rotation));
        auto q = lua_.create_table(); q["x"] = t.rotation.x; q["y"] = t.rotation.y;
        q["z"] = t.rotation.z; q["w"] = t.rotation.w; return sol::make_object(lua_, q);
    }
    catch (const std::exception&) { return sol::make_object(lua_, sol::nil); }
}

bool writeTargetTransform(Scene::Entity owner, Scene::Entity target, const std::string& field, bool world, sol::table value)
{
    try
    {
        auto t = world && field != "position" ? scene_.worldTransformComponents(target)
            : scene_.getComponent<Scene::TransformComponent>(target);
        const sol::optional<float> x = value["x"], y = value["y"], z = value["z"];
        if (!x || !y || !z || !std::isfinite(*x) || !std::isfinite(*y) || !std::isfinite(*z))
            return rejectCommunication(owner, "Entity.Transform", "Expected finite XYZ values");
        if (field == "position")
        {
            glm::vec3 position(*x, *y, *z);
            if (world && t.parent)
            {
                const auto parent = scene_.worldTransform({*t.parent});
                if (glm::determinant(parent) == 0) return rejectCommunication(owner, "Entity.Transform", "Singular parent Transform");
                position = glm::vec3(glm::inverse(parent) * glm::vec4(position, 1));
            }
            t.translation = position;
        }
        else if (field == "scale") t.scale = {*x, *y, *z};
        else if (field == "euler") t.rotation = glm::quat(glm::vec3(*x, *y, *z));
        else
        {
            const sol::optional<float> w = value["w"];
            if (!w) return rejectCommunication(owner, "Entity.Transform", "Expected quaternion XYZW values");
            t.rotation = glm::quat(*w, *x, *y, *z);
        }
        std::string error;
        if (!(world && field != "position" ? scene_.setWorldTransform(target, t, &error) : scene_.setTransform(target, t, &error)))
            return rejectCommunication(owner, "Entity.Transform", error);
        return true;
    }
    catch (const std::exception& error) { return rejectCommunication(owner, "Entity.Transform", error.what()); }
}

sol::object dataLuaValue(const nlohmann::json& value)
{
    if(value.is_boolean())return sol::make_object(lua_,value.get<bool>());
    if(value.is_number_integer())return sol::make_object(lua_,value.get<std::int64_t>());
    if(value.is_number())return sol::make_object(lua_,value.get<double>());
    if(value.is_string())return sol::make_object(lua_,value.get<std::string>());
    if(value.is_array()) {auto table=lua_.create_table();const char* keys[]={"x","y","z","w"};for(std::size_t i=0;i<value.size()&&i<4;++i)table[keys[i]]=value[i].get<double>();return sol::make_object(lua_,table);}
    return sol::make_object(lua_,sol::nil);
}
nlohmann::json dataJsonValue(const sol::object& value,const std::string& type)
{
    if(type=="bool"&&value.is<bool>())return value.as<bool>();
    if(type=="string"||type=="asset")return value.as<std::string>();
    if(type=="integer") {sol::stack::push(value.lua_state(),value);const bool integer=lua_isinteger(value.lua_state(),-1);lua_pop(value.lua_state(),1);if(!integer)throw std::runtime_error("Expected integer");return value.as<std::int64_t>();}
    if(type=="number")return value.as<double>();
    if(type=="vec2"||type=="vec3"||type=="vec4") {
        auto table=value.as<sol::table>();const char* keys[]={"x","y","z","w"};auto out=nlohmann::json::array();
        for(int i=0;i<(type=="vec2"?2:type=="vec3"?3:4);++i)out.push_back(table[keys[i]].get<double>());return out;
    }
    throw std::runtime_error("Unsupported data value");
}

#include "ScriptComponentBindings.inl"

sol::object componentProxy(Scene::Entity owner, std::uint64_t generation, Scene::Entity target, const std::string& name, Core::Uuid requested = {})
{
    if (!hasComponent(target, name)) return sol::make_object(lua_, sol::nil);
    const auto valid = [this, owner, generation, target, name] {
        return liveInstance(owner.id, generation) && hasComponent(target, name);
    };
    auto proxy = lua_.create_table();
    proxy["entity"] = target.id.toString();
    if (name == "Light" || name == "MeshRenderer" || name == "Sprite")
        bindRenderProxy(proxy, target, name, valid);
    if(name.starts_with("project.")) {
        for(auto* instance:orderedInstances())if(instance->entity==target&&(!requested.isValid()||instance->scriptId==requested)&&instance->fields&&liveInstance(instance->scriptId,instance->generation))
            if(const auto* script=instanceComponent(*instance);script&&script->fields&&script->fields->type==name)return scriptProxy(*instance);
        return sol::make_object(lua_,sol::nil);
    }
    else if (name == "Transform")
    {
        for (const bool world : {false, true}) for (const std::string field : {"position", "scale", "rotation", "euler"})
        {
            const std::string prefix = world ? "world_" : "local_";
            registerMethod(proxy, "get_" + prefix + field, [this, target, field, world, valid] {
                return valid() ? targetTransform(target, field, world) : sol::make_object(lua_, sol::nil);
            });
            registerMethod(proxy, "set_" + prefix + field, [this, owner, target, field, world, valid](sol::table value) {
                return valid() && writeTargetTransform(owner, target, field, world, value);
            });
        }
    }
    if (name == "Sprite")
    {
        registerMethod(proxy, "get_tint", [this, target, valid]() -> sol::object {
            if (!valid()) return sol::make_object(lua_, sol::nil);
            const auto color = scene_.getComponent<Scene::SpriteComponent>(target).tint;
            auto table = lua_.create_table(); table["r"] = color.r; table["g"] = color.g;
            table["b"] = color.b; table["a"] = color.a; return sol::make_object(lua_, table);
        });
        registerMethod(proxy, "set_tint", [this, target, valid](float r, float g, float b, float a) {
            if (!valid()) return false;
            auto candidate = scene_.getComponent<Scene::SpriteComponent>(target);
            candidate.tint = {r, g, b, a};
            if (!Scene::validSprite(candidate)) return false;
            scene_.getComponent<Scene::SpriteComponent>(target) = candidate; return true;
        });
    }
    if (name == "Camera")
    {
        registerMethod(proxy, "get_clipping", [this, target, valid]() -> sol::object {
            if (!valid()) return sol::make_object(lua_, sol::nil);
            const auto& camera = scene_.getComponent<Scene::CameraComponent>(target);
            auto table = lua_.create_table(); table["near"] = camera.nearPlane; table["far"] = camera.farPlane;
            return sol::make_object(lua_, table);
        });
        registerMethod(proxy, "set_clipping", [this, target, valid](float nearPlane, float farPlane) {
            if (!valid()) return false;
            auto candidate = scene_.getComponent<Scene::CameraComponent>(target);
            candidate.nearPlane = nearPlane; candidate.farPlane = farPlane;
            if (!Scene::validCamera(candidate)) return false;
            scene_.getComponent<Scene::CameraComponent>(target) = candidate; return true;
        });
        registerMethod(proxy, "get_projection", [this, target, valid] {
            return valid() ? scene_.getComponent<Scene::CameraComponent>(target).projectionMode : -1;
        });
        registerMethod(proxy, "set_projection", [this, target, valid](int mode) {
            if (!valid()) return false;
            auto candidate = scene_.getComponent<Scene::CameraComponent>(target); candidate.projectionMode = mode;
            if (!Scene::validCamera(candidate)) return false;
            scene_.getComponent<Scene::CameraComponent>(target) = candidate; return true;
        });
        for (const bool perspective : {false, true})
        {
            const auto field = perspective ? "vertical_fov" : "orthographic_height";
            registerMethod(proxy, std::string("get_") + field, [this, target, valid, perspective]() -> sol::object {
                if (!valid()) return sol::make_object(lua_, sol::nil);
                const auto& c = scene_.getComponent<Scene::CameraComponent>(target);
                return sol::make_object(lua_, perspective ? c.verticalFovRadians : c.orthographicHeight);
            });
            registerMethod(proxy, std::string("set_") + field, [this, target, valid, perspective](float value) {
                if (!valid()) return false;
                auto c = scene_.getComponent<Scene::CameraComponent>(target);
                if (perspective) c.verticalFovRadians = value; else c.orthographicHeight = value;
                if (!Scene::validCamera(c)) return false;
                scene_.getComponent<Scene::CameraComponent>(target) = c; return true;
            });
        }
    }
    if (name == "RigidBody3D")
    {
        registerMethod(proxy, "get_velocity",[this,valid,target](){return valid()?vectorObject(scene_.getComponent<Scene::RigidBody3DComponent>(target).linearVelocity):sol::make_object(lua_,sol::nil);});
        registerMethod(proxy, "set_velocity",[this,valid,target](sol::table value){
            if(!valid())return false;const sol::optional<float> x=value["x"],y=value["y"],z=value["z"];
            if(!x||!y||!z)return false;auto b=scene_.getComponent<Scene::RigidBody3DComponent>(target);b.linearVelocity={*x,*y,*z};
            if(b.bodyType==0||!Scene::validRigidBody3D(b))return false;scene_.getComponent<Scene::RigidBody3DComponent>(target)=b;return true;
        });
        registerMethod(proxy, "is_planar",[this,valid,target](){return valid()&&scene_.getComponent<Scene::RigidBody3DComponent>(target).planar;});
    }
    if (name == "Collider3D")
    {
        registerMethod(proxy, "get_shape",[this,valid,target](){return valid()?scene_.getComponent<Scene::Collider3DComponent>(target).shape:-1;});
        registerMethod(proxy, "is_trigger",[this,valid,target](){return valid()&&scene_.getComponent<Scene::Collider3DComponent>(target).trigger;});
        registerMethod(proxy, "set_trigger",[this,valid,target](bool value){if(!valid())return false;scene_.getComponent<Scene::Collider3DComponent>(target).trigger=value;return true;});
    }
    if (name == "RigidBody2D")
    {
        registerMethod(proxy, "get_velocity", [this, target, valid]() -> sol::object {
            if (!valid()) return sol::make_object(lua_, sol::nil);
            const auto v = scene_.getComponent<Scene::RigidBody2DComponent>(target).linearVelocity;
            return vectorObject({v.x, v.y, 0});
        });
        registerMethod(proxy, "set_velocity", [this, target, valid](float x, float y) {
            if (!valid()) return false;
            auto body = scene_.getComponent<Scene::RigidBody2DComponent>(target);
            if (body.bodyType == 0) return false;
            body.linearVelocity = {x, y};
            if (!Scene::validRigidBody2D(body)) return false;
            scene_.getComponent<Scene::RigidBody2DComponent>(target).linearVelocity = body.linearVelocity; return true;
        });
    }
    if (name == "BoxCollider2D")
        registerMethod(proxy, "is_trigger", [this, target, valid] {
            return valid() && scene_.getComponent<Scene::BoxCollider2DComponent>(target).trigger;
        });
    if (name == "Script")
        registerMethod(proxy, "is_enabled", [this, target, valid] {
            return valid() && scene_.getComponent<Scene::ScriptComponent>(target).enabled;
        });
    return sol::make_object(lua_, proxy);
}

bool requestDestruction(Scene::Entity owner, std::uint64_t generation, const std::string& text)
{
    if (committingDestructions_ || !liveInstance(owner.id, generation)) return false;
    const auto id = Core::Uuid::parse(text);
    if (!id || !scene_.isAlive({*id}))
        return rejectCommunication(owner, "Entity.destroy", "Destroy target must be a live entity in this scene");
    if (destructionRequests_.contains(*id)) return true;
    if (destructionRequests_.size() >= 256)
        return rejectCommunication(owner, "Entity.destroy", "Pending destruction limit exceeded (256 roots)");
    destructionRequests_.insert(*id);
    return true;
}

void commitDestructions()
{
    if (destructionRequests_.empty() || committingDestructions_ || stopping_) return;
    const auto requests = std::exchange(destructionRequests_, {});
    // Build an iterative child-first plan before any callback or mutation. Do
    // not recurse through Scene::destroyEntity on a potentially deep hierarchy.
    std::map<Core::Uuid, std::vector<Scene::Entity>> children;
    for (const auto entity : scene_.entities())
        if (const auto parent = scene_.getComponent<Scene::TransformComponent>(entity).parent)
            children[*parent].push_back(entity);
    std::map<Core::Uuid, int> state;
    std::vector<Scene::Entity> order;
    for (const auto root : requests)
    {
        if (!scene_.isAlive({root})) continue;
        std::vector<std::pair<Scene::Entity, bool>> stack{{{root}, false}};
        while (!stack.empty())
        {
            const auto [entity, expanded] = stack.back(); stack.pop_back();
            if (expanded) { state[entity.id] = 2; order.push_back(entity); continue; }
            if (state[entity.id] == 2) continue;
            if (state[entity.id] == 1)
            {
                diagnostic(ScriptDiagnosticSeverity::Warning, ScriptDiagnosticKind::Runtime,
                    {root}, {}, {}, "Entity.destroy", "Destruction rejected: cyclic entity hierarchy");
                return;
            }
            state[entity.id] = 1;
            stack.push_back({entity, true});
            if (const auto found = children.find(entity.id); found != children.end())
                for (const auto child : found->second) stack.push_back({child, false});
        }
    }
    committingDestructions_ = true;
    struct ResetFlag { bool& flag; ~ResetFlag() { flag = false; } } reset{committingDestructions_};
    for (const auto entity : order)
    {
        for (auto it=instances_.begin(); it!=instances_.end();) {
            if(it->second.entity==entity) { deactivate(it->second); attemptedEntities_.erase(it->first); it=instances_.erase(it); }
            else ++it;
        }
        attemptedEntities_.erase(entity.id);
        if (scene_.isAlive(entity)) static_cast<void>(scene_.destroyEntity(entity));
    }
}

void installEntityApi(sol::table& api, Scene::Entity owner, std::uint64_t generation)
{
    registerMethod(api, "alive", [this, owner, generation](sol::optional<std::string> text) {
        if (!text) return scene_.isAlive(owner);
        return resolveTarget(owner, generation, text.value_or(owner.id.toString())).has_value();
    });
    registerMethod(api, "name", [this, owner, generation](sol::optional<std::string> text) {
        if (!text) return scene_.isAlive(owner) ? std::string(scene_.entityName(owner)) : std::string{};
        const auto target = resolveTarget(owner, generation, text.value_or(owner.id.toString()));
        return target ? std::string(scene_.entityName(*target)) : std::string{};
    });
    registerMethod(api, "has_component", sol::overload(
        [this, owner](const std::string& name) { return hasComponent(owner, name); },
        [this, owner, generation](const std::string& text, const std::string& name) {
            const auto target = resolveTarget(owner, generation, text); return target && hasComponent(*target, name);
        }));
    registerMethod(api, "get_component", [this, owner, generation](const std::string& text, const std::string& name, sol::optional<std::string> instance) {
        const auto target = resolveTarget(owner, generation, text);
        const auto id=instance?Core::Uuid::parse(*instance):std::optional<Core::Uuid>{};
        if(instance&&!id)return sol::make_object(lua_,sol::nil);
        return target ? componentProxy(owner, generation, *target, name, id.value_or(Core::Uuid{})) : sol::make_object(lua_, sol::nil);
    });
    if (api.raw_get<sol::object>("field").valid()) throw std::logic_error("Duplicate Entity.field");
    sol::stack::push(lua_.lua_state(),api);
    lua_pushlightuserdata(lua_.lua_state(),this);
    const auto graphOwner=owner.id.toString();lua_pushlstring(lua_.lua_state(),graphOwner.data(),graphOwner.size());
    lua_pushinteger(lua_.lua_state(),static_cast<lua_Integer>(generation));
    lua_pushcclosure(lua_.lua_state(),graphFieldAccess,3);
    lua_setfield(lua_.lua_state(),-2,"field");lua_pop(lua_.lua_state(),1);
    for (const bool world : {false, true}) for (const std::string field : {"position", "scale", "rotation", "euler"})
    {
        const std::string prefix = world ? "world_" : "local_";
        registerMethod(api, "get_" + prefix + field, [this, owner, generation, field, world](const std::string& text) {
            const auto target = resolveTarget(owner, generation, text);
            return target ? targetTransform(*target, field, world) : sol::make_object(lua_, sol::nil);
        });
        registerMethod(api, "set_" + prefix + field, [this, owner, generation, field, world](const std::string& text, sol::table value) {
            const auto target = resolveTarget(owner, generation, text);
            return target && writeTargetTransform(owner, *target, field, world, value);
        });
    }
    registerMethod(api, "set_sprite_tint", [this, owner, generation](const std::string& text, float r, float g, float b, float a) {
        const auto target = resolveTarget(owner, generation, text);
        if (!target || !hasComponent(*target, "Sprite")) return false;
        auto sprite = scene_.getComponent<Scene::SpriteComponent>(*target); sprite.tint = {r, g, b, a};
        if (!Scene::validSprite(sprite)) return false;
        scene_.getComponent<Scene::SpriteComponent>(*target) = sprite; return true;
    });
    registerMethod(api, "send", [this, owner, generation](const std::string& target, const std::string& name,
        sol::optional<sol::object> data) {
        return queueMessage(owner, generation, target, name, data.value_or(sol::make_object(lua_, sol::nil)), false);
    });
    registerMethod(api, "destroy", [this, owner, generation](const std::string& target) {
        return requestDestruction(owner, generation, target);
    });
}
