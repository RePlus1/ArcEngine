#include <Arc/Editor/ModelCollision.h>
#include <Arc/Editor/EditorServices.h>
#include <Arc/Assets/Model.h>
#include <Arc/Assets/AssetCache.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Core/AtomicFile.h>
#include <Arc/Core/Path.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Physics/ScenePhysics.h>
#include <glm/gtc/matrix_inverse.hpp>
#include <chrono>
#include <limits>
#include <map>
#include <cmath>

namespace Arc::Editor
{
struct ModelCollisionPlan final
{
    ModelCollisionRequest request;
    Core::Uuid session,document,owner;
    std::size_t documentGeneration=0;
    std::string beforeScene;
    std::optional<Scene::Collider3DComponent> before;
    Scene::Collider3DComponent after;
    std::shared_ptr<const Physics::TriangleMesh> geometry;
    Assets::AssetImportSettings sourceSettings;
    std::filesystem::path sourceRelativePath;
    std::string metadataHash;
    std::string resourceText;
    std::map<std::string,std::string,std::less<>> inputs;
};
namespace
{
using CollisionClock=std::chrono::steady_clock;
double collisionElapsed(CollisionClock::time_point start)
{return std::chrono::duration<double,std::milli>(CollisionClock::now()-start).count();}
// Preview only: native shapes are cooked directly from Collider3D parameters.
// Unique poles and separate capsule equators avoid zero-area pole/seam triangles.
void nativeRoundCollisionPreview(Physics::TriangleMesh& geometry,float radius,float halfHeight,bool capsule)
{
    constexpr int segments=16;
    constexpr float pi=3.14159265358979323846F;
    geometry.vertices.clear();geometry.indices.clear();
    geometry.vertices.push_back({0,halfHeight+radius,0});
    const int rings=capsule?10:9;
    for(int ring=0;ring<rings;++ring) {
        const int latitude=capsule&&ring>=5?ring: ring+1;
        const float angle=pi*latitude/10;
        const float radial=latitude==5?radius:radius*std::sin(angle);
        const float y=(capsule?(ring<5?halfHeight:-halfHeight):0)+(latitude==5?0:radius*std::cos(angle));
        for(int i=0;i<segments;++i) {
            const float longitude=2*pi*i/segments;
            geometry.vertices.push_back({radial*std::cos(longitude),y,radial*std::sin(longitude)});
        }
    }
    const auto bottom=static_cast<std::uint32_t>(geometry.vertices.size());
    geometry.vertices.push_back({0,-halfHeight-radius,0});
    for(int i=0;i<segments;++i) {
        const auto current=static_cast<std::uint32_t>(i),next=static_cast<std::uint32_t>((i+1)%segments);
        geometry.indices.insert(geometry.indices.end(),{0,1+next,1+current});
        for(int ring=0;ring<rings-1;++ring) {
            const auto a=1+ring*segments+current,b=1+ring*segments+next,c=b+segments,d=a+segments;
            geometry.indices.insert(geometry.indices.end(),{a,b,c,a,c,d});
        }
        geometry.indices.insert(geometry.indices.end(),{bottom,1+(rings-1)*segments+current,1+(rings-1)*segments+next});
    }
}
void assignGeneratedCollider(Scene::Scene& scene,Scene::Entity entity,
    const std::optional<Scene::Collider3DComponent>& collider)
{
    if(collider) {
        if(scene.hasComponent<Scene::Collider3DComponent>(entity))scene.getComponent<Scene::Collider3DComponent>(entity)=*collider;
        else scene.addComponent<Scene::Collider3DComponent>(entity)=*collider;
    }else if(scene.hasComponent<Scene::Collider3DComponent>(entity))static_cast<void>(scene.removeComponent<Scene::Collider3DComponent>(entity));
}
Physics::MeshProvider generatedCollisionProvider(const ModelCollisionPlan& plan,
    Physics::MeshProvider fallback)
{
    return [geometry=plan.geometry,fallback=std::move(fallback)](Core::Uuid id,std::string& error) {
        if(id==geometry->id){error.clear();return geometry;}
        if(fallback)return fallback(id,error);
        error="No collision provider for this resource";return std::shared_ptr<const Physics::TriangleMesh>{};
    };
}
}
ModelCollisionContext captureModelCollisionContext(EditorServices& services,
    const Project::ProjectContext& project,const Assets::AssetRegistry& assets)
{
    return {services.editScene(),assets,project.assetsPath(),project.cachePath(),project.root(),
        project.sessionId(),services.documentId(),services.documentGeneration(),services.isEditing()};
}
ModelCollisionPreview previewModelCollision(const ModelCollisionContext& context,
    const ModelCollisionRequest& requested)
{
    ModelCollisionPreview result;const auto start=CollisionClock::now();
    auto fail=[&](ModelCollisionError code,std::string message){result.error=code;result.message=std::move(message);result.generationMilliseconds=collisionElapsed(start);return result;};
    try {
        if(!context.editing||!context.document.isValid()||!context.session.isValid()||!context.scene.isAlive(requested.entity))
            return fail(ModelCollisionError::InvalidContext,"Model collision generation requires a live entity in an Edit document");
        auto plan=std::make_shared<ModelCollisionPlan>();plan->request=requested;
        if(!plan->request.model.isValid()&&!plan->request.mesh.isValid()&&context.scene.hasComponent<Scene::MeshRendererComponent>(requested.entity))
            plan->request.mesh=context.scene.getComponent<Scene::MeshRendererComponent>(requested.entity).meshAsset;
        const Assets::AssetRecord* owner=plan->request.model.isValid()?context.assets.find(plan->request.model):Assets::modelResourceOwner(context.assets,plan->request.mesh);
        if(!owner||owner->type!=Assets::AssetType::Model||owner->status==Assets::AssetImportStatus::Missing)
            return fail(ModelCollisionError::InvalidSource,"Select a mesh from a model registered in this project");
        const auto metadataPath=Assets::AssetMetadataSerializer::metaPathFor(context.assetsRoot/owner->relativePath);
        const auto metadata=Assets::AssetMetadataSerializer::load(metadataPath);
        if(!metadata||metadata.metadata->id!=owner->id||metadata.metadata->type!=Assets::AssetType::Model
            ||metadata.metadata->importer!=owner->importer||metadata.metadata->importerVersion!=owner->importerVersion
            ||metadata.metadata->importSettings!=owner->importSettings)
            return fail(ModelCollisionError::InvalidSource,"Model metadata changed; refresh the asset registry before preview");
        const auto metadataHash=Assets::AssetCache::hashFile(metadataPath);
        if(!metadataHash)return fail(ModelCollisionError::InvalidSource,"Unable to hash model metadata");
        std::string error;auto model=Assets::loadCurrentModel(context.assetsRoot,context.libraryRoot,*owner,error);
        if(!model) {
            model=Assets::importModel(context.assetsRoot/owner->relativePath,context.assetsRoot,*metadata.metadata,error);
        }
        if(!model)return fail(ModelCollisionError::InvalidSource,error);
        if(model->id!=owner->id)return fail(ModelCollisionError::InvalidSource,"Source model UUID does not match registration");
        if(!plan->request.mesh.isValid()&&model->meshes.size()==1)plan->request.mesh=model->meshes.front().id;
        const auto mesh=std::ranges::find(model->meshes,plan->request.mesh,&Assets::ModelMesh::id);
        if(mesh==model->meshes.end())return fail(ModelCollisionError::InvalidSource,"Selected mesh is missing from this model");
        if(requested.submesh< -1||(requested.submesh>=0&&std::size_t(requested.submesh)>=mesh->submeshes.size()))
            return fail(ModelCollisionError::InvalidSource,"Selected submesh no longer exists");
        for(int column=0;column<4;++column)for(int row=0;row<4;++row)
            if(!std::isfinite(requested.sourceToCollider[column][row]))return fail(ModelCollisionError::InvalidGeometry,"Source mapping must be finite and affine");
        const auto& mapping=requested.sourceToCollider;
        const auto determinant=glm::determinant(glm::mat3(mapping));
        if(mapping[0][3]!=0||mapping[1][3]!=0||mapping[2][3]!=0||mapping[3][3]!=1||!std::isfinite(determinant)||std::abs(determinant)<1e-9F)
            return fail(ModelCollisionError::InvalidGeometry,"Source mapping must be an invertible affine transform");
        std::size_t first=0,count=mesh->indices.size();
        if(requested.submesh>=0){const auto& sub=mesh->submeshes[requested.submesh];first=sub.firstIndex;count=sub.indexCount;}
        if(first>mesh->indices.size()||count>mesh->indices.size()-first||!count||count%3||mesh->vertices.size()>2000000||count>6000000)
            return fail(ModelCollisionError::InvalidGeometry,"Model collision selection is empty or exceeds mesh bounds");
        Physics::TriangleMesh geometry;geometry.id=Core::Uuid::generate();std::map<std::uint32_t,std::uint32_t> compact;
        for(std::size_t i=first;i<first+count;++i) {
            const auto index=mesh->indices[i];if(index>=mesh->vertices.size())return fail(ModelCollisionError::InvalidGeometry,"Source mesh index is out of bounds");
            auto [found,inserted]=compact.emplace(index,static_cast<std::uint32_t>(geometry.vertices.size()));
            if(inserted) {
                const auto point=glm::vec3(mapping*glm::vec4(mesh->vertices[index].position,1));
                if(!Physics::finiteVector(point)||glm::any(glm::greaterThan(glm::abs(point),glm::vec3(1e6F))))return fail(ModelCollisionError::InvalidGeometry,"Mapped geometry is out of physics bounds");
                geometry.vertices.push_back(point);
            }
            geometry.indices.push_back(found->second);
        }
        result.inputVertices=geometry.vertices.size();result.inputTriangles=geometry.indices.size()/3;
        if(determinant<0)for(std::size_t i=0;i<geometry.indices.size();i+=3)std::swap(geometry.indices[i+1],geometry.indices[i+2]);
        // Use the same mapped input bounds for all shapes, including static
        // meshes whose zero-area triangles are filtered below.
        glm::vec3 minimum(std::numeric_limits<float>::max()),maximum(-std::numeric_limits<float>::max());
        for(auto point:geometry.vertices){minimum=glm::min(minimum,point);maximum=glm::max(maximum,point);}
        const auto centre=(minimum+maximum)*0.5F;
        if(!Physics::finiteVector(centre)||glm::any(glm::greaterThan(glm::abs(centre),glm::vec3(10000))))
            return fail(ModelCollisionError::InvalidGeometry,"Generated collision centre exceeds Collider3D.offset range [-10000, 10000] metres");
        for(auto& point:geometry.vertices)point-=centre;
        plan->before=context.scene.hasComponent<Scene::Collider3DComponent>(requested.entity)
            ?std::optional(context.scene.getComponent<Scene::Collider3DComponent>(requested.entity)):std::nullopt;
        plan->after=plan->before.value_or(Scene::Collider3DComponent{});plan->after.meshAsset={};plan->after.points.clear();
        plan->after.offset=centre;plan->after.rotation=glm::vec3(0);
        const bool nativeShape=requested.shape==ModelCollisionShape::NativeBox||requested.shape==ModelCollisionShape::Sphere||requested.shape==ModelCollisionShape::Capsule;
        if(nativeShape&&(!std::isfinite(requested.minimumBoxThickness)||requested.minimumBoxThickness<0.01F||requested.minimumBoxThickness>10000))
            return fail(ModelCollisionError::InvalidGeometry,"Minimum native collider thickness must be in [0.01,10000] metres");
        if(requested.shape==ModelCollisionShape::BoundingBox) {
            if(!std::isfinite(requested.minimumBoxThickness)||requested.minimumBoxThickness<0.01F||requested.minimumBoxThickness>10000)
                return fail(ModelCollisionError::InvalidGeometry,"Minimum box thickness must be in [0.01,10000] metres");
            const auto half=glm::max((maximum-minimum)*0.5F,glm::vec3(requested.minimumBoxThickness*0.5F));
            geometry.vertices.clear();geometry.indices={0,2,1,1,2,3,4,5,6,5,7,6,0,1,4,1,5,4,2,6,3,3,6,7,0,4,2,2,4,6,1,3,5,3,7,5};
            for(int i=0;i<8;++i)geometry.vertices.push_back(half*glm::vec3(i&1?1:-1,i&2?1:-1,i&4?1:-1));
            // Offset owns the centre; the embedded box rotates about its own origin.
            plan->after.shape=3;plan->after.points=geometry.vertices;
        }else if(requested.shape==ModelCollisionShape::ConvexHull) {
            auto hull=Physics::convexHullGeometry(geometry.vertices,error,requested.hullOptions,&result.hullReport);
            if(!hull)return fail(ModelCollisionError::InvalidGeometry,error);
            hull->id=geometry.id;geometry=std::move(*hull);plan->after.shape=3;plan->after.points=geometry.vertices;
        }else if(requested.shape==ModelCollisionShape::StaticMesh) {
            if(context.scene.hasComponent<Scene::RigidBody3DComponent>(requested.entity)
                &&context.scene.getComponent<Scene::RigidBody3DComponent>(requested.entity).bodyType!=0)
                return fail(ModelCollisionError::UnsupportedPhysics,"Triangle mesh generation requires a static body or collider-only entity");
            std::vector<std::uint32_t> valid;
            for(std::size_t i=0;i<geometry.indices.size();i+=3) {
                const auto a=geometry.vertices[geometry.indices[i]],b=geometry.vertices[geometry.indices[i+1]],c=geometry.vertices[geometry.indices[i+2]];
                const auto cross=glm::cross(b-a,c-a);
                if(!Physics::finiteVector(cross)||!std::isfinite(glm::dot(cross,cross)))return fail(ModelCollisionError::InvalidGeometry,"Triangle area overflow");
                if(glm::dot(cross,cross)<=1e-16F){++result.discardedTriangles;continue;}
                valid.insert(valid.end(),{geometry.indices[i],geometry.indices[i+1],geometry.indices[i+2]});
            }
            geometry.indices=std::move(valid);
            if(geometry.indices.empty())return fail(ModelCollisionError::InvalidGeometry,"Selection contains no non-degenerate triangles");
            plan->after.shape=4;plan->after.meshAsset=geometry.id;
        }else if(requested.shape==ModelCollisionShape::NativeBox) {
            const glm::vec3 size=glm::max(maximum-minimum,glm::vec3(requested.minimumBoxThickness));
            plan->after.shape=0;plan->after.size=size;
            const auto half=size*.5F;
            geometry.vertices.clear();geometry.indices={0,2,1,1,2,3,4,5,6,5,7,6,0,1,4,1,5,4,2,6,3,3,6,7,0,4,2,2,4,6,1,3,5,3,7,5};
            for(int i=0;i<8;++i)geometry.vertices.push_back(half*glm::vec3(i&1?1:-1,i&2?1:-1,i&4?1:-1));
            result.message="Native Box fit: size ("+std::to_string(size.x)+", "+std::to_string(size.y)+", "+std::to_string(size.z)+") metres";
        }else if(requested.shape==ModelCollisionShape::Sphere) {
            float maxR=0;for(auto point:geometry.vertices)maxR=std::max(maxR,glm::length(point));
            const float radius=std::max(maxR,std::max(requested.minimumBoxThickness*.5F,.01F));
            plan->after.shape=1;plan->after.radius=radius;
            nativeRoundCollisionPreview(geometry,radius,0,false);
            result.message="Native Sphere fit: radius "+std::to_string(radius)+" metres";
        }else if(requested.shape==ModelCollisionShape::Capsule) {
            const glm::vec3 extent=maximum-minimum;
            int axis=1;plan->after.rotation={0,0,0};
            if(extent.x>extent.y&&extent.x>=extent.z){axis=0;plan->after.rotation={0,0,90};}
            else if(extent.z>extent.y&&extent.z>extent.x){axis=2;plan->after.rotation={90,0,0};}
            const float halfTotal=extent[axis]*.5F;
            float maxRadial=0;
            for(auto point:geometry.vertices) {
                const float radial=axis==0?std::hypot(point.y,point.z):axis==2?std::hypot(point.x,point.y):std::hypot(point.x,point.z);
                maxRadial=std::max(maxRadial,radial);
            }
            const float radius=std::max(maxRadial,std::max(requested.minimumBoxThickness*.5F,.01F));
            const float halfHeight=std::max(halfTotal-radius,.01F);
            plan->after.shape=2;plan->after.radius=radius;plan->after.halfHeight=halfHeight;
            // Keep the native mesh on local Y; the shared pose step rotates it once.
            nativeRoundCollisionPreview(geometry,radius,halfHeight,true);
            result.message=std::string("Native Capsule fit (")+(axis==0?"X":axis==2?"Z":"Y")+" axis): radius "+std::to_string(radius)+" metres; half-height "+std::to_string(halfHeight)+" metres";
        }else return fail(ModelCollisionError::InvalidGeometry,"Unknown model collision shape");
        if(!Scene::validCollider3D(plan->after))return fail(ModelCollisionError::InvalidGeometry,"Generated collider exceeds Collider3D point or material limits");
        plan->geometry=std::make_shared<const Physics::TriangleMesh>(std::move(geometry));
        if(requested.shape==ModelCollisionShape::StaticMesh) {
            plan->resourceText=Assets::serializeCollisionMesh(*plan->geometry);
            if(plan->resourceText.size()>Assets::ModelMaxResolvedBytes)return fail(ModelCollisionError::InvalidGeometry,"Baked collision source exceeds 512 MiB");
            result.resourceBytes=plan->resourceText.size();
            result.resourceRelativePath=std::filesystem::path("Collisions")/(plan->geometry->id.toString()+".arccollision");
        }
        plan->session=context.session;plan->document=context.document;plan->documentGeneration=context.documentGeneration;
        plan->beforeScene=Scene::SceneSerializer::serialize(context.scene);plan->owner=owner->id;plan->sourceSettings=owner->importSettings;plan->inputs=model->inputs;
        plan->sourceRelativePath=owner->relativePath;plan->metadataHash=*metadataHash;
        auto candidate=context.scene;assignGeneratedCollider(candidate,requested.entity,plan->after);
        result.generationMilliseconds=collisionElapsed(start);const auto cookStart=CollisionClock::now();
        if(!Physics::ScenePhysics::preflight(candidate,error,generatedCollisionProvider(*plan,
            Assets::collisionMeshProvider(context.assetsRoot,context.libraryRoot,context.projectRoot,context.assets))))
            return fail(ModelCollisionError::UnsupportedPhysics,error);
        result.preflightMilliseconds=collisionElapsed(cookStart);result.error=ModelCollisionError::None;
        result.collider=plan->after;result.geometry=plan->geometry;
        const auto localRotation=Scene::colliderLocalRotation(plan->after);
        if(plan->after.offset!=glm::vec3(0)||localRotation!=glm::quat(1,0,0,0)) {
            auto preview=std::make_shared<Physics::TriangleMesh>(*plan->geometry);
            for(auto& point:preview->vertices)point=plan->after.offset+localRotation*point;
            result.geometry=std::move(preview);
        }
        if(requested.shape==ModelCollisionShape::ConvexHull)
            result.message="Convex hull: "+std::to_string(result.hullReport.outputVertices)+" vertices"
                +(result.hullReport.vertexLimitReached?" (simplified to vertex budget)":"")
                +"; maximum local-space deviation: "+std::to_string(result.hullReport.maxError)+" metres";
        result.plan=std::move(plan);
        if(result.message.empty())result.message="Read-only collision preview ready; confirm to commit one undoable collider change";
        return result;
    }catch(const std::exception& exception){return fail(ModelCollisionError::InvalidGeometry,exception.what());}
}

GenerateModelCollisionCommand::GenerateModelCollisionCommand(const Project::ProjectContext& project,
    Assets::AssetRegistry& assets,const ModelCollisionPreview& preview,std::shared_ptr<ModelCollisionCommandStatus> status)
    :project_(project),assets_(assets),plan_(preview?preview.plan:nullptr),status_(std::move(status)) {}

bool GenerateModelCollisionCommand::execute(EditorServices& services)
{
    error_=ModelCollisionError::None;message_.clear();bool sourceCreated=false,metadataCreated=false;
    if(status_)*status_={};
    std::filesystem::path resource,sidecar;
    auto fail=[&](ModelCollisionError code,std::string message){error_=code;message_=std::move(message);if(status_)*status_={error_,message_};return false;};
    try {
        if(!plan_||!services.isEditing()||project_.sessionId()!=plan_->session||services.documentId()!=plan_->document
            ||services.documentGeneration()!=plan_->documentGeneration||!services.editScene().isAlive(plan_->request.entity))
            return fail(ModelCollisionError::Stale,"Project, document, entity or mode changed; request a new preview");
        if(!executed_) {
            if(Scene::SceneSerializer::serialize(services.editScene())!=plan_->beforeScene)return fail(ModelCollisionError::Stale,"Scene changed after preview");
            const auto* owner=assets_.find(plan_->owner);
            if(!owner||owner->type!=Assets::AssetType::Model||owner->status==Assets::AssetImportStatus::Missing||owner->relativePath!=plan_->sourceRelativePath||owner->importSettings!=plan_->sourceSettings
                ||Assets::AssetCache::hashFile(Assets::AssetMetadataSerializer::metaPathFor(project_.assetsPath()/owner->relativePath))!=std::optional(plan_->metadataHash))
                return fail(ModelCollisionError::Stale,"Source model registration or import settings changed");
            for(const auto& [path,hash]:plan_->inputs)if(Assets::AssetCache::hashFile(project_.assetsPath()/Core::pathFromUtf8(path))!=std::optional(hash))
                return fail(ModelCollisionError::Stale,"Source model inputs changed after preview");
        }
        if(executed_) {
            const auto current=services.editScene().hasComponent<Scene::Collider3DComponent>(plan_->request.entity)
                ?std::optional(services.editScene().getComponent<Scene::Collider3DComponent>(plan_->request.entity)):std::nullopt;
            if(current!=plan_->before)return fail(ModelCollisionError::Stale,"Target collider changed outside command history; redo is refused");
        }
        auto candidate=services.editScene();assignGeneratedCollider(candidate,plan_->request.entity,plan_->after);
        std::string error;
        if(!Physics::ScenePhysics::preflight(candidate,error,generatedCollisionProvider(*plan_,
            Assets::collisionMeshProvider(project_.assetsPath(),project_.cachePath(),project_.root(),assets_))))
            return fail(ModelCollisionError::UnsupportedPhysics,error);
        auto registry=assets_;
        if(plan_->request.shape==ModelCollisionShape::StaticMesh) {
            auto relative=std::filesystem::path("Collisions")/(plan_->geometry->id.toString()+".arccollision");
            if(executed_) {
                const auto* record=assets_.find(plan_->geometry->id);
                if(!record||record->type!=Assets::AssetType::CollisionMesh||record->importer!="CollisionMeshImporter"||record->importerVersion!=1)
                    return fail(ModelCollisionError::Stale,"Baked collision resource disappeared or its importer is unsupported");
                relative=record->relativePath;
            }
            const auto root=std::filesystem::canonical(project_.assetsPath());resource=root/relative;
            const auto resolved=std::filesystem::weakly_canonical(resource).lexically_relative(root);
            if(resolved.empty()||resolved.is_absolute()||*resolved.begin()=="..")return fail(ModelCollisionError::IoError,"Collision destination escapes Assets");
            sidecar=Assets::AssetMetadataSerializer::metaPathFor(resource);
            const auto& text=plan_->resourceText;
            if(executed_) {
                auto loaded=Assets::loadCollisionMesh(resource,error);
                const auto* record=assets_.find(plan_->geometry->id);
                const auto metadata=Assets::AssetMetadataSerializer::load(sidecar);
                if(!loaded||!record||!metadata||metadata.metadata->id!=plan_->geometry->id||metadata.metadata->type!=Assets::AssetType::CollisionMesh
                    ||metadata.metadata->importer!=record->importer||metadata.metadata->importerVersion!=record->importerVersion||Assets::serializeCollisionMesh(*loaded)!=text)
                    return fail(ModelCollisionError::Stale,"Baked collision resource changed or disappeared; redo is refused");
            }else {
                if(std::filesystem::exists(resource)||std::filesystem::exists(sidecar)||assets_.find(relative)||assets_.find(plan_->geometry->id))
                    return fail(ModelCollisionError::IoError,"Collision resource path or UUID is already owned");
                Assets::AssetMetadata metadata;metadata.id=plan_->geometry->id;metadata.type=Assets::AssetType::CollisionMesh;metadata.importer="CollisionMeshImporter";metadata.importerVersion=1;
                metadata.importSettings["generated.model"]=plan_->owner.toString();metadata.importSettings["generated.mesh"]=plan_->request.mesh.toString();metadata.importSettings["generated.submesh"]=std::int64_t(plan_->request.submesh);
                std::string metadataText;if(!Assets::AssetMetadataSerializer::serialize(metadata,metadataText,&error))return fail(ModelCollisionError::IoError,error);
                if(!registry.registerAsset(metadata,relative))return fail(ModelCollisionError::IoError,"Unable to register baked collision resource");
                std::filesystem::create_directories(resource.parent_path());
                if(!Core::writeNewTextFileAtomic(resource,text,&error))return fail(ModelCollisionError::IoError,error);sourceCreated=true;
                if(!Core::writeNewTextFileAtomic(sidecar,metadataText,&error))throw std::runtime_error(error);metadataCreated=true;
            }
        }
        services.editScene()=std::move(candidate);
        if(plan_->request.shape==ModelCollisionShape::StaticMesh&&!executed_)assets_=std::move(registry);
        executed_=true;return true;
    }catch(const std::exception& exception) {
        bool restored=true;std::error_code ec;
        if(metadataCreated){std::filesystem::remove(sidecar,ec);restored=!ec;}
        if(sourceCreated){ec.clear();std::filesystem::remove(resource,ec);restored=!ec&&restored;}
        return fail(ModelCollisionError::IoError,std::string(exception.what())+(restored?"":"; rollback incomplete; inspect newly created collision files"));
    }
}
bool GenerateModelCollisionCommand::undo(EditorServices& services)
{
    error_=ModelCollisionError::None;message_.clear();if(status_)*status_={};
    if(!plan_||!executed_||!services.isEditing()||services.documentId()!=plan_->document
        ||project_.sessionId()!=plan_->session||!services.editScene().isAlive(plan_->request.entity)
        ||!services.editScene().hasComponent<Scene::Collider3DComponent>(plan_->request.entity)
        ||services.editScene().getComponent<Scene::Collider3DComponent>(plan_->request.entity)!=plan_->after) {
        error_=ModelCollisionError::Stale;message_="Cannot undo collision generation after target, document or mode changed";
        if(status_)*status_={error_,message_};return false;
    }
    try {
        auto candidate=services.editScene();assignGeneratedCollider(candidate,plan_->request.entity,plan_->before);
        services.editScene()=std::move(candidate);return true;
    }catch(const std::exception& exception){error_=ModelCollisionError::IoError;message_=exception.what();if(status_)*status_={error_,message_};return false;}
}
}
