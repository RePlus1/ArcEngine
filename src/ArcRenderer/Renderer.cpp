#include <Arc/Core/DiagnosticPath.h>
#include <Arc/Core/AtomicFile.h>
#include <sstream>
#include <Arc/Renderer/Renderer.h>
#include <Arc/Renderer/Screenshot.h>
#include <Arc/Assets/IblCache.h>
#include "../ArcAssets/IblPrefilter.h"
#include <future>
#include "EntityIconAtlas.h"
#include <Arc/Assets/BuiltinPrimitives.h>
#include <Arc/Renderer/RenderSnapshot.h>
#include <Arc/Renderer/SpriteUv.h>
#include <Arc/Renderer/EditorGrid.h>
#include <Arc/Renderer/PhysicsDebugDraw.h>
#include <Arc/Renderer/GizmoOverlay.h>
#include <Arc/Renderer/OverlayPass.h>
#include <Arc/Assets/Model.h>
#include <Arc/Renderer/EditorMeshGeometry.h>
#include <Arc/Assets/ModelImageBudget.h>
#include <bimg/decode.h>
#include <bx/allocator.h>
#include <bx/error.h>
#include <Arc/Scene/TransformGizmo.h>
#include <Arc/Scene/Scene.h>
#include <Arc/Runtime/GameUi.h>
#include <Arc/Core/Path.h>

#include <bgfx/bgfx.h>
#include <bgfx/platform.h>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/packing.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <spdlog/spdlog.h>

#include <array>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <deque>
#include <set>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>
#include <cstdlib>
#include <cstdarg>
#include <chrono>

#include "Screenshot.inl"

namespace Arc::Rendering::Screenshot
{
static void request(bgfx::FrameBufferHandle buffer,unsigned view,unsigned frame,const std::string& label)
{
    const auto name=queueRequest(view,frame,label);
    if(!name.empty())bgfx::requestScreenShot(buffer,name.c_str());
}
}

namespace Arc::Rendering
{
namespace
{
constexpr bgfx::ViewId mainView = 0;
// Keep in sync with the per-draw arrays in vs_skinned_mesh.sc.
constexpr std::size_t skinDrawJointLimit = 64;
struct SkinDrawBatch
{
    std::uint32_t firstIndex = 0, indexCount = 0;
    std::vector<std::uint16_t> joints;
};
constexpr std::uint32_t clearColor = 0x20252bff;

struct PositionColorVertex
{
    float x;
    float y;
    float z;
    std::uint32_t color;
};

constexpr std::array triangleVertices{
    PositionColorVertex{0.0F, 0.55F, 0.0F, 0xff0000ff},
    PositionColorVertex{-0.55F, -0.55F, 0.0F, 0xff00ff00},
    PositionColorVertex{0.55F, -0.55F, 0.0F, 0xffff0000},
};

struct SpriteCorner
{
    float x;
    float y;
    float z;
    float u;
    float v;
};

using SpriteVertex = OverlayVertex;

struct RenderQuad
{
    glm::mat4 model{1.0F};
    glm::vec4 color{1.0F};
    Core::Uuid texture;
    std::uint64_t state = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_BLEND_ALPHA | BGFX_STATE_MSAA;
    float cutoff = 0;
    int category=4;
    float depth=0;
    const PhysicsDebugQuad* geometry=nullptr;
    glm::vec4 uvRect{0,0,1,1};
    std::optional<Core::SurfaceMaterial> surface;
    bool receiveShadows=true;
};

constexpr std::array spriteCorners{
    SpriteCorner{-0.5F, -0.5F, 0.0F, 0.0F, 1.0F},
    SpriteCorner{0.5F, -0.5F, 0.0F, 1.0F, 1.0F},
    SpriteCorner{0.5F, 0.5F, 0.0F, 1.0F, 0.0F},
    SpriteCorner{-0.5F, 0.5F, 0.0F, 0.0F, 0.0F},
};

constexpr std::array<std::uint16_t, 6> spriteIndices{0, 1, 2, 0, 2, 3};
constexpr std::array<std::uint8_t, 4> whiteTexturePixel{255, 255, 255, 255};
constexpr std::size_t maximumSpritesPerBatch = 16383;

std::uint32_t packColor(const glm::vec4& color)
{
    const auto channel = [](const float value) {
        return static_cast<std::uint32_t>(std::clamp(value, 0.0F, 1.0F) * 255.0F + 0.5F);
    };
    return (channel(color.r) << 24U)
        | (channel(color.g) << 16U)
        | (channel(color.b) << 8U)
        | channel(color.a);
}

std::uint32_t packVertexColor(const glm::vec4& color)
{
    const auto channel = [](const float value) {
        return static_cast<std::uint32_t>(std::clamp(value, 0.0F, 1.0F) * 255.0F + 0.5F);
    };
    return (channel(color.a) << 24U)
        | (channel(color.b) << 16U)
        | (channel(color.g) << 8U)
        | channel(color.r);
}

bgfx::ShaderHandle loadShader(const std::filesystem::path& path)
{
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    if (!stream)
    {
        spdlog::error("Unable to open shader: {}", path.string());
        return BGFX_INVALID_HANDLE;
    }

    const std::streamsize size = stream.tellg();
    if (size <= 0)
    {
        spdlog::error("Shader is empty: {}", path.string());
        return BGFX_INVALID_HANDLE;
    }

    stream.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!stream.read(reinterpret_cast<char*>(bytes.data()), size))
    {
        spdlog::error("Unable to read shader: {}", path.string());
        return BGFX_INVALID_HANDLE;
    }

    const bgfx::Memory* memory = bgfx::alloc(static_cast<std::uint32_t>(bytes.size() + 1));
    std::memcpy(memory->data, bytes.data(), bytes.size());
    memory->data[bytes.size()] = 0;
    return bgfx::createShader(memory);
}
}

#include "EnvironmentMaps.inl"

struct Renderer::Implementation
{
    // Opt-in acceptance capture. Default production bgfx callbacks remain unchanged.
    struct CaptureCallback final : bgfx::CallbackI {
        void fatal(const char*,uint16_t,bgfx::Fatal::Enum code,const char* message) override {
            spdlog::critical("bgfx: {}",message);if(code!=bgfx::Fatal::DebugCheck)std::abort();
        }
        void traceVargs(const char*,uint16_t,const char*,va_list) override {}
        void profilerBegin(const char*,uint32_t,const char*,uint16_t) override {}
        void profilerBeginLiteral(const char*,uint32_t,const char*,uint16_t) override {}
        void profilerEnd() override {}
        uint32_t cacheReadSize(uint64_t) override {return 0;}
        bool cacheRead(uint64_t,void*,uint32_t) override {return false;}
        void cacheWrite(uint64_t,const void*,uint32_t) override {}
        void screenShot(const char* path,uint32_t width,uint32_t height,uint32_t pitch,const void* data,uint32_t size,bool flip) override {
            static_cast<void>(Screenshot::save(Screenshot::session.dir,path,width,height,pitch,data,size,flip));
        }
        void captureBegin(uint32_t,uint32_t,uint32_t,bgfx::TextureFormat::Enum,bool) override {}
        void captureEnd() override {}
        void captureFrame(const void*,uint32_t) override {}
    } captureCallback;
    std::filesystem::path captureDirectory;
    std::map<ViewportId,uint32_t> captureFrames;
    std::map<ViewportId,int> captureProjection;
    std::set<std::pair<ViewportId,int>> capturedGizmoTools;
    std::map<ViewportId,int> captureGameFrames;
    std::set<ViewportId> capturedGameViews;
    std::set<std::pair<ViewportId,int>> capturedMarquees, capturedClearedMarquees;
    std::map<ViewportId,int> previousMarquees;
    std::set<ViewportId> capturedPhysicsViews;
    std::map<ViewportId,std::size_t> physicsCaptureFrames;
    std::ofstream frameMetrics;
    Core::FrameProfiler profiler;
    std::filesystem::path profileOutput;
    std::chrono::steady_clock::time_point metricsStart;
    bool metricsStarted=false;
    std::uint64_t metricsFrame=0;
    std::string lastTransformError;
    RenderSnapshotBuffer snapshots;
    std::vector<PreparedSprite> preparedSprites;
    bool publish(const Scene::Scene& scene, Core::Uuid selected,
        std::span<const Animation::SkinPoseOverride> poses, std::span<const Physics::DebugLine> lines,
        std::span<const Runtime::UiQuad> ui = {}, bool requireCamera = false,
        const Scene::ViewportFilter* filter = nullptr);
    std::set<std::string> modelDiagnostics;
    struct EmbeddedView
    {
        void* nativeWindow = nullptr;
        bgfx::FrameBufferHandle frameBuffer = BGFX_INVALID_HANDLE;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
    };

    std::uint32_t resetFlags = BGFX_RESET_NONE;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    bgfx::VertexBufferHandle diagnosticVertexBuffer = BGFX_INVALID_HANDLE;
    bgfx::ProgramHandle diagnosticProgram = BGFX_INVALID_HANDLE;
    struct GpuMesh
    {
        bgfx::VertexBufferHandle vertices = BGFX_INVALID_HANDLE;
        bgfx::IndexBufferHandle indices = BGFX_INVALID_HANDLE;
        int skin = -1;
        bool ownsIndices = true;
        std::shared_ptr<const EditorMeshGeometry> picking;
        std::shared_ptr<const Animation::SkinningPalette> referencePalette;
        std::uint64_t skeletonRevision = 0;
        std::vector<std::vector<SkinDrawBatch>> skinBatches;
    };
    struct GpuModel {
        Assets::ModelAsset asset;std::vector<GpuMesh> meshes;
        std::unordered_map<Core::Uuid,bgfx::TextureHandle> images;
        ~GpuModel(){for(auto& m:meshes){if(bgfx::isValid(m.vertices))bgfx::destroy(m.vertices);if(m.ownsIndices&&bgfx::isValid(m.indices))bgfx::destroy(m.indices);}for(auto [id,h]:images)if(bgfx::isValid(h))bgfx::destroy(h);}
    };
    std::unordered_map<Core::Uuid,std::unique_ptr<GpuModel>> models;
    std::map<Core::Uuid,Assets::ModelMaterial> materials;
    std::array<bgfx::UniformHandle,14> lightingUniforms=[] {
        std::array<bgfx::UniformHandle,14> handles;handles.fill(BGFX_INVALID_HANDLE);return handles;}();
    // D3D11 view IDs 0..63 are scene views, 64..127 are their depth passes, 128+ are overlays.
    static constexpr bgfx::ViewId sunBase=64;
    static constexpr std::uint16_t sunSize=1024;
    struct SunTarget {
        bgfx::FrameBufferHandle buffer;
        glm::mat4 viewProjection{1.F};
        glm::vec4 center{0.F};
    };
    std::map<bgfx::ViewId,SunTarget> sunTargets;
    bgfx::UniformHandle sunSampler=BGFX_INVALID_HANDLE, sunVP=BGFX_INVALID_HANDLE;
    bgfx::UniformHandle shadowParams=BGFX_INVALID_HANDLE, shadowCenter=BGFX_INVALID_HANDLE;
    bgfx::TextureHandle sunDepth=BGFX_INVALID_HANDLE;
    bgfx::UniformHandle iblSampler=BGFX_INVALID_HANDLE, iblParameters=BGFX_INVALID_HANDLE;
    EnvironmentMaps environmentMaps;
    bgfx::TextureHandle iblMap=BGFX_INVALID_HANDLE;
    void drawSky(bgfx::ViewId,const Scene::SkySettings&,bool,float);
    void releaseSun(bgfx::ViewId);
    void resetSun(bgfx::ViewId,bool);
    bgfx::ViewId beginSun(bgfx::ViewId,const LightingFrame&,std::size_t,const glm::mat4&);
    void bindSun(bgfx::ViewId,const LightingFrame&,std::size_t);
    bool createLighting();
    void destroyLighting();
    void bindLighting(const LightingFrame&,const glm::mat4&,bool orthographic);
    void bindSurface(const Core::SurfaceMaterial&,const glm::mat4&);
    void resetSurface();
    bgfx::TextureHandle materialTexture(Core::Uuid) const;
    const Assets::ModelMaterial* material(Core::Uuid) const;
    struct ViewMeshBounds {
        bool valid=false;
        std::unordered_map<Core::Uuid,MeshBoundsSnapshot> entities;
    };
    std::map<ViewportId,ViewMeshBounds> submittedBounds;
    void clearSubmittedBounds(ViewportId viewport) {
        if(auto found=submittedBounds.find(viewport);found!=submittedBounds.end()){
            found->second.valid=false;found->second.entities.clear();
        }
    }
    bgfx::VertexLayout meshLayout;
    bgfx::ProgramHandle meshProgram=BGFX_INVALID_HANDLE,skinProgram=BGFX_INVALID_HANDLE;
    bgfx::VertexLayout skinLayout;
    bgfx::UniformHandle skinMatrices=BGFX_INVALID_HANDLE,skinNormals=BGFX_INVALID_HANDLE,skinWorldNormal=BGFX_INVALID_HANDLE;
    bool skinningNormalDebug=false;
    bgfx::UniformHandle meshColor=BGFX_INVALID_HANDLE,meshOptions=BGFX_INVALID_HANDLE;
    bgfx::VertexLayout spriteVertexLayout;
    bgfx::ProgramHandle spriteProgram = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle spriteTextureUniform = BGFX_INVALID_HANDLE;
    bgfx::UniformHandle spriteOptions = BGFX_INVALID_HANDLE;
    bgfx::TextureHandle whiteTexture = BGFX_INVALID_HANDLE;
    std::unordered_map<Core::Uuid, bgfx::TextureHandle> textures;
    std::map<unsigned, bgfx::TextureHandle> iconAtlases;
    std::set<Core::Uuid> linearTextures;
    std::map<ViewportId, EmbeddedView> embeddedViews;
    bool embeddedMode = false;
    bool initialized = false;
};

