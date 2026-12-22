#include <Arc/Scene/SceneSerializer.h>
#include "MigrationBackup.h"
#include <nlohmann/json.hpp>
#include "MaterialBindingJson.h"
#include <Arc/Scene/ComponentRegistry.h>
#include <Arc/Scene/DataComponent.h>
#include <Arc/Core/AtomicFile.h>

#include <cmath>
#include <bit>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <set>
#include <type_traits>
#include <utility>
#include <vector>

namespace Arc::Scene
{
namespace
{
constexpr std::string_view sceneMagic = "ARC_SCENE";
constexpr std::size_t maximumEntityCount = 1'000'000;
constexpr std::size_t maximumScriptParameterCount = 1'024;

SceneLoadResult failure(const SceneIoError error, std::string message)
{
    return SceneLoadResult{std::nullopt, error, std::move(message)};
}

bool expect(std::istream& stream, const std::string_view expected)
{
    std::string token;
    return static_cast<bool>(stream >> token) && token == expected;
}

bool finiteTransform(const TransformComponent& transform)
{
    return validTransform(transform);
}

bool finiteCamera(const CameraComponent& camera)
{
    return validCamera(camera);
}

bool finiteSprite(const SpriteComponent& sprite)
{
    return validSprite(sprite);
}

std::string uuidOrNone(const Core::Uuid id)
{
    return id.isValid() ? id.toString() : "none";
}

void writeScriptParameter(
    std::ostream& output,
    const std::string& name,
    const ScriptParameterValue& value)
{
    output << "script_param " << std::quoted(name) << ' ';
    std::visit(
        [&output](const auto& typedValue) {
            using Value = std::decay_t<decltype(typedValue)>;
            if constexpr (std::is_same_v<Value, bool>)
                output << "bool " << static_cast<int>(typedValue);
            else if constexpr (std::is_same_v<Value, std::int64_t>)
                output << "integer " << typedValue;
            else if constexpr (std::is_same_v<Value, double>)
                output << "number " << std::setprecision(std::numeric_limits<double>::max_digits10)
                    << typedValue << std::setprecision(std::numeric_limits<float>::max_digits10);
            else if constexpr (std::is_same_v<Value, std::string>)
                output << "string " << std::quoted(typedValue);
            else if constexpr (std::is_same_v<Value, glm::vec2>)
                output << "vec2 " << typedValue.x << ' ' << typedValue.y;
            else if constexpr (std::is_same_v<Value, glm::vec3>)
                output << "vec3 " << typedValue.x << ' ' << typedValue.y << ' ' << typedValue.z;
            else if constexpr (std::is_same_v<Value, Core::Uuid>)
                output << "uuid " << uuidOrNone(typedValue);
            else if constexpr (std::is_same_v<Value, EntityReference>)
                output << "entity " << uuidOrNone(typedValue.id);
        },
        value);
    output << '\n';
}
}

namespace
{
void writeEntity(std::ostream& output, const Scene& scene, Entity entity)
{
    output << "entity " << entity.id.toString() << ' '
           << std::quoted(scene.entityName(entity)) << '\n';

    const auto& transform = scene.getComponent<TransformComponent>(entity);
    if (!validTransform(transform)) throw std::logic_error("Invalid spatial Transform for serialization");
    const auto rotation = canonicalRotation(transform.rotation);
    output << "transform "
           << transform.translation.x << ' '
           << transform.translation.y << ' '
           << transform.translation.z << ' '
           << rotation.x << ' ' << rotation.y << ' ' << rotation.z << ' ' << rotation.w << ' '
           << transform.scale.x << ' '
           << transform.scale.y << ' ' << transform.scale.z << ' '
           << (transform.parent ? transform.parent->toString() : "none") << '\n';

    if (scene.hasComponent<CameraComponent>(entity))
    {
        const auto& camera = scene.getComponent<CameraComponent>(entity);
        output << "camera 1 "
               << camera.orthographicHeight << ' '
               << static_cast<int>(camera.primary) << ' '
               << camera.clearColor.x << ' '
               << camera.clearColor.y << ' '
               << camera.clearColor.z << ' '
               << camera.clearColor.w << ' ' << camera.projectionMode << ' ' << camera.verticalFovRadians
               << ' ' << camera.nearPlane << ' ' << camera.farPlane << '\n';
    }
    else
    {
        output << "camera 0\n";
    }

    if (scene.hasComponent<SpriteComponent>(entity))
    {
        const auto& sprite = scene.getComponent<SpriteComponent>(entity);
        if(!validSprite(sprite))throw std::logic_error("Invalid Sprite drawing policy or UV rectangle");
        output << "sprite 1 "
               << uuidOrNone(sprite.textureAsset) << ' '
               << sprite.tint.x << ' '
               << sprite.tint.y << ' '
               << sprite.tint.z << ' '
               << sprite.tint.w << ' '
               << sprite.size.x << ' '
               << sprite.size.y << ' '
               << sprite.layer << ' ' << sprite.depthMode << ' ' << sprite.alphaMode << ' ' << sprite.alphaCutoff
               << ' ' << static_cast<int>(sprite.doubleSided) << ' ' << static_cast<int>(sprite.billboard) << '\n';
        if(sprite.castShadows || !sprite.receiveShadows || sprite.billboardLock || sprite.billboardAxis!=glm::vec3(0,1,0))
            output<<"sprite3D "<<int(sprite.castShadows)<<' '<<int(sprite.receiveShadows)<<' '<<sprite.billboardLock
                  <<' '<<sprite.billboardAxis.x<<' '<<sprite.billboardAxis.y<<' '<<sprite.billboardAxis.z<<'\n';
        if(!sprite.material.empty())output<<"binding "<<std::quoted(BindingJson::encode(sprite.material).dump())<<'\n';
        if(sprite.uvRect!=Core::fullSpriteUv)output << "spriteUV " << sprite.uvRect.x << ' ' << sprite.uvRect.y << ' ' << sprite.uvRect.z << ' ' << sprite.uvRect.w << '\n';
    }
    else
    {
        output << "sprite 0\n";
    }

    if (scene.hasComponent<ScriptComponent>(entity))
    {
        const auto& script = scene.getComponent<ScriptComponent>(entity);
        output << "script 1 "
               << uuidOrNone(script.scriptAsset) << ' '
               << static_cast<int>(script.enabled) << ' '
               << script.parameters.size() << '\n';
        for (const auto& [name, value] : script.parameters)
            writeScriptParameter(output, name, value);
    }
    else
    {
        output << "script 0\n";
    }
    if (scene.hasComponent<RigidBody2DComponent>(entity))
    {
        const auto& body = scene.getComponent<RigidBody2DComponent>(entity);
        output << "rigidbody2d 1 " << body.bodyType << ' ' << body.linearVelocity.x << ' '
            << body.linearVelocity.y << ' ' << body.gravityScale << ' ' << body.linearDamping
            << ' ' << static_cast<int>(body.fixedRotation) << ' ' << static_cast<int>(body.bullet) << '\n';
    }
    else output << "rigidbody2d 0\n";
    if (scene.hasComponent<BoxCollider2DComponent>(entity))
    {
        const auto& box = scene.getComponent<BoxCollider2DComponent>(entity);
        if(!validBoxCollider2D(box))throw std::logic_error("Invalid BoxCollider2D");
        output << "boxcollider2d 1 " << box.size.x << ' ' << box.size.y << ' '
            << box.offset.x << ' ' << box.offset.y << ' ' << box.density << ' '
            << box.friction << ' ' << box.restitution << ' ' << static_cast<int>(box.trigger)
            << ' ' << box.category << ' ' << box.mask << '\n';
        if(box.shape!=0||box.radius!=.5F||box.halfHeight!=.5F)
            output << "collider2dGeometry " << box.shape << ' ' << box.radius << ' ' << box.halfHeight << '\n';
    }
    else output << "boxcollider2d 0\n";
    if(scene.hasComponent<MeshRendererComponent>(entity)) {
        const auto* contract=ComponentRegistry::builtin("MeshRenderer");
        output<<"mesh 1 "<<std::quoted(contract->serialize(&scene.getComponent<MeshRendererComponent>(entity)))<<'\n';
    } else output<<"mesh 0\n";
    for (const auto* id : {"RigidBody3D", "Collider3D", "CharacterController", "Animator", "Skeleton", "BoneAttachment", "Light"}) {
        const auto* contract = ComponentRegistry::builtin(id);
        const auto* value = contract->read(scene, entity);
        if ((contract->id == "BoneAttachment" || contract->id == "Light") && !value) continue;
        output << id << ' ' << int(value != nullptr);
        if (value) output << ' ' << std::quoted(contract->serialize(value));
        output << '\n';
    }
    output << "extensions " << std::quoted(serializeExtensions(scene, entity)) << '\n';
    output << "end\n";
}
}

std::string SceneSerializer::serialize(const Scene& scene)
{
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << std::setprecision(std::numeric_limits<float>::max_digits10);
    output << sceneMagic << ' ' << currentVersion << '\n';
    output << "name " << std::quoted(scene.name()) << '\n';
    const auto& physics = scene.physicsSettings();
    if (!validPhysicsSettings(physics)) throw std::logic_error("Invalid scene physics settings");
    output << "physics "
        << physics.box2DGravity.x << ' ' << physics.box2DGravity.y << ' ' << physics.box2DGravity.z << ' '
        << physics.joltGravity.x << ' ' << physics.joltGravity.y << ' ' << physics.joltGravity.z << '\n';

    const auto& env = scene.environmentSettings();
    if (env != EnvironmentSettings{}) {
        output << "ambient " << int(env.enabled) << ' ' << env.ambientColor.r << ' '
               << env.ambientColor.g << ' ' << env.ambientColor.b << ' ' << env.ambientIntensity << '\n';
    }
    if (const auto& d = env.display; d != DisplaySettings{}) {
        output << "display " << int(d.overrideBackground) << ' ' << d.backgroundColor.r << ' '
               << d.backgroundColor.g << ' ' << d.backgroundColor.b << ' ' << d.exposureEV << ' '
               << int(d.toneMapping) << '\n';
    }
    if (env.sky != SkySettings{} || env.shadows != ShadowSettings{}) {
        output << "outdoor " << int(env.sky.enabled) << ' ' << uuidOrNone(env.sky.texture) << ' '
               << env.sky.rotationDegrees << ' ' << int(env.shadows.enabled) << ' '
               << env.shadows.distance << ' ' << env.shadows.bias << '\n';
    }
    if (env.useIbl || env.ibl != IblSettings{}) {
        output << "ibl " << int(env.source()) << ' ' << uuidOrNone(env.ibl.texture) << ' '
               << env.ibl.intensity << ' ' << env.ibl.rotationDegrees << ' ' << int(env.ibl.syncSkyRotation) << '\n';
    }
    // The UUID-ordered view is the persistence order. Dense pools may swap rows.
    const auto entities = scene.borrowEntities();
    output << "entity_count " << entities.size() << '\n';
    for (const auto entity : entities) writeEntity(output, scene, entity);
    return output.str();
}

void SceneSerializer::summarize(const Scene& scene, Core::StateDigest& digest)
{
    const auto number = [&](float value) { digest.append(std::bit_cast<std::uint32_t>(value)); };
    digest.append(scene.name());
    const auto& settings = scene.physicsSettings();
    if (!validPhysicsSettings(settings)) throw std::logic_error("Invalid scene physics settings");
    for (const auto gravity : {settings.box2DGravity, settings.joltGravity}) {
        number(gravity.x);
        number(gravity.y);
        number(gravity.z);
    }
    const auto entities = scene.borrowEntities();
    const auto& env = scene.environmentSettings();
    if (env != EnvironmentSettings{}) {
        digest.append("ambient");
        digest.append(static_cast<std::uint64_t>(env.enabled));
        number(env.ambientColor.r);
        number(env.ambientColor.g);
        number(env.ambientColor.b);
        number(env.ambientIntensity);
    }
    if (const auto& d = env.display; d != DisplaySettings{}) {
        digest.append("display");
        digest.append(static_cast<std::uint64_t>(d.overrideBackground));
        number(d.backgroundColor.r);
        number(d.backgroundColor.g);
        number(d.backgroundColor.b);
        number(d.exposureEV);
        digest.append(static_cast<std::uint64_t>(d.toneMapping));
    }
    if (env.sky != SkySettings{} || env.shadows != ShadowSettings{}) {
        digest.append("outdoor");
        digest.append(static_cast<std::uint64_t>(env.sky.enabled));
        digest.append(env.sky.texture);
        number(env.sky.rotationDegrees);
        digest.append(static_cast<std::uint64_t>(env.shadows.enabled));
        number(env.shadows.distance);
        number(env.shadows.bias);
    }
    if (env.useIbl || env.ibl != IblSettings{}) {
        digest.append("ibl");
        digest.append(static_cast<std::uint64_t>(env.source()));
        digest.append(env.ibl.texture);
        number(env.ibl.intensity);
        number(env.ibl.rotationDegrees);
        digest.append(static_cast<std::uint64_t>(env.ibl.syncSkyRotation));
    }
    digest.append(entities.size());
    for (const auto entity : entities) {
        const bool hasOtherComponents = scene.hasComponent<CameraComponent>(entity)
            || scene.hasComponent<SpriteComponent>(entity) || scene.hasComponent<ScriptComponent>(entity)
            || scene.hasComponent<RigidBody2DComponent>(entity) || scene.hasComponent<BoxCollider2DComponent>(entity)
            || scene.hasComponent<MeshRendererComponent>(entity) || scene.hasComponent<RigidBody3DComponent>(entity)
            || scene.hasComponent<Collider3DComponent>(entity) || scene.hasComponent<CharacterControllerComponent>(entity)
            || scene.hasComponent<AnimatorComponent>(entity) || scene.hasComponent<SkeletonComponent>(entity)
            || scene.hasComponent<BoneAttachmentComponent>(entity) || scene.hasComponent<LightComponent>(entity);
        digest.append(static_cast<std::uint64_t>(hasOtherComponents));
        if (hasOtherComponents) {
            // Reuse the persistence contract for optional/extension fields.
            std::ostringstream record;
            record.imbue(std::locale::classic());
            record << std::setprecision(std::numeric_limits<float>::max_digits10);
            writeEntity(record, scene, entity);
            digest.append(record.view());
            continue;
        }
        digest.append(entity.id);
        digest.append(scene.entityName(entity));
        const auto& transform = scene.getComponent<TransformComponent>(entity);
        if (!validTransform(transform)) throw std::logic_error("Invalid spatial Transform for replay");
        const auto r = canonicalRotation(transform.rotation);
        const auto p = transform.translation;
        const auto s = transform.scale;
        for (float value : {p.x, p.y, p.z, r.x, r.y, r.z, r.w, s.x, s.y, s.z}) number(value);
        digest.append(transform.parent.value_or(Core::Uuid{}));
    }
}

SceneLoadResult SceneSerializer::deserialize(const std::string_view text)
{
    std::istringstream input{std::string(text)};
    input.imbue(std::locale::classic());
    std::string magic;
    std::uint32_t version = 0;
    if (!(input >> magic >> version) || magic != sceneMagic)
        return failure(SceneIoError::InvalidHeader, "Scene header is missing or invalid");
    if (version < minimumVersion || version > currentVersion)
        return failure(SceneIoError::UnsupportedVersion, "Scene version is not supported");

    std::string sceneName;
    if (!expect(input, "name") || !(input >> std::quoted(sceneName)))
        return failure(SceneIoError::InvalidData, "Scene name is invalid");

    PhysicsSettings physics;
    if (version >= 9) {
        if (!expect(input, "physics")) return failure(SceneIoError::InvalidData, "Missing physics settings");
        if (version < 11) {
            int box2D = 0, jolt = 0;
            if (!(input >> box2D >> jolt) || (box2D != 0 && box2D != 1) || (jolt != 0 && jolt != 1))
                return failure(SceneIoError::InvalidData, "Invalid legacy world flags");
            // Both backends are now available by default; old enable bits no longer gate components.
        }
        if (!(input >> physics.box2DGravity.x >> physics.box2DGravity.y >> physics.box2DGravity.z
            >> physics.joltGravity.x >> physics.joltGravity.y >> physics.joltGravity.z) || !validPhysicsSettings(physics))
            return failure(SceneIoError::InvalidData, "Invalid scene physics settings");
    }
    EnvironmentSettings environment;
    if (version >= 23) {
        input >> std::ws;
        if (input.peek() == 'a') {
            int enabled = 0;
            auto& color = environment.ambientColor;
            if (!expect(input, "ambient") || !(input >> enabled >> color.r >> color.g >> color.b >> environment.ambientIntensity)
                || (enabled != 0 && enabled != 1) || !validEnvironmentSettings(environment))
                return failure(SceneIoError::InvalidData, "Invalid scene environment settings");
            environment.enabled = enabled != 0;
        }
    }
    if (version >= 24) {
        input >> std::ws;
        if (input.peek() == 'd') {
            auto& d = environment.display;
            auto& c = d.backgroundColor;
            int enabled = 0, mode = 0;
            if (!expect(input, "display") || !(input >> enabled >> c.r >> c.g >> c.b >> d.exposureEV >> mode)
                || (enabled != 0 && enabled != 1))
                return failure(SceneIoError::InvalidData, "Invalid scene display record");
            d.overrideBackground = enabled != 0;
            d.toneMapping = static_cast<ToneMapping>(mode);
            if (!validEnvironmentSettings(environment))
                return failure(SceneIoError::InvalidData, "Invalid scene display settings");
        }
    }
    if (version >= 25) {
        input >> std::ws;
        if (input.peek() == 'o') {
            auto& sky = environment.sky;
            auto& shadows = environment.shadows;
            int background = 0, shadow = 0;
            std::string texture;
            if (!expect(input, "outdoor") || !(input >> background >> texture >> sky.rotationDegrees
                    >> shadow >> shadows.distance >> shadows.bias)
                || (background != 0 && background != 1) || (shadow != 0 && shadow != 1))
                return failure(SceneIoError::InvalidData, "Invalid sky or shadow record");
            if (texture != "none") {
                const auto id = Core::Uuid::parse(texture);
                if (!id || !id->isValid()) return failure(SceneIoError::InvalidData, "Invalid sky texture UUID");
                sky.texture = *id;
            }
            sky.enabled = background != 0;
            shadows.enabled = shadow != 0;
            if (!validEnvironmentSettings(environment))
                return failure(SceneIoError::InvalidData, "Invalid sky or shadow settings");
        }
    }
    if (version >= 26) {
        input >> std::ws;
        if (input.peek()=='i') {
            auto& ibl=environment.ibl;
            int source=0, sync=0;
            std::string texture;
            if (!expect(input,"ibl") || !(input >> source >> texture >> ibl.intensity >> ibl.rotationDegrees >> sync)
                || source<0 || source>3 || (sync!=0 && sync!=1) || environment.enabled!=(source==1))
                return failure(SceneIoError::InvalidData,"Invalid IBL record");
            if (texture!="none") {
                auto id=Core::Uuid::parse(texture);
                if (!id || !id->isValid()) return failure(SceneIoError::InvalidData,"Invalid IBL texture UUID");
                ibl.texture=*id;
            }
            ibl.syncSkyRotation=sync!=0;
            environment.setSource(static_cast<EnvironmentSource>(source));
            if (!validEnvironmentSettings(environment)) return failure(SceneIoError::InvalidData,"Invalid IBL settings");
        }
    }
    std::size_t entityCount = 0;
    if (!expect(input, "entity_count") || !(input >> entityCount)
        || entityCount > maximumEntityCount)
    {
        return failure(SceneIoError::InvalidData, "Scene entity count is invalid");
    }

    Scene scene(sceneName);
    static_cast<void>(scene.setSettings({environment, physics}));
    struct PendingParent
    {
        Entity child;
        std::optional<Core::Uuid> parent;
    };
    std::vector<PendingParent> pendingParents;
    pendingParents.reserve(entityCount);

    auto batch = scene.batchEntityChanges(entityCount);

    for (std::size_t index = 0; index < entityCount; ++index)
    {
        std::string idText;
        std::string entityName;
        if (!expect(input, "entity")
            || !(input >> idText >> std::quoted(entityName)))
        {
            return failure(SceneIoError::InvalidData, "Entity record is invalid");
        }
        const auto id = Core::Uuid::parse(idText);
        if (!id.has_value())
            return failure(SceneIoError::InvalidData, "Entity UUID is invalid");

        Entity entity;
        try
        {
            entity = scene.createEntityWithId(*id, entityName);
        }
        catch (const std::exception&)
        {
            return failure(SceneIoError::InvalidData, "Entity UUID is duplicated");
        }

        auto& transform = scene.getComponent<TransformComponent>(entity);
        std::string parentText;
        if (!expect(input, "transform"))
            return failure(SceneIoError::InvalidData, "Transform component is missing");
        bool parsed = false;
        if (version >= 4)
            parsed = static_cast<bool>(input >> transform.translation.x >> transform.translation.y >> transform.translation.z
                >> transform.rotation.x >> transform.rotation.y >> transform.rotation.z >> transform.rotation.w
                >> transform.scale.x >> transform.scale.y >> transform.scale.z >> parentText);
        else
        {
            float angle = 0;
            parsed = static_cast<bool>(input >> transform.translation.x >> transform.translation.y >> angle
                >> transform.scale.x >> transform.scale.y >> parentText);
            if (!std::isfinite(angle)) parsed = false;
            transform.setRotation2D(angle);
        }
        if (!parsed || !finiteTransform(transform))
            return failure(SceneIoError::InvalidData, "Transform component is invalid");
        transform.rotation = canonicalRotation(transform.rotation);

        std::optional<Core::Uuid> parent;
        if (parentText != "none")
        {
            parent = Core::Uuid::parse(parentText);
            if (!parent.has_value())
                return failure(SceneIoError::InvalidData, "Transform parent UUID is invalid");
        }
        pendingParents.push_back(PendingParent{entity, parent});

        int cameraPresent = 0;
        if (!expect(input, "camera") || !(input >> cameraPresent)
            || (cameraPresent != 0 && cameraPresent != 1))
        {
            return failure(SceneIoError::InvalidData, "Camera component marker is invalid");
        }
        if (cameraPresent == 1)
        {
            CameraComponent camera;
            int primary = 0;
            if (!(input
                    >> camera.orthographicHeight
                    >> primary
                    >> camera.clearColor.x
                    >> camera.clearColor.y
                    >> camera.clearColor.z
                    >> camera.clearColor.w)
                || (primary != 0 && primary != 1)
                || !finiteCamera(camera))
            {
                return failure(SceneIoError::InvalidData, "Camera component is invalid");
            }
            if (version >= 5 && (!(input >> camera.projectionMode >> camera.verticalFovRadians >> camera.nearPlane >> camera.farPlane) || !validCamera(camera)))
                return failure(SceneIoError::InvalidData, "Invalid camera projection");
            camera.primary = primary != 0;
            scene.addComponent<CameraComponent>(entity, camera);
        }

        int spritePresent = 0;
        if (!expect(input, "sprite") || !(input >> spritePresent)
            || (spritePresent != 0 && spritePresent != 1))
        {
            return failure(SceneIoError::InvalidData, "Sprite component marker is invalid");
        }
        if (spritePresent == 1)
        {
            SpriteComponent sprite;
            std::string textureText;
            if (!(input
                    >> textureText
                    >> sprite.tint.x
                    >> sprite.tint.y
                    >> sprite.tint.z
                    >> sprite.tint.w
                    >> sprite.size.x
                    >> sprite.size.y
                    >> sprite.layer)
                || !finiteSprite(sprite))
            {
                return failure(SceneIoError::InvalidData, "Sprite component is invalid");
            }
            if (version >= 5) {
                int sides=0, billboard=0;
                if (!(input >> sprite.depthMode >> sprite.alphaMode >> sprite.alphaCutoff >> sides >> billboard)
                    || (sides!=0 && sides!=1) || (billboard!=0 && billboard!=1) || !validSprite(sprite))
                    return failure(SceneIoError::InvalidData, "Invalid Sprite drawing policy");
                sprite.doubleSided=sides!=0; sprite.billboard=billboard!=0;
            }
            if (textureText != "none")
            {
                const auto textureId = Core::Uuid::parse(textureText);
                if (!textureId.has_value())
                    return failure(SceneIoError::InvalidData, "Sprite texture UUID is invalid");
                sprite.textureAsset = *textureId;
            }
            if(version>=27) {
                const auto pos=input.tellg();
                std::string marker;
                if(input>>marker && marker=="sprite3D") {
                    int cast=0,receive=0;
                    if(!(input>>cast>>receive>>sprite.billboardLock>>sprite.billboardAxis.x>>sprite.billboardAxis.y>>sprite.billboardAxis.z)
                        || (cast!=0 && cast!=1) || (receive!=0 && receive!=1) || !validSprite(sprite))
                        return failure(SceneIoError::InvalidData,"Invalid Sprite shadow or axis settings");
                    sprite.castShadows=cast!=0;
                    sprite.receiveShadows=receive!=0;
                } else {input.clear();input.seekg(pos);}
            }
            if(version>=22) {
                input>>std::ws;
                if(input.peek()=='b') {
                    std::string payload;
                    if(!expect(input,"binding") || !(input>>std::quoted(payload)) || payload.size()>65536)
                        return failure(SceneIoError::InvalidData,"Invalid Sprite binding");
                    try { sprite.material=BindingJson::decode(nlohmann::json::parse(payload)); }
                    catch(...) { return failure(SceneIoError::InvalidData,"Invalid Sprite material"); }
                }
            }
            if(version>=17) {
                const auto position=input.tellg();std::string marker;
                if(input>>marker&&marker=="spriteUV") {
                    if(!(input>>sprite.uvRect.x>>sprite.uvRect.y>>sprite.uvRect.z>>sprite.uvRect.w)||!validSprite(sprite))
                        return failure(SceneIoError::InvalidData,"Invalid Sprite UV rectangle");
                }else{input.clear();input.seekg(position);}
            }
            scene.addComponent<SpriteComponent>(entity, sprite);
        }

        if (version >= 2)
        {
            int scriptPresent = 0;
            if (!expect(input, "script") || !(input >> scriptPresent)
                || (scriptPresent != 0 && scriptPresent != 1))
            {
                return failure(SceneIoError::InvalidData, "Script component marker is invalid");
            }
            if (scriptPresent == 1)
            {
                ScriptComponent script;
                script.instanceId = legacyScriptInstanceId(entity.id);
                std::string scriptText;
                int enabled = 0;
                std::size_t parameterCount = 0;
                if (!(input >> scriptText >> enabled >> parameterCount)
                    || (enabled != 0 && enabled != 1)
                    || parameterCount > maximumScriptParameterCount)
                {
                    return failure(SceneIoError::InvalidData, "Script component is invalid");
                }
                if (scriptText != "none")
                {
                    const auto scriptId = Core::Uuid::parse(scriptText);
                    if (!scriptId.has_value())
                        return failure(SceneIoError::InvalidData, "Script UUID is invalid");
                    script.scriptAsset = *scriptId;
                }
                script.enabled = enabled != 0;

                for (std::size_t parameterIndex = 0;
                     parameterIndex < parameterCount;
                     ++parameterIndex)
                {
                    std::string name;
                    std::string type;
                    if (!expect(input, "script_param")
                        || !(input >> std::quoted(name) >> type)
                        || name.empty()
                        || script.parameters.contains(name))
                    {
                        return failure(SceneIoError::InvalidData, "Script parameter header is invalid");
                    }

                    ScriptParameterValue value;
                    if (type == "bool")
                    {
                        int boolean = 0;
                        if (!(input >> boolean) || (boolean != 0 && boolean != 1))
                            return failure(SceneIoError::InvalidData, "Script boolean parameter is invalid");
                        value = boolean != 0;
                    }
                    else if (type == "integer")
                    {
                        std::int64_t integer = 0;
                        if (!(input >> integer))
                            return failure(SceneIoError::InvalidData, "Script integer parameter is invalid");
                        value = integer;
                    }
                    else if (type == "number")
                    {
                        double number = 0.0;
                        if (!(input >> number) || !std::isfinite(number))
                            return failure(SceneIoError::InvalidData, "Script number parameter is invalid");
                        value = number;
                    }
                    else if (type == "string")
                    {
                        std::string string;
                        if (!(input >> std::quoted(string)))
                            return failure(SceneIoError::InvalidData, "Script string parameter is invalid");
                        value = std::move(string);
                    }
                    else if (type == "vec3" && version >= 6)
                    {
                        glm::vec3 vector;
                        if (!(input >> vector.x >> vector.y >> vector.z) || !std::isfinite(vector.x) || !std::isfinite(vector.y) || !std::isfinite(vector.z))
                            return failure(SceneIoError::InvalidData, "Invalid vec3 script parameter");
                        value=vector;
                    }
                    else if (type == "vec2")
                    {
                        glm::vec2 vector;
                        if (!(input >> vector.x >> vector.y)
                            || !std::isfinite(vector.x) || !std::isfinite(vector.y))
                        {
                            return failure(SceneIoError::InvalidData, "Script vector parameter is invalid");
                        }
                        value = vector;
                    }
                    else if (type == "entity" && version >= 7)
                    {
                        std::string referenceText;
                        if (!(input >> referenceText)) return failure(SceneIoError::InvalidData, "Invalid entity reference");
                        if (referenceText == "none") value = EntityReference{};
                        else if (const auto referenceId = Core::Uuid::parse(referenceText)) value = EntityReference{*referenceId};
                        else return failure(SceneIoError::InvalidData, "Invalid entity reference UUID");
                    }
                    else if (type == "uuid")
                    {
                        std::string uuidText;
                        if (!(input >> uuidText))
                            return failure(SceneIoError::InvalidData, "Script UUID parameter is invalid");
                        if (uuidText == "none")
                            value = Core::Uuid{};
                        else
                        {
                            const auto parameterId = Core::Uuid::parse(uuidText);
                            if (!parameterId.has_value())
                                return failure(SceneIoError::InvalidData, "Script UUID parameter is invalid");
                            value = *parameterId;
                        }
                    }
                    else
                    {
                        return failure(SceneIoError::InvalidData, "Script parameter type is invalid");
                    }
                    script.parameters.emplace(std::move(name), std::move(value));
                }
                scene.addComponent<ScriptComponent>(entity, std::move(script));
            }
        }

        if (version >= 3)
        {
            int present = 0;
            if (!expect(input, "rigidbody2d") || !(input >> present) || (present != 0 && present != 1))
                return failure(SceneIoError::InvalidData, "RigidBody2D marker is invalid");
            if (present)
            {
                RigidBody2DComponent body;
                int fixed = 0, bullet = 0;
                if (!(input >> body.bodyType >> body.linearVelocity.x >> body.linearVelocity.y
                    >> body.gravityScale >> body.linearDamping >> fixed >> bullet)
                    || (fixed != 0 && fixed != 1) || (bullet != 0 && bullet != 1) || !validRigidBody2D(body))
                    return failure(SceneIoError::InvalidData, "RigidBody2D component is invalid");
                body.fixedRotation = fixed != 0;
                body.bullet = bullet != 0;
                scene.addComponent<RigidBody2DComponent>(entity, body);
            }
            if (!expect(input, "boxcollider2d") || !(input >> present) || (present != 0 && present != 1))
                return failure(SceneIoError::InvalidData, "BoxCollider2D marker is invalid");
            if (present)
            {
                BoxCollider2DComponent box;
                int trigger = 0;
                if (!(input >> box.size.x >> box.size.y >> box.offset.x >> box.offset.y
                    >> box.density >> box.friction >> box.restitution >> trigger)
                    || (trigger != 0 && trigger != 1) || !validBoxCollider2D(box))
                    return failure(SceneIoError::InvalidData, "BoxCollider2D component is invalid");
                box.trigger = trigger != 0;
                if (version >= 10 && (!(input >> box.category >> box.mask) || !validBoxCollider2D(box)))
                    return failure(SceneIoError::InvalidData, "Invalid Box2D collision filter");
                if(version>=18) {
                    const auto position=input.tellg();std::string marker;
                    if(input>>marker&&marker=="collider2dGeometry") {
                        if(!(input>>box.shape>>box.radius>>box.halfHeight)||!validBoxCollider2D(box))
                            return failure(SceneIoError::InvalidData,"Invalid BoxCollider2D geometry");
                    }else{input.clear();input.seekg(position);}
                }
                scene.addComponent<BoxCollider2DComponent>(entity, box);
            }
        }
        if(version>=8) {
            int present=0;if(!expect(input,"mesh")||!(input>>present)||(present!=0&&present!=1))return failure(SceneIoError::InvalidData,"Invalid MeshRenderer marker");
            if(present){std::string data;MeshRendererComponent mesh;if(!(input>>std::quoted(data))||!ComponentRegistry::builtin("MeshRenderer")->deserialize(&mesh,data))return failure(SceneIoError::InvalidData,"Invalid MeshRenderer or unsupported component version");scene.addComponent<MeshRendererComponent>(entity,std::move(mesh));}
        }
        if (version >= 9) for (const auto* componentId : {"RigidBody3D", "Collider3D", "CharacterController", "Animator", "Skeleton", "AnimationGraph", "BoneAttachment", "Light", "Environment", "MaterialInstance"}) {
            const std::string_view componentName(componentId);
            if(componentName=="MaterialInstance") {
                if(version!=21)continue;
                input>>std::ws;
                if(input.peek()!='M')continue;
                int present=0;
                if(!expect(input,componentId)||!(input>>present)||(present!=0&&present!=1))
                    return failure(SceneIoError::InvalidData,"Invalid v21 material marker");
                if(!present)continue;
                try {
                    std::string data;
                    if(!(input>>std::quoted(data))||data.size()>65536)throw std::logic_error("Invalid v21 material");
                    auto binding=BindingJson::decode(nlohmann::json::parse(data),true);
                    if(scene.hasComponent<MeshRendererComponent>(entity)) {
                        auto& mesh=scene.getComponent<MeshRendererComponent>(entity);
                        mesh.materials.clear();
                        mesh.overrides.clear();
                        mesh.legacyDefault=binding;
                    }
                    if(scene.hasComponent<SpriteComponent>(entity))
                        scene.getComponent<SpriteComponent>(entity).material=binding;
                } catch(...) { return failure(SceneIoError::InvalidData,"Invalid v21 material"); }
                continue;
            }
            if (componentName == "Environment") {
                if (version != 21 && version != 22) continue;
                input >> std::ws;
                if (input.peek() != 'E') continue;
                int present = 0;
                if (!expect(input, componentId) || !(input >> present) || (present != 0 && present != 1))
                    return failure(SceneIoError::InvalidData, "Invalid legacy Environment marker");
                if (!present) continue;
                if (scene.environmentSettings().enabled)
                    return failure(SceneIoError::InvalidData, "Multiple legacy Environment components");
                try {
                    std::string data;
                    if (!(input >> std::quoted(data)) || data.size() > 32768)
                        throw std::logic_error("Invalid legacy Environment payload");
                    const auto doc = nlohmann::json::parse(data);
                    const auto& rgb = doc.at("ambient");
                    if (doc.size() != 2 || doc.at("version") != 1 || !rgb.is_array() || rgb.size() != 3
                        || !scene.setEnvironmentSettings({{rgb[0].get<float>(), rgb[1].get<float>(), rgb[2].get<float>()}, 1.0F, true}))
                        throw std::logic_error("Invalid legacy Environment parameters");
                } catch (...) {
                    return failure(SceneIoError::InvalidData, "Invalid legacy Environment settings");
                }
                continue;
            }
            if(componentName=="Light") {
                if(version<21)continue;
                input>>std::ws;if(input.peek()!=componentId[0])continue;
            }
            if (std::string_view(componentId)=="CharacterController" && version<12) continue;
            if (std::string_view(componentId)=="Animator" && version<15) continue;
            if (std::string_view(componentId)=="Skeleton" && version<16) continue;
            if (std::string_view(componentId) == "AnimationGraph") {
                if (version != 19) continue;
                input >> std::ws;
                if (input.peek() != 'A') continue;
                int present = 0;
                if (!expect(input, componentId) || !(input >> present) || (present != 0 && present != 1))
                    return failure(SceneIoError::InvalidData, "Invalid v19 animation graph marker");
                if (present) {
                    try {
                        std::string data;
                        if (!(input >> std::quoted(data)) || data.size() > 32768) throw std::runtime_error("Invalid graph data");
                        const auto doc = nlohmann::json::parse(data);
                        const auto uuid = [](const auto& field) -> Core::Uuid {
                            const auto text = field.template get<std::string>();
                            if (text == "none") return {};
                            const auto id = Core::Uuid::parse(text);
                            if (!id) throw std::runtime_error("Invalid graph UUID");
                            return *id;
                        };
                        if (doc.at("version") != 1 || !doc.at("booleans").is_object() || !doc.at("numbers").is_object())
                            throw std::runtime_error("Invalid v19 graph version or parameters");
                        AnimationGraphComponent graph{uuid(doc.at("graph")), uuid(doc.at("state")),
                            doc.at("booleans").get<std::map<std::string, bool>>(),
                            doc.at("numbers").get<std::map<std::string, double>>()};
                        const bool hasAnimator = scene.hasComponent<AnimatorComponent>(entity);
                        auto animator = hasAnimator ? scene.getComponent<AnimatorComponent>(entity) : AnimatorComponent{};
                        if (graph.graphAsset.isValid() || !animator.animationAsset.isValid()) {
                            applyLegacyAnimationGraph(animator, std::move(graph));
                            if (!validAnimator(animator)) throw std::runtime_error("Invalid v19 graph overrides");
                            if (hasAnimator) scene.getComponent<AnimatorComponent>(entity) = std::move(animator);
                            else scene.addComponent<AnimatorComponent>(entity, std::move(animator));
                        }
                    } catch (const std::exception& exception) {
                        return failure(SceneIoError::InvalidData, exception.what());
                    }
                }
                continue;
            }
            if (std::string_view(componentId) == "BoneAttachment") {
                if (version < 19) continue;
                input >> std::ws;
                if (input.peek() != 'B') continue;
            }
            int present = 0;
            if (!expect(input, componentId) || !(input >> present) || (present != 0 && present != 1))
                return failure(SceneIoError::InvalidData, std::string("Invalid component marker: ") + componentId);
            if (present) {
                const auto* contract = ComponentRegistry::builtin(componentId);
                std::string data;
                if (!(input >> std::quoted(data)) || !contract->add(scene, entity)
                    || !contract->deserialize(contract->write(scene, entity), data))
                    return failure(SceneIoError::InvalidData, std::string("Invalid component or unsupported version: ") + componentId);
            }
        }
        if (version >= 13) {
            std::string block, error;
            if (!expect(input, "extensions") || !(input >> std::quoted(block))
                || !deserializeExtensions(scene, entity, block, error))
                return failure(SceneIoError::InvalidData, "Invalid component extension: " + error);
        }
        if (!expect(input, "end"))
            return failure(SceneIoError::InvalidData, "Entity terminator is missing");
    }

    batch.finish();
    for (const auto& pending : pendingParents)
    {
        if (!pending.parent.has_value())
            continue;
        const Entity parent{*pending.parent};
        if (!scene.isAlive(parent) || !scene.setParent(pending.child, parent))
            return failure(SceneIoError::InvalidData, "Entity parent reference is invalid");
    }

    std::set<Core::Uuid> scriptIds;
    for(auto entity:scene.entities())if(scene.hasComponent<ScriptComponent>(entity))
        for(const auto* script:scene.getComponent<ScriptComponent>(entity).instances())
            if(!script->instanceId.isValid()||!scriptIds.insert(script->instanceId).second
                ||scene.isAlive({script->instanceId}))
                return failure(SceneIoError::InvalidData,"Script instance identity collides in this scene");
    std::string trailing;
    if (input >> trailing)
        return failure(SceneIoError::InvalidData, "Scene contains trailing data");
    return SceneLoadResult{std::move(scene), SceneIoError::None, {}};
}

bool SceneSerializer::save(
    const Scene& scene,
    const std::filesystem::path& path,
    std::string* errorMessage)
{
    try
    {
        const auto data = serialize(scene);
        if (!deserialize(data))
        {
            if (errorMessage) *errorMessage = "Invalid scene; original file preserved";
            return false;
        }
        if (std::filesystem::exists(path))
        {
            std::ifstream old(path, std::ios::binary);
            std::string magic; unsigned version = 0;
            if (!(old >> magic >> version) || magic != sceneMagic || version < minimumVersion || version > currentVersion)
            { if (errorMessage) *errorMessage = "Invalid existing scene; refusing overwrite"; return false; }
            if (version < currentVersion)
            {
                auto backup = path;
                // Preserve historical migration contracts; new formats never share a backup name.
                backup += version >= 15 ? ".pre-v" + std::to_string(version) + "-to-v" + std::to_string(currentVersion)
                    : version >= 14 ? ".pre-v15" : version >= 13 ? ".pre-v14" : version >= 12 ? ".pre-v13" : version >= 11 ? ".pre-v12" : version >= 10 ? ".pre-v11" : version >= 9 ? ".pre-v10" : version >= 8 ? ".pre-v9" : ".pre-v7";
                old.close();
                if (!Core::preserveMigrationOriginal(path, backup, "scene v" + std::to_string(version)
                    + " -> v" + std::to_string(currentVersion), errorMessage)) return false;
            }
        }
        return Core::writeTextFileAtomic(path, data, errorMessage);
    }
    catch (const std::exception& exception)
    { if (errorMessage) *errorMessage = exception.what(); return false; }
}

SceneLoadResult SceneSerializer::load(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        return failure(SceneIoError::FileOpenFailed, "Unable to open scene file");

    std::ostringstream data;
    data << input.rdbuf();
    if (input.bad())
        return failure(SceneIoError::ReadFailed, "Unable to read scene file");
    return deserialize(data.str());
}
}

#include "DataComponent.inl"
