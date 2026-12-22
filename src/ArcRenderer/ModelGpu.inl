// Included after Renderer::Implementation. Preparation is CPU-only; upload and
// model lifetime operations remain on the submission thread.
std::shared_ptr<const Assets::PreparedModelImages> Renderer::prepareModelImages(const Assets::ModelAsset& model)
{
    auto prepared=std::make_shared<Assets::PreparedModelImages>();prepared->model=model.id;prepared->sourceIdentity=&model;
    try {
        for(const auto& material:model.materials) {
            if(!Core::validSurfaceMaterial(Assets::modelSurface(material)))throw std::runtime_error("MATERIAL_PARAMETERS_INVALID");
            for(auto id:Core::surfaceTextures(Assets::modelSurface(material)))if(id.isValid()
                &&std::none_of(model.images.begin(),model.images.end(),[&](const auto& image){return image.id==id;}))
                throw std::runtime_error("MATERIAL_TEXTURE_MISSING");
        }
        bx::DefaultAllocator allocator;
        std::uint64_t decoded=0;
        for(const auto& image:model.images) {
            if(std::none_of(model.materials.begin(),model.materials.end(),[&](const auto& material){return Assets::materialUsesImage(material,image.id);} ))continue;
            if(image.encoded.empty()||image.encoded.size()>UINT32_MAX)throw std::runtime_error("Invalid encoded model image");
            const auto dimensions = Assets::readModelImageDimensions(image.encoded);
            const auto size = Assets::modelImageRgbaBytes(dimensions, decoded);
            bx::Error error;
            std::unique_ptr<bimg::ImageContainer,decltype(&bimg::imageFree)> data(
                bimg::imageParse(&allocator,image.encoded.data(),static_cast<unsigned>(image.encoded.size()),bimg::TextureFormat::RGBA8,&error),&bimg::imageFree);
            if(!error.isOk()||!data)throw std::runtime_error("Model image PNG/JPEG decoding failed");
            if (data->m_width != dimensions.width || data->m_height != dimensions.height || size > data->m_size)
                throw std::runtime_error("Decoded model image size does not match its header");
            decoded+=size;
            Assets::DecodedModelImage pixels;pixels.id=image.id;pixels.width=data->m_width;pixels.height=data->m_height;
            const auto* bytes=static_cast<const std::uint8_t*>(data->m_data);
            pixels.rgba.assign(bytes,bytes+static_cast<std::size_t>(size));
            prepared->images.push_back(std::move(pixels));
        }
    }catch(const std::exception& error){prepared->images.clear();prepared->error=error.what();}
    return prepared;
}
namespace
{
struct SkinVertex { Assets::ModelVertex vertex; glm::vec4 joints, weights; };
static_assert(sizeof(SkinVertex) == 64);

bool buildSkinBatches(const Assets::ModelMesh& mesh, const Animation::SkinnedMesh& skin,
    std::vector<SkinVertex>& vertices, std::vector<Assets::ModelIndex>& indices,
    std::vector<std::vector<SkinDrawBatch>>& batches, std::uint64_t& remainingBytes)
{
    constexpr auto unmapped = std::numeric_limits<Assets::ModelIndex>::max();
    std::array<int, Animation::MaxSkinJoints> slots;
    slots.fill(-1);
    std::vector<Assets::ModelIndex> remapped(mesh.vertices.size(), unmapped);
    std::vector<Assets::ModelIndex> touched;
    batches.resize(mesh.submeshes.size());
    const auto resetBatch = [&](const SkinDrawBatch& batch) {
        for (const auto joint : batch.joints) slots[joint] = -1;
        for (const auto vertex : touched) remapped[vertex] = unmapped;
        touched.clear();
    };
    for (std::size_t primitive = 0; primitive < mesh.submeshes.size(); ++primitive)
    {
        auto& output = batches[primitive];
        const auto& sub = mesh.submeshes[primitive];
        const auto end = sub.firstIndex + sub.indexCount;
        for (auto first = sub.firstIndex; first < end; first += 3)
        {
            // A triangle can use at most 3 vertices x 4 influences. Preserve
            // primitive/triangle order and cut only between whole triangles.
            std::array<std::uint16_t, 12> triangleJoints;
            std::size_t used = 0;
            for (auto i = first; i < first + 3; ++i) {
                const auto& weights = skin.influences[mesh.indices[i]];
                for (int k = 0; k < 4; ++k) {
                    const auto joint = weights.joints[k];
                    if (weights.weights[k] > 0 &&
                        std::find(triangleJoints.begin(), triangleJoints.begin() + used, joint) == triangleJoints.begin() + used)
                        triangleJoints[used++] = joint;
                }
            }
            const auto newJoints = std::count_if(triangleJoints.begin(), triangleJoints.begin() + used,
                [&](auto joint) { return slots[joint] < 0; });
            if (output.empty() || output.back().joints.size() + newJoints > skinDrawJointLimit) {
                if (!output.empty()) resetBatch(output.back());
                output.push_back({static_cast<std::uint32_t>(indices.size()), 0, {}});
            }
            auto& batch = output.back();
            for (std::size_t j = 0; j < used; ++j) {
                const auto joint = triangleJoints[j];
                if (slots[joint] < 0) {
                    slots[joint] = static_cast<int>(batch.joints.size());
                    batch.joints.push_back(joint);
                }
            }
            for (auto i = first; i < first + 3; ++i) {
                const auto original = mesh.indices[i];
                auto& mapped = remapped[original];
                if (mapped == unmapped) {
                    if (remainingBytes < sizeof(SkinVertex)) return false;
                    remainingBytes -= sizeof(SkinVertex);
                    const auto& weights = skin.influences[original];
                    glm::vec4 jointSlots(0);
                    for (int j = 0; j < 4; ++j)
                        if (weights.weights[j] > 0) jointSlots[j] = static_cast<float>(slots[weights.joints[j]]);
                    mapped = static_cast<Assets::ModelIndex>(vertices.size());
                    touched.push_back(original);
                    vertices.push_back({mesh.vertices[original], jointSlots, weights.weights});
                }
                if (remainingBytes < sizeof(Assets::ModelIndex)) return false;
                remainingBytes -= sizeof(Assets::ModelIndex);
                indices.push_back(mapped);
            }
            batch.indexCount += 3;
        }
        if (!output.empty()) resetBatch(output.back());
    }
    return !indices.empty();
}
}

