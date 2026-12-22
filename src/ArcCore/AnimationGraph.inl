#include <Arc/Animation/AnimationGraph.h>
#include <Arc/Assets/Model.h>

#include <map>
#include <set>

namespace Arc::Animation
{
namespace
{
constexpr std::size_t MaxGraphStates = 256;
constexpr std::size_t MaxGraphEvents = 256;

bool inRange(double value, double minimum, double maximum)
{
    return std::isfinite(value) && value >= minimum && value <= maximum;
}

bool validValue(ParameterType type, const ParameterValue& value)
{
    switch (type) {
    case ParameterType::Number:
        return std::holds_alternative<double>(value) && std::isfinite(std::get<double>(value));
    case ParameterType::Boolean:
    case ParameterType::Trigger:
        return std::holds_alternative<bool>(value);
    }
    return false;
}

bool compareValue(const ParameterValue& left, const GraphCondition& condition)
{
    switch (condition.comparison) {
    case Comparison::Equal: return left == condition.value;
    case Comparison::NotEqual: return left != condition.value;
    case Comparison::Less: return left < condition.value;
    case Comparison::LessEqual: return left <= condition.value;
    case Comparison::Greater: return left > condition.value;
    case Comparison::GreaterEqual: return left >= condition.value;
    }
    return false;
}

bool validClip(const AnimationClip& clip, const Skeleton& skeleton)
{
    if (!inRange(clip.duration, 0, 86400) || clip.channels.empty() || clip.channels.size() > 4096
        || std::ranges::find(clip.skeletons, skeleton.id) == clip.skeletons.end())
        return false;
    std::set<std::pair<std::uint32_t, ChannelPath>> targets;
    std::size_t keys = 0;
    for (const auto& channel : clip.channels) {
        const bool cubic = channel.interpolation == Interpolation::CubicSpline;
        if (channel.interpolation != Interpolation::Step && channel.interpolation != Interpolation::Linear && !cubic)
            return false;
        if (channel.node >= skeleton.nodes.size() || channel.path < ChannelPath::Translation
            || channel.path > ChannelPath::Scale || !targets.emplace(channel.node, channel.path).second
            || channel.times.empty() || channel.times.size() > 1000000 - keys
            || channel.values.size() != channel.times.size() * (cubic ? 3 : 1))
            return false;
        keys += channel.times.size();
        float previous = -1;
        for (const float time : channel.times) {
            if (!inRange(time, 0, clip.duration) || time <= previous) return false;
            previous = time;
        }
        for (std::size_t i = 0; i < channel.values.size(); ++i) {
            const auto& value = channel.values[i];
            for (int axis = 0; axis < 4; ++axis)
                if (!std::isfinite(value[axis])) return false;
            if (channel.path == ChannelPath::Rotation && (!cubic || i % 3 == 1)
                && std::abs(glm::dot(value, value) - 1) > 1e-4F)
                return false;
        }
    }
    return true;
}

glm::quat clipQuaternion(glm::vec4 value)
{
    return {value.w, value.x, value.y, value.z};
}

glm::vec4 sampleChannel(const AnimationChannel& channel, double time)
{
    const bool cubic = channel.interpolation == Interpolation::CubicSpline;
    const auto value = [&](std::size_t i) { return channel.values[cubic ? i * 3 + 1 : i]; };
    const auto next = std::upper_bound(channel.times.begin(), channel.times.end(), time);
    if (next == channel.times.begin()) return value(0);
    const auto right = static_cast<std::size_t>(next - channel.times.begin());
    const auto left = right - 1;
    if (next == channel.times.end() || channel.interpolation == Interpolation::Step)
        return value(left);
    const double interval = double(channel.times[right]) - channel.times[left];
    const double t = (time - channel.times[left]) / interval;
    const auto a = value(left), b = value(right);
    if (cubic) {
        // glTF Hermite tangents are derivatives. Scale by the key interval.
        const double t2 = t * t, t3 = t2 * t;
        return glm::vec4((2 * t3 - 3 * t2 + 1) * glm::dvec4(a)
            + ((t3 - 2 * t2 + t) * interval) * glm::dvec4(channel.values[left * 3 + 2])
            + (-2 * t3 + 3 * t2) * glm::dvec4(b)
            + ((t3 - t2) * interval) * glm::dvec4(channel.values[right * 3]));
    }
    if (channel.path == ChannelPath::Rotation) {
        const auto q = glm::slerp(clipQuaternion(a), clipQuaternion(b), static_cast<float>(t));
        return {q.x, q.y, q.z, q.w};
    }
    return glm::vec4(glm::mix(glm::dvec4(a), glm::dvec4(b), t));
}

SkeletonPose sampleClip(const SkeletonPose& reference, const AnimationClip& clip, double time)
{
    auto result = reference;
    for (const auto& channel : clip.channels) {
        auto& transform = result.local[channel.node];
        const auto value = sampleChannel(channel, time);
        switch (channel.path) {
        case ChannelPath::Translation: transform.translation = glm::vec3(value); break;
        case ChannelPath::Scale: transform.scale = glm::vec3(value); break;
        case ChannelPath::Rotation: {
            const auto rotation = clipQuaternion(value);
            const auto length = glm::length(glm::dquat(rotation));
            if (std::isfinite(length) && length > 1e-8)
                transform.rotation = glm::quat(glm::dquat(rotation) / length);
            else
                transform.rotation = {0, 0, 0, 0}; // Rejected before publication.
            break;
        }
        }
    }
    return result;
}

void blendPoses(SkeletonPose& result, const SkeletonPose& target, float weight)
{
    for (std::size_t i = 0; i < result.local.size(); ++i) {
        auto& a = result.local[i];
        const auto& b = target.local[i];
        a.translation = glm::vec3(glm::mix(glm::dvec3(a.translation), glm::dvec3(b.translation), double(weight)));
        a.scale = glm::vec3(glm::mix(glm::dvec3(a.scale), glm::dvec3(b.scale), double(weight)));
        a.rotation = glm::normalize(glm::slerp(a.rotation, b.rotation, weight));
    }
}

glm::mat4 parentModelTransform(const Skeleton& skeleton, const SkeletonPose& pose, std::uint32_t node)
{
    glm::mat4 result(1);
    for (int parent = skeleton.nodes[node].parent; parent >= 0; parent = skeleton.nodes[parent].parent)
        result = matrix(pose.local[parent]) * result;
    return result;
}

bool removeRootMotion(const Skeleton& skeleton, const SkeletonPose& reference,
    std::optional<std::uint32_t> motionNode, SkeletonPose& pose)
{
    if (!motionNode) {
        for (std::size_t i = 0; i < skeleton.nodes.size(); ++i) {
            if (skeleton.nodes[i].parent >= 0) continue;
            pose.local[i].translation.x = reference.local[i].translation.x;
            pose.local[i].translation.z = reference.local[i].translation.z;
        }
        return true;
    }
    const auto node = *motionNode;
    const auto parent = parentModelTransform(skeleton, pose, node);
    if (!invertibleAffine(parent)) return false;
    const auto restParent = parentModelTransform(skeleton, reference, node);
    const auto restPosition = restParent * glm::vec4(reference.local[node].translation, 1);
    auto position = parent * glm::vec4(pose.local[node].translation, 1);
    position.x = restPosition.x;
    position.z = restPosition.z;
    pose.local[node].translation = glm::vec3(glm::inverse(parent) * position);
    return true;
}

void addCount(std::uint64_t& count, double amount)
{
    const auto max = std::numeric_limits<std::uint64_t>::max();
    count = amount >= double(max - count) ? max : count + static_cast<std::uint64_t>(amount);
}
}

struct AnimationGraphPlayer::Impl
{
    struct State
    {
        const AnimationClip* clip = nullptr;
        const AnimationClip* fastClip = nullptr;
        std::size_t flipbookIndex = 0;
        double duration = 0;
        bool loop = true;
    };
    struct Transition
    {
        std::size_t to;
        std::size_t definition;
    };
    struct Clock
    {
        std::size_t state = 0;
        double time = 0, elapsed = 0;
        std::uint64_t cycle = 0;
        bool entry = true, finished = false;
    };

