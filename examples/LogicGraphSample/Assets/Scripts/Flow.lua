-- ARC_LOGIC_GRAPH_V1 {"budget":256,"frame_budget":2048,"nodes":[{"event":"on_create","id":"start","next":"write","type":"event"},{"component":"Transform","field":"translation3D","id":"write","next":"wait","type":"write","value":{"x":7,"y":0,"z":0}},{"frames":1,"id":"wait","next":"invalid","type":"wait"},{"component":"Transform","error":"fallback","field":"quaternion","id":"invalid","type":"write","value":{"w":0,"x":0,"y":0,"z":0}},{"component":"Transform","field":"translation3D","id":"fallback","next":"done","type":"write","value":{"x":9,"y":0,"z":0}},{"id":"done","type":"debug","value":"0.8 export passed"},{"event":"on_enable","id":"enabled","next":"enableLog","type":"event"},{"id":"enableLog","type":"debug","value":"enabled"},{"event":"fixed_update","id":"fixedEvent","next":"fixedLog","type":"event"},{"id":"fixedLog","input":"event","type":"debug"}],"version":1}
local graph={["budget"]=256,["entries"]={1,7,9,},["frame_budget"]=2048,["instructions"]={{["event"]="on_create",["id"]="start",["next"]=2,["no"]=0,["op"]=0,["yes"]=0,},{["component"]="Transform",["field"]="translation3D",["id"]="write",["next"]=3,["no"]=0,["op"]=3,["value"]={["x"]=7,["y"]=0,["z"]=0,},["yes"]=0,},{["frames"]=1,["id"]="wait",["next"]=4,["no"]=0,["op"]=8,["yes"]=0,},{["component"]="Transform",["error"]=5,["field"]="quaternion",["id"]="invalid",["next"]=0,["no"]=0,["op"]=3,["value"]={["w"]=0,["x"]=0,["y"]=0,["z"]=0,},["yes"]=0,},{["component"]="Transform",["field"]="translation3D",["id"]="fallback",["next"]=6,["no"]=0,["op"]=3,["value"]={["x"]=9,["y"]=0,["z"]=0,},["yes"]=0,},{["id"]="done",["next"]=0,["no"]=0,["op"]=7,["value"]="0.8 export passed",["yes"]=0,},{["event"]="on_enable",["id"]="enabled",["next"]=8,["no"]=0,["op"]=0,["yes"]=0,},{["id"]="enableLog",["next"]=0,["no"]=0,["op"]=7,["value"]="enabled",["yes"]=0,},{["event"]="fixed_update",["id"]="fixedEvent",["next"]=10,["no"]=0,["op"]=0,["yes"]=0,},{["id"]="fixedLog",["input"]="event",["next"]=0,["no"]=0,["op"]=7,["yes"]=0,},},["version"]=1,}

local nodes=graph.instructions
local pending, frameSteps, running = {}, 0, true
local function variable(name,vars)
    local value=vars[name]
    if value~=nil then return value end
    local first=true
    for part in string.gmatch(name,'[^.]+') do
        if first then value=vars[part];first=false
        elseif type(value)=='table' then value=value[part]
        else value=nil;break end
    end
    assert(value~=nil,'Missing input variable: '..name)
    return value
end
local function val(n, vars)
    if n.input then return variable(n.input,vars) end
    return n.value
end
local function target(n, vars)
    if n.target_input then return variable(n.target_input,vars) end
    return n.target or Entity.id
