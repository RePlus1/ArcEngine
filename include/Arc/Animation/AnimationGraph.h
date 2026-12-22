#pragma once

#include <Arc/Animation/Flipbook.h>
#include <Arc/Animation/Skeleton.h>

#include <optional>
#include <variant>

namespace Arc::Assets { struct ModelAsset; }

namespace Arc::Animation
{
enum class ParameterType { Boolean, Number, Trigger };
using ParameterValue = std::variant<bool, double>;

struct GraphParameter
{
    std::string name;
    ParameterType type = ParameterType::Boolean;
    ParameterValue initial = false;
};

enum class Comparison { Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual };

struct GraphCondition
{
    std::string parameter;
    Comparison comparison = Comparison::Equal;
    ParameterValue value = true;
};

struct SpeedBlend
{
    Core::Uuid fastClip;
    std::string parameter;
    double slowSpeed = 0;
    double fastSpeed = 1;
};

struct SkeletalState
{
    Core::Uuid clip;
    std::vector<Marker> markers;
    std::optional<SpeedBlend> speedBlend;
};

struct GraphState
{
    Core::Uuid id;
    std::string name;
    std::variant<std::string, SkeletalState> clip; // Flipbook clip name or model clip.
    double speed = 1;
    std::optional<bool> loop;
};

struct GraphTransition
{
    Core::Uuid from, to;
    std::vector<GraphCondition> conditions;
    int priority = 0;
    double fadeSeconds = 0;
    std::optional<double> exitTime; // Normalized, reached at least once since entry.
};

struct AnimationGraph
{
    Core::Uuid defaultState;
    std::vector<GraphParameter> parameters;
    std::vector<GraphState> states;
    std::vector<GraphTransition> transitions;
};

struct GraphPlayback
{
    Core::Uuid state, fadingFrom;
    double time = 0;
    double fadeWeight = 1;
    bool finished = false;
    std::string name;
    std::optional<std::size_t> transitionIndex;
};

// Compiles a graph against one immutable asset snapshot. A failed bind leaves
// the previous instance intact. Each player owns its own parameters and clock.
class AnimationGraphPlayer
{
public:
    class PoseSample final
    {
    public:
        [[nodiscard]] std::optional<SkeletonPose> sample(std::string& error) const;
        [[nodiscard]] const Skeleton& skeleton() const { return *skeleton_; }
    private:
        friend class AnimationGraphPlayer;
        struct Layer {
            const AnimationClip* clip = nullptr;
            const AnimationClip* fastClip = nullptr;
            double time = 0, fastTime = 0;
            float fastWeight = 0;
        };
        std::shared_ptr<const Assets::ModelAsset> model_;
        std::shared_ptr<const SkeletonPose> reference_;
        const Skeleton* skeleton_ = nullptr;
        std::optional<std::uint32_t> motionNode_;
        Layer current_;
        std::optional<Layer> source_;
        float fadeWeight_ = 0;
    };
    AnimationGraphPlayer();
    ~AnimationGraphPlayer();
    AnimationGraphPlayer(AnimationGraphPlayer&&) noexcept;
    AnimationGraphPlayer& operator=(AnimationGraphPlayer&&) noexcept;

    static bool validateDefinition(const AnimationGraph&, bool skeletal, std::string& error);
    bool bind(AnimationGraph, std::shared_ptr<const Flipbook>, std::string& error);
    bool bind(AnimationGraph, std::shared_ptr<const Assets::ModelAsset>, Core::Uuid skeleton,
        std::optional<std::uint32_t> motionNode, std::string& error);
    bool setBoolean(std::string_view parameter, bool);
    bool setNumber(std::string_view parameter, double);
    bool trigger(std::string_view parameter);
    bool resetTrigger(std::string_view parameter);
    bool play(Core::Uuid state, bool restart = false);
    bool seek(double seconds);
    bool setSpeed(double);
    void setPaused(bool);
    bool advance(double seconds, double timeScale = 1);

    [[nodiscard]] GraphPlayback playback() const;
    [[nodiscard]] Sample sprite() const;
    [[nodiscard]] std::optional<PoseSample> capturePose() const;
    [[nodiscard]] std::optional<SkeletonPose> pose(std::string& error) const;
    [[nodiscard]] const std::vector<Event>& events() const;
    [[nodiscard]] std::uint64_t droppedEvents() const;
    [[nodiscard]] std::uint64_t eventRevision() const noexcept { return eventRevision_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::uint64_t eventRevision_ = 0;
};
}
