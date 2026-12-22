// Runtime component contracts; compiled by Scene.cpp, independent of Editor/Qt.
#include <Arc/Scene/ComponentRegistry.h>
#include <nlohmann/json.hpp>
#include "MaterialBindingJson.h"

namespace Arc::Scene
{
namespace
{
template<class C, class V>
FieldDescriptor runtimeField(std::string id, FieldType type, V C::*member)
{
    return {std::move(id), type, C{}.*member,
        [member](const void* p)->FieldValue { return static_cast<const C*>(p)->*member; },
        [member](void* p, const FieldValue& value) {
            const auto* v=std::get_if<V>(&value); if (!p || !v) return false;
            C candidate=*static_cast<C*>(p); candidate.*member=*v;
            if constexpr(std::is_same_v<C,CharacterControllerComponent>&&std::is_same_v<V,glm::vec3>) {
                if(member==&C::planeNormal)candidate.planeAxis=glm::cross(glm::vec3(0,1,0),candidate.planeNormal);
                if(member==&C::planeAxis)candidate.planeNormal=glm::cross(candidate.planeAxis,glm::vec3(0,1,0));
            }
            if constexpr (std::is_same_v<C, TransformComponent>) {
                if (!validTransform(candidate)) return false;
                candidate.rotation=canonicalRotation(candidate.rotation);
            } else if constexpr(std::is_same_v<C,SpriteComponent>) {if (!validSprite(candidate)) return false;}
            else if constexpr(std::is_same_v<C,AnimatorComponent>) {if(!validAnimator(candidate))return false;}
            else if constexpr(std::is_same_v<C,RigidBody3DComponent>) {if(!validRigidBody3D(candidate)) return false;}
            else if constexpr(std::is_same_v<C,CharacterControllerComponent>) {if(!validCharacterController(candidate)) return false;}
            else if constexpr(std::is_same_v<C,Collider3DComponent>) {if(!validCollider3D(candidate)) return false;}
            else if constexpr(std::is_same_v<C,LightComponent>) {if(!validLight(candidate))return false;}
            else if(!validMeshRenderer(candidate)) return false;
            *static_cast<C*>(p)=candidate; return true;
        }};
}
template<class C>
RuntimeComponentDescriptor runtimeComponent(std::string id, std::vector<FieldDescriptor> fields)
{
    return {std::move(id),1,std::move(fields),
        [](const Scene& s,Entity e){return s.hasComponent<C>(e);},
        [](const Scene& s,Entity e)->const void*{return s.hasComponent<C>(e)?&s.getComponent<C>(e):nullptr;},
        [](Scene& s,Entity e)->void*{return s.hasComponent<C>(e)?&s.getComponent<C>(e):nullptr;},
        [](Scene& s,Entity e){if(!s.isAlive(e)||s.hasComponent<C>(e))return false;s.addComponent<C>(e);return true;},
        [](Scene& s,Entity e){return s.isAlive(e)&&s.removeComponent<C>(e);},
        [](const void* p)->std::any{return *static_cast<const C*>(p);},
        [](void* p,const std::any& snapshot){
            const auto* v=std::any_cast<C>(&snapshot);if(!p||!v)return false;
            if constexpr(std::is_same_v<C,TransformComponent>) {
                if(!validTransform(*v))return false;
            } else if constexpr(std::is_same_v<C,SpriteComponent>) {if(!validSprite(*v))return false;}
            else if constexpr(std::is_same_v<C,AnimatorComponent>) {if(!validAnimator(*v))return false;}
            else if constexpr(std::is_same_v<C,RigidBody3DComponent>) {if(!validRigidBody3D(*v))return false;}
            else if constexpr(std::is_same_v<C,CharacterControllerComponent>) {if(!validCharacterController(*v)) return false;}
            else if constexpr(std::is_same_v<C,Collider3DComponent>) {if(!validCollider3D(*v))return false;}
            else if constexpr(std::is_same_v<C,SkeletonComponent>) {if(!validSkeletonComponent(*v))return false;}
            else if constexpr(std::is_same_v<C,BoneAttachmentComponent>) {if(!validBoneAttachmentComponent(*v))return false;}
            else if constexpr(std::is_same_v<C,LightComponent>) {if(!validLight(*v))return false;}
            else if(!validMeshRenderer(*v))return false;
            *static_cast<C*>(p)=*v;return true;
        }};
}
#include "LightingRegistry.inl"
const std::map<std::string,RuntimeComponentDescriptor,std::less<>>& builtins()
{
    static const auto descriptors=[] {
        std::map<std::string,RuntimeComponentDescriptor,std::less<>> result;
        registerLightingComponents(result);
        auto animator=runtimeComponent<AnimatorComponent>("Animator",{
            runtimeField("animation",FieldType::AssetReference,&AnimatorComponent::animationAsset),
            runtimeField("initialState",FieldType::Integer,&AnimatorComponent::initialState),
            runtimeField("speed",FieldType::Float,&AnimatorComponent::speed),
            runtimeField("paused",FieldType::Boolean,&AnimatorComponent::paused),
            runtimeField("loopMode",FieldType::Integer,&AnimatorComponent::loopMode)});
        animator.version = 2;
        animator.serialize = [](const void* data) {
            const auto& c = *static_cast<const AnimatorComponent*>(data);
            if (!validAnimator(c)) throw std::logic_error("Invalid Animator");
            return nlohmann::json{{"version", 2}, {"animation", c.animationAsset.isValid() ? c.animationAsset.toString() : "none"},
                {"initialState", c.initialState}, {"speed", c.speed}, {"paused", c.paused}, {"loopMode", c.loopMode},
                {"initialGraphState", c.initialGraphState.isValid() ? c.initialGraphState.toString() : "none"},
                {"boolOverrides", c.boolOverrides}, {"numberOverrides", c.numberOverrides}}.dump();
        };
        animator.deserialize = [](void* data, std::string_view text) {
            try {
                if (!data || text.size() > 32768) return false;
                const auto doc = nlohmann::json::parse(text);
                const auto version = doc.at("version").get<int>();
                if (version != 1 && version != 2) return false;
                const auto uuid = [](const auto& field) -> std::optional<Core::Uuid> {
                    const auto value = field.template get<std::string>();
                    return value == "none" ? std::optional{Core::Uuid{}} : Core::Uuid::parse(value);
                };
                const auto asset = uuid(doc.at("animation"));
                if (!asset) return false;
                AnimatorComponent c{*asset, doc.at("initialState").get<int>(), doc.at("speed").get<float>(),
                    doc.at("paused").get<bool>(), doc.at("loopMode").get<int>()};
                if (version == 2) {
                    const auto state = uuid(doc.at("initialGraphState"));
                    if (!state || !doc.at("boolOverrides").is_object() || !doc.at("numberOverrides").is_object()) return false;
                    c.initialGraphState = *state;
                    c.boolOverrides = doc.at("boolOverrides").get<std::map<std::string, bool>>();
                    c.numberOverrides = doc.at("numberOverrides").get<std::map<std::string, double>>();
                }
                if (!validAnimator(c)) return false;
                *static_cast<AnimatorComponent*>(data) = std::move(c);
                return true;
            } catch (...) { return false; }
        };
        result.emplace("Animator",std::move(animator));
        auto transform=runtimeComponent<TransformComponent>("Transform",{
            runtimeField("translation3D",FieldType::Vector3,&TransformComponent::translation),
            runtimeField("scale3D",FieldType::Vector3,&TransformComponent::scale)});
        transform.fields.push_back({"quaternion",FieldType::Vector4,glm::vec4(0,0,0,1),
            [](const void* p)->FieldValue{const auto& q=static_cast<const TransformComponent*>(p)->rotation;return glm::vec4(q.x,q.y,q.z,q.w);},
            [](void* p,const FieldValue& value){
                const auto* q=std::get_if<glm::vec4>(&value);if(!p||!q)return false;
                auto t=*static_cast<TransformComponent*>(p);t.rotation=glm::quat(q->w,q->x,q->y,q->z);
                if(!validTransform(t))return false;t.rotation=canonicalRotation(t.rotation);
                *static_cast<TransformComponent*>(p)=t;return true;
            }});
        result.emplace("Transform",std::move(transform));
        result.emplace("Sprite",runtimeComponent<SpriteComponent>("Sprite",{
            runtimeField("texture",FieldType::AssetReference,&SpriteComponent::textureAsset),
            runtimeField("tint",FieldType::Vector4,&SpriteComponent::tint),
            runtimeField("size",FieldType::Vector2,&SpriteComponent::size),
            runtimeField("layer",FieldType::Integer,&SpriteComponent::layer),
            runtimeField("depthMode",FieldType::Integer,&SpriteComponent::depthMode),
            runtimeField("alphaMode",FieldType::Integer,&SpriteComponent::alphaMode),
            runtimeField("alphaCutoff",FieldType::Float,&SpriteComponent::alphaCutoff),
            runtimeField("doubleSided",FieldType::Boolean,&SpriteComponent::doubleSided),
            runtimeField("billboard",FieldType::Boolean,&SpriteComponent::billboard),
            runtimeField("castShadows",FieldType::Boolean, &SpriteComponent::castShadows),
            runtimeField("receiveShadows",FieldType::Boolean, &SpriteComponent::receiveShadows),
            runtimeField("billboardLock",FieldType::Integer, &SpriteComponent::billboardLock),
            runtimeField("billboardAxis",FieldType::Vector3, &SpriteComponent::billboardAxis),
            runtimeField("uvRect",FieldType::Vector4,&SpriteComponent::uvRect),
        }));
        auto mesh=runtimeComponent<MeshRendererComponent>("MeshRenderer",{
            runtimeField("mesh",FieldType::AssetReference,&MeshRendererComponent::meshAsset),
            runtimeField("materials",FieldType::AssetArray,&MeshRendererComponent::materials),
            runtimeField("enabled",FieldType::Boolean,&MeshRendererComponent::enabled)});
        mesh.serialize=[](const void* p){
            const auto& m=*static_cast<const MeshRendererComponent*>(p);
            if(!validMeshRenderer(m))throw std::logic_error("Invalid MeshRenderer");
            nlohmann::json ids=nlohmann::json::array();for(auto id:m.materials)ids.push_back(id.isValid()?id.toString():"none");
            nlohmann::json data{{"version",m.skeletonOwner.isValid()?2:1},{"mesh",m.meshAsset.isValid()?m.meshAsset.toString():"none"},{"materials",ids},{"enabled",m.enabled}};
            if (m.skeletonOwner.isValid()) data["skeletonOwner"] = m.skeletonOwner.toString();
            if (!m.overrides.empty() || !m.legacyDefault.empty()) {
                data["version"]=3;
                data["fallback"]=BindingJson::encode(m.legacyDefault);
                data["overrides"]=nlohmann::json::array();
                for(const auto& [slot,parameters]:m.overrides)
                    data["overrides"].push_back({slot,BindingJson::encode({{},parameters})});
            }
            return data.dump();
        };
        mesh.deserialize=[](void* p,std::string_view text){try{
            const auto j=nlohmann::json::parse(text);const auto version=j.at("version");if(!version.is_number_integer()||(version!=1&&version!=2&&version!=3))return false;
            MeshRendererComponent m;auto parse=[](const std::string& t){if(t=="none")return Core::Uuid{};auto id=Core::Uuid::parse(t);if(!id)throw std::logic_error("Invalid mesh UUID");return *id;};
            m.meshAsset=parse(j.at("mesh").get<std::string>());m.enabled=j.at("enabled").get<bool>();
            if(version==3) {
                m.legacyDefault=BindingJson::decode(j.at("fallback"));
                const auto& slotsData=j.at("overrides");
                if(!slotsData.is_array()||slotsData.size()>1024)return false;
                for(const auto& pair:slotsData) {
                    if(!pair.is_array()||pair.size()!=2||!pair[0].is_number_unsigned()||pair[0]>=1024)return false;
                    auto binding=BindingJson::decode(pair[1]);
                    if(binding.materialAsset.isValid()||!m.overrides.emplace(pair[0].get<std::size_t>(),binding.parameters).second)return false;
                }
            }
            if(version==2||(version==3&&j.contains("skeletonOwner"))) {
                m.skeletonOwner=parse(j.at("skeletonOwner").get<std::string>());
                if(!m.skeletonOwner.isValid())return false;
            }
            if(!j.at("materials").is_array()||j.at("materials").size()>1024)return false;
            for(const auto& id:j.at("materials"))m.materials.push_back(parse(id.get<std::string>()));
            *static_cast<MeshRendererComponent*>(p)=std::move(m);return true;
        }catch(...){return false;}};
        result.emplace("MeshRenderer",std::move(mesh));
        auto skeleton = runtimeComponent<SkeletonComponent>("Skeleton", {});
        skeleton.serialize = [](const void* value) {
            const auto& component = *static_cast<const SkeletonComponent*>(value);
            if (!validSkeletonComponent(component)) throw std::logic_error("Invalid Skeleton component");
            auto ids = nlohmann::json::array();
            for (auto id : component.skeletonAssets) ids.push_back(id.toString());
            return nlohmann::json{{"version",1},{"model",component.modelAsset.toString()},{"skeletons",ids}}.dump();
        };
        skeleton.deserialize = [](void* value, std::string_view text) {
            try {
                if (!value) return false;
                const auto data = nlohmann::json::parse(text);
                const auto& ids = data.at("skeletons");
                if (data.at("version") != 1 || !ids.is_array() || ids.size() > 1024) return false;
                const auto model = Core::Uuid::parse(data.at("model").get<std::string>());
                if (!model) return false;
                SkeletonComponent component{*model, {}};
                for (const auto& entry : ids) {
                    const auto id = Core::Uuid::parse(entry.get<std::string>());
                    if (!id) return false;
                    component.skeletonAssets.push_back(*id);
                }
                if (!validSkeletonComponent(component)) return false;
                *static_cast<SkeletonComponent*>(value) = std::move(component);
                return true;
            } catch (...) { return false; }
        };
        result.emplace("Skeleton", std::move(skeleton));
        auto attachment = runtimeComponent<BoneAttachmentComponent>("BoneAttachment", {});
        attachment.serialize = [](const void* data) {
            const auto& value = *static_cast<const BoneAttachmentComponent*>(data);
            if (!validBoneAttachmentComponent(value)) throw std::logic_error("Invalid BoneAttachment component");
            return nlohmann::json{{"version", 1}, {"skeleton", value.skeletonAsset.isValid() ? value.skeletonAsset.toString() : "none"},
                {"jointPath", value.jointPath}}.dump();
        };
        attachment.deserialize = [](void* data, std::string_view text) {
            try {
                if (!data || text.size() > 1600000) return false;
                const auto doc = nlohmann::json::parse(text);
                if (doc.at("version") != 1 || !doc.at("jointPath").is_array()) return false;
                const auto name = doc.at("skeleton").get<std::string>();
                const auto skeleton = name == "none" ? std::optional{Core::Uuid{}} : Core::Uuid::parse(name);
                if (!skeleton) return false;
                BoneAttachmentComponent value{*skeleton, doc.at("jointPath").get<std::vector<std::string>>()};
                if (!validBoneAttachmentComponent(value)) return false;
                *static_cast<BoneAttachmentComponent*>(data) = std::move(value);
                return true;
            } catch (...) { return false; }
        };
        result.emplace("BoneAttachment", std::move(attachment));
        auto body=runtimeComponent<RigidBody3DComponent>("RigidBody3D",{
            runtimeField("bodyType",FieldType::Integer,&RigidBody3DComponent::bodyType),
            runtimeField("linearVelocity",FieldType::Vector3,&RigidBody3DComponent::linearVelocity),
            runtimeField("angularVelocity",FieldType::Vector3,&RigidBody3DComponent::angularVelocity),
            runtimeField("gravityScale",FieldType::Float,&RigidBody3DComponent::gravityScale),
            runtimeField("linearDamping",FieldType::Float,&RigidBody3DComponent::linearDamping),
            runtimeField("angularDamping",FieldType::Float,&RigidBody3DComponent::angularDamping),
            runtimeField("continuous",FieldType::Boolean,&RigidBody3DComponent::continuous),
            runtimeField("planar",FieldType::Boolean,&RigidBody3DComponent::planar),
            runtimeField("planeDepth",FieldType::Float,&RigidBody3DComponent::planeDepth),
            runtimeField("fixedRotation",FieldType::Boolean,&RigidBody3DComponent::fixedRotation)});
        body.version=2;
        body.serialize=[](const void* p){
            const auto& v=*static_cast<const RigidBody3DComponent*>(p);
            if(!validRigidBody3D(v))throw std::logic_error("Invalid RigidBody3D");
            return nlohmann::json{{"version",2},{"type",v.bodyType},{"velocity",{v.linearVelocity.x,v.linearVelocity.y,v.linearVelocity.z}},
                {"angular",{v.angularVelocity.x,v.angularVelocity.y,v.angularVelocity.z}},{"gravity",v.gravityScale},
                {"linearDamping",v.linearDamping},{"angularDamping",v.angularDamping},{"continuous",v.continuous},
                {"planar",v.planar},{"depth",v.planeDepth},{"fixedRotation",v.fixedRotation}}.dump();
        };
        body.deserialize=[](void* p,std::string_view text){try{
            const auto j=nlohmann::json::parse(text);
            if(!j.at("version").is_number_integer()||(j.at("version")!=1&&j.at("version")!=2)
                ||!j.at("type").is_number_integer()||j.at("type")<0||j.at("type")>2)return false;
            RigidBody3DComponent v;v.bodyType=j.at("type").get<int>();
            const auto& a=j.at("velocity");if(!a.is_array()||a.size()!=3)return false;
            v.linearVelocity={a.at(0).get<float>(),a.at(1).get<float>(),a.at(2).get<float>()};v.gravityScale=j.at("gravity").get<float>();
            if(j.at("version")==2){const auto& w=j.at("angular");if(!w.is_array()||w.size()!=3)return false;
                v.angularVelocity={w.at(0).get<float>(),w.at(1).get<float>(),w.at(2).get<float>()};
                v.linearDamping=j.at("linearDamping");v.angularDamping=j.at("angularDamping");v.continuous=j.at("continuous");
                v.planar=j.at("planar");v.planeDepth=j.at("depth");v.fixedRotation=j.at("fixedRotation");}
            if(!p||!validRigidBody3D(v))return false;*static_cast<RigidBody3DComponent*>(p)=v;return true;
        }catch(...){return false;}};
        result.emplace("RigidBody3D",std::move(body));
        auto collider=runtimeComponent<Collider3DComponent>("Collider3D",{
            runtimeField("size",FieldType::Vector3,&Collider3DComponent::size),
            runtimeField("offset",FieldType::Vector3,&Collider3DComponent::offset),
            runtimeField("rotation",FieldType::Vector3,&Collider3DComponent::rotation),
            runtimeField("shape",FieldType::Integer,&Collider3DComponent::shape),
            runtimeField("radius",FieldType::Float,&Collider3DComponent::radius),
            runtimeField("halfHeight",FieldType::Float,&Collider3DComponent::halfHeight),
            runtimeField("points",FieldType::Vector3Array,&Collider3DComponent::points),
            runtimeField("mesh",FieldType::AssetReference,&Collider3DComponent::meshAsset),
            runtimeField("friction",FieldType::Float,&Collider3DComponent::friction),
            runtimeField("restitution",FieldType::Float,&Collider3DComponent::restitution),
            runtimeField("density",FieldType::Float,&Collider3DComponent::density),
            runtimeField("trigger",FieldType::Boolean,&Collider3DComponent::trigger),
            runtimeField("category",FieldType::Integer,&Collider3DComponent::category),
            runtimeField("mask",FieldType::Integer,&Collider3DComponent::mask)});
        collider.version=4;
        collider.serialize=[](const void* p){const auto& v=*static_cast<const Collider3DComponent*>(p);
            if(!validCollider3D(v))throw std::logic_error("Invalid Collider3D");
            auto points=nlohmann::json::array();for(auto x:v.points)points.push_back({x.x,x.y,x.z});
            return nlohmann::json{{"version",4},{"size",{v.size.x,v.size.y,v.size.z}},{"offset",{v.offset.x,v.offset.y,v.offset.z}},
                {"rotation",{v.rotation.x,v.rotation.y,v.rotation.z}},{"shape",v.shape},{"radius",v.radius},
                {"halfHeight",v.halfHeight},{"points",points},{"mesh",v.meshAsset.isValid()?v.meshAsset.toString():"none"},
                {"friction",v.friction},{"restitution",v.restitution},{"density",v.density},{"trigger",v.trigger},
                {"category",v.category},{"mask",v.mask}}.dump();};
        collider.deserialize=[](void* p,std::string_view text){try{
            const auto j=nlohmann::json::parse(text);
            if(!j.at("version").is_number_integer()||(j.at("version")!=1&&j.at("version")!=2&&j.at("version")!=3&&j.at("version")!=4))return false;
            const auto& a=j.at("size");if(!a.is_array()||a.size()!=3)return false;
            Collider3DComponent v;v.size={a.at(0).get<float>(),a.at(1).get<float>(),a.at(2).get<float>()};
            if(j.contains("offset")) {
                const auto& offset=j.at("offset");if(!offset.is_array()||offset.size()!=3)return false;
                v.offset={offset.at(0).get<float>(),offset.at(1).get<float>(),offset.at(2).get<float>()};
            }
            if(j.contains("rotation")) {
                const auto& rotation=j.at("rotation");if(!rotation.is_array()||rotation.size()!=3)return false;
                for(const auto& angle:rotation)if(!angle.is_number())return false;
                v.rotation={rotation.at(0).get<float>(),rotation.at(1).get<float>(),rotation.at(2).get<float>()};
            }
            if(j.at("version")>=2){
                for(auto key:{"shape","category","mask"})if(!j.at(key).is_number_integer()||j.at(key)<0||j.at(key)>65535)return false;
                v.shape=j.at("shape");v.radius=j.at("radius");v.halfHeight=j.at("halfHeight");
                const auto& points=j.at("points");if(!points.is_array()||points.size()>256)return false;
                for(const auto& x:points){if(!x.is_array()||x.size()!=3)return false;v.points.push_back({x.at(0).get<float>(),x.at(1).get<float>(),x.at(2).get<float>()});}
                if(j.at("mesh")!="none"){auto id=Core::Uuid::parse(j.at("mesh").get<std::string>());if(!id)return false;v.meshAsset=*id;}
                v.friction=j.at("friction");v.restitution=j.at("restitution");v.density=j.at("density");v.trigger=j.at("trigger");
                v.category=j.at("category");v.mask=j.at("mask");}
            if(!p||!validCollider3D(v))return false;*static_cast<Collider3DComponent*>(p)=v;return true;
        }catch(...){return false;}};
        result.emplace("Collider3D",std::move(collider));
        auto character=runtimeComponent<CharacterControllerComponent>("CharacterController",{
            runtimeField("offset",FieldType::Vector3,&CharacterControllerComponent::offset),
            runtimeField("shape",FieldType::Integer,&CharacterControllerComponent::shape),
            runtimeField("size",FieldType::Vector3,&CharacterControllerComponent::size),
            runtimeField("radius",FieldType::Float,&CharacterControllerComponent::radius),
            runtimeField("halfHeight",FieldType::Float,&CharacterControllerComponent::halfHeight),
            runtimeField("speed",FieldType::Float,&CharacterControllerComponent::speed),
            runtimeField("acceleration",FieldType::Float,&CharacterControllerComponent::acceleration),
            runtimeField("airControl",FieldType::Float,&CharacterControllerComponent::airControl),
            runtimeField("jumpSpeed",FieldType::Float,&CharacterControllerComponent::jumpSpeed),
            runtimeField("gravityScale",FieldType::Float,&CharacterControllerComponent::gravityScale),
            runtimeField("maxSlopeDegrees",FieldType::Float,&CharacterControllerComponent::maxSlopeDegrees),
            runtimeField("stepHeight",FieldType::Float,&CharacterControllerComponent::stepHeight),
            runtimeField("stickDistance",FieldType::Float,&CharacterControllerComponent::stickDistance),
            runtimeField("maxPushForce",FieldType::Float,&CharacterControllerComponent::maxPushForce),
            runtimeField("category",FieldType::Integer,&CharacterControllerComponent::category),
            runtimeField("mask",FieldType::Integer,&CharacterControllerComponent::mask),
            runtimeField("mode",FieldType::Integer,&CharacterControllerComponent::mode),
            runtimeField("planeOrigin",FieldType::Vector3,&CharacterControllerComponent::planeOrigin),
            runtimeField("planeNormal",FieldType::Vector3,&CharacterControllerComponent::planeNormal),
            runtimeField("planeAxis",FieldType::Vector3,&CharacterControllerComponent::planeAxis)});
        character.version=3;
        character.serialize=[](const void* p){const auto& c=*static_cast<const CharacterControllerComponent*>(p);
            if(!validCharacterController(c))throw std::logic_error("Invalid CharacterController");
            return nlohmann::json{{"version",3},{"offset",{c.offset.x,c.offset.y,c.offset.z}},{"shape",c.shape},{"size",{c.size.x,c.size.y,c.size.z}},{"mode",c.mode},{"planeOrigin",{c.planeOrigin.x,c.planeOrigin.y,c.planeOrigin.z}},{"planeNormal",{c.planeNormal.x,c.planeNormal.y,c.planeNormal.z}},{"planeAxis",{c.planeAxis.x,c.planeAxis.y,c.planeAxis.z}},{"radius",c.radius},{"halfHeight",c.halfHeight},{"speed",c.speed},{"acceleration",c.acceleration},{"airControl",c.airControl},{"jumpSpeed",c.jumpSpeed},{"gravityScale",c.gravityScale},{"maxSlopeDegrees",c.maxSlopeDegrees},{"stepHeight",c.stepHeight},{"stickDistance",c.stickDistance},{"maxPushForce",c.maxPushForce},{"category",c.category},{"mask",c.mask}}.dump();};
        character.deserialize=[](void* p,std::string_view text){try{const auto j=nlohmann::json::parse(text);
            if(!p||!j.at("version").is_number_integer()||j.at("version")<1||j.at("version")>3)return false;
            for(auto key:{"category","mask"})if(!j.at(key).is_number_integer()||j.at(key)<0||j.at(key)>65535)return false;
            CharacterControllerComponent c;
            c.radius=j.at("radius").get<float>();
            c.halfHeight=j.at("halfHeight").get<float>();
            c.speed=j.at("speed").get<float>();
            c.acceleration=j.at("acceleration").get<float>();
            c.airControl=j.at("airControl").get<float>();
            c.jumpSpeed=j.at("jumpSpeed").get<float>();
            c.gravityScale=j.at("gravityScale").get<float>();
            c.maxSlopeDegrees=j.at("maxSlopeDegrees").get<float>();
            c.stepHeight=j.at("stepHeight").get<float>();
            c.stickDistance=j.at("stickDistance").get<float>();
            c.maxPushForce=j.at("maxPushForce").get<float>();
            c.category=j.at("category").get<int>();
            c.mask=j.at("mask").get<int>();
            if(j.at("version")>=2) {
                if(!j.at("mode").is_number_integer()||j.at("mode")<0||j.at("mode")>1)return false;
                c.mode=j.at("mode").get<int>();
                auto read=[](const nlohmann::json& a){if(!a.is_array()||a.size()!=3)throw std::logic_error("Invalid plane vector");return glm::vec3(a.at(0).get<float>(),a.at(1).get<float>(),a.at(2).get<float>());};
                c.planeOrigin=read(j.at("planeOrigin"));c.planeNormal=read(j.at("planeNormal"));c.planeAxis=read(j.at("planeAxis"));
            }
            if(j.at("version")>=3) {
                const auto read=[](const nlohmann::json& a){if(!a.is_array()||a.size()!=3)throw std::logic_error("Invalid character geometry vector");glm::vec3 v;for(int i=0;i<3;++i){if(!a[i].is_number())throw std::logic_error("Invalid character geometry number");v[i]=a[i].get<float>();}return v;};
                if(j.contains("shape")){if(!j["shape"].is_number_integer()||j["shape"]<0||j["shape"]>1)return false;c.shape=j["shape"].get<int>();}
                if(j.contains("offset"))c.offset=read(j["offset"]);
                if(j.contains("size"))c.size=read(j["size"]);
            }
            if(!validCharacterController(c))return false;*static_cast<CharacterControllerComponent*>(p)=c;return true;
        }catch(...){return false;}};
        result.emplace("CharacterController",std::move(character));
        return result;
    }();
    return descriptors;
}
}
const FieldDescriptor* RuntimeComponentDescriptor::findField(std::string_view fieldId) const
{
    for(const auto& field:fields)if(field.id==fieldId)return &field;
    return nullptr;
}
const RuntimeComponentDescriptor* ComponentRegistry::builtin(std::string_view id)
{
    const auto& values=builtins();const auto it=values.find(id);return it==values.end()?nullptr:&it->second;
}
const RuntimeComponentDescriptor* ComponentRegistry::find(std::string_view id) const
{
    if(const auto* b=builtin(id))return b;
    const auto it=extensions_.find(id);return it==extensions_.end()?nullptr:&it->second;
}
bool ComponentRegistry::registerProject(RuntimeComponentDescriptor descriptor,std::string& error)
{
    error.clear();
    if(!descriptor.id.starts_with("project.")||descriptor.id.size()==8||find(descriptor.id)) {
        error="Project type ID must be unique and start with project.";return false;
    }
    if(!descriptor.version||!descriptor.contains||!descriptor.read||!descriptor.write||!descriptor.add||
        !descriptor.remove||!descriptor.capture||!descriptor.restore) {
        error="Incomplete component contract";return false;
    }
    std::map<std::string,bool> ids;
    for(const auto& field:descriptor.fields) {
        if(field.id.empty()||!ids.emplace(field.id,true).second||!field.read||!field.write||
            static_cast<std::size_t>(field.type)!=field.defaultValue.index()) {
            error="Invalid or duplicate field contract";return false;
        }
    }
    auto id=descriptor.id;extensions_.emplace(std::move(id),std::move(descriptor));return true;
}
}