end
local execute
execute=function(id, vars, channel, asynchronous)
    local steps=0
    while id and id~=0 do
        local n=nodes[id]
        steps,frameSteps=steps+1,frameSteps+1
        if steps>graph.budget or frameSteps>graph.frame_budget then
            error('Logic graph node '..n.id..': execution budget exceeded',0)
        end
        local nextId=n.next
        local ok,err=pcall(function()
            if n.op==1 then
                if val(n,vars)==n.equals then nextId=n.yes else nextId=n.no end
            elseif n.op==2 then
                local v
                if string.sub(n.component,1,8)=='project.' then
                    local c=assert(Entity.get_component(target(n,vars),n.component,n.instance), 'Component unavailable')
                    v=c[n.field]
                else v=Entity.field('read',target(n,vars),n.component,n.field) end
                assert(v~=nil,'Field unavailable')
                vars[n.output]=v
            elseif n.op==3 then
                if string.sub(n.component,1,8)=='project.' then
                    local c=assert(Entity.get_component(target(n,vars),n.component,n.instance), 'Component unavailable')
                    c[n.field]=val(n,vars)
                else Entity.field('write',target(n,vars),n.component,n.field,val(n,vars)) end
            elseif n.op==4 then
                local c=assert(Entity.get_component(target(n,vars),n.component,n.instance), 'Component unavailable')
                local fn=assert(c[n.method], 'Script method unavailable')
                local v=fn(c,val(n,vars))
                if n.output then vars[n.output]=v end
            elseif n.op==5 then
                vars[n.output]=Physics.raycast_world(n.world,n.origin,n.delta,n.filter)
                vars[n.output..'_hit']=#vars[n.output]>0
                vars[n.output..'_count']=#vars[n.output]
            elseif n.op==6 then
                vars[n.output]=Physics.overlap_point_world(n.world,n.origin,n.filter)
                vars[n.output..'_hit']=#vars[n.output]>0
                vars[n.output..'_count']=#vars[n.output]
            elseif n.op==7 then
                Entity.field('observe',Entity.id,n.id,'',{value=val(n,vars),variables=vars})
            elseif n.op==9 then
                local key=n.channel
                if pending[key] then Task.cancel(pending[key]); pending[key]=nil end
            elseif n.op==8 then
                assert(asynchronous,'Cannot wait in shutdown callback')
            end
        end)
        if not ok then
            vars.error=tostring(err)
            if n.error then nextId=n.error
            else error('Logic graph node '..n.id..': '..tostring(err),0) end
        elseif n.op==8 then
            -- One continuation per named channel; restarting a channel cancels
            -- its previous task. Native scheduler enforces task/resume limits.
            if pending[channel] then Task.cancel(pending[channel]); pending[channel]=nil end
            local scheduled,task=pcall(function()
                return Task.spawn(function()
                    if n.frames then Task.wait_frames(n.frames) else Task.wait_seconds(n.seconds) end
                    pending[channel]=nil
                    if running then execute(nextId,vars,channel,true) end
                end)
            end)
            if scheduled then pending[channel]=task; return end
            vars.error=tostring(task)
            if n.error then nextId=n.error
            else error('Logic graph node '..n.id..': '..tostring(task),0) end
        end
        id=nextId
    end
end
local function dispatch(event, data, shutdown, name, sender)
    for _,pc in ipairs(graph.entries) do
        local n=nodes[pc]
        if n.event==event and (not n.name or n.name==name) then
            execute(pc,{event=data,event_name=name,event_sender=sender,params=params},n.channel or n.id,not shutdown)
        end
    end
end
local function close(event)
    running=false
    for key,id in pairs(pending) do Task.cancel(id); pending[key]=nil end
    dispatch(event,nil,true)
end
return {
    on_create=function()
        local subscribed={}
        for _,pc in ipairs(graph.entries) do
            local n=nodes[pc]
            if n.event=='on_event' and not subscribed[n.name] then
                assert(Events.subscribe(n.name),'Event subscription unavailable')
                subscribed[n.name]=true
            end
        end
        dispatch('on_create')
    end,
    on_enable=function() running=true; dispatch('on_enable') end,
    update=function(_,dt) frameSteps=0; dispatch('update',dt) end,
    fixed_update=function(_,dt) dispatch('fixed_update',dt) end,
    on_disable=function() close('on_disable') end,
    on_destroy=function() close('on_destroy') end,
    on_message=function(_,name,data,sender) dispatch('on_message',data,false,name,sender) end,
    on_event=function(_,name,data,sender) dispatch('on_event',data,false,name,sender) end,
    on_collision_enter=function(_,other) dispatch('on_collision_enter',other) end,
    on_collision_exit=function(_,other) dispatch('on_collision_exit',other) end,
    on_trigger_enter=function(_,other) dispatch('on_trigger_enter',other) end,
    on_trigger_exit=function(_,other) dispatch('on_trigger_exit',other) end
}
