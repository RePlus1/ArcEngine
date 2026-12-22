bool Renderer::Implementation::createLighting()
{
    const std::array names{"u_surface","u_materialExtras","u_emissive","u_ambientCount","u_cameraPosition",
        "u_lightPosition","u_lightDirection","u_lightColor","u_lightExtra",
        "s_materialNormal","s_materialMetalRough","s_materialAO","s_materialEmissive","u_displaySettings"};
    for(std::size_t i=0;i<names.size();++i) {
        lightingUniforms[i]=bgfx::createUniform(names[i],i>=9&&i<=12?bgfx::UniformType::Sampler:bgfx::UniformType::Vec4,
            i>=5&&i<=8?static_cast<std::uint16_t>(directLightLimit):1);
        if(!bgfx::isValid(lightingUniforms[i]))return false;
    }
    iblSampler=bgfx::createUniform("s_environment",bgfx::UniformType::Sampler);
    iblParameters=bgfx::createUniform("u_ibl",bgfx::UniformType::Vec4);
    if (!bgfx::isValid(iblSampler) || !bgfx::isValid(iblParameters)) return false;
    sunSampler=bgfx::createUniform("s_sunDepth",bgfx::UniformType::Sampler);
    sunVP=bgfx::createUniform("u_sunVP",bgfx::UniformType::Mat4);
    shadowParams=bgfx::createUniform("u_shadowParams",bgfx::UniformType::Vec4);
    shadowCenter=bgfx::createUniform("u_shadowCenter",bgfx::UniformType::Vec4);
    return bgfx::isValid(sunSampler) && bgfx::isValid(sunVP)
        && bgfx::isValid(shadowParams) && bgfx::isValid(shadowCenter);
}
void Renderer::Implementation::destroyLighting()
{
    for(auto& handle:lightingUniforms){if(bgfx::isValid(handle))bgfx::destroy(handle);handle=BGFX_INVALID_HANDLE;}
    while (!sunTargets.empty()) releaseSun(sunTargets.begin()->first);
    for (auto* handle : {&sunSampler,&sunVP,&shadowParams,&shadowCenter,&iblSampler,&iblParameters}) {
        if (bgfx::isValid(*handle)) bgfx::destroy(*handle);
        *handle=BGFX_INVALID_HANDLE;
    }
    materials.clear();
}
bgfx::TextureHandle Renderer::Implementation::materialTexture(Core::Uuid id) const
{
    if(!id.isValid())return whiteTexture;
    if(const auto it=textures.find(id);it!=textures.end())return it->second;
    for(const auto& [owner,model]:models)if(const auto it=model->images.find(id);it!=model->images.end())return it->second;
    throw std::logic_error("MATERIAL_TEXTURE_MISSING: "+id.toString());
}
const Assets::ModelMaterial* Renderer::Implementation::material(Core::Uuid id) const
{
    if(id==Assets::builtinPrimitiveMaterialId()) {
        static const auto fallback=Assets::surfaceModelMaterial(Assets::builtinPrimitiveMaterialId(),Core::SurfaceMaterial{});
        return &fallback;
    }
    if(const auto it=materials.find(id);it!=materials.end())return &it->second;
    for(const auto& [owner,model]:models)for(const auto& candidate:model->asset.materials)if(candidate.id==id)return &candidate;
    return nullptr;
}
void Renderer::Implementation::resetSurface()
{
    const glm::vec4 unlit(0);bgfx::setUniform(lightingUniforms[0],glm::value_ptr(unlit));
}
void Renderer::Implementation::bindSurface(const Core::SurfaceMaterial& s,const glm::mat4& world)
{
    bgfx::setTexture(6,iblSampler,bgfx::isValid(iblMap)?iblMap:whiteTexture,BGFX_SAMPLER_V_CLAMP);
    bgfx::setTexture(5,sunSampler,bgfx::isValid(sunDepth)?sunDepth:whiteTexture,
        BGFX_SAMPLER_POINT|BGFX_SAMPLER_U_CLAMP|BGFX_SAMPLER_V_CLAMP);
    if(!Core::validSurfaceMaterial(s))throw std::logic_error("MATERIAL_PARAMETERS_INVALID");
    const glm::vec4 surface{s.metallic,s.roughness,static_cast<float>(s.mode),s.doubleSided?1.0F:0.0F};
    const glm::vec4 extras{s.normalScale,s.normalTexture.isValid()?1.0F:0.0F,static_cast<float>(s.toonBands),s.occlusion};
    const glm::vec4 emission{s.emissive,0};
    bgfx::setUniform(lightingUniforms[0],glm::value_ptr(surface));bgfx::setUniform(lightingUniforms[1],glm::value_ptr(extras));
    bgfx::setUniform(lightingUniforms[2],glm::value_ptr(emission));
    if(s.mode) {
        const auto determinant=glm::determinant(glm::mat3(world));
        if(!std::isfinite(determinant)||std::abs(determinant)<1e-12F)throw std::logic_error("MATERIAL_NORMAL_TRANSFORM_INVALID");
        const auto normal=glm::transpose(glm::inverse(world));bgfx::setUniform(skinWorldNormal,glm::value_ptr(normal));
    }
    const std::array textures{s.normalTexture,s.metallicRoughnessTexture,s.occlusionTexture,s.emissiveTexture};
    for(std::size_t i=0;i<textures.size();++i)bgfx::setTexture(static_cast<std::uint8_t>(i+1),lightingUniforms[i+9],materialTexture(textures[i]),0);
}
void Renderer::Implementation::bindLighting(const LightingFrame& frame,const glm::mat4& view,bool orthographic)
{
    iblMap=BGFX_INVALID_HANDLE;
    float atlasWidth=0.F;
    if (frame.iblTexture.isValid()) {
        const auto it=textures.find(frame.iblTexture);
        if (it==textures.end()) throw std::runtime_error("IBL_TEXTURE_MISSING: "+frame.iblTexture.toString());
        iblMap=it->second;
        if(frame.iblIntensity>0.F) {
            const auto filtered=environmentMaps.resolve(frame.iblTexture);
            if(bgfx::isValid(filtered)) {
                iblMap=filtered;
                atlasWidth=float(Assets::Ibl::defaultWidth);
            }
        }
    }
    const glm::vec4 ibl{bgfx::isValid(iblMap)?frame.iblIntensity:0.F,
        glm::radians(frame.iblRotationDegrees),linearTextures.contains(frame.iblTexture)?1.F:0.F,atlasWidth};
    bgfx::setUniform(iblParameters,glm::value_ptr(ibl));
    const glm::vec4 display{std::exp2(frame.display.exposureEV),
        frame.display.toneMapping == Scene::ToneMapping::Reinhard ? 1.0F : 0.0F, 0, 0};
    bgfx::setUniform(lightingUniforms[13],glm::value_ptr(display));
    const glm::vec4 ambient{frame.ambient,static_cast<float>(frame.count)},eye{glm::vec3(glm::inverse(view)[orthographic?2:3]),orthographic?1.0F:0.0F};
    bgfx::setUniform(lightingUniforms[3],glm::value_ptr(ambient));bgfx::setUniform(lightingUniforms[4],glm::value_ptr(eye));
    std::array<glm::vec4,directLightLimit> positions{},directions{},colors{},extras{};
    for(std::size_t i=0;i<frame.count;++i){const auto& light=frame.lights[i];
        positions[i]={light.position,light.range};directions[i]={light.direction,light.outerCos};
        colors[i]={light.color*light.intensity,static_cast<float>(light.type)};extras[i]={light.innerCos,0,0,0};}
    bgfx::setUniform(lightingUniforms[5],positions.data(),directLightLimit);bgfx::setUniform(lightingUniforms[6],directions.data(),directLightLimit);
    bgfx::setUniform(lightingUniforms[7],colors.data(),directLightLimit);bgfx::setUniform(lightingUniforms[8],extras.data(),directLightLimit);
}
void Renderer::Implementation::drawSky(bgfx::ViewId view,const Scene::SkySettings& sky,bool ortho,float aspect)
{
    const auto it=textures.find(sky.texture);
    if (it==textures.end()) return; // Editor preview while a texture is being resolved.
    if (bgfx::getAvailTransientVertexBuffer(3,spriteVertexLayout)<3)
        throw std::runtime_error("SKY_VERTEX_BUFFER_EXHAUSTED");
    bgfx::TransientVertexBuffer buffer;
    bgfx::allocTransientVertexBuffer(&buffer,3,spriteVertexLayout);
    constexpr SpriteVertex triangle[]={{-1,-1,0,0,0,0},{3,-1,0,0,0,0},{-1,3,0,0,0,0}};
    std::memcpy(buffer.data,triangle,sizeof(triangle));
    const glm::vec4 options{glm::radians(sky.rotationDegrees),ortho?1.F:0.F,aspect,linearTextures.contains(sky.texture)?2.F:1.F};
    bgfx::setUniform(spriteOptions,glm::value_ptr(options));
    bgfx::setVertexBuffer(0,&buffer);
    bgfx::setTexture(0,spriteTextureUniform,it->second,BGFX_SAMPLER_V_CLAMP);
    bgfx::setState(BGFX_STATE_WRITE_RGB|BGFX_STATE_WRITE_A);
    bgfx::submit(view,spriteProgram);
}

