#pragma once
#include <Arc/AI/ModelProfiles.h>

namespace Arc::AI
{
// One native dialog shared by the Qt assistant and the non-Qt sample.
// Saving a profile alone never sends a model request. Connection tests require a separate confirmation.
bool editModelSettings(void* owner, AIConfiguration& configuration, std::string capability,
    const std::filesystem::path& bindingFile, AIError& error);
int runModelSettingsSmoke(const std::filesystem::path& report);
}
