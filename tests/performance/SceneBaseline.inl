// Test-only instrumentation; no engine cache or execution path is changed.
#include <Arc/Scene/Prefab.h>
#include <Arc/Scene/SceneSerializer.h>
#include <Arc/Scripting/ScriptEngine.h>
#include <Arc/Physics/PhysicsWorld2D.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <new>
#include <sstream>
#ifdef _WIN32
#include <malloc.h>
#endif

namespace SceneBaselineAllocations
{
inline thread_local bool enabled = false;
inline thread_local bool failAllocations = false;
inline thread_local std::size_t minimumFailureBytes = 0;
inline thread_local std::size_t calls = 0, bytes = 0;
inline void record(std::size_t size)
{
    if (enabled) { ++calls; bytes += size; }
}
inline void* allocate(std::size_t size, std::size_t alignment = 0)
{
    if (failAllocations && size >= minimumFailureBytes) throw std::bad_alloc();
    for (;;)
    {
#ifdef _WIN32
        void* result = alignment ? _aligned_malloc(size ? size : 1, alignment)
                                 : std::malloc(size ? size : 1);
#else
        const auto rounded = alignment ? ((size ? size : 1) + alignment - 1) / alignment * alignment : size;
        void* result = alignment ? std::aligned_alloc(alignment, rounded) : std::malloc(size ? size : 1);
#endif
        if (result) { record(size); return result; }
        auto handler = std::get_new_handler();
        if (!handler) throw std::bad_alloc();
        handler();
    }
}
inline void freeAligned(void* value) noexcept
{
#ifdef _WIN32
    _aligned_free(value);
#else
    std::free(value);
#endif
}
struct Scope
{
    Scope() { calls = bytes = 0; enabled = true; }
    ~Scope() { enabled = false; }
};
struct FailScope
{
    explicit FailScope(std::size_t minimumBytes) { minimumFailureBytes = minimumBytes; failAllocations = true; }
    ~FailScope() { failAllocations = false; }
};
}

// Counts C++ allocations on the measuring thread, including engine static libraries.
// Lua/Box2D C malloc, GPU/driver allocations and other threads are outside this counter.
void* operator new(std::size_t size) { return SceneBaselineAllocations::allocate(size); }
void* operator new[](std::size_t size) { return SceneBaselineAllocations::allocate(size); }
void operator delete(void* value) noexcept { std::free(value); }
void operator delete[](void* value) noexcept { std::free(value); }
void operator delete(void* value, std::size_t) noexcept { std::free(value); }
void operator delete[](void* value, std::size_t) noexcept { std::free(value); }
void* operator new(std::size_t size, std::align_val_t align)
{ return SceneBaselineAllocations::allocate(size, static_cast<std::size_t>(align)); }
void* operator new[](std::size_t size, std::align_val_t align)
{ return SceneBaselineAllocations::allocate(size, static_cast<std::size_t>(align)); }
void operator delete(void* value, std::align_val_t) noexcept { SceneBaselineAllocations::freeAligned(value); }
void operator delete[](void* value, std::align_val_t) noexcept { SceneBaselineAllocations::freeAligned(value); }
void operator delete(void* value, std::size_t, std::align_val_t) noexcept { SceneBaselineAllocations::freeAligned(value); }
void operator delete[](void* value, std::size_t, std::align_val_t) noexcept { SceneBaselineAllocations::freeAligned(value); }