void Renderer::Implementation::releaseSun(bgfx::ViewId view)
{
    if (const auto it=sunTargets.find(view); it!=sunTargets.end()) {
        bgfx::resetView(sunBase+view);
        bgfx::destroy(it->second.buffer);
        sunTargets.erase(it);
    }
}

void Renderer::Implementation::resetSun(bgfx::ViewId view,bool active)
{
    if (!active) releaseSun(view);
    sunDepth=BGFX_INVALID_HANDLE;
    const glm::vec4 disabled{0};
    bgfx::setUniform(shadowParams,glm::value_ptr(disabled));
}

bgfx::ViewId Renderer::Implementation::beginSun(bgfx::ViewId view,const LightingFrame& frame,
    std::size_t index,const glm::mat4& cameraView)
{
    if (view>=sunBase || bgfx::getCaps()->limits.maxViews<2*sunBase)
        throw std::runtime_error("SHADOW_VIEW_LIMIT");
    if (!sunTargets.contains(view)) {
        const auto target=bgfx::createFrameBuffer(sunSize,sunSize,bgfx::TextureFormat::D32F,
            BGFX_TEXTURE_RT|BGFX_SAMPLER_POINT|BGFX_SAMPLER_U_CLAMP|BGFX_SAMPLER_V_CLAMP);
        if (!bgfx::isValid(target)) throw std::runtime_error("SHADOW_TARGET_FAILED");
        sunTargets.emplace(view,SunTarget{target});
    }
    std::array<bgfx::ViewId,2*sunBase> order;
    for (bgfx::ViewId i=0;i<sunBase;++i) { order[i]=sunBase+i; order[sunBase+i]=i; }
    bgfx::setViewOrder(0,static_cast<std::uint16_t>(order.size()),order.data());
    const auto id=static_cast<bgfx::ViewId>(sunBase+view);
    const auto direction=frame.lights[index].direction;
    const auto up=std::abs(direction.y)>.99F?glm::vec3(1,0,0):glm::vec3(0,1,0);
    const float radius=frame.shadows.distance;
    const glm::vec4 center=glm::inverse(cameraView)[3];
    const auto origin=glm::vec3(center);
    auto lightView=glm::lookAtRH(origin-direction*(2*radius),origin,up);
    const float texel=2*radius/sunSize;
    for (int i=0;i<2;++i) lightView[3][i]=std::round(lightView[3][i]/texel)*texel;
    const auto projection=glm::orthoRH_ZO(-radius,radius,-radius,radius,0.F,4*radius);
    auto& target=sunTargets.at(view);
    target.viewProjection=projection*lightView;
    target.center=center;
    bgfx::setViewName(id,"Directional shadow");
    bgfx::setViewFrameBuffer(id,target.buffer);
    bgfx::setViewRect(id,0,0,sunSize,sunSize);
    bgfx::setViewClear(id,BGFX_CLEAR_DEPTH,0,1.F,0);
    bgfx::setViewTransform(id,glm::value_ptr(lightView),glm::value_ptr(projection));
    bgfx::touch(id);
    return id;
}