    AnimationGraph graph;
    std::shared_ptr<const Flipbook> flipbook;
    std::shared_ptr<const Assets::ModelAsset> model;
    const Skeleton* skeleton = nullptr;
    std::shared_ptr<const SkeletonPose> reference;
    std::optional<std::uint32_t> motionNode;
    std::map<std::string, std::size_t, std::less<>> parametersByName;
    std::map<Core::Uuid, std::size_t> statesById;
    std::vector<ParameterValue> parameters;
    std::vector<State> states;
    std::vector<std::vector<Transition>> outgoing;
    FlipbookPlayer flip;
    Clock current;
    std::optional<Clock> source;
    std::optional<std::size_t> transitionIndex;
    std::vector<Event> events;
    double fadeElapsed = 0, fadeDuration = 0, speed = 1;
    std::uint64_t dropped = 0;
    bool paused = false;

    bool compile(std::string& error, std::optional<bool> definitionMode = {})
    {
        const auto fail = [&](const char* message) { error = message; return false; };
        const bool skeletal = definitionMode.value_or(bool(skeleton));
        if (graph.states.empty() || graph.states.size() > MaxGraphStates
            || graph.parameters.size() > 128 || graph.transitions.size() > 2048)
            return fail("Animation graph size is out of range");
        for (const auto& parameter : graph.parameters) {
            if (parameter.name.empty() || parameter.name.size() > 64
                || !validValue(parameter.type, parameter.initial)
                || !parametersByName.try_emplace(parameter.name, parameters.size()).second)
                return fail("Invalid animation parameter");
            parameters.push_back(parameter.type == ParameterType::Trigger ? ParameterValue(false) : parameter.initial);
        }
        if (flipbook && !valid(*flipbook, error)) return false;
        if (skeleton) {
            if (!valid(*skeleton, error)) return false;
            if (motionNode && *motionNode >= skeleton->nodes.size()) return fail("Invalid motion node");
            reference = std::make_shared<const SkeletonPose>(referencePose(*skeleton));
        }
        std::set<std::string> names;
        std::set<Core::Uuid> checkedClips;
        auto resolveClip = [&](Core::Uuid id) -> const AnimationClip* {
            if (!id.isValid() || !model) return nullptr;
            const auto found = std::ranges::find(model->animations, id, &AnimationClip::id);
            if (found == model->animations.end()) return nullptr;
            if (!checkedClips.contains(id) && !validClip(*found, *skeleton)) return nullptr;
            checkedClips.insert(id);
            return &*found;
        };
        for (const auto& state : graph.states) {
            if (!state.id.isValid() || !statesById.try_emplace(state.id, states.size()).second
                || state.name.empty() || state.name.size() > 64 || !names.emplace(state.name).second
                || !inRange(state.speed, 0, 100))
                return fail("Invalid animation state");
            State next;
            if (!skeletal) {
                const auto name = std::get_if<std::string>(&state.clip);
                if (!name || name->empty() || name->size() > 64) return fail("A sprite graph requires Flipbook states");
                if (!definitionMode) {
                const auto found = std::ranges::find(flipbook->clips, *name, &Clip::name);
                if (found == flipbook->clips.end()) return fail("Flipbook clip was not found");
                next.flipbookIndex = static_cast<std::size_t>(found - flipbook->clips.begin());
                next.duration = duration(*found);
                next.loop = state.loop.value_or(found->loop);
                }
            } else {
                const auto spec = std::get_if<SkeletalState>(&state.clip);
                if (!spec || !spec->clip.isValid() || (!definitionMode && !(next.clip = resolveClip(spec->clip))))
                    return fail("Skeletal clip is missing, malformed or incompatible");
                next.duration = definitionMode ? 86401 : next.clip->duration;
                next.loop = state.loop.value_or(true);
                if (spec->markers.size() > MaxGraphEvents) return fail("Skeletal marker limit exceeded");
                double previous = -1;
                for (const auto& marker : spec->markers) {
                    if (!inRange(marker.time, 0, next.duration) || marker.time == next.duration
                        || marker.time < previous || marker.name.empty() || marker.name.size() > 64
                        || marker.payload.size() > 256)
                        return fail("Invalid or unordered skeletal animation marker");
                    previous = marker.time;
                }
                if (spec->speedBlend) {
                    const auto& blend = *spec->speedBlend;
                    const auto parameter = parametersByName.find(blend.parameter);
                    if (parameter == parametersByName.end()
                        || graph.parameters[parameter->second].type != ParameterType::Number
                        || !std::isfinite(blend.slowSpeed) || !std::isfinite(blend.fastSpeed)
                        || !std::isfinite(blend.fastSpeed - blend.slowSpeed) || blend.slowSpeed >= blend.fastSpeed
                        || !blend.fastClip.isValid()
                        || (!definitionMode && !(next.fastClip = resolveClip(blend.fastClip))))
                        return fail("Invalid skeletal speed blend");
                }
            }
            states.push_back(next);
        }
        const auto initial = statesById.find(graph.defaultState);
        if (initial == statesById.end()) return fail("Default animation state is missing");

        outgoing.resize(states.size());
        for (std::size_t i = 0; i < graph.transitions.size(); ++i) {
            const auto& transition = graph.transitions[i];
            const auto from = statesById.find(transition.from), to = statesById.find(transition.to);
            if (from == statesById.end() || to == statesById.end() || from == to
                || transition.conditions.size() > 32 || !inRange(transition.fadeSeconds, 0, skeletal ? 60 : 0)
                || (transition.exitTime && !inRange(*transition.exitTime, 0, 1)))
                return fail("Invalid animation transition");
            for (const auto& condition : transition.conditions) {
                const auto parameter = parametersByName.find(condition.parameter);
                if (parameter == parametersByName.end()) return fail("Unknown transition parameter");
                const auto type = graph.parameters[parameter->second].type;
                if (!validValue(type, condition.value)
                    || condition.comparison < Comparison::Equal || condition.comparison > Comparison::GreaterEqual
                    || (type == ParameterType::Boolean && condition.comparison > Comparison::NotEqual)
                    || (type == ParameterType::Trigger
                        && (condition.comparison != Comparison::Equal || !std::get<bool>(condition.value))))
                    return fail("Invalid animation transition condition");
            }
            outgoing[from->second].push_back({to->second, i});
        }
        for (auto& transitions : outgoing)
            std::ranges::stable_sort(transitions, [&](const Transition& a, const Transition& b) {
                return graph.transitions[a.definition].priority > graph.transitions[b.definition].priority;
            });

        if (definitionMode) { error.clear(); return true; }
        if (flipbook && !flip.bind(flipbook, states[initial->second].flipbookIndex))
            return fail("Could not bind Flipbook player");
        enter(initial->second, 0);
        error.clear();
        return true;
    }