namespace SceneBaseline
{
using namespace Arc;
using Clock = std::chrono::steady_clock;
inline volatile double sink = 0;
inline constexpr Core::Uuid scriptId{0x5500, 1};
inline Core::Uuid id(std::size_t index) { return {0x55, index + 1}; }

struct Fixture
{
    Scene::Scene scene{"Scene performance baseline v1"};
    std::vector<Scene::Entity> ordered;
    std::size_t matrixEvaluations = 0;
    Fixture(std::size_t count, bool deep)
    {
        auto batch = scene.batchEntityChanges(count);
        // Reverse insertion ensures the UUID contract is independent of hash/insertion order.
        for (std::size_t i = count; i-- > 0;)
        {
            auto entity = scene.createEntityWithId(id(i), "Entity");
            auto& transform = scene.getComponent<Scene::TransformComponent>(entity);
            transform.translation = {static_cast<float>(i % 100), static_cast<float>(i / 100), 0};
            if (i && (!deep || i % 256)) transform.parent = deep ? id(i - 1) : id(0);
            scene.addComponent<Scene::SpriteComponent>(entity).layer = static_cast<int>(i % 8);
            if (i % 100 == 0) scene.addComponent<Scene::ScriptComponent>(entity).scriptAsset = scriptId;
            matrixEvaluations += deep ? i % 256 + 1 : (i ? 2 : 1);
        }
        batch.finish();
        ordered = scene.entities();
    }
};

inline auto provider()
{
    return [](Core::Uuid asset, Scripting::ScriptSource& source, std::string&) {
        source = {asset, "baseline.lua", "return {fixed_update=function() end, update=function() end}"};
        return true;
    };
}

struct Sample { double us; std::size_t allocations, bytes; };
template<class Function> Sample measure(Function&& function)
{
    SceneBaselineAllocations::Scope scope;
    const auto begin = Clock::now();
    function();
    const auto end = Clock::now();
    return {std::chrono::duration<double, std::micro>(end - begin).count(),
        SceneBaselineAllocations::calls, SceneBaselineAllocations::bytes};
}
inline double percentile(std::vector<double> values, double fraction)
{
    std::ranges::sort(values);
    return values[static_cast<std::size_t>(std::ceil(fraction * values.size())) - 1];
}

// Deliberately isolates the Scene-facing render preparation from bgfx, windowing and GPU.
// Mirrors viewport sprite discovery/layer ordering/world matrix & size composition.
inline std::size_t prepareRender(const Scene::Scene& scene)
{
    auto matrices = scene.synchronizeWorldTransforms(Scene::Scene::WorldTransformUpdate::ReuseUnchanged);
    std::vector<Scene::Entity> sprites;
    for (auto entity : scene.borrowEntities())
        if (scene.hasComponent<Scene::SpriteComponent>(entity)) sprites.push_back(entity);
    std::ranges::sort(sprites, [&scene](auto a, auto b) {
        auto al = scene.getComponent<Scene::SpriteComponent>(a).layer;
        auto bl = scene.getComponent<Scene::SpriteComponent>(b).layer;
        return al == bl ? a.id < b.id : al < bl;
    });
    double checksum = 0;
    for (auto entity : sprites)
    {
        const auto matrix = matrices.matrix(entity);
        const auto size = scene.getComponent<Scene::SpriteComponent>(entity).size;
        checksum += matrix[3].x + matrix[0].x * size.x + matrix[1].y * size.y;
    }
    sink = checksum;
    return matrices.computedMatrixCount();
}

inline std::filesystem::path outputDirectory()
{
    const char* value = std::getenv("ARC_SCENE_BASELINE_DIR");
    if (!value) throw std::runtime_error("Set ARC_SCENE_BASELINE_DIR to a new result directory");
    std::filesystem::path path(value);
    if (!path.is_absolute())
        throw std::runtime_error("Baseline output must be an absolute path");
    if (std::filesystem::exists(path)) throw std::runtime_error("Baseline refuses to overwrite results");
    std::filesystem::create_directories(path);
    return path;
}

inline void check(bool valid, const char* message)
{ if (!valid) throw std::runtime_error(message); }

inline std::string behavior()
{
    Scene::Scene scene("Scene behavior baseline v1");
    for (std::size_t i : {3U, 1U, 2U, 0U})
    {
        auto entity = scene.createEntityWithId(id(i), "Entity" + std::to_string(i));
        auto& transform = scene.getComponent<Scene::TransformComponent>(entity);
        transform.translation = {static_cast<float>(i), 1, 0};
        if (i) transform.parent = id(0);
        auto& script = scene.addComponent<Scene::ScriptComponent>(entity);
        script.scriptAsset = scriptId;
        script.instanceId = Scene::legacyScriptInstanceId(entity.id);
        script.parameters["target"] = id(0);
    }
    const auto text = Scene::SceneSerializer::serialize(scene);
    auto loaded = Scene::SceneSerializer::deserialize(text);
    check(static_cast<bool>(loaded), "Behavior scene failed to load");
    check(Scene::SceneSerializer::serialize(*loaded.scene) == text, "Serialized bytes changed after round trip");
    std::ostringstream output;
    output << "UUID order\n";
    for (auto entity : scene.entities()) output << entity.id.toString() << '\n';
    Scripting::ScriptEngine engine(scene, [](Core::Uuid asset, Scripting::ScriptSource& source, std::string&) {
        source = {asset, "behavior.lua", R"(return {
            on_create=function() print('create') end, on_enable=function() print('enable') end,
            fixed_update=function() print('fixed') end, update=function() print('update') end,
            on_disable=function() print('disable') end, on_destroy=function() print('destroy') end})"};
        return true;
    });
    check(engine.start(), "Behavior scripts failed to start");
    engine.fixedUpdate(1.0 / 60); engine.update(1.0 / 60); engine.stop();
    output << "Callback order\n";
    for (const auto& diagnostic : engine.diagnostics())
    {
        check(diagnostic.kind == Scripting::ScriptDiagnosticKind::Output, "Unexpected script diagnostic");
        output << diagnostic.entity.toString() << ' ' << diagnostic.message << '\n';
    }
    output << "Canonical scene\n" << text;
    return output.str();
}
}

