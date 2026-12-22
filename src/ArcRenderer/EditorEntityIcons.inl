#include "CameraIconPngs.inl"

namespace
{
std::vector<Scene::EntityIcon> prepareEntityIcons(const Scene::Scene& scene, EditorSceneView& view,
    std::uint32_t width,std::uint32_t height,float pixelRatio,
    std::vector<Scene::EntityIconLine>& spatialFrustum)
{
    if (!std::isfinite(pixelRatio) || pixelRatio<=0) return {};
    const Scene::ViewportMetrics viewport{float(width),float(height),pixelRatio};
    auto settings=view.spatialCamera.value_or(Scene::CameraComponent{});
    if(!view.spatialCamera)settings.orthographicHeight=view.orthographicHeight;
    if(!Scene::validCamera(settings))return {};
    const auto world=view.spatialCamera?view.cameraWorld:glm::translate(glm::mat4(1),glm::vec3(view.center,0));
    const auto camera=Scene::cameraMatrices(settings,world,viewport,bgfx::getCaps()->homogeneousDepth);
    auto icons=Scene::editorEntityIcons(scene,camera,viewport,view.selectedEntity,view.entityIconSize,true,
        view.filter.get(),view.selectedEntities,view.previewEntity,view.originColor);
    Scene::mergeEditorOrigins(icons);
    const Scene::Entity selected{view.selectedEntity};
    if (!scene.isAlive(selected)) return icons;
    const bool frustum=view.filter ? view.filter->show(selected.id,Scene::ViewportHelper::CameraFrustum)
        : std::ranges::any_of(icons,[](const auto& icon){return icon.selected && icon.kind==Scene::EntityIconKind::Camera;});
    if (frustum && scene.hasComponent<Scene::CameraComponent>(selected)) {
        auto lines=Scene::editorCameraFrustum(scene.getComponent<Scene::CameraComponent>(selected),
            scene.worldTransform(selected),float(width)/height,view.spatialCamera.has_value());
        if (view.spatialCamera) spatialFrustum=std::move(lines);
        else for (const auto& line:lines) view.physicsLines.push_back({line.a,line.b,{1,.82F,.25F,1}});
    }
    if (view.filter && view.filter->show(selected.id,Scene::ViewportHelper::LightRange)
        && scene.hasComponent<Scene::LightComponent>(selected)) {
        for (const auto& line:Scene::editorLightRange(scene.getComponent<Scene::LightComponent>(selected),
                                                      scene.worldTransform(selected)))
            view.physicsLines.push_back({line.a,line.b,{1,.82F,.25F,1}});
    }
    return icons;
}

// editorCameraFrustum emits the selected camera's near loop, far loop, then
// four near-to-far edges. Observer depth only clips the geometry.
std::vector<OverlayVertex> cameraFrustumVertices(std::span<const Scene::EntityIconLine> lines,
    const glm::mat4& viewProjection, unsigned width, unsigned height, bool homogeneousDepth)
{
    constexpr glm::vec3 tint{1.F, .85F, .52F};
    constexpr float nearAlpha = .78F, farAlpha = .24F;
    std::vector<OverlayVertex> vertices;
    vertices.reserve(lines.size() * 6);
    const auto inverse = glm::inverse(viewProjection);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const auto& line = lines[i];
        const auto quad = buildPhysicsDebugQuad({line.a, line.b, glm::vec4(1)}, viewProjection,
            inverse, width, height, homogeneousDepth);
        if (!quad) continue;
        const auto& corners = quad->corners;
        const auto colorAt = [&](glm::vec3 point) {
            float t = i < 4 ? 0.F : 1.F;
            if (i >= 8) {
                // Preserve the original gradient if the observer clips a connector.
                const auto axis = line.b - line.a;
                const float lengthSquared = glm::dot(axis, axis);
                if (lengthSquared > 0)
                    t = glm::clamp(glm::dot(point - line.a, axis) / lengthSquared, 0.F, 1.F);
            }
            return packVertexColor(glm::vec4(tint, glm::mix(nearAlpha, farAlpha, t)));
        };
        const auto a = colorAt((corners[0]+corners[3])*.5F);
        const auto b = colorAt((corners[1]+corners[2])*.5F);
        for (const auto index : spriteIndices) {
            const auto p = corners[index];
            vertices.push_back({p.x,p.y,p.z,0,0,(index == 0 || index == 3) ? a : b});
        }
    }
    return vertices;
}

bgfx::TextureHandle createIconAtlas(unsigned size)
{
    std::span<const std::uint8_t> png;
    switch (size) {
    case 32: png = iconAtlas32; break;
    case 64: png = iconAtlas64; break;
    case 128: png = iconAtlas128; break;
    default: png = iconAtlas256; break;
    }
    bx::DefaultAllocator allocator;
    bx::Error error;
    std::unique_ptr<bimg::ImageContainer, decltype(&bimg::imageFree)> image(
        bimg::imageParse(&allocator, png.data(), static_cast<unsigned>(png.size()),
            bimg::TextureFormat::RGBA8, &error), &bimg::imageFree);
    const unsigned width = 5 * (size + 2), height = 2 * (size + 2);
    if (!error.isOk() || !image || image->m_width != width || image->m_height != height ||
        image->m_size < width * height * 4) {
        spdlog::error("Invalid embedded editor icon atlas ({} px)", size);
        return BGFX_INVALID_HANDLE;
    }
    // Filter premultiplied texels to avoid dark fringes along transparent edges.
    auto* pixels = static_cast<std::uint8_t*>(image->m_data);
    for (unsigned i = 0; i < width * height * 4; i += 4)
        for (unsigned c = 0; c < 3; ++c)
            pixels[i+c] = static_cast<std::uint8_t>((pixels[i+c] * pixels[i+3] + 127) / 255);
    return bgfx::createTexture2D(static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height),
        false, 1, bgfx::TextureFormat::RGBA8, BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
        bgfx::copy(pixels, width * height * 4));
}
}
