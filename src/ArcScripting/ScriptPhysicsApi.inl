// Included inside the per-entity environment builder. Existing Physics velocity
// functions remain Box2D-only; new APIs explicitly declare their routing policy.
const auto requirePhysics=[physics]() -> Physics::ScenePhysics& {
    if(!physics||!physics->running())throw sol::error("Physics runtime is unavailable");
    return *physics;
};
const auto ownBackend=[lua,&scene,entity]() {
    if(scene.hasComponent<Scene::RigidBody3DComponent>(entity)||scene.hasComponent<Scene::Collider3DComponent>(entity))return Scene::PhysicsBackend::Jolt;
    if(scene.hasComponent<Scene::RigidBody2DComponent>(entity)||scene.hasComponent<Scene::BoxCollider2DComponent>(entity))return Scene::PhysicsBackend::Box2D;
    throw sol::error("Entity has no physics backend");
};
const auto requirePlanar=[lua,&scene,entity,ownBackend]() {
    if(ownBackend()==Scene::PhysicsBackend::Jolt&&(!scene.hasComponent<Scene::RigidBody3DComponent>(entity)
        ||!scene.getComponent<Scene::RigidBody3DComponent>(entity).planar))
        throw sol::error("Physics2D requires Box2D or an explicitly planar Jolt body");
};
const auto parseBackend=[](const std::string& name) {
    if(name=="Box2D")return Scene::PhysicsBackend::Box2D;
    if(name=="Jolt")return Scene::PhysicsBackend::Jolt;
    throw sol::error("Unknown physics world; expected Box2D or Jolt");
};
const auto queryFilter=[](sol::optional<sol::table> value) {
    Physics::QueryFilter f;if(!value)return f;
    f.mask=value->get_or("mask",65535);f.includeSensors=value->get_or("include_sensors",true);
    const auto ignore=value->get_or<std::string>("ignore","");
    if(!ignore.empty()){auto id=Core::Uuid::parse(ignore);if(!id)throw sol::error("Invalid ignored entity UUID");f.ignore=*id;}
    return f;
};
const auto queryValues=[lua,&scene,vectorValue](const std::vector<Physics::QueryHit>& hits) {
    auto values=sol::state_view(lua.lua_state()).create_table();int index=1;
    for(const auto& h:hits){auto v=sol::state_view(lua.lua_state()).create_table();v["entity"]=h.entity.toString();v["position"]=vectorValue(h.position);
        v["normal"]=vectorValue(h.normal);v["fraction"]=h.fraction;v["backend"]=h.backend==Scene::PhysicsBackend::Box2D?"Box2D":"Jolt";
        v["collider"]=(h.collider.isValid()?h.collider:h.entity).toString();v["session"]=h.session.toString();values[index++]=v;}
    return values;
};
registerMethod(physicsApi, "raycast_xy",[requirePhysics,queryValues,queryFilter](float x,float y,float dx,float dy,sol::optional<sol::table> f){
    return queryValues(requirePhysics().raycast(Scene::PhysicsBackend::Box2D,{x,y,0},{dx,dy,0},queryFilter(f)));});
registerMethod(physicsApi, "overlap_point_xy",[requirePhysics,queryValues,queryFilter](float x,float y,sol::optional<sol::table> f){
    return queryValues(requirePhysics().overlapPoint(Scene::PhysicsBackend::Box2D,{x,y,0},queryFilter(f)));});
auto legacyBox=sol::state_view(lua.lua_state()).create_table();
for(const auto* name:{"get_velocity","set_velocity","raycast_xy","overlap_point_xy"})legacyBox[name]=physicsApi[name];
environment["Box2D"]=legacyBox;
registerMethod(physicsApi, "raycast_world",[requirePhysics,parseBackend,readVector,queryValues,queryFilter](const std::string& world,sol::table origin,sol::table delta,sol::optional<sol::table> f){
    return queryValues(requirePhysics().raycast(parseBackend(world),readVector(origin),readVector(delta),queryFilter(f)));});
registerMethod(physicsApi, "overlap_point_world",[requirePhysics,parseBackend,readVector,queryValues,queryFilter](const std::string& world,sol::table point,sol::optional<sol::table> f){
    return queryValues(requirePhysics().overlapPoint(parseBackend(world),readVector(point),queryFilter(f)));});

