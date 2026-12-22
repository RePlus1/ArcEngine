#pragma once

#include <string_view>

namespace Arc::Core
{
[[nodiscard]] std::string_view version() noexcept;
[[nodiscard]] float dependencyProbe() noexcept;
void initializeLogging();
}