#include "ModelGpu.inl"
#include "EditorEntityIcons.inl"
#include "LightingGpu.inl"

Renderer::Renderer() = default;

bool Renderer::Implementation::publish(
    const Scene::Scene& scene, Core::Uuid selected, std::span<const Animation::SkinPoseOverride> poses,
    std::span<const Physics::DebugLine> lines, std::span<const Runtime::UiQuad> ui, bool requireCamera,
    const Scene::ViewportFilter* filter)
{
    profiler.beginFrame();
    Core::FrameProfileBinding binding(profiler);
    Core::FrameStageScope capture(&profiler, Core::FrameStage::Snapshot);
    try
    {
        auto writer = snapshots.tryWrite();
        if (!writer) return false;
        writer->frame().capture(scene, selected, poses, lines, ui, requireCamera, filter);
        lastTransformError.clear();
        return writer->publish();
    }
    catch (const std::logic_error& error)
    {
        if (lastTransformError != error.what())
            spdlog::error("Scene '{}' world matrix synchronization failed: {}", scene.name(), error.what());
        lastTransformError = error.what();
        snapshots.invalidate();
        return false;
    }
}

Renderer::~Renderer()
{
    shutdown();
}

bool Renderer::initialize(const RendererConfig& config)
{
    if (implementation_ && implementation_->initialized)
    {
        spdlog::warn("ArcRenderer initialization requested more than once");
        return true;
    }

    if (config.nativeWindow == nullptr || config.width == 0 || config.height == 0)
    {
        spdlog::error("ArcRenderer received an invalid native window or backbuffer size");
        return false;
    }

    if (config.shaderDirectory.empty())
    {
        spdlog::error("ArcRenderer received an empty shader directory");
        return false;
    }

    implementation_ = std::make_unique<Implementation>();
    const char* profileFlag = std::getenv("ARC_FRAME_PROFILING");
    implementation_->profiler.configure(config.frameProfiling || (profileFlag && std::string_view(profileFlag) == "1"));
    if (const char* file = std::getenv("ARC_FRAME_PROFILE_FILE")) {
        const auto path = Core::pathFromUtf8(file);
        if (Arc::Core::newDiagnosticPath(path)) {
            implementation_->profileOutput = path;
            implementation_->profiler.configure(true);
        }
    }
    implementation_->resetFlags = config.vsync ? BGFX_RESET_VSYNC : BGFX_RESET_NONE;
    implementation_->width = config.width;
    implementation_->height = config.height;
    if(const char* directory=std::getenv("ARC_SCREENSHOT_DIR");directory && *directory) {
        const auto path=Core::pathFromUtf8(directory);
        if(Screenshot::begin(path,config.width,config.height))implementation_->captureDirectory=path;
    }
    if(const char* file=std::getenv("ARC_RENDER_METRICS_FILE")) {
        const auto path=Core::pathFromUtf8(file);
        if(Arc::Core::newDiagnosticPath(path)) {
            implementation_->frameMetrics.open(path);
            implementation_->frameMetrics<<"frame,submission_wall_us,bgfx_cpu_submit_us,gpu_frame,gpu_us,gpu_memory_bytes,gpu_budget_bytes,texture_estimate_bytes,render_target_estimate_bytes,draw_calls,triangles\n";
        }
    }

    bgfx::Init initialization;
    // All bgfx submission uses the owning render thread/default encoder.
    // Resource workers only decode immutable CPU data; they never submit.
    initialization.limits.maxEncoders = 1;
    initialization.profile=implementation_->frameMetrics.is_open() || implementation_->profiler.enabled();
    if(!implementation_->captureDirectory.empty())initialization.callback=&implementation_->captureCallback;
    initialization.type = bgfx::RendererType::Direct3D11;
    initialization.vendorId = BGFX_PCI_ID_NONE;
    initialization.platformData.nwh = config.nativeWindow;
    initialization.resolution.width = config.embeddedMode ? 1 : config.width;
    initialization.resolution.height = config.embeddedMode ? 1 : config.height;
    initialization.resolution.reset = implementation_->resetFlags;

    if (config.singleThreaded)
    {
        bgfx::renderFrame();
    }

    const auto* startupFlag=std::getenv("ARC_RENDERER_PROFILE_STARTUP");
    const bool profileStartup=startupFlag&&std::string_view(startupFlag)=="1";
    const auto backendStart=profileStartup?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
    if (!bgfx::init(initialization))
    {
        spdlog::error("Failed to initialize bgfx with the Direct3D 11 backend");
        return false;
    }

    const auto backendReady=profileStartup?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
    implementation_->initialized = true;
    implementation_->embeddedMode = config.embeddedMode;

    if (!implementation_->embeddedMode)
    {
        bgfx::setViewName(mainView, "ArcEngine Main View");
        bgfx::setViewClear(mainView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, clearColor, 1.0F, 0);
        bgfx::setViewRect(
            mainView,
            0,
            0,
            static_cast<std::uint16_t>(std::min(config.width, 65535U)),
            static_cast<std::uint16_t>(std::min(config.height, 65535U)));
    }

    bgfx::VertexLayout vertexLayout;
    vertexLayout.begin()
        .add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
        .end();

    implementation_->diagnosticVertexBuffer = bgfx::createVertexBuffer(
        bgfx::copy(triangleVertices.data(), sizeof(triangleVertices)),
        vertexLayout);

    const std::filesystem::path shaderDirectory = Core::pathFromUtf8(config.shaderDirectory);
    const bgfx::ShaderHandle vertexShader = loadShader(shaderDirectory / "vs_triangle.bin");
    const bgfx::ShaderHandle fragmentShader = loadShader(shaderDirectory / "fs_triangle.bin");

    if (!bgfx::isValid(implementation_->diagnosticVertexBuffer)
        || !bgfx::isValid(vertexShader)
        || !bgfx::isValid(fragmentShader))
    {
        if (bgfx::isValid(vertexShader))
        {
            bgfx::destroy(vertexShader);
        }
        if (bgfx::isValid(fragmentShader))
        {
            bgfx::destroy(fragmentShader);
        }
        spdlog::error("ArcRenderer failed to create triangle resources");
        shutdown();
        return false;
    }

    implementation_->diagnosticProgram = bgfx::createProgram(vertexShader, fragmentShader, true);
    if (!bgfx::isValid(implementation_->diagnosticProgram))
    {
        spdlog::error("ArcRenderer failed to link the triangle shader program");
        shutdown();
        return false;
    }

    implementation_->meshLayout.begin().add(bgfx::Attrib::Position,3,bgfx::AttribType::Float)
        .add(bgfx::Attrib::Normal,3,bgfx::AttribType::Float).add(bgfx::Attrib::TexCoord0,2,bgfx::AttribType::Float).end();
    const auto meshVS=loadShader(shaderDirectory/"vs_mesh.bin"),meshFS=loadShader(shaderDirectory/"fs_mesh.bin");
    if(!bgfx::isValid(meshVS)||!bgfx::isValid(meshFS)){
        if(bgfx::isValid(meshVS))bgfx::destroy(meshVS);if(bgfx::isValid(meshFS))bgfx::destroy(meshFS);
        spdlog::error("Mesh shaders are unavailable");shutdown();return false;
    }
    implementation_->meshProgram=bgfx::createProgram(meshVS,meshFS,true);
    implementation_->skinLayout.begin().add(bgfx::Attrib::Position,3,bgfx::AttribType::Float).add(bgfx::Attrib::Normal,3,bgfx::AttribType::Float).add(bgfx::Attrib::TexCoord0,2,bgfx::AttribType::Float).add(bgfx::Attrib::Indices,4,bgfx::AttribType::Float).add(bgfx::Attrib::Weight,4,bgfx::AttribType::Float).end();
    if(std::filesystem::is_regular_file(shaderDirectory/"vs_skinned_mesh.bin")&&std::filesystem::is_regular_file(shaderDirectory/"fs_skinned_mesh.bin")){
        const auto vs=loadShader(shaderDirectory/"vs_skinned_mesh.bin"),fs=loadShader(shaderDirectory/"fs_skinned_mesh.bin");
        if(bgfx::isValid(vs)&&bgfx::isValid(fs))implementation_->skinProgram=bgfx::createProgram(vs,fs,true);
        else{if(bgfx::isValid(vs))bgfx::destroy(vs);if(bgfx::isValid(fs))bgfx::destroy(fs);}
    }
    implementation_->skinMatrices=bgfx::createUniform("u_skinMatrices",bgfx::UniformType::Mat4,skinDrawJointLimit);
    implementation_->skinNormals=bgfx::createUniform("u_skinNormals",bgfx::UniformType::Mat4,skinDrawJointLimit);
    implementation_->skinWorldNormal=bgfx::createUniform("u_skinWorldNormal",bgfx::UniformType::Mat4);
    implementation_->meshColor=bgfx::createUniform("u_meshColor",bgfx::UniformType::Vec4);
    implementation_->meshOptions=bgfx::createUniform("u_meshOptions",bgfx::UniformType::Vec4);
    if(!bgfx::isValid(implementation_->meshProgram)||!bgfx::isValid(implementation_->meshColor)||!bgfx::isValid(implementation_->meshOptions)){shutdown();return false;}
    implementation_->spriteVertexLayout.begin()
        .add(bgfx::Attrib::Position, 3, bgfx::AttribType::Float)
        .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
        .end();
    implementation_->spriteOptions = bgfx::createUniform("u_spriteOptions", bgfx::UniformType::Vec4);
    implementation_->spriteTextureUniform = bgfx::createUniform(
        "s_spriteTexture",
        bgfx::UniformType::Sampler);
    implementation_->whiteTexture = bgfx::createTexture2D(
        1,
        1,
        false,
        1,
        bgfx::TextureFormat::RGBA8,
        BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
        bgfx::copy(whiteTexturePixel.data(), sizeof(whiteTexturePixel)));

    const bgfx::ShaderHandle spriteVertexShader = loadShader(shaderDirectory / "vs_sprite.bin");
    const bgfx::ShaderHandle spriteFragmentShader = loadShader(shaderDirectory / "fs_sprite.bin");
    if (!bgfx::isValid(implementation_->spriteOptions) || !bgfx::isValid(implementation_->spriteTextureUniform)
        || !bgfx::isValid(implementation_->whiteTexture)
        || !bgfx::isValid(spriteVertexShader)
        || !bgfx::isValid(spriteFragmentShader))
    {
        if (bgfx::isValid(spriteVertexShader))
            bgfx::destroy(spriteVertexShader);
        if (bgfx::isValid(spriteFragmentShader))
            bgfx::destroy(spriteFragmentShader);
        spdlog::error("ArcRenderer failed to create sprite resources");
        shutdown();
        return false;
    }

    implementation_->spriteProgram = bgfx::createProgram(
        spriteVertexShader,
        spriteFragmentShader,
        true);
    if (!bgfx::isValid(implementation_->spriteProgram))
    {
        spdlog::error("ArcRenderer failed to link the sprite shader program");
        shutdown();
        return false;
    }
    if(!implementation_->createLighting()){shutdown();return false;}
    implementation_->bindSurface(Core::SurfaceMaterial{},glm::mat4(1));

    if(profileStartup)spdlog::info("Renderer startup profile: backend-ms={} resources-ms={} encoders={} debug={} vendor={} device={}",
        std::chrono::duration<double,std::milli>(backendReady-backendStart).count(),
        std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-backendReady).count(),
        bgfx::getCaps()->limits.maxEncoders,initialization.debug,bgfx::getCaps()->vendorId,bgfx::getCaps()->deviceId);
    spdlog::info("ArcRenderer initialized with {}", bgfx::getRendererName(bgfx::getRendererType()));
    return true;
}

