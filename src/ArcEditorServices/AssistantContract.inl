// Single source of structural command definitions. Domain permissions, current
// scene validation and resource limits remain in the command handlers.
namespace {
struct CommandContract { std::string id; std::vector<Json> variants; std::string meaning; };
Json contractObject(Json properties)
{
    Json required=Json::array();for(const auto& [key,value]:properties.items()){(void)value;required.push_back(key);}
    return {{"type","object"},{"properties",std::move(properties)},{"required",std::move(required)},{"additionalProperties",false}};
}
const std::vector<CommandContract>& commandContracts()
{
    static const auto definitions=[] {
        const Json str{{"type","string"}},num{{"type","number"}},boolean{{"type","boolean"}};
        const Json ref=str, refs{{"type","array"},{"items",ref}};
        const Json vec{{"type","array"},{"items",num},{"minItems",3},{"maxItems",3}};
        const Json value{{"anyOf",Json::array({str,num,boolean,Json{{"type","null"}},
            Json{{"type","array"},{"items",Json{{"anyOf",Json::array({str,num,Json{{"type","null"}},vec})}}}}})}};
        std::vector<CommandContract> result;
        const auto add=[&](std::string id,std::vector<Json> fields,std::string meaning) {
            for(auto& properties:fields){properties["id"]={{"type","string"},{"enum",Json::array({id})}};properties=contractObject(std::move(properties));}
            result.push_back({std::move(id),std::move(fields),std::move(meaning)});
        };
        add("entity.create",{{{"localId",str},{"name",str}}},"Transform already exists.");
        add("entity.rename",{{{"entity",ref},{"name",str}}},"");
        for(const auto* id:{"entity.set_property","component.add","component.remove"}) {
            std::vector<Json> variants;
            for(const auto* target:{"entity","entities"}) {
                Json fields{{target,std::string_view(target)=="entity"?ref:refs},{"component",str}};
                if(std::string_view(id)=="entity.set_property"){fields["property"]=str;fields["value"]=value;}
                variants.push_back(fields);fields["instance"]=str;variants.push_back(fields);
            }
            add(id,std::move(variants),"instance is only for shared project component instances; omit otherwise.");
        }
        add("script.propose",{{{"script",str},{"text",str}},{{"path",str},{"text",str}}},"One complete Lua file. script=shared Script UUID; path=provided newScriptPath. New files import after apply; never invent UUID or claim attachment.");
        add("entity.duplicate",{{{"entities",refs},{"count",Json{{"type","integer"}}},{"step",vec},{"localId",str}}},"count NEW copies, world offset i*step. Preserve components, remap internal references, reuse Lua assets. Requires includeSubtrees=true.");
        add("entity.transform",{{{"entities",refs},{"translation",vec},{"rotationDegrees",vec},{"scale",vec},
            {"space",{{"type","string"},{"enum",{"world","local"}}}},{"pivot",{{"type","string"},{"enum",{"shared","individual"}}}}}},"Relative: add translation/rotation, multiply scale.");
        add("entity.arrange",{{{"entities",refs},{"axis",{{"type","string"},{"enum",{"x","y","z"}}}},
            {"mode",{{"type","string"},{"enum",{"align","distribute"}}}}}},"Align to last target; distribute between outer roots.");
        add("entity.reparent",{{{"entities",refs},{"parent",{{"type",{"string","null"}}}},{"keepWorld",boolean}}},"");
        add("entity.delete",{{{"entities",refs}}},"Includes descendants; requires includeSubtrees=true.");
        add("asset.instantiate",{{{"asset",str},{"positions",{{"type","array"},{"items",vec}}},{"localId",str}}},"Shared Ready Model/Prefab only.");
        add("script.instance.add",{{{"entities",refs},{"asset",str}}},"Already imported shared Lua asset only.");
        add("script.instance.remove",{{{"entities",refs},{"instance",str}}},"");
        add("script.instance.move",{{{"entities",refs},{"instance",str},{"index",{{"type","integer"}}}}},"index is zero-based.");
        add("script.instance.enable",{{{"entities",refs},{"instance",str},{"enabled",boolean}}},"");
        return result;
    }();
    return definitions;
}
Json planContract(bool explanationOnly)
{
    Json variants=Json::array();for(const auto& definition:commandContracts())for(const auto& variant:definition.variants)variants.push_back(variant);
    return contractObject({{"version",{{"type","integer"},{"enum",{contractVersion}}}},
        {"commands",{{"type","array"},{"items",{{"anyOf",variants}}},{"maxItems",explanationOnly?0:32}}},
        {"explanation",{{"type","string"},{"minLength",1},{"maxLength",4096}}}});
}
void contractKeys(const Json& item,const Json& properties)
{
    requirePlan(item.is_object(),PlanError::Schema,"Expected a JSON object");
    std::string missing,allowed;
    for(const auto& [field,value]:properties.items()) {
        (void)value;if(!allowed.empty())allowed+=", ";allowed+=field;
        if(!item.contains(field)){if(!missing.empty())missing+=", ";missing+=field;}
    }
    requirePlan(missing.empty(),PlanError::Schema,"Missing required fields: "+missing);
    requirePlan(item.size()==properties.size(),PlanError::Schema,"Unexpected fields; allowed fields: "+allowed);
}
void planContractKeys(const Json& item)
{
    auto properties=planContract(false).at("properties");
    // Legacy version-1 plans may omit explanation; strict generation always includes it.
    if(!item.contains("explanation"))properties.erase("explanation");
    contractKeys(item,properties);
}
std::string contractType(const Json& schema)
{
    if(schema.contains("enum"))return schema.at("enum").dump();
    if(schema.contains("anyOf"))return "typedValue";
    if(schema.at("type")=="array")return "["+contractType(schema.at("items"))+"]";
    return schema.at("type").is_string()?schema.at("type").get<std::string>():"string|null";
}
std::string commandContractInstructions()
{
    std::string text;
    for(const auto& definition:commandContracts()) {
        text+=definition.id+": ";std::vector<Json> variants;bool instance=false;
        for(const auto& variant:definition.variants) {
            if(variant.at("properties").contains("instance") && !definition.id.starts_with("script.instance.")){instance=true;continue;}
            variants.push_back(variant.at("properties"));
        }
        auto common=variants.front();common.erase("id");
        for(const auto& variant:variants)for(auto it=common.begin();it!=common.end();)
            if(!variant.contains(it.key()) || variant.at(it.key())!=it.value())it=common.erase(it);else ++it;
        bool first=true;for(const auto& [field,schema]:common.items()) {
            if(!first)text+=",";first=false;text+=field+":"+contractType(schema);
        }
        if(variants.size()>1) {
            text+=" + (";bool firstVariant=true;
            for(const auto& variant:variants) {
                if(!firstVariant)text+=" OR ";firstVariant=false;bool firstField=true;
                for(const auto& [field,schema]:variant.items())if(field!="id"&&!common.contains(field)) {
                    if(!firstField)text+=",";firstField=false;text+=field+":"+contractType(schema);
                }
            }
            text+=")";
        }
        if(instance)text+="; optional instance:string";
        text+=". "+definition.meaning+"\n";
    }
    return text;
}
// Required/allowed keys come exclusively from the registry; handlers validate
// values using reflection and current scene/resource state.
void commandContractKeys(const Json& item)
{
    requirePlan(item.is_object()&&item.contains("id"),PlanError::Schema,"Missing required fields: id");
    const auto id=text(item,"id",64);
    const auto& definitions=commandContracts();
    const auto found=std::find_if(definitions.begin(),definitions.end(),[&](const auto& entry){return entry.id==id;});
    requirePlan(found!=definitions.end(),PlanError::Forbidden,
        "Unsupported command ID; use the documented command whitelist, including script.propose for Lua files");
    const Json* best=nullptr;std::size_t distance=std::numeric_limits<std::size_t>::max();
    for(const auto& variant:found->variants) {
        const auto& properties=variant.at("properties");std::size_t score=0;
        for(const auto& [field,value]:properties.items()){(void)value;if(!item.contains(field))++score;}
        for(const auto& [field,value]:item.items()){(void)value;if(!properties.contains(field))score+=2;}
        if(score<distance){distance=score;best=&properties;}
    }
    contractKeys(item,*best);
    for(const auto& [field,schema]:best->items()) {
        const auto& value=item.at(field);
        if(schema.contains("type") && schema.at("type").is_string()) {
            const auto type=schema.at("type").get<std::string>();
            const bool matches=type=="string"?value.is_string():type=="integer"?value.is_number_integer():
                type=="number"?value.is_number():type=="boolean"?value.is_boolean():type=="array"?value.is_array():true;
            requirePlan(matches,PlanError::Schema,field+": expected "+type);
        }
        if(schema.contains("enum"))requirePlan(std::find(schema.at("enum").begin(),schema.at("enum").end(),value)!=schema.at("enum").end(),
            PlanError::InvalidValue,field+": value is outside the documented enum");
    }
    if(item.contains("instance") && item.contains("component"))
        requirePlan(item.at("component").is_string() && item.at("component").get<std::string>().starts_with("project."),PlanError::Schema,
            "instance is only supported for shared project component types");
}
}
std::vector<std::string> commandWhitelist()
{
    std::vector<std::string> names;for(const auto& definition:commandContracts())names.push_back(definition.id);return names;
}
std::string assistantOutputSchema(bool explanationOnly)
{
    return planContract(explanationOnly).dump();
}
