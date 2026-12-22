#pragma once
#include <Arc/Animation/Flipbook.h>
#include <Arc/Assets/AssetRegistry.h>
#include <filesystem>
#include <optional>
namespace Arc::Assets {
std::string serializeFlipbook(const Animation::Flipbook& asset);
std::optional<Animation::Flipbook> parseFlipbook(std::string_view text,std::string& error);
std::optional<Animation::Flipbook> loadFlipbook(const std::filesystem::path& path,std::string& error);
// Session-owned provider; source identity is checked against its sidecar. Reuses
// decoded immutable assets until the import content hash changes. Not thread-safe.
Animation::FlipbookProvider flipbookProvider(const std::filesystem::path& assets,const AssetRegistry& registry);
}