    void enter(std::size_t state, double fade)
    {
        transitionIndex.reset();
        source = fade > 0 ? std::optional{current} : std::nullopt;
        fadeElapsed = 0;
        fadeDuration = fade;
        current = {state};
        if (!flipbook) return;
        static_cast<void>(flip.play(std::get<std::string>(graph.states[state].clip), true));
        static_cast<void>(flip.setLoopMode(states[state].loop ? 1 : 2));
    }

    bool setParameter(std::string_view name, ParameterType type, ParameterValue value)
    {
        const auto found = parametersByName.find(name);
        if (found == parametersByName.end() || graph.parameters[found->second].type != type
            || !validValue(type, value))
            return false;
        parameters[found->second] = value;
        return true;
    }

    void evaluateTransition()
    {
        if (source) return;
        for (const auto edge : outgoing[current.state]) {
            const auto& transition = graph.transitions[edge.definition];
            if (transition.exitTime && current.elapsed < *transition.exitTime * states[current.state].duration)
                continue;
            const auto satisfied = [&](const GraphCondition& condition) {
                return compareValue(parameters[parametersByName.at(condition.parameter)], condition);
            };
            if (!std::ranges::all_of(transition.conditions, satisfied)) continue;
            for (const auto& condition : transition.conditions) {
                const auto parameter = parametersByName.at(condition.parameter);
                if (graph.parameters[parameter].type == ParameterType::Trigger) parameters[parameter] = false;
            }
            enter(edge.to, transition.fadeSeconds);
            transitionIndex = edge.definition;
            break;
        }
    }

