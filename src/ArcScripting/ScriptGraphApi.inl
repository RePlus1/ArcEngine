static int graphFieldAccess(lua_State* state)
{
    // Raise Lua errors only after C++ exception-owned storage has unwound.
    try {
        auto* host=static_cast<Impl*>(lua_touserdata(state,lua_upvalueindex(1)));
        const auto owner=Core::Uuid::parse(lua_tostring(state,lua_upvalueindex(2)));
        const auto generation=static_cast<std::uint64_t>(lua_tointeger(state,lua_upvalueindex(3)));
        if(!owner || lua_type(state,1)!=LUA_TSTRING || lua_type(state,2)!=LUA_TSTRING || lua_type(state,3)!=LUA_TSTRING || lua_type(state,4)!=LUA_TSTRING)
            throw std::runtime_error("Invalid graph field arguments");
        const std::string mode=lua_tostring(state,1),text=lua_tostring(state,2),component=lua_tostring(state,3),field=lua_tostring(state,4);
        if(mode=="observe") {
            if(component.size()>64 || !host->validScriptCapability({*owner},generation))throw std::runtime_error("Graph observation is unavailable");
            const auto instance=host->instances_.find(host->diagnosticInstance_);
            if(instance==host->instances_.end())throw std::runtime_error("Graph observation has no active instance");
            const auto snapshot=graphSnapshot(sol::stack::get<sol::object>(state,5));
            host->diagnostic(ScriptDiagnosticSeverity::Info,ScriptDiagnosticKind::GraphObservation,{*owner},instance->second.asset,
                instance->second.sourceName,component,"Logic graph ["+component+"] "+snapshot);
            lua_pushboolean(state,true);return 1;
        }
        const auto target=host->resolveTarget({*owner},generation,text);
        if(!target)throw std::runtime_error("Graph target is unavailable");
        if(mode=="read")sol::stack::push(state,graphReadNativeField(sol::state_view(state),host->scene_,*target,component,field));
        else if(mode=="write") {
            auto value = sol::stack::get<sol::object>(state,5);
            // A UUID accepted by the field codec need not be a resource of the right type.
            if ((component == "MeshRenderer" && field == "mesh") ||
                (component == "Sprite" && field == "texture")) {
                if (value.get_type() != sol::type::string) throw std::runtime_error("Expected asset UUID");
                const auto id = Core::Uuid::parse(value.as<std::string>());
                const auto& resources = host->config_.renderResources;
                if (!id || !id->isValid()) throw std::runtime_error("Invalid asset UUID");
                if (component == "MeshRenderer") {
                    if (!Assets::builtinPrimitiveMesh(*id) && (!resources || !resources->defaults.contains(*id)))
                        throw std::runtime_error("Mesh is unavailable in this scene");
                } else {
                    Core::Uuid texture;
                    if (!host->readRenderValue(value, texture))
                        throw std::runtime_error("Texture is unavailable in this scene");
                }
            }
            lua_pushboolean(state,graphWriteNativeField(host->scene_,*target,component,field,value));
        }
        else throw std::runtime_error("Invalid graph field operation");
        return 1;
    } catch(const std::exception& error) {lua_pushstring(state,error.what());}
    return lua_error(state);
}
