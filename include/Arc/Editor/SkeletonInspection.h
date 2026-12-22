#pragma once
#include <Arc/Assets/Model.h>
#include <Arc/Assets/AssetRegistry.h>
#include <Arc/Assets/AssetMetadataSerializer.h>
#include <Arc/Project/ProjectContext.h>

namespace Arc::Editor {
// Call on a worker with a captured project/registry snapshot. The returned
// immutable model owns its skeleton/skin/clip arrays; no GPU handles or UI state.
inline std::shared_ptr<const Assets::ModelAsset> inspectSkeletalModel(
    const Project::ProjectContext& project,const Assets::AssetRegistry& registry,
    Core::Uuid resource,std::string& error) {
    const auto* owner=Assets::modelResourceOwner(registry,resource);
    if(!owner){error="Skeletal resource is missing from this project";return {};}
    auto model=Assets::loadCurrentModel(project.assetsPath(),project.cachePath(),*owner,error);
    if(!model){const auto meta=Assets::AssetMetadataSerializer::load(Assets::AssetMetadataSerializer::metaPathFor(project.assetsPath()/owner->relativePath));if(!meta){error="Model metadata unavailable";return {};}model=Assets::importModel(project.assetsPath()/owner->relativePath,project.assetsPath(),*meta.metadata,error);}
    if(!model)return {};error.clear();return std::make_shared<const Assets::ModelAsset>(std::move(*model));
}
}
