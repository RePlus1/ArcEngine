#pragma once

namespace Arc::Editor::Assistant {
// Automatic is resolved by the model response, never by local text matching.
// Explicit Chat/Clarify remain host-enforced read-only overrides.
enum class RequestIntent { Automatic, Chat, Edit, Clarify };
}