auto common=sol::state_view(lua.lua_state()).create_table();
const auto bodyType=[lua,&scene,entity,ownBackend](){
    if(ownBackend()==Scene::PhysicsBackend::Jolt){if(!scene.hasComponent<Scene::RigidBody3DComponent>(entity))return 0;return scene.getComponent<Scene::RigidBody3DComponent>(entity).bodyType;}
    return scene.hasComponent<Scene::RigidBody2DComponent>(entity)?scene.getComponent<Scene::RigidBody2DComponent>(entity).bodyType:0;
};
const auto gravityScale=[lua,&scene,entity,ownBackend](){
    if(ownBackend()==Scene::PhysicsBackend::Jolt)return scene.hasComponent<Scene::RigidBody3DComponent>(entity)?scene.getComponent<Scene::RigidBody3DComponent>(entity).gravityScale:0.0F;
    return scene.hasComponent<Scene::RigidBody2DComponent>(entity)?scene.getComponent<Scene::RigidBody2DComponent>(entity).gravityScale:0.0F;
};
const auto sensorValue=[lua,&scene,entity,ownBackend](){return ownBackend()==Scene::PhysicsBackend::Jolt?scene.getComponent<Scene::Collider3DComponent>(entity).trigger:scene.getComponent<Scene::BoxCollider2DComponent>(entity).trigger;};
const auto filterValue=[lua,&scene,entity,ownBackend](){
    if(ownBackend()==Scene::PhysicsBackend::Jolt){const auto& c=scene.getComponent<Scene::Collider3DComponent>(entity);return std::make_tuple(c.category,c.mask);}
    const auto& c=scene.getComponent<Scene::BoxCollider2DComponent>(entity);return std::make_tuple(c.category,c.mask);
};
registerMethod(common, "get_body_type",[requirePlanar,bodyType](){requirePlanar();return bodyType();});
registerMethod(common, "get_gravity_scale",[requirePlanar,gravityScale](){requirePlanar();return gravityScale();});
registerMethod(common, "is_sensor",[requirePlanar,sensorValue](){requirePlanar();return sensorValue();});
registerMethod(common, "get_filter",[requirePlanar,filterValue](){requirePlanar();return filterValue();});
registerMethod(common, "get_backend",[ownBackend](){return ownBackend()==Scene::PhysicsBackend::Box2D?"Box2D":"Jolt";});
registerMethod(common, "get_velocity",[requirePhysics,requirePlanar,entity](){requirePlanar();auto v=requirePhysics().velocity(entity);return std::make_tuple(v.x,v.y);});
registerMethod(common, "set_velocity",[requirePhysics,requirePlanar,entity](float x,float y){requirePlanar();std::string error;
    if(!requirePhysics().setVelocity(entity,{x,y,0},true,error))throw sol::error(error);return true;});
registerMethod(common, "set_body_type",[requirePhysics,requirePlanar,entity](int type){requirePlanar();std::string error;
    if(!requirePhysics().setBodyType(entity,type,true,error))throw sol::error(error);return true;});
registerMethod(common, "set_gravity_scale",[requirePhysics,requirePlanar,entity](float scale){requirePlanar();std::string error;
    if(!requirePhysics().setGravityScale(entity,scale,error))throw sol::error(error);return true;});
registerMethod(common, "set_sensor",[requirePhysics,requirePlanar,entity](bool sensor){requirePlanar();std::string error;
    if(!requirePhysics().setSensor(entity,sensor,error))throw sol::error(error);return true;});
registerMethod(common, "set_filter",[requirePhysics,requirePlanar,entity](int category,int mask){requirePlanar();std::string error;
    if(!requirePhysics().setFilter(entity,category,mask,error))throw sol::error(error);return true;});
const auto planeDepth=[lua,&scene,entity,ownBackend](){return ownBackend()==Scene::PhysicsBackend::Jolt?scene.getComponent<Scene::RigidBody3DComponent>(entity).planeDepth:0.0F;};
registerMethod(common, "raycast_xy",[requirePhysics,requirePlanar,ownBackend,planeDepth,queryValues,queryFilter](float x,float y,float dx,float dy,sol::optional<sol::table> f){
    requirePlanar();return queryValues(requirePhysics().raycast(ownBackend(),{x,y,planeDepth()},{dx,dy,0},queryFilter(f)));});
registerMethod(common, "overlap_point_xy",[requirePhysics,requirePlanar,ownBackend,planeDepth,queryValues,queryFilter](float x,float y,sol::optional<sol::table> f){
    requirePlanar();return queryValues(requirePhysics().overlapPoint(ownBackend(),{x,y,planeDepth()},queryFilter(f)));});
registerMethod(common, "capabilities",[lua,&scene,requirePlanar,ownBackend](){requirePlanar();const auto caps=Physics::ScenePhysics::capabilities(ownBackend());
    auto c=sol::state_view(lua.lua_state()).create_table();c["raycast"]=caps.raycast;c["point_query"]=caps.pointQuery;c["static_mesh"]=caps.staticMesh;
    c["joints"]=caps.joints;c["character_controller"]=caps.characterController;c["plane"]=true;c["point_query_mesh"]=false;return c;});
registerMethod(common, "require_capability",[requirePlanar](const std::string& capability){requirePlanar();
    if(capability!="velocity"&&capability!="body_type"&&capability!="gravity"&&capability!="sensor"&&capability!="filter"&&capability!="raycast"&&capability!="point_query")
        throw sol::error("Unsupported planar physics capability: "+capability);return true;});
environment["Physics2D"]=common;