TEST_CASE("Scene normalized bytes and callback order match the stage 5.5 baseline", "[scene][baseline]")
{
    std::ifstream file(std::filesystem::path(ARC_TEST_SOURCE_DIR) / "tests/performance/scene-behavior-v1.txt", std::ios::binary);
    REQUIRE(file.good());
    std::string expected((std::istreambuf_iterator<char>(file)), {});
    std::erase(expected, '\r'); // Reference text uses normalized LF across Git checkout policies.
    // Preserve the original v3 golden. Compare its explicit v4 migration, with callback/UUID bytes unchanged.
    const auto sceneStart = expected.find("ARC_SCENE ");
    REQUIRE(sceneStart != std::string::npos);
    auto legacy = Arc::Scene::SceneSerializer::deserialize(expected.substr(sceneStart));
    REQUIRE(legacy);
    expected = expected.substr(0, sceneStart) + Arc::Scene::SceneSerializer::serialize(*legacy.scene);
    REQUIRE(SceneBaseline::behavior() == expected);
}

TEST_CASE("Measure Scene stage 5.5 Release baseline", "[.scene-performance]")
{
    using namespace SceneBaseline;
    if (!std::getenv("ARC_SCENE_BASELINE_DIR")) SKIP("Run explicitly with Run-SceneBaseline.ps1");
#ifndef NDEBUG
    FAIL("Performance baseline requires Release");
#else
    const auto directory = outputDirectory();
    std::ofstream raw(directory / "frames.csv");
    raw << "entities,hierarchy,motion_percent,round,frame,stage,us,cpp_allocations,cpp_bytes\n";
    std::ofstream summary(directory / "summary.csv");
    summary << "entities,hierarchy,motion_percent,stage,p50_us,p95_us\n";
    std::ofstream counters(directory / "source-model-counters.csv");
    counters << "entities,hierarchy,stage,entities_calls,uuid_sorts,sprite_sorts,world_queries,local_matrix_evaluations_upper_bound,borrow_acquisitions,world_snapshot_syncs,world_matrix_lookup_calls\n";
    std::ofstream matrixStats(directory / "matrix-statistics.csv");
    matrixStats << "entities,hierarchy,motion_percent,round,frame,computed,entities_scanned,world_syncs\n";
    std::ofstream structure(directory / "structure.csv");
    structure << "entities,round,operation,us,cpp_allocations,cpp_bytes\n";
    std::ofstream borrowed(directory / "borrowed-traversal.csv");
    borrowed << "entities,round,frame,us,cpp_allocations,cpp_bytes\n";
    std::ofstream(directory / "behavior.txt", std::ios::binary) << behavior();
    for (std::size_t count : {1000U, 10000U})
    {
        for (int round = 0; round < 3; ++round)
        {
            Fixture fixture(count, false);
            for (int frame = -5; frame < 20; ++frame)
            {
                const auto sample = measure([&] {
                    std::uint64_t sum = 0;
                    for (auto entity : fixture.scene.borrowEntities()) sum += entity.id.low();
                    sink = static_cast<double>(sum);
                });
                REQUIRE(sample.allocations == 0);
                REQUIRE(sample.bytes == 0);
                if (frame >= 0) borrowed << count << ',' << round << ',' << frame << ',' << sample.us
                    << ',' << sample.allocations << ',' << sample.bytes << '\n';
            }
        }
        for (bool deep : {false, true})
        {
            const char* hierarchy = deep ? "chains256" : "wide";
            counters << count << ',' << hierarchy << ",scene,1,0,0,0,0,0,0,0\n";
            counters << count << ',' << hierarchy << ",script,2,0,0,0,0,0,0,0\n";
            counters << count << ',' << hierarchy << ",physics,0,0,0,0,0,1,0,0\n";
            for (int motion : {0, 1, 100})
            {
                std::cout << "baseline " << count << ' ' << hierarchy << ' ' << motion << "%" << std::endl;
                std::vector<double> distributions[5];
                for (auto& values : distributions) values.reserve(60);
                for (int round = 0; round < 3; ++round)
                {
                    Fixture fixture(count, deep);
                    if (motion == 0 && round == 0)
                        counters << count << ',' << hierarchy << ",render_prepare,0,0,1,0," << count << ",1,1," << count << '\n';
                    Scripting::ScriptEngine engine(fixture.scene, provider());
                    REQUIRE(engine.start());
                    // Separate root-only scene: the current physics contract rejects parented bodies.
                    Scene::Scene physical("Root-only physics baseline");
                    for (std::size_t i = 0; i < count; ++i)
                    {
                        auto entity = physical.createEntityWithId(id(i));
                        physical.getComponent<Scene::TransformComponent>(entity).translation =
                            {static_cast<float>(i % 100) * 4, static_cast<float>(i / 100) * 4, 0};
                        physical.addComponent<Scene::BoxCollider2DComponent>(entity);
                        auto& body = physical.addComponent<Scene::RigidBody2DComponent>(entity);
                        body.bodyType = 1;
                        if (i < count * motion / 100) body.linearVelocity = {0.25F, 0};
                    }
                    Physics::PhysicsWorld2D physics(physical);
                    std::string error;
                    REQUIRE(physics.start(error));
                    for (int frame = -5; frame < 20; ++frame)
                    {
                        Sample samples[4];
                        samples[0] = measure([&] {
                            auto snapshot = fixture.scene.entities();
                            for (std::size_t i = 0; i < count * motion / 100; ++i)
                                fixture.scene.getComponent<Scene::TransformComponent>(snapshot[i]).translation.x += 0.001F;
                            sink = static_cast<double>(snapshot.back().id.low());
                        });
                        samples[1] = measure([&] { engine.fixedUpdate(1.0 / 60); engine.update(1.0 / 60); });
                        bool success = false;
                        samples[2] = measure([&] { success = physics.step(1.0 / 60, error); });
                        REQUIRE(success);
                        std::size_t computed = 0;
                        samples[3] = measure([&] { computed = prepareRender(fixture.scene); });
                        if (frame < 0) continue;
                        matrixStats << count << ',' << hierarchy << ',' << motion << ',' << round << ',' << frame
                            << ',' << computed << ',' << count << ",1\n";
                        const char* names[] = {"scene", "script", "physics", "render_prepare"};
                        double total = 0;
                        for (int stage = 0; stage < 4; ++stage)
                        {
                            const auto sample = samples[stage];
                            total += sample.us;
                            distributions[stage].push_back(sample.us);
                            raw << count << ',' << hierarchy << ',' << motion << ',' << round << ',' << frame << ','
                                << names[stage] << ',' << sample.us << ',' << sample.allocations << ',' << sample.bytes << '\n';
                        }
                        distributions[4].push_back(total);
                    }
                    REQUIRE(engine.diagnostics().empty());
                }
                const char* names[] = {"scene", "script", "physics", "render_prepare", "synthetic_frame_sum"};
                for (int stage = 0; stage < 5; ++stage)
                    summary << count << ',' << hierarchy << ',' << motion << ',' << names[stage] << ','
                            << percentile(distributions[stage], 0.50) << ',' << percentile(distributions[stage], 0.95) << '\n';
            }
        }
        for (int round = 0; round < 8; ++round)
        {
            Fixture fixture(count, false);
            Scene::Scene source("Prefab baseline");
            auto root = source.createEntityWithId(id(0));
            for (std::size_t i = 1; i < 100; ++i)
            {
                auto child = source.createEntityWithId(id(i));
                REQUIRE(source.setParent(child, root));
            }
            std::string error;
            auto prefab = Scene::Prefab::capture(source, root, error);
            REQUIRE(prefab);
            Scene::Entity added;
            const auto create = measure([&] { added = fixture.scene.createEntityWithId({0x56, 1}); });
            bool removed = false;
            const auto erase = measure([&] { removed = fixture.scene.destroyEntity(added); });
            REQUIRE(removed);
            Scene::Entity front;
            const auto createFront = measure([&] { front = fixture.scene.createEntityWithId({0x55, 0}); });
            const auto eraseFront = measure([&] { removed = fixture.scene.destroyEntity(front); });
            REQUIRE(removed);
            const auto batch = measure([&] {
                for (int i = 0; i < 10; ++i)
                    check(prefab->instantiate(fixture.scene, {0, 0}, error).has_value(), "Prefab instantiate failed");
            });
            REQUIRE(fixture.scene.entityCount() == count + 1000);
            const auto prefabFirstBorrow = measure([&] {
                std::uint64_t sum = 0;
                for (auto entity : fixture.scene.borrowEntities()) sum += entity.id.low();
                sink = static_cast<double>(sum);
            });
            // Measure the populated N-entity fixture separately from the small Prefab source.
            const auto sceneText = Scene::SceneSerializer::serialize(fixture.scene);
            std::optional<Scene::Scene> copy;
            const auto copySample = measure([&] { copy = fixture.scene; });
            const auto copyFirstBorrow = measure([&] {
                auto view = copy->borrowEntities();
                sink = static_cast<double>(view.size());
            });
            const auto copyWarmBorrow = measure([&] {
                auto view = copy->borrowEntities();
                sink = static_cast<double>(view.size());
            });
            Scene::SceneLoadResult loaded;
            const auto loadSample = measure([&] { loaded = Scene::SceneSerializer::deserialize(sceneText); });
            REQUIRE(loaded);
            if (round < 3) continue;
            const Sample samples[] = {create, erase, batch, copySample, loadSample, createFront, eraseFront,
                prefabFirstBorrow, copyFirstBorrow, copyWarmBorrow};
            const char* names[] = {"create_one", "destroy_one_leaf", "prefab_10x100", "copy_after_prefab", "load_after_prefab", "create_front", "destroy_front",
                "prefab_first_borrow", "copy_first_borrow", "copy_warm_borrow"};
            for (int i = 0; i < 10; ++i)
                structure << count << ',' << round - 3 << ',' << names[i] << ',' << samples[i].us << ','
                          << samples[i].allocations << ',' << samples[i].bytes << '\n';
        }
    }
    REQUIRE(raw.good()); REQUIRE(summary.good()); REQUIRE(counters.good()); REQUIRE(structure.good());
    REQUIRE(borrowed.good());
    REQUIRE(matrixStats.good());
    std::cout << "Results: " << directory.string() << std::endl;
#endif
}

