#include <Arc/Assets/AnimationGraph.h>
#include <set>

namespace Arc::Assets
{
namespace
{
using GraphJson = nlohmann::json;

Core::Uuid readGraphId(const GraphJson& value)
{
    const auto id = Core::Uuid::parse(value.get<std::string>());
    if (!id || !id->isValid()) throw std::runtime_error("Invalid animation graph UUID");
    return *id;
}

const GraphJson& graphArray(const GraphJson& value, const char* field, std::size_t maximum)
{
    const auto& array = value.at(field);
    if (!array.is_array() || array.size() > maximum)
        throw std::runtime_error(std::string("Invalid animation graph array: ") + field);
    return array;
}

double graphNumber(const GraphJson& value)
{
    if (!value.is_number()) throw std::runtime_error("Expected animation graph number");
    return value.get<double>();
}

int graphInteger(const GraphJson& value)
{
    if (!value.is_number_integer()) throw std::runtime_error("Expected animation graph integer");
    const auto number = graphNumber(value);
    if (number < std::numeric_limits<int>::min() || number > std::numeric_limits<int>::max())
        throw std::runtime_error("Animation graph integer is outside its range");
    return static_cast<int>(number);
}

Animation::ParameterValue readGraphValue(const GraphJson& value)
{
    if (value.is_boolean()) return value.get<bool>();
    return graphNumber(value);
}

GraphJson graphValue(const Animation::ParameterValue& value)
{
    return std::visit([](const auto& item) { return GraphJson(item); }, value);
}

bool validGraphAsset(const AnimationGraphAsset& asset, std::string& error)
{
    if (!asset.source.isValid() || (asset.motionNode && (!asset.skeleton.isValid()
        || *asset.motionNode >= Animation::MaxSkeletonNodes))) {
        error = "Invalid animation graph source or motion node";
        return false;
    }
    if (!Animation::AnimationGraphPlayer::validateDefinition(asset.graph, asset.skeleton.isValid(), error))
        return false;
    for (const auto& [id, position] : asset.nodePositions) {
        if (!std::isfinite(position.x) || !std::isfinite(position.y)
            || std::abs(position.x) > 1000000 || std::abs(position.y) > 1000000
            || std::ranges::find(asset.graph.states, id, &Animation::GraphState::id) == asset.graph.states.end()) {
            error = "Invalid animation graph canvas position";
            return false;
        }
    }
    return true;
}
}

std::string serializeAnimationGraph(const AnimationGraphAsset& asset)
{
    std::string error;
    if (!validGraphAsset(asset, error)) throw std::invalid_argument(error);
    GraphJson doc{{"format", "ARC_ANIMATION_GRAPH"}, {"version", 1}, {"source", asset.source.toString()},
        {"defaultState", asset.graph.defaultState.toString()}, {"parameters", GraphJson::array()},
        {"states", GraphJson::array()}, {"transitions", GraphJson::array()}};
    if (asset.skeleton.isValid()) doc["skeleton"] = asset.skeleton.toString();
    if (asset.motionNode) doc["motionNode"] = *asset.motionNode;
    for (const auto& parameter : asset.graph.parameters)
        doc["parameters"].push_back({{"name", parameter.name}, {"type", static_cast<int>(parameter.type)},
            {"initial", graphValue(parameter.initial)}});
    for (const auto& state : asset.graph.states) {
        GraphJson row{{"id", state.id.toString()}, {"name", state.name}, {"speed", state.speed}};
        if (state.loop) row["loop"] = *state.loop;
        if (const auto found = asset.nodePositions.find(state.id); found != asset.nodePositions.end())
            row["position"] = {found->second.x, found->second.y};
        if (const auto* clip = std::get_if<std::string>(&state.clip)) row["clip"] = *clip;
        else {
            const auto& spec = std::get<Animation::SkeletalState>(state.clip);
            row["clip"] = spec.clip.toString();
            row["markers"] = GraphJson::array();
            for (const auto& marker : spec.markers)
                row["markers"].push_back({{"time", marker.time}, {"name", marker.name}, {"payload", marker.payload}});
            if (spec.speedBlend) {
                const auto& blend = *spec.speedBlend;
                row["blend"] = {{"clip", blend.fastClip.toString()}, {"parameter", blend.parameter},
                    {"slow", blend.slowSpeed}, {"fast", blend.fastSpeed}};
            }
        }
        doc["states"].push_back(std::move(row));
    }
    for (const auto& edge : asset.graph.transitions) {
        GraphJson row{{"from", edge.from.toString()}, {"to", edge.to.toString()}, {"priority", edge.priority},
            {"fade", edge.fadeSeconds}, {"conditions", GraphJson::array()}};
        if (edge.exitTime) row["exit"] = *edge.exitTime;
        for (const auto& condition : edge.conditions)
            row["conditions"].push_back({{"parameter", condition.parameter},
                {"comparison", static_cast<int>(condition.comparison)}, {"value", graphValue(condition.value)}});
        doc["transitions"].push_back(std::move(row));
    }
    auto text = doc.dump();
    if (text.size() > 4 * 1024 * 1024) throw std::length_error("Animation graph exceeds 4 MiB");
    return text;
}

std::optional<AnimationGraphAsset> parseAnimationGraph(std::string_view text, std::string& error)
{
    try {
        if (text.size() > 4 * 1024 * 1024) throw std::length_error("Animation graph exceeds 4 MiB");
        const auto doc = GraphJson::parse(text, [](int depth, auto, auto&) {
            if (depth > 16) throw std::runtime_error("Animation graph nesting limit exceeded");
            return true;
        });
        if (doc.at("format") != "ARC_ANIMATION_GRAPH" || doc.at("version") != 1)
            throw std::runtime_error("Unsupported animation graph format/version");
        AnimationGraphAsset result;
        result.source = readGraphId(doc.at("source"));
        result.graph.defaultState = readGraphId(doc.at("defaultState"));
        if (doc.contains("skeleton")) result.skeleton = readGraphId(doc.at("skeleton"));
        if (doc.contains("motionNode")) result.motionNode = static_cast<std::uint32_t>(graphInteger(doc.at("motionNode")));
        for (const auto& row : graphArray(doc, "parameters", 128))
            result.graph.parameters.push_back({row.at("name").get<std::string>(),
                static_cast<Animation::ParameterType>(graphInteger(row.at("type"))), readGraphValue(row.at("initial"))});
        for (const auto& row : graphArray(doc, "states", 256)) {
            Animation::GraphState state;
            state.id = readGraphId(row.at("id"));
            state.name = row.at("name").get<std::string>();
            state.speed = graphNumber(row.at("speed"));
            if (row.contains("loop")) state.loop = row.at("loop").get<bool>();
            if (row.contains("position")) {
                const auto& pos = graphArray(row, "position", 2);
                result.nodePositions.emplace(state.id, glm::vec2(graphNumber(pos.at(0)), graphNumber(pos.at(1))));
            }
            if (result.skeleton.isValid()) {
                Animation::SkeletalState spec;
                spec.clip = readGraphId(row.at("clip"));
                for (const auto& marker : graphArray(row, "markers", 256))
                    spec.markers.push_back({graphNumber(marker.at("time")), marker.at("name").get<std::string>(),
                        marker.at("payload").get<std::string>()});
                if (row.contains("blend")) {
                    const auto& blend = row.at("blend");
                    spec.speedBlend = Animation::SpeedBlend{readGraphId(blend.at("clip")),
                        blend.at("parameter").get<std::string>(), graphNumber(blend.at("slow")), graphNumber(blend.at("fast"))};
                }
                state.clip = std::move(spec);
            } else state.clip = row.at("clip").get<std::string>();
            result.graph.states.push_back(std::move(state));
        }
        for (const auto& row : graphArray(doc, "transitions", 2048)) {
            Animation::GraphTransition edge;
            edge.from = readGraphId(row.at("from"));
            edge.to = readGraphId(row.at("to"));
            edge.priority = graphInteger(row.at("priority"));
            edge.fadeSeconds = graphNumber(row.at("fade"));
            if (row.contains("exit")) edge.exitTime = graphNumber(row.at("exit"));
            for (const auto& condition : graphArray(row, "conditions", 32))
                edge.conditions.push_back({condition.at("parameter").get<std::string>(),
                    static_cast<Animation::Comparison>(graphInteger(condition.at("comparison"))),
                    readGraphValue(condition.at("value"))});
            result.graph.transitions.push_back(std::move(edge));
        }
        if (!validGraphAsset(result, error)) return {};
        error.clear();
        return result;
    } catch (const std::exception& exception) { error = exception.what(); return {}; }
}

std::optional<AnimationGraphAsset> loadAnimationGraph(const std::filesystem::path& path, std::string& error)
{
    std::error_code ec;
    if (std::filesystem::file_size(path, ec) > 4 * 1024 * 1024 || ec) {
        error = "Animation graph is unavailable or exceeds 4 MiB";
        return {};
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) { error = "Cannot read animation graph"; return {}; }
    return parseAnimationGraph(std::string(std::istreambuf_iterator<char>{input}, {}), error);
}

std::optional<AnimationGraphAsset> loadAnimationGraph(const std::filesystem::path& root,
    const AssetRegistry& registry, Core::Uuid id, std::string& error)
{
    const auto* record = registry.find(id);
    if (!record || record->type != AssetType::AnimationGraph || record->status == AssetImportStatus::Missing) {
        error = "Animation graph is unavailable in this project";
        return {};
    }
    std::error_code ec;
    const auto base = std::filesystem::weakly_canonical(root, ec);
    if (ec) { error = "Cannot resolve project assets directory"; return {}; }
    const auto path = std::filesystem::weakly_canonical(base / record->relativePath, ec);
    const auto relative = path.lexically_relative(base);
    if (ec || relative.empty() || relative.is_absolute() || *relative.begin() == "..") {
        error = "Animation graph escapes this project";
        return {};
    }
    const auto meta = AssetMetadataSerializer::load(AssetMetadataSerializer::metaPathFor(path));
    if (!meta || meta.metadata->id != id || meta.metadata->type != AssetType::AnimationGraph) {
        error = "Animation graph asset identity changed";
        return {};
    }
    return loadAnimationGraph(path, error);
}

std::vector<Core::Uuid> animationGraphDependencies(const AnimationGraphAsset& asset)
{
    std::set<Core::Uuid> refs{asset.source};
    if (asset.skeleton.isValid()) {
        refs.insert(asset.skeleton);
        for (const auto& state : asset.graph.states) {
            const auto& spec = std::get<Animation::SkeletalState>(state.clip);
            refs.insert(spec.clip);
            if (spec.speedBlend) refs.insert(spec.speedBlend->fastClip);
        }
    }
    return {refs.begin(), refs.end()};
}

bool validateAnimatorOverrides(const AnimationGraphAsset& asset,
    const Scene::AnimatorComponent& binding, std::string& error)
{
    if (!Scene::validAnimator(binding)) { error = "Invalid Animator graph binding"; return false; }
    const auto parameterMatches = [&](const auto& settings, Animation::ParameterType type) {
        for (const auto& [name, ignored] : settings) {
            const auto parameter = std::ranges::find(asset.graph.parameters, name, &Animation::GraphParameter::name);
            if (parameter == asset.graph.parameters.end() || parameter->type != type) return false;
        }
        return true;
    };
    if (!parameterMatches(binding.boolOverrides, Animation::ParameterType::Boolean)
        || !parameterMatches(binding.numberOverrides, Animation::ParameterType::Number)) {
        error = "Graph instance has an unknown parameter or a mismatched parameter type";
        return false;
    }
    if (binding.initialGraphState.isValid()
        && std::ranges::find(asset.graph.states, binding.initialGraphState, &Animation::GraphState::id) == asset.graph.states.end()) {
        error = "Animator initial graph state is unavailable";
        return false;
    }
    error.clear();
    return true;
}

bool validateAnimatorGraphBinding(const AnimationGraphAsset& asset, const AnimationGraphInputs& inputs,
    const Scene::AnimatorComponent& binding, std::string& error)
{
    if (!validateAnimatorOverrides(asset, binding, error)) return false;
    auto graph = asset.graph;
    if (binding.initialGraphState.isValid()) graph.defaultState = binding.initialGraphState;
    Animation::AnimationGraphPlayer probe;
    return asset.skeleton.isValid() ? probe.bind(std::move(graph), inputs.model, asset.skeleton, asset.motionNode, error)
        : probe.bind(std::move(graph), inputs.flipbook, error);
}

bool validateAnimationGraphBinding(const AnimationGraphAsset& asset, const AnimationGraphInputs& inputs,
    const Scene::AnimationGraphComponent& binding, std::string& error)
{
    Scene::AnimatorComponent animator;
    Scene::applyLegacyAnimationGraph(animator, binding);
    return validateAnimatorGraphBinding(asset, inputs, animator, error);
}

bool animatorFieldApplies(AssetType type, std::string_view field)
{
    if (field == "animation" || field == "animationAsset") return true;
    if (type == AssetType::Flipbook)
        return field == "initialState" || field == "speed" || field == "paused" || field == "loopMode";
    if (type == AssetType::AnimationGraph)
        return field == "initialGraphState" || field == "boolOverrides" || field == "numberOverrides";
    return false;
}

bool validateAnimatorTarget(const Scene::Scene& scene, Scene::Entity entity, AssetType type,
    const AnimationGraphAsset* graph, std::string& error)
{
    error.clear();
    if (!scene.isAlive(entity)) { error = "Animator entity is missing"; return false; }
    if (type == AssetType::Flipbook || (type == AssetType::AnimationGraph && graph && !graph->skeleton.isValid())) {
        if (scene.hasComponent<Scene::SpriteComponent>(entity)) return true;
        error = "Sprite animation requires a Sprite";
        return false;
    }
    if (type == AssetType::AnimationGraph && graph && scene.hasComponent<Scene::SkeletonComponent>(entity)) {
        const auto& owner = scene.getComponent<Scene::SkeletonComponent>(entity);
        if (owner.modelAsset == graph->source && std::ranges::find(owner.skeletonAssets, graph->skeleton) != owner.skeletonAssets.end())
            return true;
    }
    error = "Animator requires a Flipbook or an animation graph with a compatible Sprite or Skeleton";
    return false;
}
}