const auto requireSpatial=[ownBackend](){if(ownBackend()!=Scene::PhysicsBackend::Jolt)throw sol::error("Physics3D requires a Jolt entity");};
auto spatial=sol::state_view(lua.lua_state()).create_table();
registerMethod(spatial, "capabilities",[lua,requireSpatial](){requireSpatial();auto c=sol::state_view(lua.lua_state()).create_table();
    c["spatial"]=true;c["static_mesh"]=true;c["raycast"]=true;c["point_query"]=true;c["point_query_mesh"]=false;
    c["continuous"]=true;c["joints"]=false;c["character_controller"]=true;return c;});
registerMethod(spatial, "get_body_type",[requireSpatial,bodyType](){requireSpatial();return bodyType();});
registerMethod(spatial, "get_gravity_scale",[requireSpatial,gravityScale](){requireSpatial();return gravityScale();});
registerMethod(spatial, "is_sensor",[requireSpatial,sensorValue](){requireSpatial();return sensorValue();});
registerMethod(spatial, "get_filter",[requireSpatial,filterValue](){requireSpatial();return filterValue();});
registerMethod(spatial, "get_velocity",[requirePhysics,requireSpatial,entity,vectorValue](){requireSpatial();return vectorValue(requirePhysics().velocity(entity));});
registerMethod(spatial, "set_velocity",[requirePhysics,requireSpatial,entity,readVector](sol::table velocity){requireSpatial();std::string error;
    if(!requirePhysics().setVelocity(entity,readVector(velocity),false,error))throw sol::error(error);return true;});
registerMethod(spatial, "set_body_type",[requirePhysics,requireSpatial,entity](int type){requireSpatial();std::string error;
    if(!requirePhysics().setBodyType(entity,type,false,error))throw sol::error(error);return true;});
registerMethod(spatial, "set_gravity_scale",[requirePhysics,requireSpatial,entity](float scale){requireSpatial();std::string error;
    if(!requirePhysics().setGravityScale(entity,scale,error))throw sol::error(error);return true;});
registerMethod(spatial, "set_sensor",[requirePhysics,requireSpatial,entity](bool value){requireSpatial();std::string error;
    if(!requirePhysics().setSensor(entity,value,error))throw sol::error(error);return true;});
registerMethod(spatial, "set_filter",[requirePhysics,requireSpatial,entity](int category,int mask){requireSpatial();std::string error;
    if(!requirePhysics().setFilter(entity,category,mask,error))throw sol::error(error);return true;});
registerMethod(spatial, "raycast",[requirePhysics,requireSpatial,readVector,queryValues,queryFilter](sol::table origin,sol::table delta,sol::optional<sol::table> f){
    requireSpatial();return queryValues(requirePhysics().raycast(Scene::PhysicsBackend::Jolt,readVector(origin),readVector(delta),queryFilter(f)));});
registerMethod(spatial, "overlap_point",[requirePhysics,requireSpatial,readVector,queryValues,queryFilter](sol::table point,sol::optional<sol::table> f){
    requireSpatial();return queryValues(requirePhysics().overlapPoint(Scene::PhysicsBackend::Jolt,readVector(point),queryFilter(f)));});
environment["Physics3D"]=spatial;

// Controllers submit intent; rigid-body velocity APIs retain their own contract.
auto character=sol::state_view(lua.lua_state()).create_table();
const auto requireCharacter=[&scene,entity]() {
    if(!scene.hasComponent<Scene::CharacterControllerComponent>(entity))throw sol::error("Entity has no CharacterController");
};
registerMethod(character, "move",[requirePhysics,requireCharacter,entity,readVector](sol::table intent){
    requireCharacter();std::string error;if(!requirePhysics().moveCharacter(entity,readVector(intent),false,error))throw sol::error(error);return true;});
registerMethod(character, "move_planar",[requirePhysics,requireCharacter,entity](float x,float y){
    requireCharacter();std::string error;if(!requirePhysics().moveCharacterPlanar(entity,{x,y},false,error))throw sol::error(error);return true;});
registerMethod(character, "jump",[requirePhysics,requireCharacter,entity](){
    requireCharacter();std::string error;if(!requirePhysics().jumpCharacter(entity,error))throw sol::error(error);return true;});
registerMethod(character, "teleport",[requirePhysics,requireCharacter,entity,readVector](sol::table p){
    requireCharacter();std::string error;if(!requirePhysics().teleportCharacter(entity,readVector(p),error))throw sol::error(error);return true;});
registerMethod(character, "state",[lua,requirePhysics,requireCharacter,entity,vectorValue](){
    requireCharacter();const auto s=requirePhysics().characterState(entity);auto t=sol::state_view(lua.lua_state()).create_table();
    t["grounded"]=s.ground==Physics::CharacterGroundState::Grounded;t["ground_state"]=static_cast<int>(s.ground);
    t["velocity"]=vectorValue(s.velocity);t["ground_normal"]=vectorValue(s.groundNormal);t["ground_velocity"]=vectorValue(s.groundVelocity);
    t["ground_entity"]=s.groundEntity.isValid()?s.groundEntity.toString():"";
    t["mode"]=s.mode==1?"planar":"spatial";t["jumped"]=s.jumped;t["landed"]=s.landed;
    t["backend"]="Jolt";t["session"]=requirePhysics().session().toString();return t;});
environment["Character"]=character;
