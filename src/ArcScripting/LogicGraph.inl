// Kept in the existing scripting translation unit to preserve the configured
// build graph and avoid reconfiguring third-party packages.
#include <Arc/Scripting/LogicGraph.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <set>
#include <map>
#include <stdexcept>

namespace Arc::Scripting
{
namespace LogicGraphDetail
{
using Json = nlohmann::json;
constexpr std::string_view marker = LogicGraphSourceMarker;

// Escape bytes for Lua, including control characters and UTF-8, without using
// JSON's incompatible Unicode escapes or permitting executable expressions.
std::string quote(std::string_view value)
{
    std::string out = "\"";
    for (const unsigned char c : value)
    {
        if (c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
        else if (c < 32 || c >= 127) {
            out += '\\'; out += static_cast<char>('0' + c / 100);
            out += static_cast<char>('0' + c / 10 % 10); out += static_cast<char>('0' + c % 10);
        } else out += static_cast<char>(c);
    }
    return out + '"';
}
std::string literal(const Json& value, unsigned depth = 0)
{
    if (depth > 8) throw std::runtime_error("Value exceeds nesting limit");
    if (value.is_null()) return "nil";
    if (value.is_string()) return quote(value.get_ref<const std::string&>());
    if (value.is_boolean()) return value.get<bool>() ? "true" : "false";
    if (value.is_number()) {
        if (!std::isfinite(value.get<double>())) throw std::runtime_error("Non-finite value");
        return value.dump();
    }
    std::string out = "{";
    for (auto it = value.begin(); it != value.end(); ++it) {
        if (value.is_object()) out += "[" + quote(it.key()) + "]=";
        out += literal(it.value(), depth + 1) + ",";
    }
    return out + "}";
}
bool name(const std::string& value)
{
    return !value.empty() && value.size() <= 64 && std::all_of(value.begin(), value.end(),
        [](unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
            || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.'; });
}
constexpr auto runtime = R"lua(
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
)lua";
}

LogicGraphResult compileLogicGraph(std::string_view document)
{
    using namespace LogicGraphDetail;
    LogicGraphResult result;
    try {
        if (document.size() > 128 * 1024) throw std::runtime_error("Graph exceeds 128 KiB");
        auto graph = Json::parse(document,[](int depth,Json::parse_event_t,const Json&) {
            if(depth>16)throw std::runtime_error("Graph exceeds nesting limit");return true;
        });
        if (!graph.is_object() || graph.at("version") != 1) throw std::runtime_error("Expected graph version 1");
        const auto& nodes = graph.at("nodes");
        if (!nodes.is_array() || nodes.empty() || nodes.size() > 256) throw std::runtime_error("Expected 1..256 nodes");
        for (const auto* key : {"budget", "frame_budget"}) {
            if (!graph.contains(key)) graph[key] = key == std::string_view("budget") ? 256 : 2048;
            if (!graph[key].is_number_integer() || graph[key].get<int>() < 1 || graph[key].get<int>() > 8192)
                throw std::runtime_error("Budget must be an integer in 1..8192");
        }
        std::set<std::string> ids;
        std::size_t events = 0;
        for (const auto& n : nodes) {
            result.node = n.at("id").get<std::string>();
            if (!name(result.node) || !ids.insert(result.node).second) throw std::runtime_error("Invalid or duplicate node ID");
        }
        const std::set<std::string> types{"event","branch","read","write","call","raycast","overlap","debug","wait","cancel"};
        const std::set<std::string> eventTypes{"on_create","on_enable","update","fixed_update","on_disable","on_destroy","on_message","on_event","on_collision_enter","on_collision_exit","on_trigger_enter","on_trigger_exit"};
        for (const auto& n : nodes) {
            result.node = n.at("id").get<std::string>();
            const auto type = n.at("type").get<std::string>();
            if(type=="ai")throw std::runtime_error("AI opcode is reserved for stage 19; model execution is unavailable");
            if (!types.contains(type)) throw std::runtime_error("Unknown node type");
            for(const auto* key:{"x","y"}) if(n.contains(key) && (!n[key].is_number() || !std::isfinite(n[key].get<double>()) || std::abs(n[key].get<double>())>1e6))
                throw std::runtime_error("Invalid node position");
            for (const auto* key : {"next","yes","no","error"}) if (n.contains(key)) {
                const auto edge=n.at(key).get<std::string>();
                if (!edge.empty() && !ids.contains(edge)) throw std::runtime_error(std::string("Missing edge target: ")+key);
            }
            auto requiredName = [&](const char* key) {
                if (!name(n.at(key).get<std::string>())) throw std::runtime_error(std::string("Invalid name: ")+key);
            };
            for (const auto* key : {"input","output","channel","target_input"}) if(n.contains(key)) requiredName(key);
            if (n.contains("target") && !Core::Uuid::parse(n.at("target").get<std::string>())) throw std::runtime_error("Invalid target UUID");
            if (n.contains("instance") && !Core::Uuid::parse(n.at("instance").get<std::string>())) throw std::runtime_error("Invalid script instance UUID");
            if (type=="event") { ++events; if(!eventTypes.contains(n.at("event").get<std::string>())) throw std::runtime_error("Unknown lifecycle event"); }
            if (type=="event" && (n["event"]=="on_event" || n.contains("name"))) requiredName("name");
            if (type=="branch") { if(!n.contains("equals") || !n.contains("yes") || !n.contains("no")) throw std::runtime_error("Branch requires equals, yes and no"); }
            if (type=="read" || type=="write" || type=="call") requiredName("component");
            if (type=="read" || type=="write") requiredName("field");
            if (type=="read" || type=="raycast" || type=="overlap") requiredName("output");
            if (type=="call") requiredName("method");
            if (type=="cancel") requiredName("channel");
            if (type=="branch" || type=="write" || type=="debug")
                if(!n.contains("input") && !n.contains("value")) throw std::runtime_error("Node requires input or value");
            if (type=="wait") {
                if(n.contains("frames")==n.contains("seconds")) throw std::runtime_error("Wait requires either frames or seconds");
                if(n.contains("frames") && (!n["frames"].is_number_integer() || n["frames"].get<double>()<1 || n["frames"].get<double>()>1e6)) throw std::runtime_error("Invalid frame wait");
                if(n.contains("seconds") && (!n["seconds"].is_number() || n["seconds"].get<double>()<0 || n["seconds"].get<double>()>86400)) throw std::runtime_error("Invalid seconds wait");
            }
            if(type=="raycast" || type=="overlap") {
                if(n.at("world")!="Box2D" && n.at("world")!="Jolt") throw std::runtime_error("Expected Box2D or Jolt world");
                for(const auto* key : {"origin","delta"}) if(type=="raycast" || key==std::string_view("origin")) {
                    const auto& v=n.at(key);
                    for(const auto* axis : {"x","y","z"}) if(!v.at(axis).is_number()) throw std::runtime_error("Expected vector x/y/z numbers");
                }
            }
        }
        if(!events) throw std::runtime_error("Graph requires an event entry");
        std::map<std::string,std::size_t> indices;
        for(std::size_t i=0;i<nodes.size();++i)indices.emplace(nodes[i]["id"].get<std::string>(),i);
        const std::map<std::string,LogicOpcode> opcodes{{"event",LogicOpcode::Event},{"branch",LogicOpcode::Branch},{"read",LogicOpcode::Read},{"write",LogicOpcode::Write},{"call",LogicOpcode::Call},{"raycast",LogicOpcode::Raycast},{"overlap",LogicOpcode::Overlap},{"debug",LogicOpcode::Debug},{"wait",LogicOpcode::Wait},{"cancel",LogicOpcode::Cancel}};
        Json lowered={{"version",1},{"budget",graph["budget"]},{"frame_budget",graph["frame_budget"]},{"instructions",Json::array()},{"entries",Json::array()}};
        result.program.budget=graph["budget"].get<std::size_t>();result.program.frameBudget=graph["frame_budget"].get<std::size_t>();
        for(const auto& n:nodes) {
            LogicInstruction instruction;instruction.node=n["id"].get<std::string>();instruction.opcode=opcodes.at(n["type"].get<std::string>());
            auto operands=n;for(const auto* key:{"id","type","x","y","next","yes","no","error"})operands.erase(key);
            instruction.operands=operands.dump();
            auto edge=[&](const char* key){const auto value=n.value(key,std::string{});return value.empty()?LogicGraphEnd:indices.at(value);};
            instruction.next=edge("next");instruction.yes=edge("yes");instruction.no=edge("no");instruction.error=edge("error");
            const auto pc=result.program.instructions.size();
            if(instruction.opcode==LogicOpcode::Event){result.program.entries.push_back(pc);lowered["entries"].push_back(pc+1);}
            operands["id"]=instruction.node;operands["op"]=static_cast<unsigned>(instruction.opcode);
            operands["next"]=instruction.next==LogicGraphEnd?0:instruction.next+1;
            operands["yes"]=instruction.yes==LogicGraphEnd?0:instruction.yes+1;
            operands["no"]=instruction.no==LogicGraphEnd?0:instruction.no+1;
            if(instruction.error!=LogicGraphEnd)operands["error"]=instruction.error+1;
            lowered["instructions"].push_back(std::move(operands));result.program.instructions.push_back(std::move(instruction));
        }
        result.source=std::string(marker)+graph.dump(-1,' ',true)+"\nlocal graph="+literal(lowered)+"\n"+runtime;
        result.node.clear();
    } catch(const std::exception& e) {
        result.source.clear();result.program={}; result.error="Logic graph"+(result.node.empty()?std::string{}:" node "+result.node)+": "+e.what();
    }
    return result;
}

std::string logicGraphDocument(std::string_view source)
{
    if(!source.starts_with(LogicGraphDetail::marker)) return {};
    source.remove_prefix(LogicGraphDetail::marker.size());
    return std::string(source.substr(0,source.find('\n')));
}

std::string defaultLogicGraph()
{
    return R"({"version":1,"nodes":[{"id":"start","type":"event","event":"on_create","next":"hello"},{"id":"hello","type":"debug","value":"Hello from logic graph"}]})";
}
}