void Renderer::Implementation::bindSun(bgfx::ViewId view,const LightingFrame& frame,std::size_t index)
{
    // bgfx sorts all shadow views ahead of the sequential color views.
    // Record the receiver uniforms with this view's draw, never with a caster.
    const auto& target=sunTargets.at(view);
    sunDepth=bgfx::getTexture(target.buffer);
    bgfx::setUniform(sunVP,glm::value_ptr(target.viewProjection));
    bgfx::setUniform(shadowCenter,glm::value_ptr(target.center));
    const glm::vec4 params{float(index+1),1.F/sunSize,frame.shadows.bias/(2*sunSize),frame.shadows.distance};
    bgfx::setUniform(shadowParams,glm::value_ptr(params));
}

bool Renderer::setMaterials(const std::map<Core::Uuid,Core::SurfaceMaterial>& input)
{
    if(!isInitialized()||input.size()>1024)return false;
    std::map<Core::Uuid,Assets::ModelMaterial> staged;
    for(const auto& [id,surface]:input) {
        if(!id.isValid()||!Core::validSurfaceMaterial(surface))return false;
        staged.emplace(id,Assets::surfaceModelMaterial(id,surface));
    }
    implementation_->materials.swap(staged);return true;
}
void Renderer::clearMaterials(){if(implementation_)implementation_->materials.clear();}
