// Private ScriptEngine implementation. One native dispatcher avoids per-field
// callback templates and keeps the existing MSVC object format/build graph.
static constexpr const char* ComponentSupport = R"lua(
local access=__arc_component_access
local function proxy(id,generation)
    local result={}
    result.get=function(key) local kind,value=access('read',id,generation,key);if kind=='field' then return value end end
    result.set=function(key,value) local kind,ok=access('assign',id,generation,key,value);return kind=='field' and ok end
    return setmetatable(result,{
        __index=function(_,key)
            local kind,value=access('read',id,generation,key)
            if kind=='field' then return value end
            if kind=='method' then return function(_,...)
                local fn,self=access('method',id,generation,key)
                if not fn then error('Component handle expired') end
                return fn(self,...)
            end end
        end,
        __newindex=function(_,key,value)
            local kind,ok=access('assign',id,generation,key,value)
            if kind~='field' or not ok then error('Invalid component field: '..tostring(key)) end
        end,
        __metatable='Arc component'
    })
end
return {
    proxy=proxy,
    bind=function(module,id,generation)
        setmetatable(module,{
            __index=function(_,key)
                local kind,value=access('read',id,generation,key)
                if kind=='stale' then error('Component handle expired') end
                if kind=='field' then return value end
            end,
            __newindex=function(self,key,value)
                local kind,ok=access('assign',id,generation,key,value)
                if kind=='unknown' then rawset(self,key,value)
                elseif kind~='field' or not ok then error('Invalid component field: '..tostring(key)) end
            end,
            __metatable='Arc component instance'
        })
        return proxy(id,generation)
    end
}
)lua";

static int componentAccess(lua_State* state)
{
    auto* host=static_cast<Impl*>(lua_touserdata(state,lua_upvalueindex(1)));
    try {return host->accessComponent(state);}
    catch(const std::exception& error){lua_pushstring(state,error.what());}
    return lua_error(state);
}
int accessComponent(lua_State* state)
{
    const auto mode=std::string_view(luaL_checkstring(state,1));
    const auto id=Core::Uuid::parse(luaL_checkstring(state,2));
    const auto generation=static_cast<std::uint64_t>(luaL_checkinteger(state,3));
    const std::string key=luaL_checkstring(state,4);
    Instance* instance=nullptr;
    if(id)if(auto it=instances_.find(*id);it!=instances_.end()) {
        auto& value=it->second;
        if(value.generation==generation&&(value.active||value.closing&&diagnosticInstance_==*id)&&value.fields&&instanceComponent(value))instance=&value;
    }
    const auto stale=[&](){if(mode=="method"){lua_pushnil(state);lua_pushnil(state);}else {lua_pushliteral(state,"stale");lua_pushnil(state);}return 2;};
    if(!instance)return stale();
    auto* storage=scene_.getComponent<Scene::ScriptComponent>(instance->entity).find(instance->scriptId);
    if(!storage||!storage->fields)return stale();
    const auto* definition=instance->fields->find(storage->fields->type);
    if(!definition)return stale();
    const auto field=std::find_if(definition->fields.begin(),definition->fields.end(),[&](auto& f){return f.id==key;});
    if(mode=="assign") {
        if(field==definition->fields.end()){lua_pushliteral(state,"unknown");lua_pushboolean(state,false);return 2;}
        bool ok=false;
        try {std::string error;const auto value=sol::stack::get<sol::object>(state,5);ok=instance->fields->set(*storage->fields,key,dataJsonValue(value,field->type).dump(),error);}catch(...){ok=false;}
        lua_pushliteral(state,"field");lua_pushboolean(state,ok);return 2;
    }
    if(mode=="read"&&field!=definition->fields.end()) {
        const auto value=instance->fields->get(*storage->fields,key);
        if(!value)return stale();
        lua_pushliteral(state,"field");sol::stack::push(state,dataLuaValue(nlohmann::json::parse(*value)));return 2;
    }
    sol::stack::push(state,instance->module);lua_pushlstring(state,key.data(),key.size());lua_rawget(state,-2);
    if(!lua_isfunction(state,-1)){lua_pop(state,2);lua_pushliteral(state,"unknown");lua_pushnil(state);return 2;}
    if(mode=="method") {lua_insert(state,-2);return 2;}
    lua_pop(state,2);lua_pushliteral(state,"method");lua_pushnil(state);return 2;
}
sol::object scriptProxy(Instance& instance)
{
    sol::protected_function create=componentSupport_["proxy"];
    auto result=create(instance.scriptId.toString(),instance.generation);
    if(!result.valid())throw std::runtime_error(result.get<sol::error>().what());
    return result.get<sol::object>();
}