ViewportId Renderer::createViewWindow(
    void* nativeWindow,
    const std::uint32_t width,
    const std::uint32_t height)
{
    if (!isInitialized()
        || !implementation_->embeddedMode
        || nativeWindow == nullptr
        || width == 0
        || height == 0)
    {
        return invalidViewportId;
    }

    ViewportId viewport = 0;
    const std::uint32_t maxViews = std::min<std::uint32_t>(Implementation::sunBase,bgfx::getCaps()->limits.maxViews);
    while (viewport < maxViews
        && implementation_->embeddedViews.contains(viewport))
    {
        ++viewport;
    }
    if (viewport >= maxViews)
    {
        spdlog::error("ArcRenderer exhausted the available bgfx view IDs");
        return invalidViewportId;
    }
    const bgfx::FrameBufferHandle frameBuffer = bgfx::createFrameBuffer(
        nativeWindow,
        static_cast<std::uint16_t>(std::min(width, 65535U)),
        static_cast<std::uint16_t>(std::min(height, 65535U)), bgfx::TextureFormat::Count, bgfx::TextureFormat::D24S8);
    if (!bgfx::isValid(frameBuffer))
    {
        spdlog::error("ArcRenderer failed to attach the embedded view framebuffer");
        return invalidViewportId;
    }

    implementation_->embeddedViews.emplace(
        viewport,
        Implementation::EmbeddedView{nativeWindow, frameBuffer, width, height});
    bgfx::setViewName(viewport, "ArcEngine Embedded View");
    bgfx::setViewClear(viewport, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, clearColor, 1.0F, 0);
    bgfx::setViewFrameBuffer(viewport, frameBuffer);
    bgfx::setViewRect(
        viewport,
        0,
        0,
        static_cast<std::uint16_t>(std::min(width, 65535U)),
        static_cast<std::uint16_t>(std::min(height, 65535U)));
    return viewport;
}

void Renderer::destroyViewWindow(const ViewportId viewport)
{
    if(implementation_)implementation_->submittedBounds.erase(viewport);
    if (!isInitialized())
    {
        return;
    }

    const auto view = implementation_->embeddedViews.find(viewport);
    if (view == implementation_->embeddedViews.end())
    {
        return;
    }

    implementation_->releaseSun(viewport);
    bgfx::setViewFrameBuffer(viewport, BGFX_INVALID_HANDLE);
    if (viewport < 128) bgfx::resetView(static_cast<bgfx::ViewId>(viewport + 128));
    bgfx::destroy(view->second.frameBuffer);
    implementation_->embeddedViews.erase(view);
    bgfx::frame();
}

void Renderer::resizeViewWindow(
    const ViewportId viewport,
    const std::uint32_t width,
    const std::uint32_t height)
{
    if (!isInitialized() || width == 0 || height == 0)
    {
        return;
    }

    const auto view = implementation_->embeddedViews.find(viewport);
    if (view == implementation_->embeddedViews.end())
    {
        return;
    }

    if(view->second.width==width&&view->second.height==height&&bgfx::isValid(view->second.frameBuffer))return;
    bgfx::destroy(view->second.frameBuffer);
    view->second.frameBuffer = bgfx::createFrameBuffer(
        view->second.nativeWindow,
        static_cast<std::uint16_t>(std::min(width, 65535U)),
        static_cast<std::uint16_t>(std::min(height, 65535U)), bgfx::TextureFormat::Count, bgfx::TextureFormat::D24S8);
    view->second.width = width;
    view->second.height = height;
    bgfx::setViewFrameBuffer(viewport, view->second.frameBuffer);
    bgfx::setViewRect(
        viewport,
        0,
        0,
        static_cast<std::uint16_t>(std::min(width, 65535U)),
        static_cast<std::uint16_t>(std::min(height, 65535U)));
}

void Renderer::resize(const std::uint32_t width, const std::uint32_t height)
{
    if (!isInitialized() || width == 0 || height == 0)
    {
        return;
    }

    if (!implementation_->embeddedMode)
    {
        // SDL can report the initial pixel size again after the prepared window
        // is shown. Do not rebuild an unchanged swap chain on its first frames.
        if(implementation_->width==width&&implementation_->height==height)return;
        implementation_->width = width;
        implementation_->height = height;
        bgfx::reset(width, height, implementation_->resetFlags);
        bgfx::setViewRect(
            mainView,
            0,
            0,
            static_cast<std::uint16_t>(std::min(width, 65535U)),
            static_cast<std::uint16_t>(std::min(height, 65535U)));
    }
}

void Renderer::renderFrame()
{
    if(implementation_)implementation_->submittedBounds.clear();
    if (!isInitialized())
    {
        return;
    }
    implementation_->profiler.beginFrame();

    const auto submitView = [this](const bgfx::ViewId view) {
        bgfx::touch(view);
        bgfx::setVertexBuffer(0, implementation_->diagnosticVertexBuffer);
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_MSAA);
        bgfx::submit(view, implementation_->diagnosticProgram);
    };
    if (implementation_->embeddedMode)
    {
        for (const auto& [viewport, embeddedView] : implementation_->embeddedViews)
        {
            static_cast<void>(embeddedView);
            submitView(viewport);
        }
    }
    else
    {
        submitView(mainView);
    }
    present();
}

bool Renderer::publishScene(const Scene::Scene& scene, const Runtime::GameUi* ui,
    std::span<const Animation::SkinPoseOverride> skinPoses)
{
    if (!isInitialized()) return false;
    const std::span<const Runtime::UiQuad> quads = ui && !implementation_->embeddedMode
        ? std::span<const Runtime::UiQuad>{ui->quads()} : std::span<const Runtime::UiQuad>{};
    return implementation_->publish(scene, {}, skinPoses, {}, quads, true);
}

void Renderer::presentScene()
{
    if (!isInitialized()) return;
    const auto lease = implementation_->snapshots.tryReadLatest();
    const auto* snapshot = lease ? &lease->frame() : nullptr;
    if (implementation_->embeddedMode) {
        for (const auto& [viewport, embeddedView] : implementation_->embeddedViews)
            static_cast<void>(submitGameSnapshot(viewport, snapshot));
    } else static_cast<void>(submitGameSnapshot(mainView, snapshot));
    present();
}

void Renderer::discardSceneSnapshots()
{
    if (implementation_) {
        implementation_->snapshots.invalidate();
        implementation_->profiler.clear();
    }
}

void Renderer::renderScene(const Scene::Scene& scene, const Runtime::GameUi* ui, std::span<const Animation::SkinPoseOverride> skinPoses)
{
    const bool published = publishScene(scene, ui, skinPoses);
    if (!published && ui && isInitialized() && !implementation_->embeddedMode) renderGameUi(mainView, *ui);
    presentScene();
}

void Renderer::renderGameView(const ViewportId viewport, const Scene::Scene& scene, std::span<const Physics::DebugLine> physicsLines, std::span<const Animation::SkinPoseOverride> skinPoses)
{
    (void)renderGameViewWithReceipt(viewport, scene, physicsLines, skinPoses);
}

GameViewRenderReceipt Renderer::renderGameViewWithReceipt(
    const ViewportId viewport, const Scene::Scene& scene,
    std::span<const Physics::DebugLine> physicsLines, std::span<const Animation::SkinPoseOverride> skinPoses)
{
    const bool published = isInitialized() && implementation_->publish(scene, {}, skinPoses, physicsLines, {}, true);
    const auto lease = published ? implementation_->snapshots.tryReadLatest() : std::nullopt;
    return submitGameSnapshot(viewport, lease ? &lease->frame() : nullptr);
}

GameViewRenderReceipt Renderer::submitGameSnapshot(const ViewportId viewport, const RenderSnapshot* published)
{
    GameViewRenderReceipt receipt;
    receipt.viewport = viewport;
    if(implementation_)implementation_->clearSubmittedBounds(viewport);
    if (!isInitialized())
        return receipt;
    if (viewport >= bgfx::getCaps()->limits.maxViews)
    {
        receipt.status = GameViewRenderStatus::InvalidViewport;
        return receipt;
    }
    if (implementation_->embeddedMode)
    {
        const auto view = implementation_->embeddedViews.find(viewport);
        if (view == implementation_->embeddedViews.end()
            || !view->second.width || !view->second.height
            || !bgfx::isValid(view->second.frameBuffer))
        {
            receipt.status = GameViewRenderStatus::ViewportUnavailable;
            return receipt;
        }
    }
    else if (viewport != mainView || !implementation_->width || !implementation_->height)
    {
        receipt.status = GameViewRenderStatus::ViewportUnavailable;
        return receipt;
    }
    beginFrameMetrics();

    if (!published)
    {
        bgfx::touch(viewport);
        receipt.status = GameViewRenderStatus::SceneSynchronizationFailed;
        return receipt;
    }
    const auto& snapshot = *published;
    if (!snapshot.camera)
    {
        bgfx::setViewClear(viewport, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, clearColor, 1.0F, 0);
        bgfx::touch(viewport);
        renderUiQuads(viewport, snapshot.ui);
        receipt.status = GameViewRenderStatus::MissingPrimaryCamera;
        return receipt;
    }

    receipt.cameraEntity = snapshot.camera->entity;
    const auto& camera = snapshot.camera->settings;
    const bool processed = renderViewport(
        viewport,
        snapshot,
        glm::inverse(snapshot.camera->world),
        camera,
        camera.clearColor,
        {},
        false,
        false,
        false);
    renderUiQuads(viewport, snapshot.ui);
    receipt.status = processed ? GameViewRenderStatus::Processed : GameViewRenderStatus::RenderFailed;
    if (!processed) return receipt;
    if(implementation_->embeddedMode&&!implementation_->captureDirectory.empty()) {
        // Let camera-transition and initial Game captures finish before
        // requesting a dedicated physics capture from a stable Game frame.
        if(!snapshot.physicsLines.empty()&&++implementation_->physicsCaptureFrames[viewport]>=4
            &&implementation_->capturedPhysicsViews.emplace(viewport).second) {
            if(Screenshot::wants(viewport,0,"physics"))
                Screenshot::request(implementation_->embeddedViews.at(viewport).frameBuffer,viewport,implementation_->captureFrames[viewport],"-physics");
        }
        const int gameFrame=++implementation_->captureGameFrames[viewport];
        const auto frame=implementation_->captureFrames[viewport];
        if(gameFrame>=3&&frame!=2&&frame!=45&&frame!=90&&implementation_->capturedGameViews.emplace(viewport).second) {
            if(Screenshot::wants(viewport,frame,"game"))
                Screenshot::request(implementation_->embeddedViews.at(viewport).frameBuffer,viewport,frame,"-game");
        }
    }
    return receipt;
}

