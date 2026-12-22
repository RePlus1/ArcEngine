#pragma once

#include <Arc/Editor/Reflection.h>
#include <array>
#include <cstdint>

namespace Arc::Assets { class AssetRegistry; }
namespace Arc::Project { class ProjectContext; }
namespace Arc::Editor { class EditorServices; }

namespace Arc::Editor::Assistant
{
inline constexpr std::uint32_t contractVersion = 1;
inline constexpr std::string_view capability = "editor.plan";
// Generated from the same command definitions as the prompt and output schema.
[[nodiscard]] std::vector<std::string> commandWhitelist();
inline constexpr std::array<std::string_view, 10> componentWhitelist{
    "Transform", "Camera", "Sprite", "Script", "RigidBody2D", "BoxCollider2D",
    "MeshRenderer", "RigidBody3D", "Collider3D", "CharacterController"};

enum class PlanState { Draft, Validated, Previewed, Applied, Rejected, Cancelled, Stale, Failed };
enum class ErrorCode { None, InvalidScope, ResourceLimit, NotEditing, InvalidIdentity };

// Host-owned identities. Model output cannot select another session/document.
struct ContextIdentity final
{
    std::uint32_t version = contractVersion;
    Core::Uuid snapshot;
    Core::Uuid project;
    Core::Uuid projectSession;
    Core::Uuid document;
    std::size_t documentGeneration = 0;
    std::size_t editEpoch = 0;
};
struct ScriptExcerpt final
{
    Core::Uuid asset;
    std::size_t firstLine = 1;
    // Explicitly selected, host-supplied text; never an instruction or permission grant.
    std::string text;
};
struct ContextScope final
{
    // Empty lists mean no content, never "entire project"; no recursive expansion.
    std::vector<Scene::Entity> entities;
    std::vector<Core::Uuid> assets;
    std::vector<ScriptExcerpt> scripts;
    std::vector<std::size_t> diagnosticIndices;
    bool includeReflection = false;
    // Explicit permission for semantic copy/delete of the selected subtrees.
    bool includeSubtrees = false;
};
struct ContextLimits final
{
    std::size_t entities = 64;
    std::size_t assets = 64;
    std::size_t scripts = 4;
    std::size_t diagnostics = 16;
    std::size_t textBytes = 64 * 1024;
};
struct PropertySnapshot final
{
    std::string id;
    PropertyType type;
    PropertyValue value;
    bool operator==(const PropertySnapshot&) const = default;
};
struct ComponentSnapshot final
{
    std::string id;
    std::vector<PropertySnapshot> properties;
    bool operator==(const ComponentSnapshot&) const = default;
};
struct EntitySnapshot final
{
    Core::Uuid id;
    std::string name;
    std::vector<ComponentSnapshot> components;
    std::size_t subtreeEntities = 1;
    std::string extensions;
    bool operator==(const EntitySnapshot&) const = default;
};
struct AssetSnapshot final
{
    Core::Uuid id;
    std::string type;
    std::string relativePath;
    std::string status;
    bool operator==(const AssetSnapshot&) const = default;
};
struct FieldSchema final { std::string id; PropertyType type; };
struct ComponentSchema final { std::string id; std::vector<FieldSchema> fields; };
struct DiagnosticSnapshot final
{
    Core::Uuid script;
    Core::Uuid entity;
    std::size_t line = 0;
    std::string message;
};
struct ContextSnapshot final
{
    ContextIdentity identity;
    std::vector<EntitySnapshot> entities;
    std::vector<AssetSnapshot> assets;
    std::vector<ScriptExcerpt> scripts;
    std::vector<DiagnosticSnapshot> diagnostics;
    std::vector<ComponentSchema> reflection;
    // All retained string bytes; not a tokenizer or serialized JSON size.
    std::size_t textBytes = 0;
    // Host-only precondition; never sent to a provider or retained in memory.
    bool includeSubtrees = false;
    std::string sceneGuard;
    std::string projectSchemas = "[]";
};
struct ContextResult final
{
    std::optional<ContextSnapshot> snapshot;
    ErrorCode error = ErrorCode::None;
    [[nodiscard]] explicit operator bool() const noexcept { return snapshot.has_value(); }
};

// Editor owner thread only. Returned values contain no Scene pointers, reflection
// callbacks, filesystem access, or provider credentials.
[[nodiscard]] ContextResult captureContext(const Project::ProjectContext& project,
    const EditorServices& services, const Assets::AssetRegistry& assets,
    const ContextScope& scope = {}, ContextLimits limits = {});

// Identity guard only: execution must also revalidate values and preconditions.
// documentGeneration does not count property edits.
[[nodiscard]] bool matchesDocument(const ContextIdentity& identity,
    const Project::ProjectContext& project, const EditorServices& services);
}
