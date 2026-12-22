#pragma once

#include <Arc/Scene/Components.h>

#include <glm/mat4x4.hpp>

namespace Arc::Scene
{
enum class TransformSpace { Local, World };

enum class TransformSpaceError
{
    None,
    InvalidTarget,
    InvalidInput,
    MissingInstance,
    StalePose,
    SingularParent,
    DegenerateBasis,
    Shear,
    Unrepresentable,
    NoChange
};

struct TransformFieldsEdit
{
    std::optional<glm::vec3> position;
    std::optional<glm::quat> rotation;
    std::optional<glm::vec3> scale;
};

struct TransformSpaceRead
{
    TransformFieldsEdit fields;
    TransformSpaceError positionEditError = TransformSpaceError::None;
    TransformSpaceError basisEditError = TransformSpaceError::None;
};

[[nodiscard]] glm::mat4 localTransformMatrix(const TransformComponent& local);

// An empty parent matrix reads/edits the local TRS directly. In another space
// the parent matrix maps the local parent frame into that space.
[[nodiscard]] TransformSpaceRead inspectTransformFields(
    const TransformComponent& local, const std::optional<glm::mat4>& parentToSpace = {});

// The supplied fields are absolute. Rotation/scale preserve position unless
// position is included. A position-only edit keeps the original local basis.
[[nodiscard]] std::optional<TransformComponent> solveTransformFields(
    const TransformComponent& local, const std::optional<glm::mat4>& parentToSpace,
    const TransformFieldsEdit& edit, TransformSpaceError& error);
}
