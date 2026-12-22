#include <Arc/Scene/TransformSpace.h>

namespace Arc::Scene
{
namespace
{
constexpr double spaceTolerance = 1e-5;

bool isAffineFrame(const glm::mat4& matrix)
{
    return finiteMatrix(matrix) && glm::vec4(matrix[0].w, matrix[1].w, matrix[2].w, matrix[3].w)
        == glm::vec4(0, 0, 0, 1);
}

glm::dmat4 spaceMatrix(const TransformComponent& transform)
{
    auto result = glm::dmat4(glm::mat4_cast(canonicalRotation(transform.rotation)));
    for (int axis = 0; axis < 3; ++axis) result[axis] *= transform.scale[axis];
    result[3] = glm::dvec4(transform.translation, 1);
    return result;
}

std::optional<glm::dmat3> inverseFrameBasis(const glm::mat4& frame)
{
    const auto basis = glm::dmat3(frame);
    auto normalized = basis;
    for (auto axis : {0, 1, 2})
    {
        const double length = glm::length(basis[axis]);
        if (!(length > 0)) return {};
        normalized[axis] /= length;
    }
    if (std::abs(glm::determinant(normalized)) <= 1e-8) return {};
    return glm::inverse(basis);
}

bool finitePosition(const glm::vec3& position)
{
    return finiteSpatialFloat(position.x) && finiteSpatialFloat(position.y) && finiteSpatialFloat(position.z);
}

bool basisMatches(const glm::dmat3& actual, const glm::dmat3& target)
{
    for (int axis = 0; axis < 3; ++axis)
    {
        const double distance = glm::length(actual[axis] - target[axis]);
        if (!std::isfinite(distance) || distance > spaceTolerance * glm::length(target[axis])) return false;
    }
    return true;
}

TransformSpaceError readSpaceBasis(const glm::dmat3& basis, TransformFieldsEdit& fields)
{
    glm::dvec3 lengths;
    for (int axis = 0; axis < 3; ++axis) lengths[axis] = glm::length(basis[axis]);
    const glm::vec3 scale(lengths);
    if (!finitePosition(scale)) return TransformSpaceError::Unrepresentable;
    // Also available as a read-only axis-length measurement when sheared.
    fields.scale = scale;
    auto orthogonal = basis;
    for (int axis = 0; axis < 3; ++axis)
    {
        if (!(scale[axis] > 0)) return TransformSpaceError::DegenerateBasis;
        orthogonal[axis] /= lengths[axis];
    }
    for (int axis = 0; axis < 3; ++axis)
        for (int other = axis + 1; other < 3; ++other)
            if (std::abs(glm::dot(orthogonal[axis], orthogonal[other])) > spaceTolerance)
                return TransformSpaceError::Shear;
    auto signedScale = scale;
    if (glm::determinant(orthogonal) < 0)
    {
        orthogonal[0] = -orthogonal[0];
        signedScale.x = -signedScale.x;
    }
    TransformComponent transform;
    transform.rotation = canonicalRotation(glm::quat(glm::quat_cast(orthogonal)));
    transform.scale = signedScale;
    if (!validTransform(transform) || !basisMatches(glm::dmat3(spaceMatrix(transform)), basis))
        return TransformSpaceError::Unrepresentable;
    fields.scale = signedScale;
    fields.rotation = transform.rotation;
    return TransformSpaceError::None;
}

TransformSpaceRead spaceReadError(TransformSpaceError error)
{
    return {{}, error, error};
}
}

glm::mat4 localTransformMatrix(const TransformComponent& local)
{
    return transformMatrix(local);
}

TransformSpaceRead inspectTransformFields(const TransformComponent& local, const std::optional<glm::mat4>& parentToSpace)
{
    if (!validTransform(local) || (parentToSpace && !isAffineFrame(*parentToSpace)))
        return spaceReadError(TransformSpaceError::InvalidInput);
    if (!parentToSpace) return {{local.translation, canonicalRotation(local.rotation), local.scale}};
    const auto world = glm::dmat4(*parentToSpace) * spaceMatrix(local);
    TransformSpaceRead result;
    const glm::vec3 position(world[3]);
    if (finitePosition(position)) result.fields.position = position;
    else result.positionEditError = TransformSpaceError::Unrepresentable;
    result.basisEditError = readSpaceBasis(glm::dmat3(world), result.fields);
    if (!inverseFrameBasis(*parentToSpace))
    {
        result.positionEditError = TransformSpaceError::SingularParent;
        result.basisEditError = TransformSpaceError::SingularParent;
    }
    return result;
}

std::optional<TransformComponent> solveTransformFields(const TransformComponent& local,
    const std::optional<glm::mat4>& parentToSpace, const TransformFieldsEdit& edit, TransformSpaceError& error)
{
    const auto fail = [&](TransformSpaceError value) -> std::optional<TransformComponent> {
        error = value;
        return {};
    };
    TransformComponent requested;
    if (edit.position) requested.translation = *edit.position;
    if (edit.rotation) requested.rotation = *edit.rotation;
    if (edit.scale) requested.scale = *edit.scale;
    if (!validTransform(local) || !validTransform(requested) || (parentToSpace && !isAffineFrame(*parentToSpace)))
        return fail(TransformSpaceError::InvalidInput);
    requested.rotation = canonicalRotation(requested.rotation);
    auto result = local;
    error = TransformSpaceError::None;
    if (!parentToSpace)
    {
        if (edit.position) result.translation = requested.translation;
        if (edit.rotation) result.rotation = requested.rotation;
        if (edit.scale) result.scale = requested.scale;
        return result;
    }
    if (!edit.position && !edit.rotation && !edit.scale) return result;
    const auto inverse = inverseFrameBasis(*parentToSpace);
    if (!inverse) return fail(TransformSpaceError::SingularParent);
    const glm::dmat3 parentBasis(*parentToSpace);
    const glm::dvec3 parentOrigin((*parentToSpace)[3]);

    if (edit.position)
    {
        const glm::dvec3 targetPosition(*edit.position);
        result.translation = glm::vec3(*inverse * (targetPosition - parentOrigin));
        const auto rebuilt = parentBasis * glm::dvec3(result.translation) + parentOrigin;
        for (int axis = 0; axis < 3; ++axis)
            if (!std::isfinite(rebuilt[axis])
                || std::abs(rebuilt[axis] - targetPosition[axis]) > spaceTolerance * std::max(1.0, std::abs(targetPosition[axis])))
                return fail(TransformSpaceError::Unrepresentable);
    }
    if (edit.rotation || edit.scale)
    {
        TransformFieldsEdit current;
        const auto status = readSpaceBasis(parentBasis * glm::dmat3(spaceMatrix(local)), current);
        if (status != TransformSpaceError::None) return fail(status);
        requested.rotation = edit.rotation ? requested.rotation : *current.rotation;
        requested.scale = edit.scale.value_or(*current.scale);

        if (requested.rotation != *current.rotation || requested.scale != *current.scale)
        {
            const glm::dmat3 desired(spaceMatrix(requested));
            if (requested.rotation == *current.rotation)
            {
                // World scale changes only the lengths and signs of the
                // existing axes. This also handles a requested zero length.
                result.scale = glm::vec3(glm::dvec3(local.scale)
                    * glm::dvec3(requested.scale) / glm::dvec3(*current.scale));
            }
            else
            {
                TransformFieldsEdit solved;
                const auto localStatus = readSpaceBasis(*inverse * desired, solved);
                if (localStatus != TransformSpaceError::None) return fail(localStatus);
                result.rotation = *solved.rotation;
                result.scale = *solved.scale;
            }
            if (!validTransform(result)) return fail(TransformSpaceError::Unrepresentable);
            if (!basisMatches(parentBasis * glm::dmat3(spaceMatrix(result)), desired))
                return fail(TransformSpaceError::Unrepresentable);
        }
    }
    if (!validTransform(result)) return fail(TransformSpaceError::Unrepresentable);
    return result;
}
}