TEST_CASE("Measure Scene copy and first index rebuild", "[.scene-copy-performance]")
{
    using namespace SceneBaseline;
    if (!std::getenv("ARC_SCENE_BASELINE_DIR")) SKIP("Run explicitly with Run-SceneBaseline.ps1");
#ifndef NDEBUG
    FAIL("Performance baseline requires Release");
#else
    const auto directory = outputDirectory();
    std::ofstream raw(directory / "copy-lifecycle.csv");
    raw << "entities,round,frame,stage,us,cpp_allocations,cpp_bytes\n";
    for (std::size_t count : {1000U, 10000U})
    {
        Fixture source(count, false);
        for (int round = 0; round < 3; ++round)
        {
            for (int frame = -5; frame < 20; ++frame)
            {
                std::optional<Scene::Scene> copy;
                const auto clone = measure([&] { copy.emplace(source.scene); });
                const auto first = measure([&] {
                    std::uint64_t sum = 0;
                    for (auto entity : copy->borrowEntities()) sum += entity.id.low();
                    sink = static_cast<double>(sum);
                });
                const auto warm = measure([&] {
                    std::uint64_t sum = 0;
                    for (auto entity : copy->borrowEntities()) sum += entity.id.low();
                    sink = static_cast<double>(sum);
                });
                REQUIRE(first.allocations == 1);
                REQUIRE(warm.allocations == 0);
                const Sample samples[] = {clone, first, warm};
                const char* names[] = {"copy_primary_data", "first_borrow_rebuild", "warm_borrow"};
                if (frame < 0) continue;
                for (int stage = 0; stage < 3; ++stage)
                    raw << count << ',' << round << ',' << frame << ',' << names[stage] << ','
                        << samples[stage].us << ',' << samples[stage].allocations << ',' << samples[stage].bytes << '\n';
            }
        }
    }
    REQUIRE(raw.good());
    std::cout << "Results: " << directory.string() << std::endl;
#endif
}