void Renderer::renderEditorView(
    const ViewportId viewport,
    const Scene::Scene& scene,
    const EditorSceneView& requestedView)
{
    if(implementation_)implementation_->clearSubmittedBounds(viewport);
    if (!isInitialized()) return;
    std::vector<Scene::EntityIcon> icons;
    std::vector<Scene::EntityIconLine> cameraFrustum;
    std::optional<EditorSceneView> decorated;
    if (requestedView.showEntityIcons) {
        auto width=implementation_->width,height=implementation_->height;
        if(implementation_->embeddedMode) {
            const auto found=implementation_->embeddedViews.find(viewport);
            if(found==implementation_->embeddedViews.end())return;
            width=found->second.width;height=found->second.height;
        }
        if(width&&height) {
            decorated=requestedView;
            icons=prepareEntityIcons(scene,*decorated,width,height,requestedView.entityIconPixelRatio,cameraFrustum);
        }
    }
    const auto& view=decorated?*decorated:requestedView;
    beginFrameMetrics();
    const bool published = implementation_->publish(scene, view.selectedEntity, view.skinPoses,
        view.physicsLines, {}, false, view.filter.get());
    const auto lease = published ? implementation_->snapshots.tryReadLatest() : std::nullopt;
    if (!lease) { bgfx::touch(viewport); return; }
    glm::mat4 viewMatrix(1.0F);
    viewMatrix = view.spatialCamera ? glm::inverse(view.cameraWorld) : glm::translate(viewMatrix, glm::vec3(-view.center, 0.0F));
    renderViewport(
        viewport,
        lease->frame(),
        viewMatrix,
        view.spatialCamera.value_or([&] { Scene::CameraComponent c; c.orthographicHeight=view.orthographicHeight; return c; }()),
        view.clearColor,
        view.selectedEntity,
        view.spatialCamera.has_value(),
        view.showGrid,
        view.showTransformGizmo && (!view.filter || view.filter->show(view.selectedEntity,Scene::ViewportHelper::TransformGizmo)),
        view.gizmoAxis,
        view.gizmoLocal,
        view.gizmoTool, &view, std::any_of(icons.begin(), icons.end(), [&](const auto& icon) { return icon.selected && icon.entity.id==view.selectedEntity; }),
        cameraFrustum);
    if (!icons.empty()) renderUiQuads(viewport, {}, icons, view.entityIconPixelRatio);
    if(view.selectionRectangle) {
        const auto rect=*view.selectionRectangle;
        auto width=implementation_->width,height=implementation_->height;
        if(implementation_->embeddedMode)if(const auto found=implementation_->embeddedViews.find(viewport);found!=implementation_->embeddedViews.end()){
            width=found->second.width;height=found->second.height;
        }
        if(width&&height&&rect.z>0&&rect.w>0) {
            const float x=rect.x*1280,y=rect.y*720,w=rect.z*1280,h=rect.w*720;
            const float tx=std::min(w,view.selectionBorderPixels*1280/width),ty=std::min(h,view.selectionBorderPixels*720/height);
            const glm::vec4 border(.2F,.7F,1,1),fill(.2F,.7F,1,.12F);
            const std::array<Runtime::UiQuad,5> overlay{{
                {x,y,w,h,fill},{x,y,w,ty,border},{x,y+h-ty,w,ty,border},
                {x,y,tx,h,border},{x+w-tx,y,tx,h,border}}};
            renderUiQuads(viewport,overlay);
        }
    }
    if(implementation_->embeddedMode&&!implementation_->captureDirectory.empty()) {
        const int projection=view.spatialCamera?view.spatialCamera->projectionMode:0;
        std::string suffix;
        if(view.selectionRectangle&&view.selectionRectangle->z>0&&view.selectionRectangle->w>0) {
            implementation_->previousMarquees[viewport]=projection;
            if(implementation_->capturedMarquees.emplace(viewport,projection).second)suffix="-marquee-"+std::to_string(projection);
        } else if(const auto found=implementation_->previousMarquees.find(viewport);found!=implementation_->previousMarquees.end()) {
            if(implementation_->capturedClearedMarquees.emplace(viewport,found->second).second)suffix="-marquee-cleared-"+std::to_string(found->second);
            implementation_->previousMarquees.erase(found);
        }
        if(!suffix.empty() && Screenshot::wants(viewport,0,"marquee")) {
            Screenshot::request(implementation_->embeddedViews.at(viewport).frameBuffer,viewport,implementation_->captureFrames[viewport],suffix);
        }
    }
}

void Renderer::present()
{
    if (isInitialized()) {
        implementation_->profiler.beginFrame();
        {
            Core::FrameStageScope wait(&implementation_->profiler, Core::FrameStage::PresentWait);
            bgfx::frame();
        }
        recordFrameMetrics();
    }
}

void Renderer::beginFrameMetrics()
{
    implementation_->profiler.beginFrame();
    if(implementation_->frameMetrics.is_open()&&!implementation_->metricsStarted) {
        implementation_->metricsStarted=true;implementation_->metricsStart=std::chrono::steady_clock::now();
    }
}
void Renderer::recordFrameMetrics()
{
    if (!implementation_->frameMetrics.is_open() && !implementation_->profiler.active()) return;
    const auto* stats=bgfx::getStats();const auto us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-implementation_->metricsStart).count();
    if (!stats) { implementation_->profiler.finishFrame(); implementation_->metricsStarted=false; return; }
    const double cpu=stats->cpuTimerFreq>0?double(stats->cpuTimeEnd-stats->cpuTimeBegin)*1000000/stats->cpuTimerFreq:-1;
    const double gpu=stats->gpuTimerFreq>0&&stats->gpuTimeEnd>stats->gpuTimeBegin?double(stats->gpuTimeEnd-stats->gpuTimeBegin)*1000000/stats->gpuTimerFreq:-1;
    if (implementation_->frameMetrics.is_open() && implementation_->metricsStarted)
        implementation_->frameMetrics<<implementation_->metricsFrame++<<','<<us<<','<<cpu<<','<<stats->gpuFrameNum<<','<<gpu<<','<<stats->gpuMemoryUsed<<','<<stats->gpuMemoryMax<<','
        <<stats->textureMemoryUsed<<','<<stats->rtMemoryUsed<<','<<stats->numDraw<<','<<stats->numPrims[bgfx::Topology::TriList]<<'\n';
    implementation_->metricsStarted=false;
    if (implementation_->profiler.active()) {
        Core::FrameBackendMetrics metrics;
        metrics.cpuSubmitMs = Core::frameTimerMs(stats->cpuTimeBegin, stats->cpuTimeEnd, stats->cpuTimerFreq);
        if (stats->gpuTimeEnd > stats->gpuTimeBegin)
            metrics.gpuMs = Core::frameTimerMs(stats->gpuTimeBegin, stats->gpuTimeEnd, stats->gpuTimerFreq);
        if (metrics.gpuMs) metrics.gpuFrame = stats->gpuFrameNum;
        if (stats->gpuMemoryUsed >= 0) metrics.gpuMemoryBytes = static_cast<std::uint64_t>(stats->gpuMemoryUsed);
        if (stats->gpuMemoryMax > 0) metrics.gpuBudgetBytes = static_cast<std::uint64_t>(stats->gpuMemoryMax);
        if (stats->textureMemoryUsed >= 0) metrics.textureEstimateBytes = static_cast<std::uint64_t>(stats->textureMemoryUsed);
        if (stats->rtMemoryUsed >= 0) metrics.renderTargetEstimateBytes = static_cast<std::uint64_t>(stats->rtMemoryUsed);
        metrics.drawCalls = stats->numDraw;
        metrics.triangles = stats->numPrims[bgfx::Topology::TriList];
        implementation_->profiler.finishFrame(std::move(metrics));
    }
}

bool Renderer::renderViewport(
    const ViewportId viewport,
    const RenderSnapshot& snapshot,
    const glm::mat4& viewMatrix,
    const Scene::CameraComponent& camera,
    const glm::vec4& viewClearColor,
    const Core::Uuid selectedEntity,
    const bool spatialMode,
    const bool showGrid,
    const bool showTransformGizmo,
    const int gizmoAxis,
    const bool gizmoLocal,
    const int gizmoTool, const EditorSceneView* editorView, const bool selectedIconVisible,
    std::span<const Scene::EntityIconLine> cameraFrustum)
