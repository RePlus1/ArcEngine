#pragma once

#include <Arc/AI/AIProvider.h>
#include <Arc/Editor/AssistantIntent.h>
#include <Arc/Editor/AssistantContext.h>
#include <memory>

namespace Arc::Editor::Assistant
{
enum class PlanError
{
    None, IncompleteResponse, InvalidJson, Schema, ResourceLimit, Forbidden,
    InvalidReference, InvalidValue, Stale, Busy, ConfirmationRequired,
    FileChangesPending, InvalidState, ApplyFailed
};
struct PlanDiagnostic final
{
    PlanError code = PlanError::None;
    // 0-based command index; absent means the envelope or host context failed.
    std::optional<std::size_t> command;
    std::string message;
};
struct PreviewChange final
{
    std::string command;
    Core::Uuid entity;
    std::string component;
    std::string property;
    std::string before;
    std::string after;
};
struct PlanResult;
enum class ExecutionState { Preview, Applied, Undone };
struct ExecutionReceipt final
{
    ExecutionState state = ExecutionState::Preview;
    std::vector<Core::Uuid> createdRoots;
    std::vector<Core::Uuid> affected;
    // Validated operation parameters and host-generated UUIDs; no Lua source.
    std::string operations;
    bool selectCreated = false;
};

// Host-owned, noncopyable preview. Does not expose mutable commands or snapshots.
// prepare/apply/cancel are serialized on the editor owner thread.
class PreparedPlan final
{
public:
    ~PreparedPlan();
    PreparedPlan(const PreparedPlan&) = delete;
    PreparedPlan& operator=(const PreparedPlan&) = delete;
    [[nodiscard]] PlanState state() const noexcept;
    [[nodiscard]] const std::vector<PreviewChange>& changes() const noexcept;
    [[nodiscard]] bool hasFileChanges() const noexcept;
    [[nodiscard]] const std::string& explanation() const noexcept;
    [[nodiscard]] std::shared_ptr<const ExecutionReceipt> receipt() const noexcept;
    [[nodiscard]] PlanDiagnostic apply(const Project::ProjectContext& project,
        EditorServices& services, bool confirmed);
    [[nodiscard]] bool cancel() noexcept;
private:
    struct Impl;
    explicit PreparedPlan(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
    friend PlanResult preparePlan(const AI::AIResponse&, const ContextSnapshot&,
        const Project::ProjectContext&, const EditorServices&, const Assets::AssetRegistry&, bool);
};
struct PlanResult final
{
    std::unique_ptr<PreparedPlan> plan;
    PlanDiagnostic diagnostic;
    [[nodiscard]] explicit operator bool() const noexcept { return plan != nullptr; }
};

// Only a complete successful response is accepted; streaming deltas and
// OutputLimit completions cannot enter this API as an executable plan.
[[nodiscard]] PlanResult preparePlan(const AI::AIResponse& response,
    const ContextSnapshot& snapshot, const Project::ProjectContext& project,
    const EditorServices& services, const Assets::AssetRegistry& assets, bool explanationOnly = false);

// Full, explicitly selected script only; bounded and confined to the project's Scripts root.
[[nodiscard]] std::optional<std::string> readAssistantScript(
    const Project::ProjectContext& project, const Assets::AssetRegistry& assets, Core::Uuid script);
[[nodiscard]] std::string assistantContextJson(const ContextSnapshot& snapshot);
[[nodiscard]] std::string assistantInstructions(bool nativeTools = false);
[[nodiscard]] std::string assistantOutputSchema(bool explanationOnly = false);
[[nodiscard]] std::string assistantDecisionSchema(bool editOnly = false);
[[nodiscard]] std::string assistantDecisionInstructions();
[[nodiscard]] AI::FunctionTool assistantNativeEditTool();
[[nodiscard]] std::string assistantNativeToolInstructions();
struct AssistantDecision final {
    std::optional<RequestIntent> intent;
    std::string reply;
    AI::AIResponse planResponse;
    PlanDiagnostic diagnostic;
    [[nodiscard]] explicit operator bool() const noexcept { return intent.has_value(); }
};
[[nodiscard]] AssistantDecision parseAssistantDecision(const AI::AIResponse& response, bool allowConversation = true);
[[nodiscard]] std::string assistantProjectRules(const Project::ProjectContext& project);
// Structural repairs only, preflighted against the original snapshot. No writes
// and no invented entity/resource references. Returns the exact allowed plan.
[[nodiscard]] std::optional<std::string> preparePlanCorrection(const AI::AIResponse& response,
    const PlanDiagnostic& failure, const ContextSnapshot& snapshot,
    const Project::ProjectContext& project, const EditorServices& services,
    const Assets::AssetRegistry& assets);
[[nodiscard]] bool matchesPlanCorrection(std::string_view expected, const AI::AIResponse& response);
}