bool Renderer::setModel(const Assets::ModelAsset& model)
{
    if(!isInitialized())return false;
    return setPreparedModel(model,prepareModelImages(model));
}
bool Renderer::setPreparedModel(const Assets::ModelAsset& model,
    std::shared_ptr<const Assets::PreparedModelImages> images)
{
    if(!isInitialized()||!model.id.isValid()||model.meshes.empty()){spdlog::error("Model {} has no usable geometry or renderer",model.id.toString());return false;}
    if(!(bgfx::getCaps()->supported&BGFX_CAPS_INDEX32)){spdlog::error("GPU does not support model uint32 indices");return false;}
    if(!images||images->model!=model.id||images->sourceIdentity!=&model||!images->error.empty()) {
        spdlog::error("Model image preparation unavailable or stale");return false;
    }
    for(const auto& material:model.materials)if(!Core::validSurfaceMaterial(Assets::modelSurface(material)))return false;
    std::size_t expected=0;std::set<Core::Uuid> imageIds;
    for(const auto& source:model.images) {
        if(std::none_of(model.materials.begin(),model.materials.end(),[&](const auto& material){return Assets::materialUsesImage(material,source.id);} ))continue;
        if(expected>=images->images.size()||images->images[expected].id!=source.id||!imageIds.insert(source.id).second)return false;
        ++expected;
    }
    if(expected!=images->images.size())return false;
    const auto* profileFlag=std::getenv("ARC_RENDERER_PROFILE_MODEL");
    const bool profile=profileFlag&&std::string_view(profileFlag)=="1";
    using Clock=std::chrono::steady_clock;
    const auto start=profile?Clock::now():Clock::time_point{};
    double validationUs=0,bufferUs=0,decodeUs=0;
    auto staged=std::make_unique<Implementation::GpuModel>();staged->asset.id=model.id;staged->asset.materials=model.materials;
    staged->asset.skeletons=model.skeletons;staged->asset.skinnedMeshes=model.skinnedMeshes;
    if(!model.skinnedMeshes.empty()&&(!bgfx::isValid(implementation_->skinProgram)||!bgfx::isValid(implementation_->skinMatrices)||!bgfx::isValid(implementation_->skinNormals)||!bgfx::isValid(implementation_->skinWorldNormal)))return false;
    staged->asset.meshes.reserve(model.meshes.size()+model.skinnedMeshes.size());staged->meshes.reserve(model.meshes.size()+model.skinnedMeshes.size());
    for(const auto& source:model.meshes){Assets::ModelMesh descriptor;descriptor.id=source.id;descriptor.bounds=source.bounds;descriptor.submeshes=source.submeshes;staged->asset.meshes.push_back(std::move(descriptor));}
    for(const auto& mesh:model.meshes) {
        const auto validateStart=profile?Clock::now():Clock::time_point{};
        if(!mesh.id.isValid()||mesh.vertices.empty()||mesh.indices.empty())return false;
        // max_element unwraps checked STL iterators once and can use the
        // library's vectorized scan. Checking the maximum validates every index.
        if(*std::max_element(mesh.indices.begin(),mesh.indices.end())>=mesh.vertices.size())return false;
        for(const auto& sub:mesh.submeshes)if(sub.firstIndex>mesh.indices.size()||sub.indexCount>mesh.indices.size()-sub.firstIndex||sub.indexCount%3||sub.materialSlot>=model.materials.size())return false;
        if(mesh.vertices.size()>UINT32_MAX/sizeof(Assets::ModelVertex)||mesh.indices.size()>UINT32_MAX/4)return false;
        const auto bufferStart=profile?Clock::now():Clock::time_point{};
        Implementation::GpuMesh gpu;
        if(implementation_->embeddedMode) gpu.picking=EditorMeshGeometry::create(mesh);
        gpu.vertices=bgfx::createVertexBuffer(bgfx::copy(mesh.vertices.data(),static_cast<unsigned>(mesh.vertices.size()*sizeof(Assets::ModelVertex))),implementation_->meshLayout);
        gpu.indices=bgfx::createIndexBuffer(bgfx::copy(mesh.indices.data(),static_cast<unsigned>(mesh.indices.size()*4)),BGFX_BUFFER_INDEX32);
        staged->meshes.push_back(gpu);
        if(!bgfx::isValid(gpu.vertices)||!bgfx::isValid(gpu.indices)){spdlog::error("Model {} GPU buffer creation failed",model.id.toString());return false;}
        if(profile){validationUs+=std::chrono::duration<double,std::micro>(bufferStart-validateStart).count();bufferUs+=std::chrono::duration<double,std::micro>(Clock::now()-bufferStart).count();}
    }
    std::uint64_t remainingBatchBytes = Assets::ModelMaxResolvedBytes;
    for(std::size_t k=0;k<model.skinnedMeshes.size();++k){
        const auto& binding=model.skinnedMeshes[k];const auto base=std::ranges::find(model.meshes,binding.mesh,&Assets::ModelMesh::id);
        const auto skeleton=std::ranges::find(model.skeletons,binding.skeleton,&Animation::Skeleton::id);
        if(base==model.meshes.end()||skeleton==model.skeletons.end()||base->vertices.size()!=binding.influences.size())return false;
        Animation::SkinningPalette reference;std::string error;
        const auto referencePose = Animation::referencePose(*skeleton);
        if(!Animation::skinningPalette(*skeleton,binding,referencePose,reference,error))return false;
        for(const auto& w:binding.influences){float total=0;
            for(int j=0;j<4;++j){if(w.joints[j]>=skeleton->joints.size()||!std::isfinite(w.weights[j])||w.weights[j]<0)return false;total+=w.weights[j];}
            if(std::abs(total-1)>1e-4F)return false;
        }
        std::vector<SkinVertex> vertices;
        std::vector<Assets::ModelIndex> indices;
        Implementation::GpuMesh gpu;
        gpu.skin=static_cast<int>(k);
        if (skeleton->joints.size() > skinDrawJointLimit) {
            if (!buildSkinBatches(*base, binding, vertices, indices, gpu.skinBatches, remainingBatchBytes)) {
                spdlog::error("Model {} has empty or oversized expanded skin geometry", model.id.toString());
                return false;
            }
        } else {
            vertices.reserve(base->vertices.size());
            for (std::size_t i = 0; i < base->vertices.size(); ++i) {
                const auto& w = binding.influences[i];
                vertices.push_back({base->vertices[i], glm::vec4(w.joints[0],w.joints[1],w.joints[2],w.joints[3]), w.weights});
            }
            gpu.ownsIndices = false;
            gpu.indices = staged->meshes[base-model.meshes.begin()].indices;
        }
        if(vertices.size()>UINT32_MAX/sizeof(SkinVertex))return false;
        gpu.skeletonRevision=referencePose.revision;
        gpu.referencePalette=std::make_shared<const Animation::SkinningPalette>(std::move(reference));
        gpu.vertices=bgfx::createVertexBuffer(bgfx::copy(vertices.data(),static_cast<unsigned>(vertices.size()*sizeof(SkinVertex))),implementation_->skinLayout);
        if (gpu.ownsIndices)
            gpu.indices = bgfx::createIndexBuffer(bgfx::copy(indices.data(), static_cast<unsigned>(indices.size()*sizeof(Assets::ModelIndex))), BGFX_BUFFER_INDEX32);
        staged->meshes.push_back(std::move(gpu));
        const auto& uploaded = staged->meshes.back();
        if (!bgfx::isValid(uploaded.vertices) || !bgfx::isValid(uploaded.indices)) return false;
        Assets::ModelMesh descriptor;descriptor.id=binding.id;descriptor.bounds=uploaded.referencePalette->bounds;descriptor.submeshes=base->submeshes;staged->asset.meshes.push_back(std::move(descriptor));
        // Influences are now owned by immutable GPU buffers; keep only small
        // bounds/binding descriptors and skeleton data on the submission side.
        staged->asset.skinnedMeshes[k].influences.clear();
    }
    std::uint64_t decoded=0;
    for(const auto& image:images->images) {
        std::uint64_t size;
        try {
            size = Assets::modelImageRgbaBytes({image.width, image.height}, decoded);
        } catch (const std::exception& error) {
            spdlog::error("Model {}: {}", model.id.toString(), error.what());
            return false;
        }
        if(size!=image.rgba.size()
            ||image.width>bgfx::getCaps()->limits.maxTextureSize||image.height>bgfx::getCaps()->limits.maxTextureSize)return false;
        decoded+=size;
        // bgfx consumes this immutable storage asynchronously; the callback can
        // run on any thread and retains it through consumption/shutdown.
        auto* owner=new std::shared_ptr<const Assets::PreparedModelImages>(images);
        const auto* memory=bgfx::makeRef(image.rgba.data(),static_cast<unsigned>(size),
            [](void*,void* user){delete static_cast<std::shared_ptr<const Assets::PreparedModelImages>*>(user);},owner);
        auto texture=bgfx::createTexture2D(static_cast<std::uint16_t>(image.width),static_cast<std::uint16_t>(image.height),false,1,bgfx::TextureFormat::RGBA8,0,memory);
        if(!bgfx::isValid(texture)){spdlog::error("Model {} GPU texture creation failed",model.id.toString());return false;}staged->images.emplace(image.id,texture);
    }
    implementation_->models[model.id]=std::move(staged);
    // All views must render again after model replacement. Failed uploads do
    // not invalidate the still-resident old model or its submitted bounds.
    implementation_->submittedBounds.clear();
    if(profile)spdlog::info("Model GPU preparation: validation-us={} buffer-us={} decode-us={} total-us={}",validationUs,bufferUs,decodeUs,std::chrono::duration<double,std::micro>(Clock::now()-start).count());
    return true;
}
void Renderer::removeModel(Core::Uuid id) {if(implementation_&&implementation_->models.erase(id))implementation_->submittedBounds.clear();}
void Renderer::clearModels() {if(implementation_){implementation_->submittedBounds.clear();implementation_->models.clear();}}
bool Renderer::hasModel(Core::Uuid id) const noexcept {return implementation_&&implementation_->models.contains(id);}
std::optional<MeshBoundsSnapshot> Renderer::referenceMeshBounds(Core::Uuid mesh,const glm::mat4& entityWorld) const
{
    if(!isInitialized())return {};
    for(const auto& [id,model]:implementation_->models)
        for(std::size_t index=0;index<model->asset.meshes.size();++index){
            const auto& descriptor=model->asset.meshes[index];if(descriptor.id!=mesh)continue;
            const auto& palette=model->meshes[index].referencePalette;
            const auto local=palette?palette->bounds:descriptor.bounds;
            const auto world=palette?entityWorld*palette->meshDelta:entityWorld;
            if(auto bounds=transformedMeshBounds(local,world))return MeshBoundsSnapshot{id,mesh,local,world,*bounds};
            return {};
        }
    return {};
}
std::optional<MeshBoundsSnapshot> Renderer::submittedMeshBounds(ViewportId viewport,Core::Uuid entity) const
{
    if(!isInitialized())return {};
    const auto view=implementation_->submittedBounds.find(viewport);
    if(view==implementation_->submittedBounds.end()||!view->second.valid)return {};
    const auto found=view->second.entities.find(entity);
    return found==view->second.entities.end()?std::nullopt:std::optional<MeshBoundsSnapshot>{found->second};
}
void Renderer::setSkinningNormalDebug(bool enabled){if(implementation_)implementation_->skinningNormalDebug=enabled;}