try
{
    if (!isInitialized())
        return false;
    Core::FrameProfileBinding binding(implementation_->profiler);
    Core::FrameStageScope submission(&implementation_->profiler, Core::FrameStage::RenderSubmit);

    for (const auto& mesh : snapshot.meshes) {
        if (mesh.settings.enabled && Assets::builtinPrimitiveMesh(mesh.settings.meshAsset)
            && !implementation_->models.contains(Assets::builtinPrimitiveModel().id)) {
            if (!setModel(Assets::builtinPrimitiveModel())) return false;
            break;
        }
    }
    std::uint32_t width = implementation_->width;
    std::uint32_t height = implementation_->height;
    if (implementation_->embeddedMode)
    {
        const auto found = implementation_->embeddedViews.find(viewport);
        if (found == implementation_->embeddedViews.end())
            return false;
        width = found->second.width;
        height = found->second.height;
    }
    if (width == 0 || height == 0)
        return false;

    auto& submittedBounds=implementation_->submittedBounds[viewport];

    const auto matrices = Scene::cameraMatrices(camera, glm::inverse(viewMatrix),
        {static_cast<float>(width),static_cast<float>(height),1}, bgfx::getCaps()->homogeneousDepth);
    bgfx::setViewClear(
        viewport,
        BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH,
        packColor(snapshot.lighting.display.clearColor(viewClearColor)),
        1.0F,
        0);
    bgfx::setViewMode(viewport, bgfx::ViewMode::Sequential);
    bgfx::touch(viewport);

    const float viewHeight = camera.orthographicHeight;
    const float halfHeight = viewHeight * 0.5F;
    const float halfWidth = viewHeight * 0.5F * static_cast<float>(width) / static_cast<float>(height);
    bgfx::setViewTransform(viewport, glm::value_ptr(matrices.view), glm::value_ptr(matrices.projection));
    const auto sun=snapshot.lighting.shadowLight();
    const bool spriteShadow=sun && std::ranges::any_of(snapshot.sprites,[](const auto& s){return s.settings.castShadows;});
    implementation_->resetSun(viewport,sun && (!snapshot.meshes.empty() || spriteShadow));
    // A depth submission must not consume the color view's camera and lighting
    // uniforms. All shadow views run before the first color view.
    implementation_->iblMap=BGFX_INVALID_HANDLE;
    const auto beginColor = [&]() {
        implementation_->bindLighting(snapshot.lighting,viewMatrix,camera.projectionMode==0);
        if (snapshot.lighting.sky.enabled)
            implementation_->drawSky(viewport,snapshot.lighting.sky,camera.projectionMode==0,static_cast<float>(width)/height);
    };

    const auto groundGrid = showGrid && spatialMode
        ? buildEditorGroundGrid(glm::inverse(viewMatrix), camera, height,static_cast<float>(width)/height) : EditorGroundGrid{};
    bool gridPending = !groundGrid.indices.empty();
    const auto submitGroundGrid = [&]() {
        gridPending = false;
        bgfx::TransientVertexBuffer vb;
        bgfx::TransientIndexBuffer ib;
        if (!bgfx::allocTransientBuffers(&vb, implementation_->spriteVertexLayout,
                static_cast<std::uint32_t>(groundGrid.vertices.size()), &ib,
                static_cast<std::uint32_t>(groundGrid.indices.size()))) return;
        auto* vertices = reinterpret_cast<SpriteVertex*>(vb.data);
        for (std::size_t i=0; i<groundGrid.vertices.size(); ++i) {
            const auto& v=groundGrid.vertices[i];
            vertices[i]={v.position.x,v.position.y,v.position.z,0,0,packVertexColor(v.color)};
        }
        std::memcpy(ib.data,groundGrid.indices.data(),groundGrid.indices.size()*sizeof(std::uint16_t));
        const glm::mat4 identity(1);
        const glm::vec4 options(0);
        bgfx::setTransform(glm::value_ptr(identity));
        bgfx::setVertexBuffer(0,&vb); bgfx::setIndexBuffer(&ib);
        bgfx::setTexture(0,implementation_->spriteTextureUniform,implementation_->whiteTexture);
        bgfx::setUniform(implementation_->spriteOptions,glm::value_ptr(options));
        implementation_->resetSurface();
        // One batch, after opaque depth and before transparent objects/selection overlays.
        // Do not write depth: faded lines must not hide scene objects behind the plane.
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_BLEND_ALPHA
            | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_MSAA);
        bgfx::submit(viewport,implementation_->spriteProgram);
    };

    std::vector<RenderQuad> quads;
    bool decorations=false;
    const auto addRectangle = [&quads,&decorations](
                                  const glm::vec2 center,
                                  const glm::vec2 size,
                                  const glm::vec4 color) {
        glm::mat4 model(1.0F);
        model = glm::translate(model, glm::vec3(center, 0.0F));
        model = glm::scale(model, glm::vec3(size, 1.0F));
        RenderQuad quad{model,color};quad.category=decorations?4:0;quads.push_back(quad);
    };

    if (showGrid && !spatialMode)
    {
        const glm::mat4 inverseView = glm::inverse(viewMatrix);
        const glm::vec2 center{inverseView[3].x, inverseView[3].y};
        const float lineWidth = viewHeight / static_cast<float>(std::max<std::uint32_t>(height, 1U));
        const int firstX = static_cast<int>(std::floor(center.x - halfWidth)) - 1;
        const int lastX = static_cast<int>(std::ceil(center.x + halfWidth)) + 1;
        const int firstY = static_cast<int>(std::floor(center.y - halfHeight)) - 1;
        const int lastY = static_cast<int>(std::ceil(center.y + halfHeight)) + 1;
        if (lastX - firstX < 400 && lastY - firstY < 400)
        {
            for (int x = firstX; x <= lastX; ++x)
            {
                const glm::vec4 color = x == 0
                    ? glm::vec4{0.20F, 0.44F, 0.24F, 1.0F}
                    : glm::vec4{0.18F, 0.20F, 0.23F, 1.0F};
                addRectangle({static_cast<float>(x), center.y},
                    {x == 0 ? lineWidth * 2.0F : lineWidth, viewHeight}, color);
            }
            for (int y = firstY; y <= lastY; ++y)
            {
                const glm::vec4 color = y == 0
                    ? glm::vec4{0.48F, 0.20F, 0.20F, 1.0F}
                    : glm::vec4{0.18F, 0.20F, 0.23F, 1.0F};
                addRectangle({center.x, static_cast<float>(y)},
                    {halfWidth * 2.0F, y == 0 ? lineWidth * 2.0F : lineWidth}, color);
            }
        }
    }

    const auto viewProjection = matrices.projection * matrices.view;
    prepareSprites(snapshot, viewMatrix, viewProjection, bgfx::getCaps()->homogeneousDepth,
        implementation_->preparedSprites);
    const auto spriteQuad=[this](const Scene::SpriteComponent& sprite,const glm::mat4& model) {
        RenderQuad quad{model,sprite.tint,sprite.textureAsset};
        quad.uvRect=sprite.uvRect;
        if(!sprite.material.empty()) {
            const auto& binding=sprite.material;
            Core::SurfaceMaterial surface;
            surface.alphaMode=sprite.alphaMode;
            surface.alphaCutoff=sprite.alphaCutoff;
            surface.doubleSided=sprite.doubleSided;
            if(binding.materialAsset.isValid()) {
                const auto* material=implementation_->material(binding.materialAsset);
                if(!material)throw std::logic_error("MATERIAL_RESOURCE_MISSING: "+binding.materialAsset.toString());
                surface=Assets::modelSurface(*material);
            }
            surface=binding.parameters.apply(surface);
            quad.surface=surface;quad.color*=surface.baseColor;
            if(surface.baseTexture.isValid())quad.texture=surface.baseTexture;
        }
        quad.receiveShadows=sprite.receiveShadows;
        return quad;
    };
    const auto* filter=editorView?editorView->filter.get():nullptr;
    const bool spriteBorder=!filter || filter->show(selectedEntity,Scene::ViewportHelper::SpriteBorder);
    const glm::vec4 selectionColor{0.25F, 0.64F, 1.0F, 1.0F};
    std::vector<OverlayTriangle> spriteOutline;
    for (const auto& prepared : implementation_->preparedSprites)
    {
        const auto& item = snapshot.sprites[prepared.source];
        const auto& sprite = item.settings;
        if (editorView && spatialMode && spriteBorder && selectedEntity.isValid() && item.entity == selectedEntity)
        {
            // Use the visible quad for this camera, including its billboard basis.
            // Clip each edge before expanding it in screen pixels, like the camera frustum.
            const auto inverse = glm::inverse(viewProjection);
            const auto corner = [&](std::size_t i) {
                const auto& c = spriteCorners[i % spriteCorners.size()];
                return glm::vec3(prepared.model * glm::vec4(c.x, c.y, c.z, 1.F));
            };
            spriteOutline.reserve(8);
            for (std::size_t i = 0; i < spriteCorners.size(); ++i) {
                const auto edge = buildPhysicsDebugQuad({corner(i), corner(i+1), selectionColor},
                    viewProjection, inverse, width, height, bgfx::getCaps()->homogeneousDepth);
                if (!edge) continue;
                const auto& p = edge->corners;
                spriteOutline.push_back({p[0], p[1], p[2], selectionColor});
                spriteOutline.push_back({p[0], p[2], p[3], selectionColor});
            }
        }
        auto quad=spriteQuad(sprite,prepared.model);
        if(sprite.depthMode==1) {
            quad.state=BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_MSAA | BGFX_STATE_DEPTH_TEST_LESS;
            if(sprite.alphaMode==2) quad.state |= BGFX_STATE_BLEND_ALPHA;
            else quad.state |= BGFX_STATE_WRITE_Z;
            if(!sprite.doubleSided) quad.state |= BGFX_STATE_CULL_CW;
            if(sprite.alphaMode==1) quad.cutoff=sprite.alphaCutoff;
        }
        quad.category=sprite.depthMode==0?3:(sprite.alphaMode==2?2:1);
        quad.depth=(viewMatrix*quad.model[3]).z;
        if(quad.surface) {
            const auto& s=*quad.surface;
            quad.cutoff=s.alphaMode==1?s.alphaCutoff:0;
            if(sprite.depthMode==1) {
                quad.state=BGFX_STATE_WRITE_RGB|BGFX_STATE_WRITE_A|BGFX_STATE_MSAA|BGFX_STATE_DEPTH_TEST_LESS;
                if(s.alphaMode==2)quad.state|=BGFX_STATE_BLEND_ALPHA;else quad.state|=BGFX_STATE_WRITE_Z;
                if(!s.doubleSided)quad.state|=glm::determinant(glm::mat3(quad.model))<0?BGFX_STATE_CULL_CCW:BGFX_STATE_CULL_CW;
            }
            quad.category=sprite.depthMode==0?3:(s.alphaMode==2?2:1);
        }
        quads.push_back(quad);
    }
    const auto& physicsLines = snapshot.physicsLines;
    std::vector<PhysicsDebugQuad> physicsGeometry;physicsGeometry.reserve(physicsLines.size());
    std::vector<RenderQuad> occludedPhysics;occludedPhysics.reserve(physicsLines.size());
    if(!physicsLines.empty()) {
        const auto inverseViewProjection=glm::inverse(viewProjection);
        for(const auto& line:physicsLines) {
            const auto geometry=buildPhysicsDebugQuad(line,viewProjection,inverseViewProjection,width,height,bgfx::getCaps()->homogeneousDepth);
            if(!geometry)continue;
            physicsGeometry.push_back(*geometry);
            const auto style=physicsDebugStyle(line);
            RenderQuad visible{glm::mat4(1),style.visible};visible.geometry=&physicsGeometry.back();
            // Category 4 runs after scene depth and before selection/gizmo overlays.
            // Neither pass writes depth, so lines never occlude scene geometry.
            if(style.xray)visible.state=BGFX_STATE_WRITE_RGB|BGFX_STATE_WRITE_A|BGFX_STATE_DEPTH_TEST_LEQUAL|BGFX_STATE_MSAA;
            quads.push_back(visible);
            if(style.xray) {
                auto hidden=visible;hidden.color=style.occluded;
                hidden.state=BGFX_STATE_WRITE_RGB|BGFX_STATE_WRITE_A|BGFX_STATE_DEPTH_TEST_GREATER|BGFX_STATE_BLEND_ALPHA|BGFX_STATE_MSAA;
                occludedPhysics.push_back(hidden);
            }
        }
        quads.insert(quads.end(),occludedPhysics.begin(),occludedPhysics.end());
    }
    decorations=true;

    std::vector<OverlayTriangle> gizmoTriangles;
    const auto activePart=editorView?effectiveGizmoActivePart(*editorView)
        :(gizmoAxis>=0&&gizmoAxis<=2?static_cast<Scene::GizmoPart>(gizmoAxis):Scene::GizmoPart::None);
    const auto hoveredPart=editorView&&editorView->gizmoHoveredPart>=0&&editorView->gizmoHoveredPart<=6
        ?static_cast<Scene::GizmoPart>(editorView->gizmoHoveredPart):Scene::GizmoPart::None;
    if (spatialMode && showTransformGizmo && snapshot.selection)
    {
        const auto& world=snapshot.selection->world;
        const auto cameraWorld=glm::inverse(viewMatrix);
        Scene::GizmoGeometryOptions options;
        options.local=gizmoLocal;options.activePart=activePart;
        if(camera.projectionMode==0){options.orthographicHeight=camera.orthographicHeight;options.towardCamera=glm::vec3(cameraWorld[2]);}
        if(editorView){options.dragStartDir=editorView->gizmoDragStartDir;options.dragAngleRad=editorView->gizmoDragAngleRad;}
        const auto geometry=Scene::buildTransformGizmoGeometry(world,glm::vec3(cameraWorld[3]),gizmoTool,options);
        gizmoTriangles=buildGizmoOverlayTriangles(geometry,hoveredPart,activePart,viewMatrix);
    }
    if (selectedEntity.isValid() && !spatialMode)
    {
        if (snapshot.selection)
        {
            const auto& world = snapshot.selection->world;
            const glm::vec2 origin{world[3].x, world[3].y};
            const float lineWidth = viewHeight * 0.006F;
            glm::vec2 minimum = origin - glm::vec2{lineWidth * 2.0F};
            glm::vec2 maximum = origin + glm::vec2{lineWidth * 2.0F};
            if (snapshot.selection->spriteSize)
            {
                const auto selected=std::ranges::find(snapshot.sprites,selectedEntity,&RenderSnapshot::Sprite::entity);
                const auto model=selected!=snapshot.sprites.end()?Scene::spriteModel(selected->settings,world,viewMatrix)
                    :glm::scale(world,glm::vec3(*snapshot.selection->spriteSize,1.F));
                minimum = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
                maximum = {std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};
                for (const auto& corner : spriteCorners)
                {
                    const glm::vec4 point = model * glm::vec4(corner.x, corner.y, 0.0F, 1.0F);
                    minimum = glm::min(minimum, glm::vec2{point.x, point.y});
                    maximum = glm::max(maximum, glm::vec2{point.x, point.y});
                }
            }
            // Only the fallback origin marker duplicates icon selection feedback.
            if (snapshot.selection->spriteSize ? spriteBorder : (!filter && !selectedIconVisible))
            {
                const glm::vec2 size = maximum - minimum;
                const glm::vec2 center = (minimum + maximum) * 0.5F;
                addRectangle({center.x, minimum.y}, {size.x + lineWidth, lineWidth}, selectionColor);
                addRectangle({center.x, maximum.y}, {size.x + lineWidth, lineWidth}, selectionColor);
                addRectangle({minimum.x, center.y}, {lineWidth, size.y + lineWidth}, selectionColor);
                addRectangle({maximum.x, center.y}, {lineWidth, size.y + lineWidth}, selectionColor);
            }

            if (showTransformGizmo && gizmoTool==0)
            {
                const auto geometry=Scene::buildMoveGizmo2DGeometry(glm::vec3(origin,0),viewHeight*.12F);
                gizmoTriangles=buildGizmoOverlayTriangles(geometry,hoveredPart,activePart,viewMatrix);
            }
        }
    }

    // Keep the original batching path byte-for-byte when no model is resident.
    const bool hasSceneMeshes = !implementation_->models.empty()
        && std::ranges::any_of(snapshot.meshes, [](const auto& mesh) { return mesh.settings.meshAsset.isValid(); });
    if(hasSceneMeshes || spriteShadow) {
        struct Draw {int category;float depth;Core::Uuid entity;std::size_t order;
            const RenderQuad* quad=nullptr;const Implementation::GpuModel* model=nullptr;
            const Assets::ModelMesh* mesh=nullptr;const Assets::ModelSubmesh* sub=nullptr;
            const Assets::ModelMaterial* material=nullptr;std::size_t gpuIndex=0;glm::mat4 world{1};
            std::shared_ptr<const Animation::SkinningPalette> palette;
            const SkinDrawBatch* skinBatch=nullptr;bool explicitMode=false;};
        std::unordered_map<Core::Uuid,std::vector<std::size_t>> skippedPrimitives;
        std::vector<Draw> draws;std::deque<Assets::ModelMaterial> instanceMaterials;std::size_t sequence=0;
        for(const auto& quad:quads)draws.push_back({quad.category,quad.depth,{},sequence++,&quad});
        for(const auto& renderMesh : snapshot.meshes) {
            const Scene::Entity entity{renderMesh.entity};
            const auto& component=renderMesh.settings;
            const auto& world=renderMesh.world;
            const auto determinant=glm::determinant(glm::mat3(world));
            if(!std::isfinite(determinant)||std::abs(determinant)<1e-12F){if(implementation_->modelDiagnostics.emplace("singular:"+entity.id.toString()).second)spdlog::warn("Model has singular world transform: {}",entity.id.toString());continue;}
            bool foundMesh=false;
            for(const auto& [modelId,owner]:implementation_->models)for(std::size_t i=0;i<owner->asset.meshes.size();++i) {
                const auto& mesh=owner->asset.meshes[i];if(mesh.id!=component.meshAsset)continue;foundMesh=true;
                auto drawWorld=world;std::shared_ptr<const Animation::SkinningPalette> palette;
                if(owner->meshes[i].skin>=0){
                    const auto override=std::ranges::find(snapshot.skinPoses,entity.id,&Animation::SkinPoseOverride::entity);
                    if(override==snapshot.skinPoses.end())palette=owner->meshes[i].referencePalette;
                    else if(override->prepared){
                        const auto& gpu=owner->meshes[i];
                        const auto& binding=owner->asset.skinnedMeshes.at(gpu.skin);
                        const auto character=snapshot.skeletons.find(override->owner);
                        if(component.skeletonOwner!=override->owner||character==snapshot.skeletons.end())continue;
                        const auto& settings=character->second;
                        if(settings.modelAsset!=owner->asset.id
                            ||std::ranges::find(settings.skeletonAssets,binding.skeleton)==settings.skeletonAssets.end())continue;
                        if(!override->prepared->matches(binding,gpu.skeletonRevision))continue;
                        palette=std::shared_ptr<const Animation::SkinningPalette>(override->prepared,&override->prepared->palette());
                    }
                    else{
                        if(!override->pose)continue;
                        const auto& binding=owner->asset.skinnedMeshes.at(owner->meshes[i].skin);
                        const auto skeleton=std::ranges::find(owner->asset.skeletons,binding.skeleton,&Animation::Skeleton::id);
                        if(skeleton==owner->asset.skeletons.end())continue;
                        auto next=std::make_shared<Animation::SkinningPalette>();std::string error;
                        if(!Animation::skinningPalette(*skeleton,binding,*override->pose,*next,error)){if(implementation_->modelDiagnostics.emplace("skin:"+entity.id.toString()).second)spdlog::warn("{}",error);continue;}
                        palette=std::move(next);
                    }
                    if(!palette)continue;
                    drawWorld*=palette->meshDelta;
                }
                std::size_t primitiveSlot=0;
                for(const auto& sub:mesh.submeshes) {
                    const auto overrideSlot=primitiveSlot++;
                    const Assets::ModelMaterial* material=&owner->asset.materials[sub.materialSlot];
                    const auto binding=component.binding(overrideSlot);
                    if(binding.materialAsset.isValid()) {
                        material=implementation_->material(binding.materialAsset);
                        if(!material) {
                            if(editorView && !palette) skippedPrimitives[entity.id].push_back(overrideSlot);
                            if(implementation_->modelDiagnostics.emplace("material:"+binding.materialAsset.toString()).second)
                                spdlog::info("Model material override is unresolved: {}",binding.materialAsset.toString());
                            continue;
                        }
                    }
                    if(binding.parameters.mask) {
                        auto surface=binding.parameters.apply(Assets::modelSurface(*material));
                        auto& local=instanceMaterials.emplace_back(Assets::surfaceModelMaterial(material->id,surface));
                        local.wrapU=material->wrapU;
                        local.wrapV=material->wrapV;
                        local.filter=material->filter;
                        material=&local;
                    }
                    const auto center=palette?(palette->bounds.minimum+palette->bounds.maximum)*0.5F:(sub.bounds.minimum+sub.bounds.maximum)*0.5F;
                    const auto addDraw = [&](const SkinDrawBatch* batch) {
                        draws.push_back({material->alphaMode==2?2:1,(viewMatrix*drawWorld*glm::vec4(center,1)).z,
                            entity.id,sequence++,nullptr,owner.get(),&mesh,&sub,material,i,drawWorld,palette,batch,(binding.parameters.mask & Scene::MaterialOverrides::Mode)!=0});
                    };
                    const auto& batches = owner->meshes[i].skinBatches;
                    if (batches.empty()) addDraw(nullptr);
                    else for (const auto& batch : batches[overrideSlot]) addDraw(&batch);
                }
            }
            if(!foundMesh&&implementation_->modelDiagnostics.emplace("mesh:"+component.meshAsset.toString()).second)spdlog::info("Model mesh is unresolved: {}",component.meshAsset.toString());
        }
        std::stable_sort(draws.begin(),draws.end(),[](const Draw& a,const Draw& b){
            if(a.category!=b.category)return a.category<b.category;
            if(a.category==2&&a.depth!=b.depth)return a.depth<b.depth;
            // Preserve legacy layer/UUID order; never sort transparent submissions by material.
            return a.order<b.order;
        });
        // Share the resolved slot, cutout texture, transform and animation palette across passes.
        const auto submitMesh = [&](const Draw& draw, bgfx::ViewId targetView, bool depthOnly) {
            const auto& m=*draw.material;const auto texture=implementation_->materialTexture(m.image);
            auto surface=Assets::modelSurface(m);
            if(!snapshot.lighting.active&&!draw.explicitMode&&!implementation_->materials.contains(m.id))surface.mode=0;
            if (depthOnly) surface.mode=0;
            implementation_->bindSurface(surface,draw.world);
            auto sampler=std::uint32_t(0);
            if(m.wrapU==33071)sampler|=BGFX_SAMPLER_U_CLAMP;else if(m.wrapU==33648)sampler|=BGFX_SAMPLER_U_MIRROR;
            if(m.wrapV==33071)sampler|=BGFX_SAMPLER_V_CLAMP;else if(m.wrapV==33648)sampler|=BGFX_SAMPLER_V_MIRROR;
            if(m.filter==9728)sampler|=BGFX_SAMPLER_MIN_POINT|BGFX_SAMPLER_MAG_POINT;
            auto state=BGFX_STATE_WRITE_RGB|BGFX_STATE_WRITE_A|BGFX_STATE_MSAA|BGFX_STATE_DEPTH_TEST_LESS;
            if(m.alphaMode==2)state|=BGFX_STATE_BLEND_ALPHA;else state|=BGFX_STATE_WRITE_Z;
            if(!m.doubleSided)state|=glm::determinant(glm::mat3(draw.world))<0?BGFX_STATE_CULL_CCW:BGFX_STATE_CULL_CW;
            if (depthOnly) state=BGFX_STATE_WRITE_Z|BGFX_STATE_DEPTH_TEST_LESS;
            const glm::vec4 options{m.alphaMode==1?m.alphaCutoff:0,static_cast<float>(m.alphaMode),draw.palette&&implementation_->skinningNormalDebug?1.0F:0.0F,0};
            bgfx::setUniform(implementation_->meshColor,glm::value_ptr(m.baseColor));bgfx::setUniform(implementation_->meshOptions,glm::value_ptr(options));
            bgfx::setTransform(glm::value_ptr(draw.world));bgfx::setVertexBuffer(0,draw.model->meshes[draw.gpuIndex].vertices);
            bgfx::setIndexBuffer(draw.model->meshes[draw.gpuIndex].indices,
                draw.skinBatch ? draw.skinBatch->firstIndex : draw.sub->firstIndex,
                draw.skinBatch ? draw.skinBatch->indexCount : draw.sub->indexCount);
            if (draw.palette) {
                if (draw.skinBatch) {
                    std::array<glm::mat4, skinDrawJointLimit> positions, normals;
                    const auto count = static_cast<std::uint16_t>(draw.skinBatch->joints.size());
                    for (std::size_t slot = 0; slot < count; ++slot) {
                        const auto joint = draw.skinBatch->joints[slot];
                        positions[slot] = draw.palette->positions[joint];
                        normals[slot] = draw.palette->normals[joint];
                    }
                    bgfx::setUniform(implementation_->skinMatrices, positions.data(), count);
                    bgfx::setUniform(implementation_->skinNormals, normals.data(), count);
                } else {
                    const auto count = static_cast<std::uint16_t>(draw.palette->positions.size());
                    bgfx::setUniform(implementation_->skinMatrices, draw.palette->positions.data(), count);
                    bgfx::setUniform(implementation_->skinNormals, draw.palette->normals.data(), count);
                }
                const auto normal = glm::transpose(glm::inverse(draw.world));
                bgfx::setUniform(implementation_->skinWorldNormal, glm::value_ptr(normal));
            }
            bgfx::setTexture(0,implementation_->spriteTextureUniform,texture,sampler);bgfx::setState(state);bgfx::submit(targetView,draw.palette?implementation_->skinProgram:implementation_->meshProgram);
        };
        if (const auto light=snapshot.lighting.shadowLight()) {
            const auto shadowView=implementation_->beginSun(viewport,snapshot.lighting,*light,viewMatrix);
            for (const auto& draw:draws)
                if (!draw.quad && draw.material->alphaMode!=2) submitMesh(draw,shadowView,true);
            // Include off-camera casters. Orient to this viewport, never the sun camera.
            if(spriteShadow) for(const auto& item:snapshot.sprites) {
                const auto& s=item.settings;
                if(!s.castShadows) continue;
                const auto model=Scene::spriteModel(s,item.world,viewMatrix);
                const auto q=spriteQuad(s,model);
                const auto it=implementation_->textures.find(q.texture);
                if(q.texture.isValid() && it==implementation_->textures.end()) continue;
                bgfx::TransientVertexBuffer vb;
                bgfx::TransientIndexBuffer ib;
                if(!bgfx::allocTransientBuffers(&vb,implementation_->spriteVertexLayout,4,&ib,6)) return false;
                auto* v=reinterpret_cast<SpriteVertex*>(vb.data);
                for(std::size_t k=0;k<4;++k) {
                    const auto& c=spriteCorners[k];
                    const auto uv=spriteCornerUv(q.uvRect,c.u,c.v);
                    v[k]={c.x,c.y,c.z,uv.x,uv.y,packVertexColor(q.color)};
                }
                std::copy(spriteIndices.begin(),spriteIndices.end(),reinterpret_cast<std::uint16_t*>(ib.data));
                bgfx::setTransform(glm::value_ptr(model));
                bgfx::setVertexBuffer(0,&vb);
                bgfx::setIndexBuffer(&ib);
                bgfx::setTexture(0,implementation_->spriteTextureUniform,
                    it==implementation_->textures.end()?implementation_->whiteTexture:it->second);
                const glm::vec4 options{q.surface?q.surface->alphaCutoff:s.alphaCutoff,0,0,-1};
                bgfx::setUniform(implementation_->spriteOptions,glm::value_ptr(options));
                implementation_->bindSurface(Core::SurfaceMaterial{},model);
                bgfx::setState(BGFX_STATE_WRITE_Z|BGFX_STATE_DEPTH_TEST_LESS);
                bgfx::submit(shadowView,implementation_->spriteProgram);
            }
            implementation_->bindSun(viewport,snapshot.lighting,*light);
        }
        beginColor();
        const auto textureForQuad=[this](const RenderQuad& quad) {
            if(quad.surface)return implementation_->materialTexture(quad.texture);
            const auto found=implementation_->textures.find(quad.texture);
            return found==implementation_->textures.end()?implementation_->whiteTexture:found->second;
        };
        for(std::size_t drawIndex=0;drawIndex<draws.size();) {
            const auto& draw=draws[drawIndex];
            if(gridPending && draw.category>=2)submitGroundGrid();
            if(draw.quad) {
                const auto& quad=*draw.quad;bgfx::TransientVertexBuffer vb;bgfx::TransientIndexBuffer ib;
                const auto texture=textureForQuad(quad);
                std::size_t count=1;
                // Merge only adjacent compatible quads after the mixed depth
                // sort. Never cross a mesh, category or pending grid barrier.
                while(drawIndex+count<draws.size()&&count<maximumSpritesPerBatch) {
                    const auto& next=draws[drawIndex+count];
                    if(quad.surface||!next.quad||next.quad->surface||next.category!=draw.category
                        ||(gridPending&&next.category>=2)||next.quad->state!=quad.state
                        ||next.quad->cutoff!=quad.cutoff||textureForQuad(*next.quad).idx!=texture.idx)break;
                    ++count;
                }
                if(!bgfx::allocTransientBuffers(&vb,implementation_->spriteVertexLayout,static_cast<std::uint32_t>(count*4),&ib,static_cast<std::uint32_t>(count*6)))return false;
                auto* vertices=reinterpret_cast<SpriteVertex*>(vb.data);
                auto* indices=reinterpret_cast<std::uint16_t*>(ib.data);
                for(std::size_t item=0;item<count;++item) {
                    const auto& q=*draws[drawIndex+item].quad;const auto color=packVertexColor(q.color);
                    for(std::size_t k=0;k<4;++k){const auto& c=spriteCorners[k];auto p=q.geometry?glm::vec4(q.geometry->corners[k],1):q.model*glm::vec4(c.x,c.y,c.z,1);const auto uv=spriteCornerUv(q.uvRect,c.u,c.v);vertices[item*4+k]={p.x,p.y,p.z,uv.x,uv.y,color};}
                    for(std::size_t k=0;k<spriteIndices.size();++k)indices[item*6+k]=static_cast<std::uint16_t>(item*4+spriteIndices[k]);
                }
                const glm::mat4 identity(1);bgfx::setTransform(glm::value_ptr(identity));bgfx::setVertexBuffer(0,&vb);bgfx::setIndexBuffer(&ib);
                bgfx::setTexture(0,implementation_->spriteTextureUniform,texture);bgfx::setState(quad.state);
                const bool skipSun=sun && !quad.receiveShadows && quad.surface;
                if(skipSun) {
                    const glm::vec4 disabled{0};
                    bgfx::setUniform(implementation_->shadowParams,glm::value_ptr(disabled));
                }
                implementation_->bindSurface(quad.surface.value_or(Core::SurfaceMaterial{}),quad.model);
                const glm::vec4 options{quad.cutoff,quad.surface?static_cast<float>(quad.surface->alphaMode):2.0F,quad.surface?1.0F:0.0F,0};bgfx::setUniform(implementation_->spriteOptions,glm::value_ptr(options));bgfx::submit(viewport,implementation_->spriteProgram);
                if(skipSun) implementation_->bindSun(viewport,snapshot.lighting,*sun);
                drawIndex+=count;
            } else {
                submitMesh(draw,viewport,false);
                if(!submittedBounds.entities.contains(draw.entity)){
                    const auto local=draw.palette?draw.palette->bounds:draw.mesh->bounds;
                    if(auto bounds=transformedMeshBounds(local,draw.world)) {
                        submittedBounds.entities.emplace(draw.entity,MeshBoundsSnapshot{
                            draw.model->asset.id,draw.mesh->id,local,draw.world,*bounds,
                            editorView ? draw.model->meshes[draw.gpuIndex].picking : nullptr, bool(draw.palette)});
                        if(auto it=skippedPrimitives.find(draw.entity);it!=skippedPrimitives.end())
                            submittedBounds.entities.at(draw.entity).skippedPrimitives=std::move(it->second);
                    }
                }
                ++drawIndex;
            }
        }
        quads.clear();
    } else beginColor();
    std::size_t firstQuad = 0;
    while (firstQuad < quads.size())
    {
        if(gridPending && quads[firstQuad].category>=2)submitGroundGrid();
        const auto textureFor = [this](const RenderQuad& quad) {
            if(quad.surface)return implementation_->materialTexture(quad.texture);
            const auto found = implementation_->textures.find(quad.texture);
            return found == implementation_->textures.end()
                ? implementation_->whiteTexture
                : found->second;
        };
        const bgfx::TextureHandle batchTexture = textureFor(quads[firstQuad]);
        std::size_t quadCount = 1;
        while (firstQuad + quadCount < quads.size()
            && !quads[firstQuad].surface && !quads[firstQuad+quadCount].surface
            && !(gridPending && quads[firstQuad+quadCount].category>=2)
            && quadCount < maximumSpritesPerBatch
            && textureFor(quads[firstQuad + quadCount]).idx == batchTexture.idx
            && quads[firstQuad+quadCount].state == quads[firstQuad].state
            && quads[firstQuad+quadCount].cutoff == quads[firstQuad].cutoff)
        {
            ++quadCount;
        }
        bgfx::TransientVertexBuffer vertexBuffer;
        bgfx::TransientIndexBuffer indexBuffer;
        if (!bgfx::allocTransientBuffers(
                &vertexBuffer,
                implementation_->spriteVertexLayout,
                static_cast<std::uint32_t>(quadCount * 4),
                &indexBuffer,
                static_cast<std::uint32_t>(quadCount * 6)))
        {
            return false;
        }

        auto* vertices = reinterpret_cast<SpriteVertex*>(vertexBuffer.data);
        auto* indices = reinterpret_cast<std::uint16_t*>(indexBuffer.data);
        for (std::size_t quadIndex = 0; quadIndex < quadCount; ++quadIndex)
        {
            const auto& quad = quads[firstQuad + quadIndex];
            const std::uint32_t packedColor = packVertexColor(quad.color);
            const std::size_t vertexOffset = quadIndex * 4;
            for (std::size_t cornerIndex = 0; cornerIndex < spriteCorners.size(); ++cornerIndex)
            {
                const auto& corner = spriteCorners[cornerIndex];
            const glm::vec4 position = quad.geometry?glm::vec4(quad.geometry->corners[cornerIndex],1):quad.model
                    * glm::vec4(corner.x, corner.y, corner.z, 1.0F);
                vertices[vertexOffset + cornerIndex] = SpriteVertex{
                    position.x, position.y, position.z,
                    spriteCornerUv(quad.uvRect,corner.u,corner.v).x, spriteCornerUv(quad.uvRect,corner.u,corner.v).y, packedColor};
            }
            const std::size_t indexOffset = quadIndex * spriteIndices.size();
            for (std::size_t localIndex = 0; localIndex < spriteIndices.size(); ++localIndex)
            {
                indices[indexOffset + localIndex] = static_cast<std::uint16_t>(
                    vertexOffset + spriteIndices[localIndex]);
            }
        }

        const glm::mat4 identity(1.0F);
        bgfx::setTransform(glm::value_ptr(identity));
        bgfx::setTexture(0, implementation_->spriteTextureUniform, batchTexture);
        bgfx::setVertexBuffer(0, &vertexBuffer);
        bgfx::setIndexBuffer(&indexBuffer);
        bgfx::setState(quads[firstQuad].state);
        implementation_->bindSurface(quads[firstQuad].surface.value_or(Core::SurfaceMaterial{}),quads[firstQuad].model);
        const glm::vec4 options{quads[firstQuad].cutoff,quads[firstQuad].surface?static_cast<float>(quads[firstQuad].surface->alphaMode):2.0F,quads[firstQuad].surface?1.0F:0.0F,0};
        bgfx::setUniform(implementation_->spriteOptions,glm::value_ptr(options));
        bgfx::submit(viewport, implementation_->spriteProgram);
        firstQuad += quadCount;
    }
    if(gridPending)submitGroundGrid();
    // Sequential view: this final pass overlays scene depth, selection and X-Ray lines.
    // No culling/depth test/depth writes; planar handles are visible from either side.
    const auto submitOverlayVertices = [&](std::span<const OverlayVertex> vertices) {
        if (vertices.empty()) return true;
        bgfx::TransientVertexBuffer buffer;
        const auto count=static_cast<std::uint32_t>(vertices.size());
        if(bgfx::getAvailTransientVertexBuffer(count,implementation_->spriteVertexLayout)<count)return false;
        bgfx::allocTransientVertexBuffer(&buffer,count,implementation_->spriteVertexLayout);
        std::memcpy(buffer.data,vertices.data(),vertices.size()*sizeof(OverlayVertex));
        const glm::mat4 identity(1);const glm::vec4 options(0);
        bgfx::setTransform(glm::value_ptr(identity));bgfx::setVertexBuffer(0,&buffer);
        bgfx::setTexture(0,implementation_->spriteTextureUniform,implementation_->whiteTexture);
        bgfx::setUniform(implementation_->spriteOptions,glm::value_ptr(options));
        bgfx::setState(overlayTriangleRenderState);
        bgfx::submit(viewport,implementation_->spriteProgram);
        return true;
    };
    if (!cameraFrustum.empty()) {
        implementation_->resetSurface();
        const auto vertices = cameraFrustumVertices(cameraFrustum, viewProjection, width, height,
            bgfx::getCaps()->homogeneousDepth);
        if (!submitOverlayVertices(vertices)) return false;
    }
    const auto submitOverlayTriangles=[&](std::span<const OverlayTriangle> triangles) {
        implementation_->resetSurface();
        for(std::size_t first=0;first<triangles.size();first+=maximumOverlayTrianglesPerBatch) {
            const auto vertices=buildOverlayTriangleVertices(triangles.subspan(first,std::min(maximumOverlayTrianglesPerBatch,triangles.size()-first)));
            if (!submitOverlayVertices(vertices)) return false;
        }
        return true;
    };
    if(!spriteOutline.empty() && !submitOverlayTriangles(spriteOutline))return false;
    if(!submitOverlayTriangles(gizmoTriangles))return false;
    if(editorView&&!submitOverlayTriangles(editorView->overlayTriangles))return false;
    if(!implementation_->captureDirectory.empty()) {
        const auto frame=++implementation_->captureFrames[viewport];
        const auto [projection,first]=implementation_->captureProjection.try_emplace(viewport,camera.projectionMode);
        const bool transition=!first&&projection->second!=camera.projectionMode;
        projection->second=camera.projectionMode;
        const bool change=transition && Screenshot::wants(viewport,frame,"transition");
        const bool numbered=Screenshot::wants(viewport,frame);
        bgfx::FrameBufferHandle buffer=BGFX_INVALID_HANDLE;
        if(implementation_->embeddedMode)buffer=implementation_->embeddedViews.at(viewport).frameBuffer;
        if(change || numbered)
            Screenshot::request(buffer,viewport,frame,(change?"-projection-transition-":"-frame-")+std::to_string(frame));
        if(Screenshot::wants(viewport,frame,"gizmo") && showTransformGizmo && selectedEntity.isValid() &&
           spatialMode && !transition && !numbered && implementation_->capturedGizmoTools.emplace(viewport,gizmoTool).second)
            Screenshot::request(buffer,viewport,frame,"-gizmo-"+std::to_string(gizmoTool));
    }
    submittedBounds.valid=true;
    return true;
}