    void emitMarkers(const Clock& clock, double end, double crossed, double tail)
    {
        const auto& markers = std::get<SkeletalState>(graph.states[clock.state].clip).markers;
        if (markers.empty()) return;
        const double tolerance = 8 * std::numeric_limits<double>::epsilon() * states[clock.state].duration;
        const auto upper = [&](double time) {
            return std::upper_bound(markers.begin(), markers.end(), time + tolerance,
                [](double seconds, const Marker& marker) { return seconds < marker.time; });
        };
        const auto begin = clock.entry ? markers.begin() : upper(clock.time);
        const auto firstEnd = crossed > 0 ? markers.end() : upper(end);
        const auto lastEnd = upper(tail);
        auto emit = [&](auto first, auto last, double cycle) {
            auto cycleNumber = clock.cycle;
            addCount(cycleNumber, cycle);
            for (; first != last && events.size() < MaxGraphEvents; ++first)
                events.push_back({first->name, first->payload, graph.states[clock.state].name, 0, cycleNumber});
        };
        emit(begin, firstEnd, 0);
        double count = static_cast<double>(firstEnd - begin);
        if (crossed > 0) {
            count += (crossed - 1) * static_cast<double>(markers.size()) + static_cast<double>(lastEnd - markers.begin());
            for (double cycle = 1; cycle < crossed && events.size() < MaxGraphEvents; ++cycle)
                emit(markers.begin(), markers.end(), cycle);
            emit(markers.begin(), lastEnd, crossed);
        }
        addCount(dropped, std::max(0.0, count - static_cast<double>(events.size())));
    }

