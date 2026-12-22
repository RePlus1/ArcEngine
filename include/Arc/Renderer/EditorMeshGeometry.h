#pragma once
#include <Arc/Assets/Model.h>
#include <memory>

namespace Arc::Rendering
{
// One immutable copy per uploaded static mesh. Preserve index locality in small
// blocks so an editor click can reject most faces before the triangle test.
struct EditorMeshGeometry final {
    static constexpr std::size_t blockSize=64*3;
    std::vector<glm::vec3> positions;
    std::vector<Assets::ModelIndex> indices;
    std::vector<Assets::ModelBounds> blocks;
    std::vector<std::size_t> primitiveStarts;

    static std::shared_ptr<const EditorMeshGeometry> create(const Assets::ModelMesh& mesh)
    {
        auto out=std::make_shared<EditorMeshGeometry>();
        out->positions.reserve(mesh.vertices.size());
        for(const auto& v:mesh.vertices) out->positions.push_back(v.position);
        for(const auto& sub:mesh.submeshes) {
            if(sub.firstIndex>mesh.indices.size() || sub.indexCount>mesh.indices.size()-sub.firstIndex
                || sub.indexCount%3) return {};
            out->primitiveStarts.push_back(out->indices.size());
            auto first=mesh.indices.begin()+sub.firstIndex;
            out->indices.insert(out->indices.end(),first,first+sub.indexCount);
        }
        out->primitiveStarts.push_back(out->indices.size());
        for(std::size_t i=0;i<out->indices.size();++i) {
            const auto index=out->indices[i];
            if(index>=out->positions.size()) return {};
            const auto p=out->positions[index];
            if(!std::isfinite(p.x)||!std::isfinite(p.y)||!std::isfinite(p.z)) return {};
            if(i%blockSize==0) out->blocks.push_back({p,p});
            auto& b=out->blocks.back();
            b.minimum=glm::min(b.minimum,p);
            b.maximum=glm::max(b.maximum,p);
        }
        return out;
    }
};
}