catch (const std::logic_error& error)
{
    if (implementation_->lastTransformError != error.what()) spdlog::error("Spatial viewport: {}",error.what());
    implementation_->lastTransformError=error.what();
    bgfx::setViewClear(viewport,BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH,clearColor,1.0F,0);
    bgfx::touch(viewport);
    return false;
}

void Renderer::renderGameUi(ViewportId viewport, const Runtime::GameUi& ui)
{
    renderUiQuads(viewport,ui.quads());
}

void Renderer::renderUiQuads(ViewportId viewport, std::span<const Runtime::UiQuad> quads,
    std::span<const Scene::EntityIcon> icons, float pixelRatio)
{
    const auto total = icons.empty() ? quads.size() : icons.size();
    if (!isInitialized() || viewport >= 128 || !total) return;
    implementation_->resetSurface();
    const auto view = static_cast<bgfx::ViewId>(viewport + 128);
    auto width = implementation_->width, height = implementation_->height;
    bgfx::FrameBufferHandle framebuffer = BGFX_INVALID_HANDLE;
    if (implementation_->embeddedMode)
    {
        const auto found = implementation_->embeddedViews.find(viewport);
        if (found == implementation_->embeddedViews.end()) return;
        framebuffer = found->second.frameBuffer;
        width = found->second.width; height = found->second.height;
    }
    if (!width || !height) return;
    bgfx::setViewFrameBuffer(view, framebuffer);
    bgfx::setViewRect(view, 0, 0, static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height));
    bgfx::setViewClear(view, BGFX_CLEAR_NONE);
    bgfx::setViewMode(view, bgfx::ViewMode::Sequential);
    const auto projection = bgfx::getCaps()->homogeneousDepth
        ? glm::orthoRH_NO(0.0F, 1280.0F, 720.0F, 0.0F, -1.0F, 1.0F)
        : glm::orthoRH_ZO(0.0F, 1280.0F, 720.0F, 0.0F, -1.0F, 1.0F);
    const glm::mat4 identity(1);
    bgfx::setViewTransform(view, glm::value_ptr(identity), glm::value_ptr(projection));
    auto texture = implementation_->whiteTexture;
    std::uint64_t blend = BGFX_STATE_BLEND_ALPHA;
    const auto isOrigin=[](const auto& icon){return icon.kind==Scene::EntityIconKind::Origin;};
    const auto atlasIcon=std::find_if_not(icons.begin(),icons.end(),isOrigin);
    const auto sourceSize = atlasIcon==icons.end() ? 0U : EntityIconAtlas::sourceSize(atlasIcon->rect.z * pixelRatio);
    const auto canvasScale = pixelRatio * glm::vec4(1280.F / width, 720.F / height, 1280.F / width, 720.F / height);
    if (sourceSize) {
        auto [it, inserted] = implementation_->iconAtlases.try_emplace(sourceSize);
        if (inserted) it->second = createIconAtlas(sourceSize);
        texture = it->second;
        if (!bgfx::isValid(texture)) return;
        blend = BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_INV_SRC_ALPHA);
    }
    std::size_t first = 0;
    while (first < total)
    {
        auto count = std::min(maximumSpritesPerBatch, total - first);
        const bool origin=!icons.empty() && isOrigin(icons[first]);
        if (!icons.empty()) {
            // A hollow diamond uses two rings of four vertices.
            if (origin) count=std::min<std::size_t>(count,8191);
            std::size_t run=1;
            while (run<count && isOrigin(icons[first+run])==origin) ++run;
            count=run;
        }
        bgfx::TransientVertexBuffer vb;
        bgfx::TransientIndexBuffer ib;
        if (!bgfx::allocTransientBuffers(&vb, implementation_->spriteVertexLayout,
            static_cast<std::uint32_t>(count * (origin?8:4)), &ib, static_cast<std::uint32_t>(count * (origin?24:6)))) break;
        auto* vertices = reinterpret_cast<SpriteVertex*>(vb.data);
        auto* indices = reinterpret_cast<std::uint16_t*>(ib.data);
        for (std::size_t i = 0; i < count; ++i)
        {
            glm::vec4 uv(0, 0, 1, 1);
            Runtime::UiQuad quad;
            if (icons.empty()) {
                quad = quads[first + i];
            } else {
                const auto& icon = icons[first + i];
                const auto rect = icon.rect * canvasScale;
                const float opacity = icon.enabled ? 1.0F : 0.5F;
                quad = {rect.x, rect.y, rect.z, rect.w, glm::vec4(opacity)};
                if (origin) {
                    const auto center=glm::vec2(rect)+glm::vec2(rect.z,rect.w)*.5F;
                    const auto radius=glm::vec2(rect.z,rect.w)*.5F;
                    constexpr glm::vec2 axes[]={{0,-1},{1,0},{0,1},{-1,0}};
                    const auto tint=packVertexColor(icon.tint);
                    for (unsigned k=0;k<4;++k) {
                        const auto offset=radius*axes[k];
                        const auto outer=center+offset,inner=center+offset*(icon.selected?.6F:.72F);
                        vertices[i*8+k]={outer.x,outer.y,0,0,0,tint};
                        vertices[i*8+4+k]={inner.x,inner.y,0,0,0,tint};
                        const auto next=(k+1)%4;
                        unsigned j=0;
                        for (auto index:{k,next,next+4,k,next+4,k+4})
                            indices[i*24+k*6+j++]=static_cast<std::uint16_t>(i*8+index);
                    }
                    continue;
                }
                uv = EntityIconAtlas::uv(icon, sourceSize);
            }
            const auto color = packVertexColor(quad.color);
            vertices[i*4] = {quad.x, quad.y, 0, uv.x, uv.y, color};
            vertices[i*4+1] = {quad.x + quad.width, quad.y, 0, uv.z, uv.y, color};
            vertices[i*4+2] = {quad.x + quad.width, quad.y + quad.height, 0, uv.z, uv.w, color};
            vertices[i*4+3] = {quad.x, quad.y + quad.height, 0, uv.x, uv.w, color};
            for (std::size_t j = 0; j < spriteIndices.size(); ++j)
                indices[i*6+j] = static_cast<std::uint16_t>(i*4+spriteIndices[j]);
        }
        bgfx::setTransform(glm::value_ptr(identity));
        bgfx::setTexture(0, implementation_->spriteTextureUniform, origin?implementation_->whiteTexture:texture);
        bgfx::setVertexBuffer(0, &vb); bgfx::setIndexBuffer(&ib);
        const glm::vec4 options(0); bgfx::setUniform(implementation_->spriteOptions,glm::value_ptr(options));
        bgfx::setState(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | (origin ? BGFX_STATE_BLEND_ALPHA : blend) | BGFX_STATE_MSAA);
        bgfx::submit(view, implementation_->spriteProgram);
        first += count;
    }
}

