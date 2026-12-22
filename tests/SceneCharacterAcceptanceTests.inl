#include <Arc/Assets/AssetDatabaseSerializer.h>
#include <Arc/Project/ProjectSerializer.h>

TEST_CASE("Character movement agrees across render cadences and fixed step rates", "[physics][character5]")
{
    std::vector<float> distances;
    for(int hz:{30,60,120})for(int render:{20,60,144}) {
        Scene::Scene scene;terrain(scene,{0,-.5F,2},{100,1,20});auto e=character(scene,{0,.93F,2});
        auto& c=scene.getComponent<Scene::CharacterControllerComponent>(e);c.mode=1;c.planeOrigin.z=2;
        Physics::ScenePhysics world(scene);std::string error;REQUIRE(world.start(error));
        REQUIRE(world.moveCharacterPlanar(e,{1,0},false,error));
        double accumulator=0;int steps=0;bool jumped=false,landed=false;
        for(int frame=0;frame<render*4;++frame) {
            accumulator+=1.0/render;
            while(accumulator+1e-10>=1.0/hz) {
                if(steps==hz/2)REQUIRE(world.jumpCharacter(e,error));
                REQUIRE(world.step(1.0/hz,error));++steps;accumulator-=1.0/hz;
                auto s=world.characterState(e);jumped|=s.jumped;landed|=s.landed;
                REQUIRE(std::abs(position(scene,e).z-2)<1e-5F);
            }
        }
        REQUIRE(steps==hz*4);REQUIRE(jumped);REQUIRE(landed);
        REQUIRE(world.characterState(e).ground==Physics::CharacterGroundState::Grounded);
        distances.push_back(position(scene,e).x);
        const auto text=Scene::SceneSerializer::serialize(scene);auto loaded=Scene::SceneSerializer::deserialize(text);REQUIRE(loaded);
        world.stop();Physics::ScenePhysics reopened(*loaded.scene);REQUIRE(reopened.start(error));REQUIRE(reopened.step(1.0/hz,error));
        REQUIRE(std::abs(loaded.scene->getComponent<Scene::TransformComponent>(e).translation.z-2)<1e-5F);
    }
    const auto [lo,hi]=std::minmax_element(distances.begin(),distances.end());REQUIRE(*hi-*lo<.1F);
}

TEST_CASE("Replay Character course across render cadences and fixed steps", "[.character-project]")
{
    const char* projectPath=std::getenv("ARC_CHARACTER_PROJECT");const char* reportPath=std::getenv("ARC_CHARACTER_REPLAY_REPORT");
    REQUIRE(projectPath);REQUIRE(reportPath);
    auto definition=Project::ProjectSerializer::load(projectPath);REQUIRE(definition);
    Project::ProjectContext project(*definition.project,projectPath);
    auto database=Assets::AssetDatabaseSerializer::load(project.assetDatabasePath());REQUIRE(database);
    Assets::AssetRegistry assets;REQUIRE(assets.replaceRecords(*database.records));
    nlohmann::json report={{"schema",1},{"cases",nlohmann::json::array()}};
    std::vector<double> durations;
    for(int hz:{30,60,120})for(int render:{20,60,144}) {
        auto loaded=Scene::SceneSerializer::load(project.scenesPath()/"Course.arcscene");REQUIRE(loaded);
        Scripting::ProjectScriptRuntime runtime(*loaded.scene,project,assets);REQUIRE(runtime.start());
        double accumulator=0;bool complete=false;int frames=0;double maximumDepth=0;
        for(;frames<render*25&&!complete;++frames) {
            accumulator+=1.0/render;
            while(accumulator+1e-10>=1.0/hz) {
                runtime.fixedUpdate(1.0/hz);accumulator-=1.0/hz;REQUIRE(runtime.running());
                if(runtime.sceneGeneration()==0) {
                    const auto id=*Core::Uuid::parse("59500000-0000-0000-0000-000000000010");
                    maximumDepth=std::max(maximumDepth,double(std::abs(loaded.scene->getComponent<Scene::TransformComponent>({id}).translation.z)));
                }
            }
            runtime.update(1.0/render);
            for(const auto& d:runtime.diagnostics()) {
                INFO(d.message);REQUIRE(d.severity!=Scripting::ScriptDiagnosticSeverity::Error);
                complete=complete||d.message=="Character5 free passed";
            }
        }
        REQUIRE(complete);REQUIRE(runtime.sceneGeneration()==1);REQUIRE(maximumDepth<1e-5);
        const double duration=double(frames)/render;durations.push_back(duration);
        report["cases"].push_back({{"fixedHz",hz},{"renderHz",render},{"completionSeconds",duration},{"maxDepthError",maximumDepth},{"transitionCount",runtime.sceneGeneration()}});
        runtime.close();REQUIRE(Physics::PhysicsWorld3D::activeResources().worlds==0);
    }
    const auto [lo,hi]=std::minmax_element(durations.begin(),durations.end());report["completionSpreadSeconds"]=*hi-*lo;
    std::ofstream output(reportPath);REQUIRE(output);output<<report.dump(2)<<'\n';output.close();REQUIRE(*hi-*lo<.5);
}

TEST_CASE("Measure Character fixed step and lifecycle budgets", "[.character-performance]")
{
    using Clock=std::chrono::steady_clock;
    const char* path=std::getenv("ARC_CHARACTER_METRICS");REQUIRE(path);REQUIRE(std::filesystem::path(path).is_absolute());
    nlohmann::json report={{"schema",1},{"units","milliseconds"},{"warmupSteps",120},{"measuredStepsPerRun",600},{"runs",3},{"modes",nlohmann::json::object()}};
    auto percentile=[](std::vector<double> v,double q){std::sort(v.begin(),v.end());return v[static_cast<std::size_t>(q*(v.size()-1))];};
    for(int count:{1,16}) {
        std::vector<double> steps,starts,stops;
        for(int run=0;run<3;++run) {
            Scene::Scene scene;terrain(scene,{0,-.5F,0},{100,1,100});
            for(int i=0;i<count;++i)static_cast<void>(character(scene,{float(i%4)*3,.93F,float(i/4)*3}));
            Physics::ScenePhysics world(scene);std::string error;auto start=Clock::now();REQUIRE(world.start(error));
            starts.push_back(std::chrono::duration<double,std::milli>(Clock::now()-start).count());
            for(int i=0;i<720;++i){start=Clock::now();const bool ok=world.step(dt,error);const auto ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();REQUIRE(ok);if(i>=120)steps.push_back(ms);}
            start=Clock::now();world.stop();stops.push_back(std::chrono::duration<double,std::milli>(Clock::now()-start).count());
            REQUIRE(Physics::PhysicsWorld3D::activeResources().worlds==0);REQUIRE(Physics::PhysicsWorld3D::activeResources().workers==0);
        }
        report["modes"][std::to_string(count)]={{"stepP50",percentile(steps,.5)},{"stepP95",percentile(steps,.95)},
            {"startP95",percentile(starts,.95)},{"stopP95",percentile(stops,.95)},{"resourcesAfterStop",0}};
    }
    std::ofstream output(path);REQUIRE(output);output<<report.dump(2)<<'\n';output.close();
#ifdef NDEBUG
    REQUIRE(report["modes"]["1"]["stepP95"].get<double>()<.5);
    REQUIRE(report["modes"]["16"]["stepP95"].get<double>()<3);
#else
    REQUIRE(report["modes"]["1"]["stepP95"].get<double>()<1);
    REQUIRE(report["modes"]["16"]["stepP95"].get<double>()<8);
#endif
}