    void advanceClock(Clock& clock, double seconds, bool markers)
    {
        if (clock.finished) return;
        const double step = seconds * graph.states[clock.state].speed;
        if (step <= 0) return;
        const auto& state = states[clock.state];
        clock.elapsed = std::min(state.duration, clock.elapsed + step);
        const double end = clock.time + step;
        const bool loop = state.loop && state.duration > 0;
        const double tolerance = 8 * std::numeric_limits<double>::epsilon() * state.duration;
        double crossed = loop ? std::floor(end / state.duration) : 0;
        double tail = loop ? std::fmod(end, state.duration) : std::min(end, state.duration);
        if (loop && tail > 0 && state.duration - tail <= tolerance) {
            crossed = std::floor((end - tail) / state.duration + 0.5) + 1;
            tail = 0;
        } else if (loop && tail <= tolerance && crossed > 0) {
            tail = 0;
        } else if (!loop && state.duration - tail <= tolerance) {
            tail = state.duration;
        }
        if (markers) emitMarkers(clock, loop ? end : tail, crossed, tail);
        addCount(clock.cycle, crossed);
        clock.time = tail;
        clock.finished = !loop && tail == state.duration;
        clock.entry = false;
    }

};

AnimationGraphPlayer::AnimationGraphPlayer() = default;
AnimationGraphPlayer::~AnimationGraphPlayer() = default;
AnimationGraphPlayer::AnimationGraphPlayer(AnimationGraphPlayer&&) noexcept = default;
AnimationGraphPlayer& AnimationGraphPlayer::operator=(AnimationGraphPlayer&&) noexcept = default;

bool AnimationGraphPlayer::validateDefinition(const AnimationGraph& graph, bool skeletal, std::string& error)
{
    Impl validator;
    validator.graph = graph;
    return validator.compile(error, skeletal);
}

bool AnimationGraphPlayer::bind(AnimationGraph graph, std::shared_ptr<const Flipbook> flipbook, std::string& error)
{
    if (!flipbook) { error = "Flipbook is missing"; return false; }
    auto next = std::make_unique<Impl>();
    next->graph = std::move(graph);
    next->flipbook = std::move(flipbook);
    if (!next->compile(error)) return false;
    impl_ = std::move(next);
    ++eventRevision_;
    return true;
}

bool AnimationGraphPlayer::bind(AnimationGraph graph, std::shared_ptr<const Assets::ModelAsset> model,
    Core::Uuid skeleton, std::optional<std::uint32_t> motionNode, std::string& error)
{
    if (!model) { error = "Animation model is missing"; return false; }
    const auto found = std::ranges::find(model->skeletons, skeleton, &Skeleton::id);
    if (found == model->skeletons.end()) { error = "Animation skeleton is missing"; return false; }
    auto next = std::make_unique<Impl>();
    next->graph = std::move(graph);
    next->skeleton = &*found;
    next->model = std::move(model);
    next->motionNode = motionNode;
    if (!next->compile(error)) return false;
    impl_ = std::move(next);
    ++eventRevision_;
    return true;
}

bool AnimationGraphPlayer::setBoolean(std::string_view name, bool value)
{ return impl_ && impl_->setParameter(name, ParameterType::Boolean, value); }
bool AnimationGraphPlayer::setNumber(std::string_view name, double value)
{ return impl_ && impl_->setParameter(name, ParameterType::Number, value); }
bool AnimationGraphPlayer::trigger(std::string_view name)
{ return impl_ && impl_->setParameter(name, ParameterType::Trigger, true); }
bool AnimationGraphPlayer::resetTrigger(std::string_view name)
{ return impl_ && impl_->setParameter(name, ParameterType::Trigger, false); }

bool AnimationGraphPlayer::play(Core::Uuid state, bool restart)
{
    if (!impl_) return false;
    const auto found = impl_->statesById.find(state);
    if (found == impl_->statesById.end()) return false;
    if (restart || found->second != impl_->current.state) {
        impl_->events.clear();
        impl_->enter(found->second, 0);
        ++eventRevision_;
    }
    return true;
}

bool AnimationGraphPlayer::seek(double seconds)
{
    if (!impl_ || !inRange(seconds, 0, impl_->states[impl_->current.state].duration)) return false;
    if (impl_->flipbook) static_cast<void>(impl_->flip.seek(seconds));
    auto& clock = impl_->current;
    clock.time = clock.elapsed = seconds;
    clock.entry = clock.finished = false;
    impl_->source.reset();
    impl_->transitionIndex.reset();
    impl_->events.clear();
    ++eventRevision_;
    return true;
}

bool AnimationGraphPlayer::setSpeed(double value)
{
    if (!impl_ || !inRange(value, 0, 100)) return false;
    impl_->speed = value;
    return true;
}

void AnimationGraphPlayer::setPaused(bool paused)
{ if (impl_) impl_->paused = paused; }

bool AnimationGraphPlayer::advance(double seconds, double timeScale)
{
    if (!impl_) return false;
    auto& player = *impl_;
    ++eventRevision_;
    player.events.clear();
    if (!inRange(seconds, 0, 3600) || !inRange(timeScale, 0, 100)) return false;
    const double step = seconds * player.speed * timeScale;
    if (step == 0 || player.paused) return true;
    if (!player.source) player.transitionIndex.reset();
    player.evaluateTransition();
    if (player.flipbook) {
        const double stateStep = step * player.graph.states[player.current.state].speed;
        static_cast<void>(player.flip.advanceStep(stateStep));
        player.events = player.flip.events();
        for (auto& event : player.events) event.state = player.graph.states[player.current.state].name;
        const auto sample = player.flip.sample();
        player.current.time = sample.time;
        player.current.finished = sample.finished;
        player.current.elapsed = std::min(player.states[player.current.state].duration,
            player.current.elapsed + stateStep);
    } else {
        player.advanceClock(player.current, step, true);
        if (player.source) {
            player.fadeElapsed += step;
            if (player.fadeElapsed >= player.fadeDuration) player.source.reset();
            else player.advanceClock(*player.source, step, false);
        }
    }
    return true;
}

GraphPlayback AnimationGraphPlayer::playback() const
{
    if (!impl_) return {};
    const auto& state = impl_->graph.states[impl_->current.state];
    return {state.id,
        impl_->source ? impl_->graph.states[impl_->source->state].id : Core::Uuid{},
        impl_->current.time, impl_->source ? impl_->fadeElapsed / impl_->fadeDuration : 1,
        impl_->current.finished, state.name, impl_->transitionIndex};
}

Sample AnimationGraphPlayer::sprite() const
{
    if (!impl_ || !impl_->flipbook) return {};
    auto sample = impl_->flip.sample();
    sample.state = impl_->graph.states[impl_->current.state].name;
    return sample;
}

std::optional<AnimationGraphPlayer::PoseSample> AnimationGraphPlayer::capturePose() const
{
    if (!impl_ || !impl_->skeleton) return {};
    PoseSample request;
    request.model_ = impl_->model;
    request.reference_ = impl_->reference;
    request.skeleton_ = impl_->skeleton;
    request.motionNode_ = impl_->motionNode;
    const auto layerFor = [&](const Impl::Clock& clock) {
        const auto& state = impl_->states[clock.state];
        PoseSample::Layer layer{state.clip, state.fastClip, clock.time};
        if (state.fastClip) {
            const auto& blend = *std::get<SkeletalState>(impl_->graph.states[clock.state].clip).speedBlend;
            const auto speed = std::get<double>(impl_->parameters[impl_->parametersByName.at(blend.parameter)]);
            layer.fastWeight = static_cast<float>(std::clamp(
                (speed - blend.slowSpeed) / (blend.fastSpeed - blend.slowSpeed), 0.0, 1.0));
            const double phase = state.duration > 0 ? clock.time / state.duration : 0;
            layer.fastTime = phase * state.fastClip->duration;
        }
        return layer;
    };
    request.current_ = layerFor(impl_->current);
    if (impl_->source) {
        request.source_ = layerFor(*impl_->source);
        request.fadeWeight_ = static_cast<float>(impl_->fadeElapsed / impl_->fadeDuration);
    }
    return request;
}

std::optional<SkeletonPose> AnimationGraphPlayer::PoseSample::sample(std::string& error) const
{
    if (!model_) { error = "Skeletal graph is not bound"; return {}; }
    const auto sampleLayer = [&](const Layer& layer) {
        auto pose = sampleClip(*reference_, *layer.clip, layer.time);
        if (layer.fastWeight > 0) {
            auto fast = sampleClip(*reference_, *layer.fastClip, layer.fastTime);
            if (layer.fastWeight == 1) return fast;
            blendPoses(pose, fast, layer.fastWeight);
        }
        return pose;
    };
    auto result = sampleLayer(current_);
    if (source_) {
        auto source = sampleLayer(*source_);
        blendPoses(source, result, fadeWeight_);
        result = std::move(source);
    }
    if (!removeRootMotion(*skeleton_, *reference_, motionNode_, result)
        || !std::ranges::all_of(result.local, [](const JointTransform& transform) { return valid(transform); })) {
        error = "Animation sampled a singular or nonfinite pose";
        return {};
    }
    error.clear();
    return result;
}

std::optional<SkeletonPose> AnimationGraphPlayer::pose(std::string& error) const
{
    const auto request = capturePose();
    if (!request) { error = "Skeletal graph is not bound"; return {}; }
    return request->sample(error);
}

const std::vector<Event>& AnimationGraphPlayer::events() const
{
    static const std::vector<Event> empty;
    return impl_ ? impl_->events : empty;
}

std::uint64_t AnimationGraphPlayer::droppedEvents() const
{ return impl_ ? (impl_->flipbook ? impl_->flip.droppedEvents() : impl_->dropped) : 0; }
}