bool Renderer::setLinearTexture(Core::Uuid id,std::uint32_t w,std::uint32_t h,std::span<const float> rgba)
{
    if (!isInitialized() || !id.isValid() || !w || !h || w>4096 || h>2048 || rgba.size()!=w*h*4)
        return false;
    if (!(bgfx::getCaps()->formats[bgfx::TextureFormat::RGBA16F]&BGFX_CAPS_FORMAT_TEXTURE_2D)) return false;
    std::vector<std::uint16_t> pixels;
    pixels.reserve(rgba.size());
    for (float value:rgba) {
        if (!(value>=0 && value<=65504)) return false;
        pixels.push_back(glm::packHalf1x16(value));
    }
    auto handle=bgfx::createTexture2D(static_cast<std::uint16_t>(w),static_cast<std::uint16_t>(h),false,1,
        bgfx::TextureFormat::RGBA16F,BGFX_SAMPLER_V_CLAMP,bgfx::copy(pixels.data(),w*h*8));
    if (!bgfx::isValid(handle)) return false;
    removeTexture(id);
    implementation_->textures.emplace(id,handle);
    implementation_->linearTextures.insert(id);
    return true;
}

bool Renderer::setTexture(
    const Core::Uuid id,
    const std::uint32_t width,
    const std::uint32_t height,
    const std::span<const std::uint8_t> rgba8Pixels)
{
    if (!isInitialized() || !id.isValid() || width == 0 || height == 0)
        return false;
    const std::uint32_t maximumSize = bgfx::getCaps()->limits.maxTextureSize;
    const std::uint64_t requiredSize =
        static_cast<std::uint64_t>(width) * height * 4U;
    if (width > maximumSize || height > maximumSize
        || width > std::numeric_limits<std::uint16_t>::max()
        || height > std::numeric_limits<std::uint16_t>::max()
        || requiredSize > std::numeric_limits<std::uint32_t>::max()
        || rgba8Pixels.size() != requiredSize)
    {
        return false;
    }
    const bgfx::TextureHandle replacement = bgfx::createTexture2D(
        static_cast<std::uint16_t>(width),
        static_cast<std::uint16_t>(height),
        false,
        1,
        bgfx::TextureFormat::RGBA8,
        BGFX_SAMPLER_U_CLAMP | BGFX_SAMPLER_V_CLAMP,
        bgfx::copy(rgba8Pixels.data(), static_cast<std::uint32_t>(requiredSize)));
    if (!bgfx::isValid(replacement))
        return false;
    implementation_->environmentMaps.remove(id);
    implementation_->linearTextures.erase(id);
    bgfx::setName(replacement, id.toString().c_str());
    const auto found = implementation_->textures.find(id);
    if (found != implementation_->textures.end())
    {
        bgfx::destroy(found->second);
        found->second = replacement;
    }
    else
    {
        implementation_->textures.emplace(id, replacement);
    }
    return true;
}

