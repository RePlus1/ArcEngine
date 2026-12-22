#pragma once
#include <Arc/Core/Uuid.h>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
namespace spdlog::sinks {class sink;}

namespace Arc::Core {
inline constexpr std::uint32_t diagnosticFormatVersion=1;
enum class DiagnosticSeverity { Info=0, Warning=1, Error=2, Fatal=3 };
enum class DiagnosticSystem { Core=0, Project=1, Assets=2, Scripting=3, Physics=4, Assistant=5, Export=6, Recovery=7, Graph=8 };
enum class DiagnosticCode { Message=0,OperationFailed=1,ResourceMissing=2,InvalidData=3,UnsupportedVersion=4,ScriptFailed=5,PhysicsRejected=6,
    AssistantRejected=7,ExportRejected=8,RecoveryRejected=9,LogOverflow=10,CrashCaptureUnavailable=11,ResourceLoadFailed=12 };
enum class DiagnosticDisposition { None=0,Rejected=1,PreviousRetained=2,Isolated=3,Recovered=4 };
enum class DiagnosticStage { None=0,Load=1,Validate=2,Prepare=3,Apply=4,Transport=5,Reply=6,Recovery=7 };
struct DiagnosticScope {
    Uuid project,session,document;
    std::uint64_t generation=0;
    std::uint64_t activity=0,runtimeGeneration=0;
    bool running=false;
    bool operator==(const DiagnosticScope&)const=default;
};
struct DiagnosticLocation {
    Uuid entity,asset,scriptInstance;
    std::string graphNode;
    std::string sourceRevision;
    std::string source; // Local display only; excluded from default diagnostic bundles.
    std::uint32_t line=0;
    bool operator==(const DiagnosticLocation&)const=default;
};
struct Diagnostic {
    DiagnosticCode code=DiagnosticCode::OperationFailed;
    DiagnosticSeverity severity=DiagnosticSeverity::Error;
    DiagnosticSystem system=DiagnosticSystem::Core;
    DiagnosticStage stage=DiagnosticStage::None;
    DiagnosticScope scope;
    DiagnosticLocation location;
    Uuid operation;
    std::int64_t detailCode=0;
    std::uint64_t fingerprint=0; // Internal raw-log deduplication; omitted from exported metadata.
    std::optional<std::uint32_t> command;
    std::string message,recommendation,scriptStack;
    DiagnosticDisposition disposition=DiagnosticDisposition::Rejected;
    std::vector<std::uint64_t> stack;
    std::uint64_t sequence=0,firstUtcMs=0,lastUtcMs=0,repeats=1;
    bool resolved=false;
};
struct DiagnosticStats { std::size_t pending=0,problems=0;std::uint64_t published=0,coalesced=0,dropped=0,evictedProblems=0; };
struct DiagnosticBatch { std::vector<Diagnostic> events;DiagnosticStats stats; };
struct DiagnosticFilter { std::optional<DiagnosticSystem> system;DiagnosticSeverity minimum=DiagnosticSeverity::Info;bool includeResolved=false;std::optional<DiagnosticScope> scope; };

class DiagnosticHub final {
public:
    explicit DiagnosticHub(std::size_t pendingLimit=1024,std::size_t problemLimit=512);
    ~DiagnosticHub();
    DiagnosticHub(const DiagnosticHub&)=delete;
    DiagnosticHub& operator=(const DiagnosticHub&)=delete;
    void publish(Diagnostic diagnostic);
    // Snapshot reconciliation resolves only this subsystem and exact document generation.
    void reconcile(const DiagnosticScope& scope,DiagnosticSystem system,std::vector<Diagnostic> current);
    void resolve(const DiagnosticScope& scope,DiagnosticSystem system);
    void closeSession(Uuid project,Uuid session);
    [[nodiscard]] std::vector<Diagnostic> problems(const DiagnosticFilter& filter={})const;
    [[nodiscard]] DiagnosticBatch drain(std::size_t maximum=128);
    [[nodiscard]] DiagnosticStats stats()const;
    [[nodiscard]] bool canNavigate(const Diagnostic& diagnostic,const DiagnosticScope& current,
        const std::function<bool(const DiagnosticLocation&)>& exists)const;
    // Defaults intentionally exclude free text, source paths, stacks and raw context.
    [[nodiscard]] std::string bundlePreview()const;
    [[nodiscard]] bool exportBundle(const std::filesystem::path& destination,std::string& error)const;
private:
    class Impl;std::unique_ptr<Impl> impl_;
};
[[nodiscard]] DiagnosticHub& diagnostics();
[[nodiscard]] std::shared_ptr<spdlog::sinks::sink> makeDiagnosticLogSink(DiagnosticHub& hub,
    DiagnosticScope scope={},DiagnosticSystem system=DiagnosticSystem::Core);
[[nodiscard]] std::vector<std::uint64_t> captureDiagnosticStack();
void reportDiagnosticFailure(DiagnosticSystem system,DiagnosticCode code,const DiagnosticScope& scope,
    std::string_view message,DiagnosticDisposition disposition=DiagnosticDisposition::Rejected,
    DiagnosticLocation location={},DiagnosticStage stage=DiagnosticStage::None)noexcept;

// Files are bounded slots. Only drained batches touch disk, never publish().
class DiagnosticJournal final {
public:
    explicit DiagnosticJournal(const std::filesystem::path& directory,std::size_t slotBytes=512*1024);
    ~DiagnosticJournal();
    [[nodiscard]] bool append(const DiagnosticBatch& batch,std::string& error);
private:
    class Impl;std::unique_ptr<Impl> impl_;
};
}