void Renderer::removeTexture(const Core::Uuid id)
{
    if (!isInitialized())
        return;
    const auto found = implementation_->textures.find(id);
    if (found == implementation_->textures.end())
        return;
    bgfx::destroy(found->second);
    implementation_->environmentMaps.remove(id);
    implementation_->linearTextures.erase(id);
    implementation_->textures.erase(found);
}

bool Renderer::hasTexture(const Core::Uuid id) const noexcept
{
    return isInitialized() && implementation_->textures.contains(id);
}

void Renderer::shutdown()
{
    if (!isInitialized())
    {
        return;
    }
    if (!implementation_->profileOutput.empty()) {
        if (std::filesystem::exists(implementation_->profileOutput)) spdlog::error("Frame profile export target already exists");
        else {
            std::ostringstream output;
            const bool written = implementation_->profiler.writeCsv(output);
            output.flush();
            if (!written || !output || !Arc::Core::writeNewTextFileAtomic(implementation_->profileOutput,output.str())) spdlog::error("Frame profile export failed");
        }
    }
    implementation_->profiler.cancelFrame();

    implementation_->snapshots.close();
    for (const auto& [id, texture] : implementation_->textures)
    {
        static_cast<void>(id);
        if (bgfx::isValid(texture))
            bgfx::destroy(texture);
    }
    implementation_->environmentMaps.clear();
    implementation_->linearTextures.clear();
    implementation_->textures.clear();
    clearModels();
    if(bgfx::isValid(implementation_->meshProgram))bgfx::destroy(implementation_->meshProgram);
    if(bgfx::isValid(implementation_->skinProgram))bgfx::destroy(implementation_->skinProgram);
    if(bgfx::isValid(implementation_->skinMatrices))bgfx::destroy(implementation_->skinMatrices);
    if(bgfx::isValid(implementation_->skinNormals))bgfx::destroy(implementation_->skinNormals);
    if(bgfx::isValid(implementation_->skinWorldNormal))bgfx::destroy(implementation_->skinWorldNormal);
    if(bgfx::isValid(implementation_->meshColor))bgfx::destroy(implementation_->meshColor);
    if(bgfx::isValid(implementation_->meshOptions))bgfx::destroy(implementation_->meshOptions);
    if (bgfx::isValid(implementation_->spriteProgram))
        bgfx::destroy(implementation_->spriteProgram);
    for (const auto& [size, texture] : implementation_->iconAtlases)
        if (bgfx::isValid(texture)) bgfx::destroy(texture);
    implementation_->iconAtlases.clear();
    if (bgfx::isValid(implementation_->whiteTexture))
        bgfx::destroy(implementation_->whiteTexture);
    if (bgfx::isValid(implementation_->spriteOptions)) bgfx::destroy(implementation_->spriteOptions);
    if (bgfx::isValid(implementation_->spriteTextureUniform))
        bgfx::destroy(implementation_->spriteTextureUniform);
    if (bgfx::isValid(implementation_->diagnosticProgram))
    {
        bgfx::destroy(implementation_->diagnosticProgram);
    }
    if (bgfx::isValid(implementation_->diagnosticVertexBuffer))
    {
        bgfx::destroy(implementation_->diagnosticVertexBuffer);
    }
    for (const auto& [viewport, embeddedView] : implementation_->embeddedViews)
    {
        implementation_->releaseSun(viewport);
    bgfx::setViewFrameBuffer(viewport, BGFX_INVALID_HANDLE);
        bgfx::destroy(embeddedView.frameBuffer);
    }
    implementation_->embeddedViews.clear();

    implementation_->destroyLighting();
    bgfx::shutdown();
    implementation_->initialized = false;
    spdlog::info("ArcRenderer shut down");
}

bool Renderer::isInitialized() const noexcept
{
    return implementation_ && implementation_->initialized;
}

bool Renderer::configureFrameProfiling(bool enabled, double hitchThresholdMs)
{
    return implementation_ && implementation_->profiler.configure(enabled, hitchThresholdMs);
}

Core::FrameProfileSnapshot Renderer::frameProfile() const
{
    return implementation_ ? implementation_->profiler.snapshot() : Core::FrameProfileSnapshot{};
}

void Renderer::clearFrameProfile()
{
    if (implementation_) implementation_->profiler.clear();
}
}
