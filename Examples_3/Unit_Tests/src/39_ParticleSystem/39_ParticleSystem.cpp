/*
 *
 * Copyright (c) 2017-2025 The Forge Interactive Inc.
 *
 * This file is part of The-Forge
 * (see https://github.com/ConfettiFX/The-Forge).
 *
 * Licensed to the Apache Software Foundation (ASF) under one
 * or more contributor license agreements.  See the NOTICE file
 * distributed with this work for additional information
 * regarding copyright ownership.  The ASF licenses this file
 * to you under the Apache License, Version 2.0 (the
 * "License"); you may not use this file except in compliance
 * with the License.  You may obtain a copy of the License at
 *
 *   http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing,
 * software distributed under the License is distributed on an
 * "AS IS" BASIS, WITHOUT WARRANTIES OR CONDITIONS OF ANY
 * KIND, either express or implied.  See the License for the
 * specific language governing permissions and limitations
 * under the License.
 */

/********************************************************************************************************
 *
 * The Forge - PARTICLE SYSTEM UNIT TEST
 *
 * The purpose of this demo is to show GPU-driven particle system of The-Forge.
 *
 *********************************************************************************************************/
#if defined(ENABLE_REMOTE_STREAMING)
#include "../../../../../Remote-Editor/RemoteEditor/src/Stream/IStream.h"
#endif
#include "../../../../Common_3/Application/Interfaces/IApp.h"
#include "../../../../Common_3/Application/Interfaces/ICamera.h"
#include "../../../../Common_3/Application/Interfaces/IFont.h"
#include "../../../../Common_3/Application/Interfaces/IProfiler.h"
#include "../../../../Common_3/Application/Interfaces/IScreenshot.h"
#include "../../../../Common_3/Application/Interfaces/IUI.h"
#include "../../../../Common_3/Game/Interfaces/IScripting.h"
#include "../../../../Common_3/Graphics/Interfaces/IGraphics.h"
#include "../../../../Common_3/OS/Interfaces/IInput.h"
#include "../../../../Common_3/Renderer/Interfaces/IParticleSystem.h"
#include "../../../../Common_3/Renderer/Interfaces/IVisibilityBuffer.h"
#include "../../../../Common_3/Resources/ResourceLoader/Interfaces/IResourceLoader.h"
#include "../../../../Common_3/Utilities/Interfaces/IFileSystem.h"
#include "../../../../Common_3/Utilities/Interfaces/ILog.h"
#include "../../../../Common_3/Utilities/Interfaces/IMath.h"
#include "../../../../Common_3/Utilities/Interfaces/ITime.h"

#include "../../../../Common_3/Utilities/RingBuffer.h"
#include "../../../Visibility_Buffer/src/SanMiguel.h"

// Gizmo system
#if defined(REMOTE_SERVER)
#include "../../../../Common_3/Application/Interfaces/IGizmo.h"
#endif

// fsl
#define NO_FSL_DEFINITIONS
#include "../../../../Common_3/Graphics/FSL/defaults.h"
#include "../../../../Common_3/Graphics/FSL/fsl_srt.h"
#include "../../../../Common_3/Utilities/Math/ShaderUtilities.h"
#include "Shaders/FSL/ShaderDefs.h.fsl"
#include "./Shaders/FSL/Global.srt.h"
#include "./Shaders/FSL/LightClusters.srt.h"
#include "./Shaders/FSL/Particle.srt.h"
#include "./Shaders/FSL/ShadowFiltering.srt.h"
#include "./Shaders/FSL/ShadowPass.srt.h"
#include "./Shaders/FSL/TriangleFiltering.srt.h"
#include "./Shaders/FSL/VisibilityBufferShade.srt.h"

#include "../../../../Common_3/Utilities/Interfaces/IMemory.h" // Must be the last include in a cpp file

#define SCENE_SCALE 1.0f
#define EPSILON     (1.e-4f)
#if defined(ANDROID)
#define RESOLUTION_FACTOR 0.5f
#else
#define RESOLUTION_FACTOR 1.0f
#endif

#define CUBE_FACE_SIZE              6

#define DEFAULT_PARTICLE_SETS_COUNT 19
#define PARTICLE_TEXTURES_COUNT     8
#define STATS_COLLECTION_FREQUENCY  30

#define pack2Floats(x, y)           (half(x).sh | (half(y).sh << 16))

#define SHADOWMAP_SIZE              2048

#define FOREACH_SETTING(X)       \
    X(BindlessSupported, 1)      \
    X(AddGeometryPassThrough, 0) \
    X(UseRelaxedThreadGroups, 0)

#define GENERATE_ENUM(x, y)   x,
#define GENERATE_STRING(x, y) #x,
#define GENERATE_STRUCT(x, y) uint32_t m##x = y;

#if defined(ANDROID) || defined(AUTOMATED_TESTING)
#define DEFAULT_ASYNC_COMPUTE false
#else
#define DEFAULT_ASYNC_COMPUTE true
#endif

typedef enum ESettings
{
    FOREACH_SETTING(GENERATE_ENUM) Count
} ESettings;

const char* gSettingNames[] = { FOREACH_SETTING(GENERATE_STRING) };

// Useful for using names directly instead of subscripting an array
struct ConfigSettings
{
    FOREACH_SETTING(GENERATE_STRUCT)
} gGpuSettings;

#define CUBE_SHADOWS_FACE_SIZE 128

// #NOTE: Two sets of resources (one in flight and one being used on CPU)
const uint32_t gDataBufferCount = 2;
uint2          gAppResolution;

// Thread local group sizes
#define RELAXED_LOCAL_GROUP_SIZE 16
bool gUseLocalGroupRelaxed = false;

uint32_t gLightClusterWidth = LIGHT_CLUSTER_WIDTH;
uint32_t gLightClusterHeight = LIGHT_CLUSTER_HEIGHT;

uint32_t gMaxParticlesCount = MAX_PARTICLES_COUNT_HIGH;

/*****************************************************/
/****************Particle System data*****************/
/*****************************************************/

// Particle system constant buffers
ParticleConstantBufferData pParticleSystemConstantData[gDataBufferCount];
Buffer*                    pParticleConstantBuffer[gDataBufferCount];

// Particle system buffers
Buffer* pParticlesBuffer = NULL;
Buffer* pParticleBitfields = NULL;
Buffer* pParticleSetsBuffer = NULL;
Buffer* pTransparencyListBuffer = NULL;
Buffer* pTransparencyListHeadBuffer = NULL;

// Default ParticleSets that are uploaded once to start the simulation and never touched again
ParticleSet* pDefaultParticleSets = NULL;
uint32_t*    pDefaultBitfields = NULL;

// Particle textures
Texture* ppParticleTextures[MAX_PARTICLE_TEXTURES_COUNT] = { NULL };
uint32_t gParticleTextureCount = 0;
Texture* pPerlinNoise = NULL;

// Depth cubemap for shadows
RenderTarget* pDepthCube = NULL;
// Shadow collector
Texture*      pShadowCollector = NULL;
Texture*      pFilteredShadowCollector = NULL;

/******************************************************/
// Fireflies
/******************************************************/
float gFirefliesFlockRadius = 5.0f;
float gFirefliesMinHeight = 1.5f;
float gFirefliesMaxHeight = 6.0f;

float gFirefliesElevationSpeeds[MAX_PARTICLE_ATTRACTORS_COUNT] = { 0.1f, 0.15f, 0.2f, 0.1f };
float gFirefliesWhirlSpeeds[MAX_PARTICLE_ATTRACTORS_COUNT] = { -0.3f, 0.4f, -0.8f, 0.6f };

float gFirefliesWhirlAngles[MAX_PARTICLE_ATTRACTORS_COUNT] = { 0.0f, PI / 4, PI / 2, (3 * PI) / 2 };
float gFirefliesElevationTs[MAX_PARTICLE_ATTRACTORS_COUNT] = { 0.0f, 0.25f, 0.5f, 0.25f };

// Rain
float gGroundWetnessT = 0.0f;
float gGroundWetnessSpeed = 0.1f;

/******************************************************/
// Shadowmap filtering
/******************************************************/
Pipeline* pPipelineFilterShadows = NULL;
Shader*   pShaderFilterShadows = NULL;

bool   gEnableDayNightCycle = true;
float  gDayNightCycleSpeed = 0.1f;
float2 gSunControl = { -1.556f, -0.58f };
float  gESMControl = 225.0f;

uint32_t gShadowPushConstsIndex = 0;
uint32_t gShadowFilteringPushConstsIndex = 0;

UIWindowDesc gWindowDesc;
bool         gEnableUIRendering = true;
float4       gTextColor = { 1, 1, 1, 1 };

// True on the first frame
bool gJustLoaded = true;
bool gAsyncComputeEnabled = DEFAULT_ASYNC_COMPUTE;
// True after 10 seconds since the start of the app
bool gParticlesLoaded = false;
// True 4 seconds after changing the light direction
bool gFirefliesLoaded = false;

#if defined(FORGE_DEBUG) && !defined(AUTOMATED_TESTING)
bstring gParticleStatsText = bempty();
#endif

/************************************************************************/
// Per frame staging data
/************************************************************************/
struct PerFrameData
{
    // Stores the camera/eye position in object space for cluster culling
    vec3                    gEyeObjectSpace[NUM_CULLING_VIEWPORTS] = {};
    PerFrameConstantsData   gPerFrameUniformData = {};
    PerFrameVBConstantsData gPerFrameVBUniformData = {};

    uint32_t gDrawCount[NUM_GEOMETRY_SETS] = {};
};

/************************************************************************/
// Profiling
/************************************************************************/
ProfileToken      gGraphicsProfileToken;
ProfileToken      gComputeProfileToken;
/************************************************************************/
// Rendering data
/************************************************************************/
Renderer*         pRenderer = NULL;
VisibilityBuffer* pVisibilityBuffer = NULL;
/************************************************************************/
// Queues and Command buffers
/************************************************************************/
Queue*            pComputeQueue = NULL;
Queue*            pGraphicsQueue = NULL;
GpuCmdRing        gGraphicsCmdRing = {};
GpuCmdRing        gComputeCmdRing = {};
/************************************************************************/
// Swapchain
/************************************************************************/
SwapChain*        pSwapChain = NULL;
Semaphore*        pImageAcquiredSemaphore = NULL;
Semaphore*        pPresentSemaphore = NULL;
Semaphore*        gPrevGraphicsSemaphore = NULL;
Semaphore*        gComputeSemaphores[gDataBufferCount] = {};

/************************************************************************/
// descriptor sets
/************************************************************************/
DescriptorSet* pDescriptorSetPersistent = NULL;
DescriptorSet* pDescriptorSetPerFrame = NULL;
DescriptorSet* pDescriptorSetParticlePerBatch = NULL;
DescriptorSet* pDescriptorSetTriangleFilteringPerBatch = NULL;
DescriptorSet* pDescriptorSetClusterLightsPerBatch = NULL;
DescriptorSet* pDescriptorSetVisibilityBufferShadePerBatch = NULL;
/************************************************************************/
// Clear buffers pipeline
/************************************************************************/
Shader*        pShaderClearBuffers = NULL;
Pipeline*      pPipelineClearBuffers = NULL;
/************************************************************************/
// Triangle filtering pipeline
/************************************************************************/
Shader*        pShaderTriangleFiltering = NULL;
Pipeline*      pPipelineTriangleFiltering = NULL;
/************************************************************************/
// Clear light clusters pipeline
/************************************************************************/
Shader*        pShaderClearLightClusters = NULL;
Pipeline*      pPipelineClearLightClusters = NULL;
/************************************************************************/
// "Downsample" depth buffer pipeline
/************************************************************************/
Shader*        pShaderDownsampleDepth = NULL;
Pipeline*      pPipelineDownsampleDepth = NULL;
RenderTarget*  pRenderTargetDownsampleDepth = NULL;
uint32_t       gDownsamplePushConstantsIndex = 0;
/************************************************************************/
// Compute depth bounds pipeline
/************************************************************************/
Shader*        pShaderComputeDepthBounds = NULL;
Shader*        pShaderComputeDepthCluster = NULL;
Pipeline*      pPipelineComputeDepthBounds = NULL;
Pipeline*      pPipelineComputeDepthCluster = NULL;
Buffer*        pDepthBoundsBuffer = NULL;
uint32_t       gDepthBoundsPushConstsIndex = 0;
/************************************************************************/
// Compute light clusters pipeline
/************************************************************************/
Shader*        pShaderClusterLights = NULL;
Pipeline*      pPipelineClusterLights = NULL;
/************************************************************************/
// Shadow pass pipeline
/************************************************************************/
Shader*        pShaderShadowPass[NUM_GEOMETRY_SETS] = { NULL };
Pipeline*      pPipelineShadowPass[NUM_GEOMETRY_SETS] = { NULL };
/************************************************************************/
// VB pass pipeline
/************************************************************************/
Shader*        pShaderVisibilityBufferPass[NUM_GEOMETRY_SETS] = {};
Pipeline*      pPipelineVisibilityBufferPass[NUM_GEOMETRY_SETS] = {};
/************************************************************************/
// VB shade pipeline
/************************************************************************/
Shader*        pShaderVisibilityBufferShade = NULL;
Pipeline*      pPipelineVisibilityBufferShadeSrgb = NULL;
/************************************************************************/
// Clean texture pipeline
/************************************************************************/
Shader*        pShaderCleanTexture = NULL;
Pipeline*      pPipelineCleanTexture = NULL;

/************************************************************************/
// Particles shaders and pipeline
/************************************************************************/
Shader* pParticleRenderShader = NULL;
Shader* pParticleSimulateShader = NULL;

Pipeline* pParticleRenderPipeline = NULL;
Pipeline* pParticleSimulatePipeline = NULL;

/************************************************************************/
// Present pipeline
/************************************************************************/
Shader*   pShaderPresent = NULL;
Shader*   pShaderBlit = NULL;
Pipeline* pPipelineResolveOIT = NULL;
Pipeline* pPipelineBlit = NULL;

/************************************************************************/
// Render targets
/************************************************************************/
RenderTarget* pDepthBuffer = NULL;
RenderTarget* pRenderTargetVBPass = NULL;
RenderTarget* pRenderTargetShadow = NULL;
RenderTarget* pScreenRenderTarget = NULL;
#if defined(REMOTE_SERVER)
RenderTarget* pResolvedOITTarget = NULL;
#endif
/************************************************************************/
// Samplers
/************************************************************************/
Sampler*         pSamplerTrilinearAniso = NULL;
Sampler*         pSamplerBilinear = NULL;
Sampler*         pSamplerPointClamp = NULL;
Sampler*         pSamplerBilinearClamp = NULL;
Sampler*         pPointClampBorderSampler = NULL;
Sampler*         pSamplerBilinearClampMipless = NULL;
/************************************************************************/
// Bindless texture array
/************************************************************************/
Texture**        gDiffuseMapsStorage = NULL;
Texture**        gNormalMapsStorage = NULL;
Texture**        gSpecularMapsStorage = NULL;
/************************************************************************/
// Vertex buffers for the scene
/************************************************************************/
Geometry*        pGeom = NULL;
VBMeshInstance*  pVBMeshInstances = NULL;
VBPreFilterStats gVBPreFilterStats[gDataBufferCount] = {};
VBPreFilterStats gVBZeroStats[gDataBufferCount] = {};

/************************************************************************/
// Indirect buffers
/************************************************************************/
Buffer* pPerFrameUniformBuffers[gDataBufferCount] = { NULL };
enum
{
    VB_UB_COMPUTE = 0,
    VB_UB_GRAPHICS,
    VB_UB_COUNT
};

#define SHADOW_CONSTANTS_BUFFERS_COUNT (7 * MAX_SHADOW_COUNT)
Buffer*        pPerFrameVBUniformBuffers[VB_UB_COUNT][gDataBufferCount] = {};
DescriptorSet* pDescriptorSetShadowFilteringPerDraw = NULL;
Buffer*        pShadowFilteringConstantsUniformBuffers[gDataBufferCount][2] = {};
DescriptorSet* pDescriptorSetShadowConstantsPerDraw = NULL;
Buffer*        pShadowConstantsBuffers[gDataBufferCount][SHADOW_CONSTANTS_BUFFERS_COUNT] = {};
// Buffers containing all indirect draw commands per geometry set (no culling)
Buffer*        pMeshConstantsBuffer = NULL;

/************************************************************************/
// Other buffers for lighting, point lights,...
/************************************************************************/
Buffer*      pLightClustersCount = NULL;
Buffer*      pLightClusters = NULL;
uint64_t     gFrameCount = 0;
uint32_t     gMeshCount = 0;
uint32_t     gMaterialCount = 0;
FontDrawDesc gFrameTimeDraw;
uint32_t     gFontID = 0;
float        gCurrTime = 0.0f;

/************************************************************************/
ICamera*     pCamera = NULL;
/************************************************************************/
// CPU staging data
/************************************************************************/
PerFrameData gPerFrame[gDataBufferCount] = {};

/************************************************************************/
// Camera walking
/************************************************************************/
static float gCameraWalkingTime = 0.0f;
float3*      gCameraPathData;
uint         gCameraPoints;
float        gTotalElpasedTime;
bool         gCameraWalking = false;
float        gCameraWalkingSpeed = 1.0;

bool gDrawVB = true;
bool gDrawSkyBox = true;

/************************************************************************/
// Gizmo system
/************************************************************************/
#if defined(REMOTE_SERVER)
Gizmo* pGizmo = NULL;
Gizmo* pGizmoBoundSpawn = NULL;
Gizmo* pGizmoBoundVisibility = NULL;
Gizmo* pGizmoGrid = NULL;

quat   gGizmoRotation;
float3 gGizmoPosition;
float3 gGizmoBoundSpawn;
float3 gGizmoBoundVisibility;
#define GIZMO_MAIN_PRIORITY          0
#define GIZMO_GRID_PRIORITY          2

#define GIZMO_SERIALIZED_BUFFER_SIZE 1024
uint8_t gGizmoSerializedBuffer[GIZMO_SERIALIZED_BUFFER_SIZE];
#endif

class Particle_System: public IApp
{
public:
    Particle_System() {}

    bool Init()
    {
        // Camera Walking
        loadCameraPath("cameraPath.txt", gCameraPoints, &gCameraPathData);
        gCameraPoints = (uint)29084 / 2;
        gTotalElpasedTime = (float)gCameraPoints * 0.00833f;

        /************************************************************************/
        // Initialize the Forge renderer with the appropriate parameters.
        /************************************************************************/
        ExtendedSettings extendedSettings = {};
        extendedSettings.mNumSettings = ESettings::Count;
        extendedSettings.pSettings = (uint32_t*)&gGpuSettings;
        extendedSettings.ppSettingNames = gSettingNames;

        RendererDesc settings;
        memset(&settings, 0, sizeof(settings));
        settings.pExtendedSettings = &extendedSettings;
        initGPUConfiguration(settings.pExtendedSettings);
        initRenderer(GetName(), &settings, &pRenderer);
        // check for init success
        if (!pRenderer)
        {
            ShowUnsupportedMessage(getUnsupportedGPUMsg());
            return false;
        }
        setupGPUConfigurationPlatformParameters(pRenderer, settings.pExtendedSettings);

        if (gGpuSettings.mUseRelaxedThreadGroups)
        {
            LOGF(LogLevel::eWARNING,
                 "Product of local group sizes exceeds allowed limit of %u. Using relaxed (16, 16) local "
                 "group size instead",
                 pRenderer->pGpu->mMaxTotalComputeThreads);

            gUseLocalGroupRelaxed = true;

            gLightClusterWidth = RELAXED_LOCAL_GROUP_SIZE;
            gLightClusterHeight = RELAXED_LOCAL_GROUP_SIZE;
        }

        if (pRenderer->pGpu->mGpuVendorPreset.mPresetLevel <= GPU_PRESET_LOW)
        {
            gMaxParticlesCount = MAX_PARTICLES_COUNT_LOW;
        }

        QueueDesc queueDesc = {};
        queueDesc.mType = QUEUE_TYPE_COMPUTE;
        queueDesc.mFlag = QUEUE_FLAG_INIT_MICROPROFILE;
        initQueue(pRenderer, &queueDesc, &pComputeQueue);

        queueDesc = {};
        queueDesc.mType = QUEUE_TYPE_GRAPHICS;
        queueDesc.mFlag = QUEUE_FLAG_INIT_MICROPROFILE;
        initQueue(pRenderer, &queueDesc, &pGraphicsQueue);

        GpuCmdRingDesc cmdRingDesc = {};
        cmdRingDesc.pQueue = pGraphicsQueue;
        cmdRingDesc.mPoolCount = gDataBufferCount;
        cmdRingDesc.mCmdPerPoolCount = 2;
        cmdRingDesc.mAddSyncPrimitives = true;
        initGpuCmdRing(pRenderer, &cmdRingDesc, &gGraphicsCmdRing);

        cmdRingDesc = {};
        cmdRingDesc.pQueue = pComputeQueue;
        cmdRingDesc.mPoolCount = gDataBufferCount;
        cmdRingDesc.mCmdPerPoolCount = 1;
        cmdRingDesc.mAddSyncPrimitives = true;
        initGpuCmdRing(pRenderer, &cmdRingDesc, &gComputeCmdRing);

        initSemaphore(pRenderer, &pImageAcquiredSemaphore);
        initSemaphore(pRenderer, &pPresentSemaphore);

        /************************************************************************/
        // Initialize helper interfaces (resource loader, profiler)
        /************************************************************************/
        initResourceLoaderInterface(pRenderer);

        RootSignatureDesc rootDesc = {};
        INIT_RS_DESC(rootDesc, "default.rootsig", "compute.rootsig");
        initRootSignature(pRenderer, &rootDesc);

        // Load fonts
        FontDesc font = {};
        font.pFontPath = "TitilliumText/TitilliumText-Bold.otf";
        fntDefineFonts(&font, 1, &gFontID);

        FontSystemDesc fontRenderDesc = {};
        fontRenderDesc.pRenderer = pRenderer;
        initFontSystem(&fontRenderDesc);

        // Initialize Forge User Interface Rendering
        UserInterfaceDesc uiRenderDesc = {};
        uiRenderDesc.pRenderer = pRenderer;
        uiRenderDesc.pFontIds = &gFontID;
        uiRenderDesc.mFontIdsCount = 1;
        initUserInterface(&uiRenderDesc);

        // Setup scripts
#if !defined(REMOTE_SERVER)
        LuaScriptDesc scriptDesc = {};
        scriptDesc.pScriptFileName = "Test_Rain.lua";
        scriptDesc.pWaitCondition = &gParticlesLoaded;
        luaDefineScripts(&scriptDesc, 1);

        scriptDesc.pScriptFileName = "Test_Fireflies.lua";
        scriptDesc.pWaitCondition = &gFirefliesLoaded;
        luaDefineScripts(&scriptDesc, 1);
#endif
        // Initialize micro profiler and its UI.
        ProfilerDesc profiler = {};
        profiler.pRenderer = pRenderer;
        initProfiler(&profiler);

        gGraphicsProfileToken = initGpuProfiler(pRenderer, pGraphicsQueue, "Graphics");
        gComputeProfileToken = initGpuProfiler(pRenderer, pComputeQueue, "Compute");

        /************************************************************************/
        // Start timing the scene load
        /************************************************************************/
        HiresTimer totalTimer;
        initHiresTimer(&totalTimer);
        /************************************************************************/
        // Setup sampler states
        /************************************************************************/
        // Create sampler for VB render target
        SamplerDesc trilinearDesc = { FILTER_LINEAR,
                                      FILTER_LINEAR,
                                      MIPMAP_MODE_LINEAR,
                                      ADDRESS_MODE_REPEAT,
                                      ADDRESS_MODE_REPEAT,
                                      ADDRESS_MODE_REPEAT,
                                      0.0f,
                                      false,
                                      0.0f,
                                      0.0f,
                                      8.0f };
        SamplerDesc bilinearDesc = { FILTER_LINEAR,       FILTER_LINEAR,       MIPMAP_MODE_LINEAR,
                                     ADDRESS_MODE_REPEAT, ADDRESS_MODE_REPEAT, ADDRESS_MODE_REPEAT };
        SamplerDesc pointDesc = { FILTER_NEAREST,
                                  FILTER_NEAREST,
                                  MIPMAP_MODE_NEAREST,
                                  ADDRESS_MODE_CLAMP_TO_EDGE,
                                  ADDRESS_MODE_CLAMP_TO_EDGE,
                                  ADDRESS_MODE_CLAMP_TO_EDGE };

        SamplerDesc bilinearClampDesc = { FILTER_LINEAR,
                                          FILTER_LINEAR,
                                          MIPMAP_MODE_LINEAR,
                                          ADDRESS_MODE_CLAMP_TO_EDGE,
                                          ADDRESS_MODE_CLAMP_TO_EDGE,
                                          ADDRESS_MODE_CLAMP_TO_EDGE };

        // Sampler
        SamplerDesc pointSamplerBorderDesc = { FILTER_NEAREST,
                                               FILTER_NEAREST,
                                               MIPMAP_MODE_NEAREST,
                                               ADDRESS_MODE_CLAMP_TO_BORDER,
                                               ADDRESS_MODE_CLAMP_TO_BORDER,
                                               ADDRESS_MODE_CLAMP_TO_BORDER };

        // Sampler
        SamplerDesc bilinearMiplessClampDesc = { FILTER_LINEAR,
                                                 FILTER_LINEAR,
                                                 MIPMAP_MODE_NEAREST,
                                                 ADDRESS_MODE_CLAMP_TO_EDGE,
                                                 ADDRESS_MODE_CLAMP_TO_EDGE,
                                                 ADDRESS_MODE_CLAMP_TO_EDGE };

        addSampler(pRenderer, &trilinearDesc, &pSamplerTrilinearAniso);
        addSampler(pRenderer, &bilinearDesc, &pSamplerBilinear);
        addSampler(pRenderer, &pointDesc, &pSamplerPointClamp);
        addSampler(pRenderer, &bilinearClampDesc, &pSamplerBilinearClamp);
        addSampler(pRenderer, &bilinearMiplessClampDesc, &pSamplerBilinearClampMipless);
        addSampler(pRenderer, &pointSamplerBorderDesc, &pPointClampBorderSampler);

        /************************************************************************/
        // Load the scene
        /************************************************************************/
        Scene* loadedScene = LoadGeometry();
        // Finish the resource loading process since the next code depends on the loaded resources
        waitForAllResourceLoads();
        exitSanMiguel(loadedScene);

        HiresTimer setupBuffersTimer;
        initHiresTimer(&setupBuffersTimer);

        /************************************************************************/
        // Load buffers
        /************************************************************************/
        // camera constant buffer
        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            BufferLoadDesc bufferLoadDesc = {};
            bufferLoadDesc.mDesc.mSize = sizeof(ParticleConstantBufferData);
            bufferLoadDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            bufferLoadDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
            bufferLoadDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
            bufferLoadDesc.mDesc.pName = "ParticleConstantBuffer";
            bufferLoadDesc.pData = nullptr;
            bufferLoadDesc.mForceReset = true;
            bufferLoadDesc.ppBuffer = &pParticleConstantBuffer[i];
            addResource(&bufferLoadDesc, nullptr);
        }

        // shadow filtering constants buffer
        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            BufferLoadDesc bufferLoadDesc = {};
            bufferLoadDesc.mDesc.mSize = sizeof(ShadowFilteringConstants);
            bufferLoadDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            bufferLoadDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
            bufferLoadDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
            bufferLoadDesc.mDesc.pName = "ShadowFilteringConstants";
            bufferLoadDesc.pData = nullptr;
            bufferLoadDesc.ppBuffer = &pShadowFilteringConstantsUniformBuffers[i][0];
            addResource(&bufferLoadDesc, nullptr);
            bufferLoadDesc.ppBuffer = &pShadowFilteringConstantsUniformBuffers[i][1];
            addResource(&bufferLoadDesc, nullptr);
        }
        BufferLoadDesc bufferLoadDesc = {};
        bufferLoadDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        bufferLoadDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
        bufferLoadDesc.mDesc.mSize = sizeof(ShadowFilteringConstants);
        bufferLoadDesc.mDesc.pName = "ShadowConstants";
        bufferLoadDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
        bufferLoadDesc.pData = NULL;
        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            for (uint32_t j = 0; j < SHADOW_CONSTANTS_BUFFERS_COUNT; ++j)
            {
                bufferLoadDesc.ppBuffer = &pShadowConstantsBuffers[i][j];
                addResource(&bufferLoadDesc, NULL);
            }
        }

        // Buffer containing data for all particles
        bufferLoadDesc = {};
        bufferLoadDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER_RAW | DESCRIPTOR_TYPE_RW_BUFFER_RAW;
        bufferLoadDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
        bufferLoadDesc.mDesc.mFirstElement = 0;
        bufferLoadDesc.mDesc.mStructStride = sizeof(uint32_t);
        bufferLoadDesc.mDesc.mElementCount = gMaxParticlesCount * PARTICLE_DATA_STRIDE;
        bufferLoadDesc.mDesc.mSize = bufferLoadDesc.mDesc.mStructStride * (uint64_t)bufferLoadDesc.mDesc.mElementCount;
        bufferLoadDesc.pData = NULL;
        bufferLoadDesc.mForceReset = false;
        bufferLoadDesc.mDesc.pName = "ParticlesDataBuffer";
        bufferLoadDesc.ppBuffer = &pParticlesBuffer;
        bufferLoadDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
        addResource(&bufferLoadDesc, NULL);
        // Buffer containing the bitfields of the particles
        BufferLoadDesc bitfieldDesc = bufferLoadDesc;
        bitfieldDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
        bitfieldDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
        bitfieldDesc.mDesc.mStructStride = sizeof(uint32_t);
        bitfieldDesc.mDesc.mElementCount = gMaxParticlesCount;
        bitfieldDesc.mDesc.mSize = sizeof(uint32_t) * (uint64_t)bitfieldDesc.mDesc.mElementCount;
        bitfieldDesc.mDesc.pName = "ParticlesBitfields";
        bitfieldDesc.ppBuffer = &pParticleBitfields;
        bitfieldDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
        bitfieldDesc.pData = NULL;
        // Buffer containing the particle sets
        BufferLoadDesc particleSetsDesc = bufferLoadDesc;

        pDefaultParticleSets = (ParticleSet*)tf_malloc(sizeof(ParticleSet) * MAX_PARTICLE_SET_COUNT);
        pDefaultBitfields = (uint32_t*)tf_malloc(sizeof(uint32_t) * gMaxParticlesCount);
        memset((void*)pDefaultParticleSets, 0, sizeof(ParticleSet) * MAX_PARTICLE_SET_COUNT);
        memset(pDefaultBitfields, 0, sizeof(uint32_t) * gMaxParticlesCount);
#if !defined(ENABLE_REMOTE_STREAMING)
        initDefaultParticleSets(pDefaultParticleSets, pDefaultBitfields);
#endif
        particleSetsDesc.pData = pDefaultParticleSets;
        bitfieldDesc.pData = pDefaultBitfields;
        addResource(&bitfieldDesc, NULL);

        particleSetsDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER;
        particleSetsDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
        particleSetsDesc.mDesc.mStructStride = sizeof(ParticleSet);
        particleSetsDesc.mDesc.mElementCount = MAX_PARTICLE_SET_COUNT;
        particleSetsDesc.mDesc.mSize = particleSetsDesc.mDesc.mStructStride * (uint64_t)particleSetsDesc.mDesc.mElementCount;
        particleSetsDesc.mDesc.pName = "ParticleSetsBuffer";
        particleSetsDesc.ppBuffer = &pParticleSetsBuffer;
        particleSetsDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
        addResource(&particleSetsDesc, NULL);
        /************************************************************************/
        // Load textures
        /************************************************************************/
        // Particle textures
        const char* particleTextureNames[] = { "Particles/FireflyParticle.tex", "Particles/WaterSplash.tex", "Particles/SwarmParticle.tex",
                                               "Particles/RainParticle.tex", "Particles/TestWater.tex" };
        TextureLoadDesc particleTexLoad = {};
        particleTexLoad.mCreationFlag = TEXTURE_CREATION_FLAG_SRGB;

        for (uint32_t i = 0; i < 5; i++)
        {
            particleTexLoad.pFileName = particleTextureNames[i];
            particleTexLoad.ppTexture = &ppParticleTextures[gParticleTextureCount++];
            addResource(&particleTexLoad, NULL);
        }

        TextureLoadDesc perlinDesc = {};
        perlinDesc.pFileName = "PerlinNoise.tex";
        perlinDesc.ppTexture = &pPerlinNoise;
        addResource(&perlinDesc, NULL);

        waitForAllResourceLoads();

        // Depth bounds buffer
        BufferLoadDesc bufferBoundsLoad = {};
        bufferBoundsLoad.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
        bufferBoundsLoad.mDesc.mElementCount =
            gLightClusterWidth * VERTICAL_SUBCLUSTER_COUNT * gLightClusterHeight * HORIZONTAL_SUBCLUSTER_COUNT * DEPTH_BOUNDS_ENTRY_SIZE;
        bufferBoundsLoad.mDesc.mStructStride = sizeof(uint);
        bufferBoundsLoad.mDesc.mFirstElement = 0;
        bufferBoundsLoad.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
        bufferBoundsLoad.mDesc.mSize = bufferBoundsLoad.mDesc.mElementCount * bufferBoundsLoad.mDesc.mStructStride;
        bufferBoundsLoad.mDesc.pName = "DepthBoundsBuffer";
        bufferBoundsLoad.ppBuffer = &pDepthBoundsBuffer;
        bufferBoundsLoad.pData = NULL;
        addResource(&bufferBoundsLoad, NULL);

        /************************************************************************/
        // Setup the fps camera for navigating through the scene
        /************************************************************************/
#if !defined(ENABLE_REMOTE_STREAMING)
        vec3 startPosition(8.765f, 4.544f, 12.593f);
#else
        vec3 startPosition(9.722f, 9.111f, 5.097f);
#endif
        vec3                   startLookAt = vec3(0.0f, 4.0f, 1.0f);
        CameraMotionParameters camParams;
        camParams.acceleration = 100;
        camParams.braking = 800;
        camParams.maxSpeed = 50;
        pCamera = initFpsCamera(startPosition, startLookAt);
        pCamera->setMotionParameters(camParams);

#if defined(REMOTE_SERVER)
        GizmoSystemDesc gizmoSystemDesc{};
        gizmoSystemDesc.mFrameCount = gDataBufferCount;
        gizmoSystemDesc.pRenderer = pRenderer;
        gizmoSystemDesc.pCache = NULL;
        initGizmoSystem(&gizmoSystemDesc);
#endif

        // App Actions
        AddCustomInputBindings();
        initScreenshotCapturer(pRenderer, pGraphicsQueue, GetName());
        return true;
    }

#if !defined(ENABLE_REMOTE_STREAMING)
    void initDefaultParticleSets(ParticleSet* pParticleSets, uint32_t* pBitfields)
    {
        const uint32_t maxLightRainParticles = 200000;
        const uint32_t maxHeavyRainParticles = 2000000;
        const uint32_t maxEdgeRainParticles = 200000;
        const uint32_t maxShadowParticles = 8;
        const uint32_t maxLightParticles = 30000;
        const uint32_t maxFakeLightParticles = 50;
        const uint32_t maxLampParticles = 5;
        const uint32_t maxFlyParticlesPerLight = 200;
        const uint32_t maxFountainParticles = 60000;
        const uint32_t maxFountainLowerCupParticles = 100000;
        const uint32_t maxFountainBottomCupRainParticles = 25000;

        const float gSteeringStrength = 2.02f;

        ParticleSet lightSet = {};
        lightSet.AllocatedAndAttractorIndex = 1 << 16;
        lightSet.ParticleSetBitfield = PARTICLE_BITFIELD_LIGHTING_MODE_LIGHT | PARTICLE_BITFIELD_MODULATION_TYPE_LIFETIME;
        lightSet.StartColor = packUnorm4x8(float4(0.43f, 1.0f, 0.13f, 0.1f));
        lightSet.EndColor = packUnorm4x8(float4(0.6f, 1.0f, 0.1f, 0.9f));
        lightSet.SteeringStrengthMinSpeed = pack2Floats(gSteeringStrength, 0.05f);
        lightSet.LightRadiusAndVelocityNoise = pack2Floats(0.5f, 0.05f);
        lightSet.LightPulseSpeedAndOffset = pack2Floats(1.5f, 0.0f);
        lightSet.SpawnVolume = uint2(pack2Floats(10, 6), pack2Floats(8.0f, 0.01f));
        lightSet.RotationAndSpawnVolumeType = uint4(pack2Floats(0, 0), pack2Floats(0, 1), PARTICLE_SPAWN_VOLUME_TYPE_BOX, 0);
        lightSet.VisibilityVolume = lightSet.SpawnVolume;
        lightSet.PositionAndInitialAge = float4(2.0f, 8.0f, 5.0f, 6.5f);
        lightSet.MaxSizeAndSpeed = pack2Floats(0.03f, 0.25f);
        lightSet.ParticlesPerSecond = maxLightParticles / lightSet.PositionAndInitialAge.w;
        lightSet.StartSizeAndTime = pack2Floats(0.0f, 0.3f);
        lightSet.EndSizeAndTime = pack2Floats(0.0f, 0.9f);
        lightSet.TextureIndices = 3 << 16;
        lightSet.MinAndMaxAlpha = pack2Floats(1.0f, 1.0f);
        lightSet.StartVelocity = uint2(pack2Floats(0.0f, 3.0f), pack2Floats(0.0f, 1.0f));
        lightSet.BoidsCohesionAlignmentStrength = pack2Floats(0.45f, 0.65f);
        // lightSet.Acceleration = uint2(pack2Floats(0.0f, 0.5f), pack2Floats(0.0f, 0.0f));
        for (uint32_t i = 0; i < DEFAULT_PARTICLE_SETS_COUNT; i++)
            pParticleSets[i] = {};

        uint32_t particleSetIdx = 0;

        // Shadow casting
        pParticleSets[particleSetIdx] = lightSet;
        pParticleSets[particleSetIdx].StartIdx = 0;
        pParticleSets[particleSetIdx].PositionAndInitialAge = float4(5.0f, 7.0f, 5.0f, 5.0f);
        pParticleSets[particleSetIdx].RotationAndSpawnVolumeType =
            uint4(pack2Floats(0, 0), pack2Floats(0, 1), PARTICLE_SPAWN_VOLUME_TYPE_BOX, 0);
        pParticleSets[particleSetIdx].ParticleSetBitfield = PARTICLE_BITFIELD_LIGHTING_MODE_LIGHTNSHADOW;
        pParticleSets[particleSetIdx].StartColor = packUnorm4x8(float4(0.83f, 1.0f, 0.13f, 0.2f));
        pParticleSets[particleSetIdx].EndColor = packUnorm4x8(float4(0.64f, 1.0f, 0.1f, 0.8f));
        pParticleSets[particleSetIdx].LightRadiusAndVelocityNoise = pack2Floats(3.0f, 0.1f);
        pParticleSets[particleSetIdx].ParticlesPerSecond = maxShadowParticles / pParticleSets[particleSetIdx].PositionAndInitialAge.w;
        pParticleSets[particleSetIdx].SpawnVolume = uint2(pack2Floats(8.0f, 3.0f), pack2Floats(4.0f, 0.1f));
        pParticleSets[particleSetIdx].SteeringStrengthMinSpeed = pack2Floats(gSteeringStrength, 1.0f);
        pParticleSets[particleSetIdx].AlivePeriod = pack2Floats(0.65f, 0.25f);
        pParticleSets[particleSetIdx].VisibilityVolume = uint2(pack2Floats(10.0f, 10.0f), pack2Floats(10.0f, 0.0f));
        pParticleSets[particleSetIdx++].LightPulseSpeedAndOffset = pack2Floats(0.0f, 1.0f);

        // Fireflies
        pParticleSets[particleSetIdx] = lightSet;
        pParticleSets[particleSetIdx].VelocityStretch = 0.0f;
        pParticleSets[particleSetIdx].AlivePeriod = pack2Floats(0.7f, 0.25f);
        pParticleSets[particleSetIdx++].StartIdx = MAX_SHADOW_COUNT;

        // Fireflies Light
        pParticleSets[particleSetIdx] = lightSet;
        pParticleSets[particleSetIdx].VelocityStretch = 0.0f;
        pParticleSets[particleSetIdx].PositionAndInitialAge = float4(2.0f, 3.f, 5.0f, 8.5f);
        pParticleSets[particleSetIdx].RotationAndSpawnVolumeType =
            uint4(pack2Floats(0, 0), pack2Floats(0, 1), PARTICLE_SPAWN_VOLUME_TYPE_BOX, 0);
        pParticleSets[particleSetIdx].SpawnVolume = uint2(pack2Floats(10.f, 3.0f), pack2Floats(8.0f, 0.01f));
        pParticleSets[particleSetIdx].AlivePeriod = pack2Floats(0.65f, 0.15f);
        pParticleSets[particleSetIdx].ParticlesPerSecond = maxFakeLightParticles / pParticleSets[particleSetIdx].PositionAndInitialAge.w;
        pParticleSets[particleSetIdx].MaxSizeAndSpeed = pack2Floats(0.0f, 0.15f);
        pParticleSets[particleSetIdx].LightPulseSpeedAndOffset = pack2Floats(0.0f, 1.0f);
        pParticleSets[particleSetIdx].StartColor = packUnorm4x8(float4(0.43f, 0.5f, 0.13f, 0.25f));
        pParticleSets[particleSetIdx].EndColor = packUnorm4x8(float4(0.24f, 0.5f, 0.1f, 0.5f));
        pParticleSets[particleSetIdx].StartIdx = pParticleSets[particleSetIdx - 1].StartIdx + maxLightParticles;
        pParticleSets[particleSetIdx++].LightRadiusAndVelocityNoise = pack2Floats(4.0f, 0.05f);

        const float3 lampPositions[] = { float3(8.09f, 5.52f, -1.53f), float3(4.60f, 5.52f, -1.53f), float3(-2.81f, 5.52f, -1.53f),
                                         float3(-2.09f, 11.74f, -1.53f), float3(4.22f, 11.74f, -1.53f) };
        for (uint32_t i = 0; i < maxLampParticles; i++)
        {
            pParticleSets[particleSetIdx] = lightSet;
            pParticleSets[particleSetIdx].SpawnVolume = uint2(pack2Floats(0.0f, 0.0f), pack2Floats(0.0f, 0.0f));
            pParticleSets[particleSetIdx].RotationAndSpawnVolumeType =
                uint4(pack2Floats(0, 0), pack2Floats(0, 1), PARTICLE_SPAWN_VOLUME_TYPE_BOX, 0);
            pParticleSets[particleSetIdx].AlivePeriod = pack2Floats(0.45f, 0.25f);
            pParticleSets[particleSetIdx].MaxSizeAndSpeed = pack2Floats(0.01f, 0.0f);
            pParticleSets[particleSetIdx].SteeringStrengthMinSpeed = pack2Floats(0.0f, 0.0f);
            pParticleSets[particleSetIdx].StartColor = packUnorm4x8(float4(1.0f, 0.95f, 0.6f, 0.05f));
            pParticleSets[particleSetIdx].EndColor = packUnorm4x8(float4(1.0f, 0.95f, 0.6f, 0.95f));
            pParticleSets[particleSetIdx].PositionAndInitialAge = float4(lampPositions[i], 40.0f);
            pParticleSets[particleSetIdx].ParticlesPerSecond = 0.025f;
            pParticleSets[particleSetIdx].LightPulseSpeedAndOffset = pack2Floats(0.0f, 1.0f);
            if (i == 0)
                pParticleSets[particleSetIdx].StartIdx = pParticleSets[particleSetIdx - 1].StartIdx + maxFakeLightParticles;
            else
                pParticleSets[particleSetIdx].StartIdx = pParticleSets[particleSetIdx - 1].StartIdx + 1;
            pParticleSets[particleSetIdx++].LightRadiusAndVelocityNoise = pack2Floats(7.0f, 0.0);
        }
        for (uint32_t i = 0; i < maxLampParticles; i++)
        {
            pParticleSets[particleSetIdx] = {};
            pParticleSets[particleSetIdx].AllocatedAndAttractorIndex = 1 << 16;
            pParticleSets[particleSetIdx].StartColor = packUnorm4x8(float4(1.f, 1.f, 1.f, 0.3f));
            pParticleSets[particleSetIdx].EndColor = packUnorm4x8(float4(1.f, 1.f, 1.f, 0.9f));
            pParticleSets[particleSetIdx].PositionAndInitialAge = float4(lampPositions[i], 0.96f);
            pParticleSets[particleSetIdx].RotationAndSpawnVolumeType =
                uint4(pack2Floats(0, 0), pack2Floats(0, 1), PARTICLE_SPAWN_VOLUME_TYPE_BOX, 0);
            pParticleSets[particleSetIdx].ParticlesPerSecond =
                maxFlyParticlesPerLight / pParticleSets[particleSetIdx].PositionAndInitialAge.w;
            pParticleSets[particleSetIdx].SpawnVolume = uint2(pack2Floats(0.36f, 0.32f), pack2Floats(0.39f, 0.001f));
            pParticleSets[particleSetIdx].VisibilityVolume = uint2(pack2Floats(2.f, 2.f), pack2Floats(2.f, 0.001f));
            pParticleSets[particleSetIdx].StartSizeAndTime = pack2Floats(0.0f, 0.0f);
            pParticleSets[particleSetIdx].EndSizeAndTime = pack2Floats(0.0f, 1.0f);
            pParticleSets[particleSetIdx].MaxSizeAndSpeed = pack2Floats(0.007f, 1.0f);
            pParticleSets[particleSetIdx].SteeringStrengthMinSpeed = pack2Floats(0.0f, 0.01f);
            pParticleSets[particleSetIdx].MinAndMaxAlpha = pack2Floats(0.7f, 1.0f);
            pParticleSets[particleSetIdx].VelocityStretch = 0.f;
            pParticleSets[particleSetIdx].LightRadiusAndVelocityNoise = pack2Floats(0.0f, 1.0f);
            pParticleSets[particleSetIdx].TextureIndices = (0 << 16);
            if (i == 0)
                pParticleSets[particleSetIdx].StartIdx = pParticleSets[particleSetIdx - 1].StartIdx + 1;
            else
                pParticleSets[particleSetIdx].StartIdx = pParticleSets[particleSetIdx - 1].StartIdx + maxFlyParticlesPerLight;
            pParticleSets[particleSetIdx++].AlivePeriod = pack2Floats(0.45f, 0.25f);
        }

        // Light Rain
        pParticleSets[particleSetIdx] = {};
        pParticleSets[particleSetIdx].AllocatedAndAttractorIndex = 1 << 16;
        pParticleSets[particleSetIdx].ParticleSetBitfield = PARTICLE_BITFIELD_COLLIDE_WITH_DEPTH_BUFFER | PARTICLE_BITFIELD_TYPE_RAIN;
        pParticleSets[particleSetIdx].StartColor = packUnorm4x8(float4(0.8f, 0.8f, 1.0f, 0.1f));
        pParticleSets[particleSetIdx].EndColor = packUnorm4x8(float4(0.8f, 0.8f, 1.0f, 2.1f));
        pParticleSets[particleSetIdx].PositionAndInitialAge = float4(0.9f, 17.3f, 6.8f, 5.0f);
        pParticleSets[particleSetIdx].RotationAndSpawnVolumeType =
            uint4(pack2Floats(0, 0), pack2Floats(0, 1), PARTICLE_SPAWN_VOLUME_TYPE_BOX, 0);
        pParticleSets[particleSetIdx].ParticlesPerSecond = maxLightRainParticles / pParticleSets[particleSetIdx].PositionAndInitialAge.w;
        pParticleSets[particleSetIdx].SpawnVolume = uint2(pack2Floats(8.0f, 0.5f), pack2Floats(6.85f, 0.001f));
        pParticleSets[particleSetIdx].VisibilityVolume = uint2(pack2Floats(7.55f, 8.0f), pack2Floats(6.85f, 0.0005f));
        pParticleSets[particleSetIdx].StartSizeAndTime = pack2Floats(1.0f, 0.1f);
        pParticleSets[particleSetIdx].EndSizeAndTime = pack2Floats(1.0f, 0.9f);
        pParticleSets[particleSetIdx].MaxSizeAndSpeed = pack2Floats(0.0025f, 4.26f);
        pParticleSets[particleSetIdx].SteeringStrengthMinSpeed = pack2Floats(0.0f, 1.25f);
        pParticleSets[particleSetIdx].MinAndMaxAlpha = pack2Floats(0.7f, 1.0f);
        pParticleSets[particleSetIdx].VelocityStretch = 1.15f;
        pParticleSets[particleSetIdx].LightRadiusAndVelocityNoise = pack2Floats(0.0f, 0.1f);
        pParticleSets[particleSetIdx].TextureIndices = (3 << 16) | 1;
        pParticleSets[particleSetIdx].AnimationTiling = (8 << 16) | 4;
        pParticleSets[particleSetIdx].StartIdx = pParticleSets[particleSetIdx - 1].StartIdx + maxFlyParticlesPerLight;
        pParticleSets[particleSetIdx].AlivePeriod = pack2Floats(0.0f, 0.4f);
        pParticleSets[particleSetIdx].StartVelocity = uint2(pack2Floats(0.0f, -2.0f), pack2Floats(0.0f, 0.0f));
        pParticleSets[particleSetIdx++].Acceleration = uint2(pack2Floats(0.0f, -9.8f), pack2Floats(0.0f, 5.0f));

        // Heavy Rain
        pParticleSets[particleSetIdx] = {};
        pParticleSets[particleSetIdx].AllocatedAndAttractorIndex = 1 << 16;
        pParticleSets[particleSetIdx].ParticleSetBitfield = PARTICLE_BITFIELD_COLLIDE_WITH_DEPTH_BUFFER | PARTICLE_BITFIELD_TYPE_RAIN;
        pParticleSets[particleSetIdx].StartColor = packUnorm4x8(float4(0.8f, 0.8f, 1.0f, 0.1f));
        pParticleSets[particleSetIdx].EndColor = packUnorm4x8(float4(0.8f, 0.8f, 1.0f, 2.1f));
        pParticleSets[particleSetIdx].PositionAndInitialAge = float4(0.9f, 17.3f, 6.8f, 5.0f);
        pParticleSets[particleSetIdx].RotationAndSpawnVolumeType =
            uint4(pack2Floats(0, 0), pack2Floats(0, 1), PARTICLE_SPAWN_VOLUME_TYPE_BOX, 0);
        pParticleSets[particleSetIdx].ParticlesPerSecond = maxHeavyRainParticles / pParticleSets[particleSetIdx].PositionAndInitialAge.w;
        pParticleSets[particleSetIdx].SpawnVolume = uint2(pack2Floats(8.0f, 0.5f), pack2Floats(6.85f, 0.001f));
        pParticleSets[particleSetIdx].VisibilityVolume = uint2(pack2Floats(7.55f, 8.0f), pack2Floats(6.85f, 0.0005f));
        pParticleSets[particleSetIdx].StartSizeAndTime = pack2Floats(1.0f, 0.1f);
        pParticleSets[particleSetIdx].EndSizeAndTime = pack2Floats(1.0f, 0.9f);
        pParticleSets[particleSetIdx].MaxSizeAndSpeed = pack2Floats(0.0025f, 4.26f);
        pParticleSets[particleSetIdx].SteeringStrengthMinSpeed = pack2Floats(0.0f, 1.25f);
        pParticleSets[particleSetIdx].MinAndMaxAlpha = pack2Floats(0.7f, 1.0f);
        pParticleSets[particleSetIdx].VelocityStretch = 1.15f;
        pParticleSets[particleSetIdx].LightRadiusAndVelocityNoise = pack2Floats(0.0f, 0.3f);
        pParticleSets[particleSetIdx].TextureIndices = (3 << 16) | 1;
        pParticleSets[particleSetIdx].AnimationTiling = (8 << 16) | 4;
        pParticleSets[particleSetIdx].StartIdx = pParticleSets[particleSetIdx - 1].StartIdx + maxLightRainParticles;
        pParticleSets[particleSetIdx].AlivePeriod = pack2Floats(0.35f, 0.7f);
        pParticleSets[particleSetIdx].StartVelocity = uint2(pack2Floats(0.0f, -2.0f), pack2Floats(0.0f, 0.0f));
        pParticleSets[particleSetIdx++].Acceleration = uint2(pack2Floats(0.0f, -9.8f), pack2Floats(0.0f, 5.0f));

        // Rain from object edges
        pParticleSets[particleSetIdx] = {};
        pParticleSets[particleSetIdx].AllocatedAndAttractorIndex = 1 << 16;
        pParticleSets[particleSetIdx].ParticleSetBitfield =
            PARTICLE_BITFIELD_SPAWN_FROM_SHADOW_MAP | PARTICLE_BITFIELD_COLLIDE_WITH_DEPTH_BUFFER | PARTICLE_BITFIELD_TYPE_RAIN;
        pParticleSets[particleSetIdx].StartColor = packUnorm4x8(float4(0.8f, 0.8f, 1.0f, 0.1f));
        pParticleSets[particleSetIdx].EndColor = packUnorm4x8(float4(0.8f, 0.8f, 1.0f, 0.95f));
        pParticleSets[particleSetIdx].PositionAndInitialAge = float4(0.9f, 17.3f, 6.8f, 0.5f);
        pParticleSets[particleSetIdx].RotationAndSpawnVolumeType =
            uint4(pack2Floats(0, 0), pack2Floats(0, 1), PARTICLE_SPAWN_VOLUME_TYPE_BOX, 0);
        pParticleSets[particleSetIdx].ParticlesPerSecond = maxEdgeRainParticles / pParticleSets[particleSetIdx].PositionAndInitialAge.w;
        pParticleSets[particleSetIdx].SpawnVolume = uint2(pack2Floats(8.0f, 0.5f), pack2Floats(6.85f, 0.001f));
        pParticleSets[particleSetIdx].VisibilityVolume = uint2(pack2Floats(7.55f, 8.0f), pack2Floats(6.85f, 0.0005f));
        pParticleSets[particleSetIdx].StartSizeAndTime = pack2Floats(7.5f, 0.1f);
        pParticleSets[particleSetIdx].EndSizeAndTime = pack2Floats(0.5f, 0.9f);
        pParticleSets[particleSetIdx].MaxSizeAndSpeed = pack2Floats(0.0075f, 4.26f);
        pParticleSets[particleSetIdx].SteeringStrengthMinSpeed = pack2Floats(0.0f, 1.25f);
        pParticleSets[particleSetIdx].MinAndMaxAlpha = pack2Floats(0.80f, 1.0f);
        pParticleSets[particleSetIdx].VelocityStretch = 1.15f;
        pParticleSets[particleSetIdx].LightRadiusAndVelocityNoise = pack2Floats(0.0f, 0.0f);
        pParticleSets[particleSetIdx].TextureIndices = (3 << 16) | 1;
        pParticleSets[particleSetIdx].StartIdx = pParticleSets[particleSetIdx - 1].StartIdx + maxHeavyRainParticles;
        pParticleSets[particleSetIdx].AlivePeriod = pack2Floats(0.0f, 0.4f);
        pParticleSets[particleSetIdx].StartVelocity = uint2(pack2Floats(0.0f, -2.0f), pack2Floats(0.0f, 0.0f));
        pParticleSets[particleSetIdx++].Acceleration = uint2(pack2Floats(0.0f, -9.8f), pack2Floats(0.0f, 5.0f));

        // Fountain
        pParticleSets[particleSetIdx] = {};
        pParticleSets[particleSetIdx].AllocatedAndAttractorIndex = 1 << 16;
        pParticleSets[particleSetIdx].ParticleSetBitfield = PARTICLE_BITFIELD_TYPE_RAIN;
        pParticleSets[particleSetIdx].StartColor = packUnorm4x8(float4(0.815f, 0.815f, 1.0f, 0.0f));
        pParticleSets[particleSetIdx].EndColor = packUnorm4x8(float4(0.918f, 0.918f, 1.0f, 0.95f));
        pParticleSets[particleSetIdx].PositionAndInitialAge = float4(1.48821437f, 4.09926796f, 3.91087198f, 1.29f);
        pParticleSets[particleSetIdx].RotationAndSpawnVolumeType =
            uint4(pack2Floats(0, 0), pack2Floats(0, 1), PARTICLE_SPAWN_VOLUME_TYPE_BOX, 0);
        pParticleSets[particleSetIdx].ParticlesPerSecond = maxFountainParticles / pParticleSets[particleSetIdx].PositionAndInitialAge.w;
        pParticleSets[particleSetIdx].SpawnVolume = uint2(pack2Floats(0.025f, 0.025f), pack2Floats(0.025f, 0.0f));
        pParticleSets[particleSetIdx].VisibilityVolume = uint2(pack2Floats(2.0f, 2.0f), pack2Floats(2.0f, 0.004f));
        pParticleSets[particleSetIdx].StartSizeAndTime = pack2Floats(0.0f, 0.0f);
        pParticleSets[particleSetIdx].EndSizeAndTime = pack2Floats(0.0f, 0.0f);
        pParticleSets[particleSetIdx].MaxSizeAndSpeed = pack2Floats(0.008f, 2.84f);
        pParticleSets[particleSetIdx].SteeringStrengthMinSpeed = pack2Floats(0.64f, 2.0f);
        pParticleSets[particleSetIdx].MinAndMaxAlpha = pack2Floats(0.76f, 0.95f);
        pParticleSets[particleSetIdx].VelocityStretch = 1.0f;
        pParticleSets[particleSetIdx].LightRadiusAndVelocityNoise = pack2Floats(0.0f, 0.2f);
        pParticleSets[particleSetIdx].TextureIndices = 4 << 16;
        pParticleSets[particleSetIdx].StartIdx = pParticleSets[particleSetIdx - 1].StartIdx + maxEdgeRainParticles;
        pParticleSets[particleSetIdx].AlivePeriod = pack2Floats(0.0f, 0.5f);
        pParticleSets[particleSetIdx].StartVelocity = uint2(pack2Floats(0.0f, 3.5f), pack2Floats(0.0f, 0.92f));
        pParticleSets[particleSetIdx].BoidsCohesionAlignmentStrength = pack2Floats(0.5f, 0.3f);
        pParticleSets[particleSetIdx].BoidsSeparationSeekStrength = pack2Floats(0.0f, 0.5f);
        pParticleSets[particleSetIdx++].Acceleration = uint2(pack2Floats(0.0f, -9.8f), pack2Floats(0.0f, 0.0f));

        // Fountain Lower Cup
        pParticleSets[particleSetIdx] = {};
        pParticleSets[particleSetIdx].AllocatedAndAttractorIndex = 1 << 16;
        pParticleSets[particleSetIdx].ParticleSetBitfield = PARTICLE_BITFIELD_TYPE_RAIN;
        pParticleSets[particleSetIdx].StartColor = packUnorm4x8(float4(0.815f, 0.815f, 1.0f, 0.0f));
        pParticleSets[particleSetIdx].EndColor = packUnorm4x8(float4(0.918f, 0.918f, 1.0f, 0.95f));
        pParticleSets[particleSetIdx].PositionAndInitialAge = float4(1.48821437f, 3.3f, 3.90999f, 1.5f);
        pParticleSets[particleSetIdx].RotationAndSpawnVolumeType =
            uint4(pack2Floats(0, 0), pack2Floats(0, 1), PARTICLE_SPAWN_VOLUME_TYPE_BOX, 0);
        pParticleSets[particleSetIdx].ParticlesPerSecond =
            maxFountainLowerCupParticles / pParticleSets[particleSetIdx].PositionAndInitialAge.w;
        pParticleSets[particleSetIdx].SpawnVolume = uint2(pack2Floats(0.54f, 0.015f), pack2Floats(0.54f, 0.0f));
        pParticleSets[particleSetIdx].VisibilityVolume = uint2(pack2Floats(2.0f, 2.0f), pack2Floats(2.0f, 0.006f));
        pParticleSets[particleSetIdx].StartSizeAndTime = pack2Floats(0.0f, 0.0f);
        pParticleSets[particleSetIdx].EndSizeAndTime = pack2Floats(0.0f, 0.0f);
        pParticleSets[particleSetIdx].MaxSizeAndSpeed = pack2Floats(0.008f, 2.5f);
        pParticleSets[particleSetIdx].SteeringStrengthMinSpeed = pack2Floats(0.77f, 2.0f);
        pParticleSets[particleSetIdx].MinAndMaxAlpha = pack2Floats(0.76f, 0.95f);
        pParticleSets[particleSetIdx].VelocityStretch = 3.5f;
        pParticleSets[particleSetIdx].LightRadiusAndVelocityNoise = pack2Floats(0.0f, 0.2f);
        pParticleSets[particleSetIdx].TextureIndices = 4 << 16;
        pParticleSets[particleSetIdx].StartIdx = pParticleSets[particleSetIdx - 1].StartIdx + maxFountainParticles;
        pParticleSets[particleSetIdx].AlivePeriod = pack2Floats(0.013f, 0.51f);
        pParticleSets[particleSetIdx].StartVelocity = uint2(pack2Floats(0.0f, 2.25f), pack2Floats(0.0f, 0.75f));
        pParticleSets[particleSetIdx++].Acceleration = uint2(pack2Floats(0.0f, -9.8f), pack2Floats(0.0f, 0.0f));

        // Fountain Bottom Cup
        pParticleSets[particleSetIdx] = {};
        pParticleSets[particleSetIdx].AllocatedAndAttractorIndex = 1 << 16;
        pParticleSets[particleSetIdx].ParticleSetBitfield = PARTICLE_BITFIELD_TYPE_RAIN;
        pParticleSets[particleSetIdx].StartColor = packUnorm4x8(float4(0.4f, 0.4f, 0.5f, 0.0f));
        pParticleSets[particleSetIdx].EndColor = packUnorm4x8(float4(0.2f, 0.2f, 0.5f, 0.95f));
        pParticleSets[particleSetIdx].PositionAndInitialAge = float4(1.48821437f, 2.58f, 3.90999f, 2.5f);
        pParticleSets[particleSetIdx].RotationAndSpawnVolumeType =
            uint4(pack2Floats(0, 0), pack2Floats(0, 1), PARTICLE_SPAWN_VOLUME_TYPE_BOX, 0);
        pParticleSets[particleSetIdx].ParticlesPerSecond =
            maxFountainBottomCupRainParticles / pParticleSets[particleSetIdx].PositionAndInitialAge.w;
        pParticleSets[particleSetIdx].SpawnVolume = uint2(pack2Floats(1.0f, 0.1f), pack2Floats(1.0f, 0.0f));
        pParticleSets[particleSetIdx].VisibilityVolume = uint2(pack2Floats(2.0f, 2.71f), pack2Floats(2.0f, 0.013f));
        pParticleSets[particleSetIdx].StartSizeAndTime = pack2Floats(0.0f, 0.0f);
        pParticleSets[particleSetIdx].EndSizeAndTime = pack2Floats(0.0f, 0.0f);
        pParticleSets[particleSetIdx].MaxSizeAndSpeed = pack2Floats(0.044f, 0.0f);
        pParticleSets[particleSetIdx].SteeringStrengthMinSpeed = pack2Floats(0.9f, 0.0f);
        pParticleSets[particleSetIdx].MinAndMaxAlpha = pack2Floats(0.69f, 0.77f);
        pParticleSets[particleSetIdx].VelocityStretch = 0.5f;
        pParticleSets[particleSetIdx].LightRadiusAndVelocityNoise = pack2Floats(0.0f, 1.0f);
        pParticleSets[particleSetIdx].TextureIndices = 3 << 16;
        pParticleSets[particleSetIdx].StartIdx = pParticleSets[particleSetIdx - 1].StartIdx + maxFountainLowerCupParticles;
        pParticleSets[particleSetIdx].AlivePeriod = pack2Floats(0.03f, 0.5f);
        pParticleSets[particleSetIdx].StartVelocity = uint2(pack2Floats(0.0f, 2.5f), pack2Floats(0.0f, 1.0f));
        pParticleSets[particleSetIdx].BoidsCohesionAlignmentStrength = pack2Floats(0.5f, 0.3f);
        pParticleSets[particleSetIdx].BoidsSeparationSeekStrength = pack2Floats(0.0f, 0.5f);
        pParticleSets[particleSetIdx++].Acceleration = uint2(pack2Floats(0.0f, 0.0f), pack2Floats(0.0f, 0.0f));

        memset((void*)pBitfields, 0, sizeof(uint32_t) * gMaxParticlesCount);

        for (uint32_t i = 0; i < DEFAULT_PARTICLE_SETS_COUNT; i++)
        {
            pParticleSets[i].AllocatedAndAttractorIndex |= 1 << 16;

            for (uint32_t j = pParticleSets[i].StartIdx;
                 j <
                 pParticleSets[i].StartIdx + (uint32_t)ceil(pParticleSets[i].PositionAndInitialAge.w * pParticleSets[i].ParticlesPerSecond);
                 j++)
            {
                pBitfields[j] = PARTICLE_BITFIELD_REQUIRES_INIT | i;
            }
        }

        for (uint32_t i = DEFAULT_PARTICLE_SETS_COUNT; i < MAX_PARTICLE_SET_COUNT; i++)
        {
            pParticleSets[i].AllocatedAndAttractorIndex = 0;
        }
    }
#endif

    Scene* LoadGeometry()
    {
        HiresTimer sceneLoadTimer;
        initHiresTimer(&sceneLoadTimer);

        SyncToken        token = {};
        GeometryLoadDesc sceneLoadDesc = {};
        sceneLoadDesc.mFlags = GEOMETRY_LOAD_FLAG_SHADOWED; // To compute CPU clusters
        Scene* pScene = initSanMiguel(&sceneLoadDesc, token, false);
        waitForToken(&token);

        LOGF(LogLevel::eINFO, "Load scene : %f ms", getHiresTimerUSec(&sceneLoadTimer, true) / 1000.0f);

        pGeom = pScene->geom;

        gMeshCount = pGeom->mDrawArgCount;
        gMaterialCount = pGeom->mDrawArgCount;

        pVBMeshInstances = (VBMeshInstance*)tf_calloc(gMeshCount, sizeof(VBMeshInstance));
        gDiffuseMapsStorage = (Texture**)tf_malloc(sizeof(Texture*) * gMaterialCount);
        gNormalMapsStorage = (Texture**)tf_malloc(sizeof(Texture*) * gMaterialCount);
        gSpecularMapsStorage = (Texture**)tf_malloc(sizeof(Texture*) * gMaterialCount);

        for (uint32_t i = 0; i < gMaterialCount; ++i)
        {
            TextureLoadDesc desc = {};
            desc.pFileName = pScene->textures[i];
            desc.ppTexture = &gDiffuseMapsStorage[i];
            // Textures representing color should be stored in SRGB or HDR format
            desc.mCreationFlag = TEXTURE_CREATION_FLAG_SRGB;
            addResource(&desc, NULL);

            TextureLoadDesc descNormal = {};
            descNormal.pFileName = pScene->normalMaps[i];
            descNormal.ppTexture = &gNormalMapsStorage[i];
            addResource(&descNormal, NULL);

            TextureLoadDesc descSpec = {};
            descSpec.pFileName = pScene->specularMaps[i];
            descSpec.ppTexture = &gSpecularMapsStorage[i];
            addResource(&descSpec, NULL);
        }

        waitForAllResourceLoads();

        addTriangleFilteringBuffers(pScene);

        return pScene;
    }

    void Exit()
    {
#ifdef REMOTE_SERVER
        exitStreamServer();
#endif

        exitScreenshotCapturer();

#ifdef REMOTE_SERVER
        exitGizmoSystem();
#endif
        exitCamera(pCamera);

        tf_free(gCameraPathData);

        removeTriangleFilteringBuffers();

        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            removeResource(pParticleConstantBuffer[i]);
            removeResource(pShadowFilteringConstantsUniformBuffers[i][0]);
            removeResource(pShadowFilteringConstantsUniformBuffers[i][1]);
        }

        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            for (uint32_t j = 0; j < SHADOW_CONSTANTS_BUFFERS_COUNT; ++j)
            {
                removeResource(pShadowConstantsBuffers[i][j]);
            }
        }

        removeResource(pParticlesBuffer);
        removeResource(pParticleBitfields);
        removeResource(pParticleSetsBuffer);
        for (uint32_t i = 0; i < PARTICLE_TEXTURES_COUNT; i++)
        {
            if (ppParticleTextures[i])
                removeResource(ppParticleTextures[i]);
        }
        removeResource(pDepthBoundsBuffer);
        removeResource(pPerlinNoise);

        exitGpuProfiler(gGraphicsProfileToken);
        exitGpuProfiler(gComputeProfileToken);
        exitProfiler();

        exitUserInterface();
        exitFontSystem();

        /************************************************************************/
        // Remove loaded scene
        /************************************************************************/
        // Remove textures
        for (uint32_t i = 0; i < gMaterialCount; i++)
        {
            removeResource(gDiffuseMapsStorage[i]);
            removeResource(gNormalMapsStorage[i]);
            removeResource(gSpecularMapsStorage[i]);
        }

        // Destroy scene buffers
#if defined(FORGE_DEBUG) && !defined(AUTOMATED_TESTING)
        bdestroy(&gParticleStatsText);
#endif
        removeResource(pGeom);
        tf_free(pVBMeshInstances);

        tf_free(gDiffuseMapsStorage);
        tf_free(gNormalMapsStorage);
        tf_free(gSpecularMapsStorage);
        tf_free(pDefaultParticleSets);
        tf_free(pDefaultBitfields);

        /************************************************************************/
        /************************************************************************/
        exitSemaphore(pRenderer, pImageAcquiredSemaphore);
        exitSemaphore(pRenderer, pPresentSemaphore);

        exitGpuCmdRing(pRenderer, &gGraphicsCmdRing);
        exitGpuCmdRing(pRenderer, &gComputeCmdRing);
        exitQueue(pRenderer, pGraphicsQueue);
        exitQueue(pRenderer, pComputeQueue);

        removeSampler(pRenderer, pSamplerBilinearClampMipless);
        removeSampler(pRenderer, pSamplerTrilinearAniso);
        removeSampler(pRenderer, pSamplerBilinear);
        removeSampler(pRenderer, pSamplerPointClamp);
        removeSampler(pRenderer, pSamplerBilinearClamp);
        removeSampler(pRenderer, pPointClampBorderSampler);

        exitVisibilityBuffer(pVisibilityBuffer);
        exitRootSignature(pRenderer);
        exitResourceLoaderInterface(pRenderer);
        exitRenderer(pRenderer);
        exitGPUConfiguration();

        pRenderer = NULL;

        gFrameCount = 0;
    }

    // Setup the render targets used in this demo.
    // The only render target that is being currently used stores the results of the Visibility Buffer pass.
    // As described earlier, this render target uses 32 bit per pixel to store draw / triangle IDs that will be
    // loaded later by the shade step to reconstruct interpolated triangle data per pixel.
    bool Load(ReloadDesc* pReloadDesc)
    {
        gAppResolution = uint2((uint32_t)(mSettings.mWidth * RESOLUTION_FACTOR), (uint32_t)(mSettings.mHeight * RESOLUTION_FACTOR));

        gFrameCount = 0;

        if (pReloadDesc->mType & RELOAD_TYPE_SHADER)
        {
            addShaders();
            addDescriptorSets();
        }

        if (pReloadDesc->mType & (RELOAD_TYPE_RESIZE | RELOAD_TYPE_RENDERTARGET))
        {
            loadProfilerUI(gAppResolution.x, gAppResolution.y);

            // Setup the UI components
            gWindowDesc = {};
            gWindowDesc.mStartPos = vec2((float)(gAppResolution.x - 600.0f), 0.0f);
            gWindowDesc.mStartSize = vec2(600, 600);
            gWindowDesc.pWindowTitle = GetName();
            gWindowDesc.mFlags = UI_WINDOW_TITLE | UI_WINDOW_SCALABLE | UI_WINDOW_MOVABLE | UI_WINDOW_MINIMIZABLE | UI_WINDOW_BORDER |
                                 UI_WINDOW_INIT_HEIGHT_FIT;

            LuaWidgetVariableDesc luaVarDesc = {};

            luaVarDesc.pLabel = "Sun Controls";
            luaVarDesc.mWidgetType = WIDGET_TYPE_SLIDER_FLOAT2;
            luaVarDesc.pFloat2 = &gSunControl;
            luaRegisterWidgetVariable(&luaVarDesc);

            luaVarDesc.pLabel = "Enable day cycle";
            luaVarDesc.mWidgetType = WIDGET_TYPE_CHECKBOX;
            luaVarDesc.pBool = &gEnableDayNightCycle;
            luaRegisterWidgetVariable(&luaVarDesc);

            luaVarDesc.pLabel = "Day cycle speed";
            luaVarDesc.mWidgetType = WIDGET_TYPE_SLIDER_FLOAT;
            luaVarDesc.pFloat = &gDayNightCycleSpeed;
            luaRegisterWidgetVariable(&luaVarDesc);

            luaVarDesc.pLabel = "Cinematic Camera walking";
            luaVarDesc.mWidgetType = WIDGET_TYPE_CHECKBOX;
            luaVarDesc.pBool = &gCameraWalking;
            luaRegisterWidgetVariable(&luaVarDesc);

            luaVarDesc.pLabel = "Cinematic Camera walking: Speed";
            luaVarDesc.mWidgetType = WIDGET_TYPE_SLIDER_FLOAT;
            luaVarDesc.pFloat = &gCameraWalkingSpeed;
            luaRegisterWidgetVariable(&luaVarDesc);

            luaVarDesc.pLabel = "Enable async compute";
            luaVarDesc.mWidgetType = WIDGET_TYPE_CHECKBOX;
            luaVarDesc.pBool = &gAsyncComputeEnabled;
            luaRegisterWidgetVariable(&luaVarDesc);

            if (!addSwapChain())
                return false;
            addRenderTargets();

            // Setup lights cluster data
            BufferLoadDesc lightClustersCountBufferDesc = {};
            lightClustersCountBufferDesc.mDesc.mSize =
                gLightClusterWidth * gLightClusterHeight * HORIZONTAL_SUBCLUSTER_COUNT * VERTICAL_SUBCLUSTER_COUNT * sizeof(uint32_t);
            lightClustersCountBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
            lightClustersCountBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
            lightClustersCountBufferDesc.mDesc.mFirstElement = 0;
            lightClustersCountBufferDesc.mDesc.mElementCount =
                gLightClusterWidth * gLightClusterHeight * HORIZONTAL_SUBCLUSTER_COUNT * VERTICAL_SUBCLUSTER_COUNT;
            lightClustersCountBufferDesc.mDesc.mStructStride = sizeof(uint32_t);
            lightClustersCountBufferDesc.pData = NULL;
            lightClustersCountBufferDesc.mDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            lightClustersCountBufferDesc.mDesc.pName = "Light Cluster Count Buffer Desc";
            lightClustersCountBufferDesc.ppBuffer = &pLightClustersCount;
            lightClustersCountBufferDesc.mForceReset = true;
            addResource(&lightClustersCountBufferDesc, NULL);

            BufferLoadDesc lightClustersDataBufferDesc = {};
            lightClustersDataBufferDesc.mDesc.mElementCount =
                MAX_LIGHTS_PER_CLUSTER * gLightClusterWidth * gLightClusterHeight * HORIZONTAL_SUBCLUSTER_COUNT * VERTICAL_SUBCLUSTER_COUNT;
            lightClustersDataBufferDesc.mDesc.mStructStride = sizeof(uint32_t);
            lightClustersDataBufferDesc.mDesc.mSize =
                lightClustersDataBufferDesc.mDesc.mElementCount * lightClustersDataBufferDesc.mDesc.mStructStride;
            lightClustersDataBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
            lightClustersDataBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
            lightClustersDataBufferDesc.mDesc.mFirstElement = 0;
            lightClustersDataBufferDesc.mDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            lightClustersDataBufferDesc.pData = NULL;
            lightClustersDataBufferDesc.mDesc.pName = "Light Cluster Data Buffer Desc";
            lightClustersDataBufferDesc.ppBuffer = &pLightClusters;
            addResource(&lightClustersDataBufferDesc, NULL);

            // Per pixel linked lists for OIT
            BufferLoadDesc transparencyListDesc = {};
            transparencyListDesc.mDesc.mElementCount = gAppResolution.x * gAppResolution.y * MAX_TRANSPARENCY_LAYERS;
            transparencyListDesc.mDesc.mStructStride = sizeof(PackedParticleTransparencyNode);
            transparencyListDesc.mDesc.mSize = transparencyListDesc.mDesc.mElementCount * transparencyListDesc.mDesc.mStructStride;
            transparencyListDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
            transparencyListDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
            transparencyListDesc.mDesc.mFirstElement = 0;
            transparencyListDesc.mDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            transparencyListDesc.pData = NULL;
            transparencyListDesc.mDesc.pName = "Transparency Linked List";
            transparencyListDesc.ppBuffer = &pTransparencyListBuffer;
            addResource(&transparencyListDesc, NULL);

            BufferLoadDesc transparencyListHeadDesc = transparencyListDesc;
            transparencyListHeadDesc.mDesc.mStructStride = sizeof(uint32_t);
            transparencyListHeadDesc.mDesc.mElementCount = gAppResolution.x * gAppResolution.y;
            transparencyListHeadDesc.mDesc.mSize =
                transparencyListHeadDesc.mDesc.mStructStride * transparencyListHeadDesc.mDesc.mElementCount;
            transparencyListHeadDesc.mDesc.pName = "Transparency List Heads";
            transparencyListHeadDesc.ppBuffer = &pTransparencyListHeadBuffer;
            addResource(&transparencyListHeadDesc, NULL);
        }

        if (pReloadDesc->mType & (RELOAD_TYPE_SHADER | RELOAD_TYPE_RENDERTARGET))
        {
            addPipelines();
        }

        prepareDescriptorSets();

        ParticleSystemInitDesc particleDesc = {};
        particleDesc.pRenderer = pRenderer;
        particleDesc.mSwapColorFormat = pScreenRenderTarget->mFormat;
        particleDesc.mSwapHeight = pScreenRenderTarget->mHeight;
        particleDesc.mSwapWidth = pScreenRenderTarget->mWidth;
        particleDesc.mFramesInFlight = gDataBufferCount;
        particleDesc.mDefaultParticleSetsCount = DEFAULT_PARTICLE_SETS_COUNT;
        particleDesc.mDepthFormat = pDepthBuffer->mFormat;
        particleDesc.mColorSampleQuality = pScreenRenderTarget->mSampleQuality;
        particleDesc.pColorBuffer = pScreenRenderTarget->pTexture;
        particleDesc.pDepthBuffer = pDepthBuffer->pTexture;
        particleDesc.pShadowMap = pRenderTargetShadow->pTexture;
        particleDesc.pTransparencyListBuffer = pTransparencyListBuffer;
        particleDesc.pTransparencyListHeadsBuffer = pTransparencyListHeadBuffer;
        particleDesc.ppParticleConstantBuffer = pParticleConstantBuffer;
        particleDesc.pParticlesBuffer = pParticlesBuffer;
        particleDesc.pParticleSetsBuffer = pParticleSetsBuffer;
        particleDesc.pBitfieldBuffer = pParticleBitfields;
        particleDesc.ppParticleTextures = ppParticleTextures;
        particleDesc.mParticleTextureCount = gParticleTextureCount;
        particleDesc.pDescriptorSetPersistent = pDescriptorSetPersistent;
        particleDesc.pDescriptorSetPerFrame = pDescriptorSetPerFrame;
        particleDesc.pDescriptorSetPerBatch = pDescriptorSetParticlePerBatch;

        // pass the indices from here so particles code can update the descriptor set
        particleDesc.mParticleTexturesIndex = SRT_RES_IDX(SrtData, Persistent, ParticleTextures);
        particleDesc.mDepthBufferIndex = SRT_RES_IDX(SrtData, Persistent, gDepthBuffer);
        particleDesc.mParticlesDataBufferIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gParticlesDataBufferRW);
        particleDesc.mTransparencyListIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gTransparencyListRW);
        particleDesc.mBitfieldBufferIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gBitfieldBufferRW);
        particleDesc.mParticleSetBufferIndex = SRT_RES_IDX(SrtData, Persistent, gParticleSetsBuffer);
        particleDesc.mParticleSetVisibilityIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gParticleSetVisibilityRW);
        particleDesc.mParticlesToRasterizeIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gParticlesToRasterizeRW);
        particleDesc.mTransparencyListHeadsIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gTransparencyListHeadsRW);
        particleDesc.mParticleRenderIndirectDataIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gParticleRenderIndirectDataRW);
        particleDesc.mStatsBufferIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gParticleStatsBufferRW);
        particleDesc.mShadowMapIndex = SRT_RES_IDX(SrtData, Persistent, gShadowMap);
        particleDesc.mShadedSceneIndex = SRT_RES_IDX(SrtData, Persistent, gShadedScene);

        particleDesc.pParticleRenderPipeline = pParticleRenderPipeline;
        particleDesc.pParticleSimulatePipeline = pParticleSimulatePipeline;

        initParticleSystem(&particleDesc);

        UserInterfaceLoadDesc uiLoad = {};
        uiLoad.mColorFormat = pSwapChain->ppRenderTargets[0]->mFormat;
        uiLoad.mWidth = gAppResolution.x;
        uiLoad.mHeight = gAppResolution.y;
        uiLoad.mDisplayWidth = mSettings.mWidth;
        uiLoad.mDisplayHeight = mSettings.mHeight;
        uiLoad.mLoadType = pReloadDesc->mType;
        loadUserInterface(&uiLoad);

        FontSystemLoadDesc fontLoad = {};
        fontLoad.mColorFormat = pSwapChain->ppRenderTargets[0]->mFormat;
        fontLoad.mHeight = mSettings.mHeight;
        fontLoad.mWidth = mSettings.mWidth;
        fontLoad.mLoadType = pReloadDesc->mType;
        loadFontSystem(&fontLoad);

        // Init Stream Server
#ifdef REMOTE_SERVER
        StreamServerLoadDesc serverLoadDesc = {};
        serverLoadDesc.pRenderTarget = pResolvedOITTarget;
        serverLoadDesc.pRenderer = pRenderer;
        serverLoadDesc.pGraphicsQueue = pGraphicsQueue;
        serverLoadDesc.mPort = REMOTE_CONNECTION_PORT;
        serverLoadDesc.mColorFormat = pSwapChain->ppRenderTargets[0]->mFormat;
        serverLoadDesc.mHeight = gAppResolution.y;
        serverLoadDesc.mWidth = gAppResolution.x;
        initStreamServer(&serverLoadDesc);
#endif

        gJustLoaded = true;
        gParticlesLoaded = false;

        gCurrTime = 0.0f;
        gFirefliesWhirlAngles[0] = 0.0f;
        gFirefliesWhirlAngles[1] = PI / 4;
        gFirefliesWhirlAngles[2] = PI / 2;
        gFirefliesWhirlAngles[3] = (3 * PI) / 2;
        gFirefliesElevationTs[0] = 0.0f;
        gFirefliesElevationTs[1] = 0.25f;
        gFirefliesElevationTs[2] = 0.5f;
        gFirefliesElevationTs[3] = 0.75f;
#if !defined(REMOTE_SERVER)
        LuaScriptDesc rainScreenDesc = {};
        rainScreenDesc.pScriptFileName = "Test_Rain.lua";
        rainScreenDesc.pWaitCondition = &gParticlesLoaded;
        luaQueueScriptToRun(&rainScreenDesc);

        LuaScriptDesc firefliesScreenDesc = {};
        firefliesScreenDesc.pScriptFileName = "Test_Fireflies.lua";
        rainScreenDesc.pWaitCondition = &gFirefliesLoaded;
        luaQueueScriptToRun(&firefliesScreenDesc);
#endif

        CameraProjectionParameters projection;
        projection.mAspectInverse = (float)gAppResolution.y / (float)gAppResolution.x;
        projection.mFovxRadians = PI / 2.0f;
        projection.mZFar = CAMERA_FAR;
        projection.mZNear = CAMERA_NEAR;
        pCamera->setProjectionParameters(projection);

#if defined(REMOTE_SERVER)
        GizmoSystemLoadDesc gizmoLoad = {};
        gizmoLoad.pCache = NULL;
        gizmoLoad.mLoadType = pReloadDesc->mType;
        gizmoLoad.mColorFormat = pResolvedOITTarget->mFormat;
        gizmoLoad.mSampleCount = pResolvedOITTarget->mSampleCount;
        gizmoLoad.mSampleQuality = pResolvedOITTarget->mSampleQuality;
        gizmoLoad.mDepthsFormat = pDepthBuffer->mFormat;

        loadGizmoSystem(&gizmoLoad);

        GizmoHandlesStyleDesc style{};
        gizmoGetHandlesDefaultStyleDesc(&style);
        pGizmo = addGizmo(GIZMO_TYPE_HANDLES, &style);
        gizmoSetHandlesState(pGizmo, GIZMO_HANDLES_STATE_MOVE);
        gizmoSetRenderPriority(pGizmo, GIZMO_MAIN_PRIORITY, 3);

        GizmoBoundStyleDesc styleBound{};
        gizmoGetBoundDefaultStyleDesc(&styleBound);
        pGizmoBoundSpawn = addGizmo(GIZMO_TYPE_BOUND, &styleBound);
        gizmoSetTouchPriority(pGizmoBoundSpawn, 1);
        gizmoSetRenderPriority(pGizmoBoundSpawn, GIZMO_MAIN_PRIORITY, 1);

        styleBound.mBoundNoselectedColor = f4Make(0.84f, 0.95f, 0.022f, 1);
        pGizmoBoundVisibility = addGizmo(GIZMO_TYPE_BOUND, &styleBound);
        gizmoSetTouchPriority(pGizmoBoundVisibility, 2);
        gizmoSetRenderPriority(pGizmoBoundVisibility, GIZMO_MAIN_PRIORITY, 2);

        GizmoGridStyleDesc styleGridDesc{};
        gizmoGetGridDefaultStyleDesc(&styleGridDesc);
        pGizmoGrid = addGizmo(GIZMO_TYPE_GRID, &styleGridDesc);
        gizmoSetRenderPriority(pGizmoGrid, GIZMO_GRID_PRIORITY, 0);

        gizmoSetTransform(pGizmo, &gGizmoPosition, &gGizmoRotation, &gGizmoBoundSpawn);
        gizmoSetTransform(pGizmoBoundSpawn, &gGizmoPosition, &gGizmoRotation, &gGizmoBoundSpawn);
        gizmoSetTransform(pGizmoBoundVisibility, &gGizmoPosition, &gGizmoRotation, &gGizmoBoundVisibility);
#endif
        return true;
    }

    void Unload(ReloadDesc* pReloadDesc)
    {
#if defined(REMOTE_SERVER)
        removeGizmo(pGizmoGrid);
        removeGizmo(pGizmoBoundVisibility);
        removeGizmo(pGizmoBoundSpawn);
        removeGizmo(pGizmo);
        unloadGizmoSystem(pReloadDesc->mType);
#endif
        waitQueueIdle(pGraphicsQueue);
        waitQueueIdle(pComputeQueue);

        unloadFontSystem(pReloadDesc->mType);
        unloadUserInterface(pReloadDesc->mType);

        if (pReloadDesc->mType & (RELOAD_TYPE_SHADER | RELOAD_TYPE_RENDERTARGET))
        {
            removePipelines();
        }

        if (pReloadDesc->mType & (RELOAD_TYPE_RESIZE | RELOAD_TYPE_RENDERTARGET))
        {
            removeRenderTargets();
            removeResource(pShadowCollector);
            removeResource(pFilteredShadowCollector);

            removeResource(pLightClusters);
            removeResource(pLightClustersCount);
            removeResource(pTransparencyListBuffer);
            removeResource(pTransparencyListHeadBuffer);

            removeSwapChain(pRenderer, pSwapChain);

            unloadProfilerUI();

            exitParticleSystem();
#ifdef REMOTE_SERVER
            exitStreamServer();
#endif
        }

        if (pReloadDesc->mType & RELOAD_TYPE_SHADER)
        {
            removeDescriptorSets();
            removeShaders();
        }
    }

    void updateGUI()
    {
        if (UI_WINDOW_IS_VISIBLE(uiBeginWidgetWindow(&gWindowDesc)))
        {
#if defined(FORGE_DEBUG) && !defined(AUTOMATED_TESTING)
            uiLayoutAutoRows(1);
            uiDynamicText(&gParticleStatsText, { 1.0f, 1.0f, 1.0f, 1.0f }, TEXT_MODE_WRAPPED, ALIGN_LEFT);
#endif
            uiLayoutAutoRows(3);
            uiLabel("Sun Controls", ALIGN_LEFT);
            uiSliderFloat2(&gSunControl, float2(-PI), float2(PI), float2(0.00001f));
            uiLayoutAutoRows(1);
            uiCheckbox("Enable day cycle", &gEnableDayNightCycle);
            uiLayoutAutoRows(2);
            uiLabel("Day cycle speed", ALIGN_LEFT);
            uiSliderFloat(&gDayNightCycleSpeed, 0.0f, 1.0f, 0.01f);
            uiLayoutAutoRows(1);
            uiCheckbox("Cinematic Camera walking", &gCameraWalking);
            uiLayoutAutoRows(2);
            uiLabel("Cinematic Camera walking: Speed", ALIGN_LEFT);
            uiSliderFloat(&gCameraWalkingSpeed, 0.0f, 20.0f, 0.01f);
            uiLayoutAutoRows(1);
            uiCheckbox("Enable async compute", &gAsyncComputeEnabled);
        }
        uiEndWidgetWindow();
    }

    void Update(float deltaTime)
    {
        // Make screenshot testing deterministic and simulate at a stable 60 FPS
#if defined(AUTOMATED_TESTING) && !defined(REMOTE_SERVER)
        deltaTime = 0.016f;
        if (gCurrTime >= 20.0f)
        {
            gParticlesLoaded = true;
        }
        if (gCurrTime >= 21.0f)
        {
            gSunControl.x = 2.0f;
        }
        if (gCurrTime >= 30.0f)
        {
            gFirefliesLoaded = true;
        }
#endif

        updateGUI();

#ifdef REMOTE_SERVER
        bool userInput = false;
#endif
        if (!uiIsFocused())
        {
            float2 moveInput = { inputGetValue(0, CUSTOM_MOVE_X), inputGetValue(0, CUSTOM_MOVE_Y) };
            float2 rotateInput = { inputGetValue(0, CUSTOM_LOOK_X), inputGetValue(0, CUSTOM_LOOK_Y) };
            float  mouseYInput = inputGetValue(0, CUSTOM_MOVE_UP);
#ifdef REMOTE_SERVER
            if (moveInput != float2(0, 0) || rotateInput != float2(0, 0) || mouseYInput != 0)
                userInput = true;
#endif
            pCamera->onMove(moveInput);
            pCamera->onRotate(rotateInput);
            pCamera->onMoveY(mouseYInput);

            if (inputGetValue(0, CUSTOM_RESET_VIEW))
            {
                pCamera->resetView();
            }
            if (inputGetValue(0, CUSTOM_TOGGLE_FULLSCREEN))
            {
                toggleFullscreen(pWindow);
            }
            if (inputGetValue(0, CUSTOM_TOGGLE_UI))
            {
                gEnableUIRendering = !gEnableUIRendering;
                uiToggleRendering(gEnableUIRendering);
            }
            if (inputGetValue(0, CUSTOM_DUMP_PROFILE))
            {
                dumpProfileData(GetName());
            }
            if (inputGetValue(0, CUSTOM_EXIT))
            {
                requestShutdown();
            }
        }

#ifdef REMOTE_SERVER
        updateStreamServer(deltaTime);

        if (streamServerIsConnected())
        {
            RemoteSceneSettings remoteSceneSettings = {};
            if (streamServerReceiveData(REMOTE_STREAM_DATA_TYPE_SETTINGS, &remoteSceneSettings, sizeof(RemoteSceneSettings)))
            {
                gDrawSkyBox = remoteSceneSettings.mRenderSkybox;
                gDrawVB = remoteSceneSettings.mRenderVB;
                gizmoSetActive(pGizmoGrid, remoteSceneSettings.mDrawGizmoGrid);
            }

            if (!userInput)
            {
                RemoteCameraInput remoteCameraInput = {};
                if (streamServerReceiveData(REMOTE_STREAM_DATA_TYPE_CAMERA, &remoteCameraInput, sizeof(RemoteCameraInput)))
                {
                    pCamera->moveTo(
                        { remoteCameraInput.mCameraPosition.x, remoteCameraInput.mCameraPosition.y, remoteCameraInput.mCameraPosition.z });
                    pCamera->setViewRotationXY({ remoteCameraInput.mCameraRotation.x, remoteCameraInput.mCameraRotation.y });
                    uiToggleRendering(remoteCameraInput.mToggleUIVisible);
                }
            }

            RemoteSceneLighting remoteLightingData = {};
            if (streamServerReceiveData(REMOTE_STREAM_DATA_TYPE_SCENE_LIGHTING, &remoteLightingData, sizeof(RemoteSceneLighting)))
            {
                PerFrameConstantsData* localLightingData = &gPerFrame[gFrameCount % gDataBufferCount].gPerFrameUniformData;
                for (uint32_t i = 0; i < DAY_CYCLE_KEY_FRAME_COUNT; i++)
                {
                    localLightingData->ambientColors[i] = remoteLightingData.mAmbientLightColors[i];
                    localLightingData->dayCycleKeyFrames[i / 4][i % 4] = remoteLightingData.mKeyFrames[i];
                }
                localLightingData->ambientLightIntensity = remoteLightingData.mAmbientLightIntensity;
                localLightingData->ambientLightFromSky = remoteLightingData.mUseAmbientLightFromSky;
                gEnableDayNightCycle = remoteLightingData.mEnableDayNightCycle;
                gDayNightCycleSpeed = remoteLightingData.mDayNightCycleSpeed;

                if (!gEnableDayNightCycle)
                {
                    gSunControl = remoteLightingData.mSunControl;
                }
            }
            streamServerReceiveBuffer(REMOTE_STREAM_BUFFER_TYPE_PARTICLE_SETS, pParticleSetsBuffer);
            streamServerReceiveBuffer(REMOTE_STREAM_BUFFER_TYPE_PARTICLE_BITFIELDS, pParticleBitfields);

            if (streamServerReceiveData(REMOTE_STREAM_DATA_TYPE_GIZMO, &gGizmoSerializedBuffer, GIZMO_SERIALIZED_BUFFER_SIZE))
            {
                gizmoBeginDeserialization();
                size_t offset = gizmoDeserialize(pGizmo, gGizmoSerializedBuffer, GIZMO_SERIALIZED_BUFFER_SIZE);
                offset += gizmoDeserialize(pGizmoBoundSpawn, gGizmoSerializedBuffer + offset, GIZMO_SERIALIZED_BUFFER_SIZE - offset);
                offset += gizmoDeserialize(pGizmoBoundVisibility, gGizmoSerializedBuffer + offset, GIZMO_SERIALIZED_BUFFER_SIZE - offset);
                gizmoEndDeserialization();
            }
        }
        else
        {
            gizmoSetActive(pGizmo, false);
            gizmoSetActive(pGizmoBoundSpawn, false);
            gizmoSetActive(pGizmoBoundVisibility, false);
            gizmoSetActive(pGizmoGrid, false);
        }
#endif

        if (gCameraWalking)
        {
            if (gTotalElpasedTime - (0.033333f * gCameraWalkingSpeed) <= gCameraWalkingTime)
            {
                gCameraWalkingTime = 0.0f;
            }

            gCameraWalkingTime += deltaTime * gCameraWalkingSpeed;

            uint32_t currentCameraFrame = (uint32_t)(gCameraWalkingTime / 0.00833f);
            float    remind = gCameraWalkingTime - (float)currentCameraFrame * 0.00833f;

            float3 newPos = (lerp((gCameraPathData[2 * currentCameraFrame]), (gCameraPathData[2 * (currentCameraFrame + 1)]), remind));
            pCamera->moveTo((newPos)*SCENE_SCALE);

            float3 newLookat =
                (lerp((gCameraPathData[2 * currentCameraFrame + 1]), (gCameraPathData[2 * (currentCameraFrame + 1) + 1]), remind));
            pCamera->lookAt((newLookat)*SCENE_SCALE);
        }

        pCamera->update(deltaTime);
        updateUniformData(gFrameCount % gDataBufferCount, deltaTime);

#ifdef REMOTE_SERVER

        if (streamServerIsConnected())
        {
            gizmoUpdateBackgroundFromCamera(pCamera, false);
        }
#endif
    }

    void Draw()
    {
        uint32_t presentIndex = 0;
        uint32_t frameIdx = gFrameCount % gDataBufferCount;

        if ((bool)pSwapChain->mEnableVsync != mSettings.mVSyncEnabled)
        {
            waitQueueIdle(pGraphicsQueue);
            ::toggleVSync(pRenderer, &pSwapChain);
        }

#if defined(FORGE_DEBUG) && !defined(AUTOMATED_TESTING)
        static Fence* pPrevFence = NULL;

        if ((gFrameCount % STATS_COLLECTION_FREQUENCY) == 0 && pPrevFence != NULL)
        {
            FenceStatus fenceStatus;
            getFenceStatus(pRenderer, pPrevFence, &fenceStatus);
            if (fenceStatus == FENCE_STATUS_INCOMPLETE)
                waitForFences(pRenderer, 1, &pPrevFence);

            ParticleSystemStats particleSystemStats = getParticleSystemStats();
            bassignliteral(&gParticleStatsText, "");
            bformat(&gParticleStatsText,
                    "Allocated particles\nShadow + light: %d, Light: %d, Standard: %d\nAlive particles\nShadow + light: %d, Light: %d, "
                    "Standard: %d\nVisible lights: %d\nVisible particles: %d\nHardware Rasterized: %d\nSoftware Rasterized: %d\n",
                    particleSystemStats.AllocatedCount[0], particleSystemStats.AllocatedCount[1], particleSystemStats.AllocatedCount[2],
                    particleSystemStats.AliveCount[0], particleSystemStats.AliveCount[1], particleSystemStats.AliveCount[2],
                    particleSystemStats.VisibleLightsCount, particleSystemStats.VisibleParticlesCount,
                    particleSystemStats.HardwareRasterized, particleSystemStats.SoftwareRasterized);
        }
#endif

        /*****************************************/
        // ASYNC COMPUTE PASS
        /*****************************************/
        if (gAsyncComputeEnabled)
        {
            GpuCmdRingElement computeElem = getNextGpuCmdRingElement(&gComputeCmdRing, true, 1);
            // check to see if we can use the cmd buffer
            FenceStatus       fenceStatus;
            getFenceStatus(pRenderer, computeElem.pFence, &fenceStatus);
            if (fenceStatus == FENCE_STATUS_INCOMPLETE)
                waitForFences(pRenderer, 1, &computeElem.pFence);

            BufferUpdateDesc update = { pPerFrameVBUniformBuffers[VB_UB_COMPUTE][frameIdx] };
            beginUpdateResource(&update);
            memcpy(update.pMappedData, &gPerFrame[frameIdx].gPerFrameVBUniformData, sizeof(gPerFrame[frameIdx].gPerFrameVBUniformData));
            endUpdateResource(&update);

            Cmd* computeCmd = computeElem.pCmds[0];

            resetCmdPool(pRenderer, computeElem.pCmdPool);
            beginCmd(computeCmd);
            cmdBindDescriptorSet(computeCmd, 0, pDescriptorSetPersistent);
            cmdBindDescriptorSet(computeCmd, frameIdx, pDescriptorSetPerFrame);

            // Filter triangles
            cmdBeginGpuFrameProfile(computeCmd, gComputeProfileToken);
            triangleFilteringPass(computeCmd, frameIdx, gComputeProfileToken);
            cmdEndGpuFrameProfile(computeCmd, gComputeProfileToken);

            endCmd(computeCmd);

            FlushResourceUpdateDesc flushUpdateDesc = {};
            flushResourceUpdates(&flushUpdateDesc);
            Semaphore* computeWaitSemaphores[] = { flushUpdateDesc.pOutSubmittedSemaphore,
                                                   gFrameCount > 1 ? gPrevGraphicsSemaphore : NULL };

            QueueSubmitDesc submitDesc = {};
            submitDesc.mCmdCount = 1;
            submitDesc.mSignalSemaphoreCount = 1;
            submitDesc.mWaitSemaphoreCount = computeWaitSemaphores[1] ? TF_ARRAY_COUNT(computeWaitSemaphores) : 1;
            submitDesc.ppCmds = &computeCmd;
            submitDesc.ppSignalSemaphores = &computeElem.pSemaphore;
            submitDesc.ppWaitSemaphores = computeWaitSemaphores;
            submitDesc.pSignalFence = computeElem.pFence;
            submitDesc.mSubmitDone = (gFrameCount < 1);
            queueSubmit(pComputeQueue, &submitDesc);

            gComputeSemaphores[frameIdx] = computeElem.pSemaphore;
        }

        /************************************************************************/
        // GRAPHICS PASS
        /************************************************************************/
        if (!gAsyncComputeEnabled || gFrameCount > 0)
        {
            GpuCmdRingElement graphicsElem = getNextGpuCmdRingElement(&gGraphicsCmdRing, true, 2);
            // check to see if we can use the cmd buffer
            FenceStatus       fenceStatus;
            getFenceStatus(pRenderer, graphicsElem.pFence, &fenceStatus);
            if (fenceStatus == FENCE_STATUS_INCOMPLETE)
            {
                waitForFences(pRenderer, 1, &graphicsElem.pFence);
            }
            resetCmdPool(pRenderer, graphicsElem.pCmdPool);

            BufferUpdateDesc update = { pPerFrameVBUniformBuffers[VB_UB_GRAPHICS][frameIdx] };
            beginUpdateResource(&update);
            memcpy(update.pMappedData, &gPerFrame[frameIdx].gPerFrameVBUniformData, sizeof(gPerFrame[frameIdx].gPerFrameVBUniformData));
            endUpdateResource(&update);

            update = { pPerFrameUniformBuffers[frameIdx] };
            beginUpdateResource(&update);
            memcpy(update.pMappedData, &gPerFrame[frameIdx].gPerFrameUniformData, sizeof(gPerFrame[frameIdx].gPerFrameUniformData));
            endUpdateResource(&update);

            if (!gAsyncComputeEnabled)
            {
                update = { pPerFrameVBUniformBuffers[VB_UB_COMPUTE][frameIdx] };
                beginUpdateResource(&update);
                memcpy(update.pMappedData, &gPerFrame[frameIdx].gPerFrameVBUniformData, sizeof(gPerFrame[frameIdx].gPerFrameVBUniformData));
                endUpdateResource(&update);
            }

            updateParticleSystemConstantBuffers(frameIdx, &pParticleSystemConstantData[frameIdx]);

            Cmd* graphicsCmd = graphicsElem.pCmds[0];
            beginCmd(graphicsCmd);
            cmdBindDescriptorSet(graphicsCmd, 0, pDescriptorSetPersistent);
            cmdBindDescriptorSet(graphicsCmd, frameIdx, pDescriptorSetPerFrame);
            cmdBeginGpuFrameProfile(graphicsCmd, gGraphicsProfileToken);

            /************************/
            // Triangle filtering
            /************************/
            if (!gAsyncComputeEnabled)
            {
                triangleFilteringPass(graphicsCmd, frameIdx, gGraphicsProfileToken);
            }

            uint32_t       numTexBarriers = 1;
            TextureBarrier shadowCollectorBarrier[] = { { pShadowCollector, RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                          RESOURCE_STATE_UNORDERED_ACCESS } };

            BufferBarrier bufBarriers[] = {
                { pTransparencyListBuffer, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
                { pTransparencyListHeadBuffer, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
            };
            cmdResourceBarrier(graphicsCmd, 2, bufBarriers, numTexBarriers, shadowCollectorBarrier, 0, NULL);

            // Clear shadow collector
            cmdBindPipeline(graphicsCmd, pPipelineCleanTexture);
            cmdBindDescriptorSet(graphicsCmd, 0, pDescriptorSetVisibilityBufferShadePerBatch);
            cmdDispatch(graphicsCmd, (uint32_t)ceil((float)gAppResolution.x / TEXTURE_CLEAR_THREAD_COUNT),
                        (uint32_t)ceil((float)gAppResolution.y / TEXTURE_CLEAR_THREAD_COUNT), 1);

            /************************/
            // Draw Pass
            /************************/
            {
                const uint32_t      rtBarriersCount = 5;
                RenderTargetBarrier rtBarriers[rtBarriersCount] = {
                    { pScreenRenderTarget, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
                    { pDepthBuffer, RESOURCE_STATE_DEPTH_READ, RESOURCE_STATE_DEPTH_WRITE },
                    { pRenderTargetVBPass, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
                    { pRenderTargetShadow, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE },
                    { pDepthCube, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE }
                };

                // Sync resources
                const uint32_t maxNumBarriers = NUM_UNIQUE_GEOMETRIES + 5;
                uint32_t       barrierCount = 0;
                BufferBarrier  barriers2[maxNumBarriers] = {};
                {
                    // VB barriers
                    barriers2[barrierCount++] = { pVisibilityBuffer->ppIndirectDrawArgBuffer[frameIdx], RESOURCE_STATE_UNORDERED_ACCESS,
                                                  RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
                    barriers2[barrierCount++] = { pVisibilityBuffer->ppIndirectDataBuffer[frameIdx], RESOURCE_STATE_UNORDERED_ACCESS,
                                                  RESOURCE_STATE_SHADER_RESOURCE };
                    for (uint32_t i = 0; i < NUM_UNIQUE_GEOMETRIES; i++)
                    {
                        barriers2[barrierCount++] = { pVisibilityBuffer->ppFilteredIndexBuffer[i], RESOURCE_STATE_UNORDERED_ACCESS,
                                                      RESOURCE_STATE_INDEX_BUFFER | RESOURCE_STATE_SHADER_RESOURCE };
                    }
                }
                cmdResourceBarrier(graphicsCmd, barrierCount, barriers2, 0, NULL, rtBarriersCount, rtBarriers);

                /***********************************/
                // Shadow pass
                /***********************************/
                drawShadowMapPass(graphicsCmd, gGraphicsProfileToken, frameIdx);

                /***********************************/
                // VB filling pass
                /***********************************/
                cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "VB Filling Pass");
                {
                    drawVisibilityBufferPass(graphicsCmd, frameIdx);

                    rtBarriers[0] = { pRenderTargetVBPass, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
                    rtBarriers[1] = { pRenderTargetShadow, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE };
                    rtBarriers[2] = { pDepthBuffer, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE };
                    rtBarriers[3] = { pDepthCube, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
                    rtBarriers[4] = { pScreenRenderTarget, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_SHADER_RESOURCE };

                    BufferBarrier bBarriers[5] = {
                        { pLightClustersCount, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
                        { pLightClusters, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
                        { pDepthBoundsBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS },
                        { pParticleBitfields, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
                        { pParticlesBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS }
                    };
                    cmdResourceBarrier(graphicsCmd, 5, bBarriers, 0, NULL, 5, rtBarriers);
                }
                cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);

                /***********************************/
                // Particle system simulation
                /***********************************/
                cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "ParticleSystemSimulate");
                {
                    cmdParticleSystemSimulate(graphicsCmd, frameIdx);

                    rtBarriers[0] = { pDepthBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE };
                    rtBarriers[1] = { pScreenRenderTarget, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
                    cmdResourceBarrier(graphicsCmd, 0, NULL, 0, NULL, 2, rtBarriers);
                }
                cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);

                /***********************************/
                // Particle system rendering
                /***********************************/
                cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "ParticleSystemRender");
                {
                    // Render particle system
                    BindRenderTargetsDesc bindDesc = {};
                    bindDesc.mRenderTargetCount = 0;
                    bindDesc.mDepthStencil.pDepthStencil = pDepthBuffer;
                    bindDesc.mDepthStencil.mLoadAction = LOAD_ACTION_LOAD;
                    cmdBindRenderTargets(graphicsCmd, &bindDesc);

                    cmdSetViewport(graphicsCmd, 0.0f, 0.0f, (float)pScreenRenderTarget->mWidth, (float)pScreenRenderTarget->mHeight, 0.0f,
                                   1.0f);
                    cmdSetScissor(graphicsCmd, 0, 0, pScreenRenderTarget->mWidth, pScreenRenderTarget->mHeight);

                    cmdParticleSystemRender(graphicsCmd, frameIdx);
                    cmdBindRenderTargets(graphicsCmd, NULL);
                }
                cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);

                BufferBarrier bufferBarriers[] = {
                    { pTransparencyListBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_PIXEL_SHADER_RESOURCE },
                    { pTransparencyListHeadBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_PIXEL_SHADER_RESOURCE },
                    { pParticleBitfields, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE },
                    { pParticlesBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE },
                };
                rtBarriers[0] = { pDepthBuffer, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE };
                rtBarriers[1] = { pRenderTargetShadow, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
                rtBarriers[2] = { pScreenRenderTarget, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET };
                cmdResourceBarrier(graphicsCmd, 4, bufferBarriers, 0, NULL, 3, rtBarriers);

                /***********************************/
                // Light clustering
                /***********************************/
                cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "Compute depth clusters");
                {
                    clearLightClusters(graphicsCmd);
                    computeDepthBounds(graphicsCmd);
                }
                cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);

                cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "Compute light clusters");
                {
                    // Wait for depth bounds
                    BufferBarrier depthBoundsBarrier = { pDepthBoundsBuffer, RESOURCE_STATE_UNORDERED_ACCESS,
                                                         RESOURCE_STATE_UNORDERED_ACCESS };
                    cmdResourceBarrier(graphicsCmd, 1, &depthBoundsBarrier, 0, NULL, 0, NULL);
                    // Light clustering
                    computeLightClusters(graphicsCmd);

                    BufferBarrier lightBarriers[4];
                    lightBarriers[0] = { pLightClustersCount, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
                    lightBarriers[1] = { pLightClusters, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
                    lightBarriers[2] = { pParticleBitfields, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
                    lightBarriers[3] = { pParticlesBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
                    cmdResourceBarrier(graphicsCmd, 4, lightBarriers, 0, NULL, 0, NULL);
                }
                cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);

                /***********************************/
                // VB shading
                /***********************************/
                cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "VB Shading Pass");
                {
                    drawVisibilityBufferShade(graphicsCmd);
                }
                cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);

                /***********************************/
                // Shadow filtering
                /***********************************/
                cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "Point shadows filtering pass");
                {
                    struct FilterConsts
                    {
                        uint2    ScreenSize;
                        uint32_t Horizontal;
                        uint32_t Pad;
                    };

                    FilterConsts   constants = { { pShadowCollector->mWidth, pShadowCollector->mHeight }, 1, 0 };
                    TextureBarrier texBarrier = { pShadowCollector, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
                    cmdResourceBarrier(graphicsCmd, 0, NULL, 1, &texBarrier, 0, NULL);

                    cmdBindPipeline(graphicsCmd, pPipelineFilterShadows);
                    BufferUpdateDesc updateVertical = { pShadowFilteringConstantsUniformBuffers[frameIdx][0] };
                    beginUpdateResource(&updateVertical);
                    memcpy(updateVertical.pMappedData, &constants, sizeof(constants));
                    endUpdateResource(&updateVertical);
                    cmdBindDescriptorSet(graphicsCmd, frameIdx * 2, pDescriptorSetShadowFilteringPerDraw);
                    // Horizontal pass
                    cmdDispatch(graphicsCmd, (uint32_t)ceil((float)gAppResolution.x / SHADOWMAP_BLUR_THREAD_COUNT),
                                (uint32_t)ceil((float)gAppResolution.y / SHADOWMAP_BLUR_THREAD_COUNT), 1);
                    texBarrier = { pFilteredShadowCollector, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
                    cmdResourceBarrier(graphicsCmd, 0, NULL, 1, &texBarrier, 0, NULL);
                    // Vertical pass, write on the shadow collector
                    constants.Horizontal = 0;
                    BufferUpdateDesc updateHorizontal = { pShadowFilteringConstantsUniformBuffers[frameIdx][1] };
                    beginUpdateResource(&updateHorizontal);
                    memcpy(updateHorizontal.pMappedData, &constants, sizeof(constants));
                    endUpdateResource(&updateHorizontal);
                    cmdBindDescriptorSet(graphicsCmd, frameIdx * 2 + 1, pDescriptorSetShadowFilteringPerDraw);
                    cmdDispatch(graphicsCmd, (uint32_t)ceil((float)gAppResolution.x / SHADOWMAP_BLUR_THREAD_COUNT),
                                (uint32_t)ceil((float)gAppResolution.y / SHADOWMAP_BLUR_THREAD_COUNT), 1);
                    texBarrier = { pShadowCollector, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
                    cmdResourceBarrier(graphicsCmd, 0, NULL, 1, &texBarrier, 0, NULL);
                }
                cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);
                cmdBindRenderTargets(graphicsCmd, NULL);

                /***********************************/
                // Synchronization
                /***********************************/
                {
                    // VB barriers
                    barrierCount = 0;
                    barriers2[barrierCount++] = { pVisibilityBuffer->ppIndirectDrawArgBuffer[frameIdx],
                                                  RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE,
                                                  RESOURCE_STATE_UNORDERED_ACCESS };
                    barriers2[barrierCount++] = { pVisibilityBuffer->ppIndirectDataBuffer[frameIdx], RESOURCE_STATE_SHADER_RESOURCE,
                                                  RESOURCE_STATE_UNORDERED_ACCESS };
                    for (uint32_t i = 0; i < NUM_UNIQUE_GEOMETRIES; ++i)
                    {
                        barriers2[barrierCount++] = { pVisibilityBuffer->ppFilteredIndexBuffer[i],
                                                      RESOURCE_STATE_INDEX_BUFFER | RESOURCE_STATE_SHADER_RESOURCE,
                                                      RESOURCE_STATE_UNORDERED_ACCESS };
                    }

                    barriers2[barrierCount++] = { pParticleBitfields, RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                  RESOURCE_STATE_SHADER_RESOURCE };
                    barriers2[barrierCount++] = { pParticlesBuffer, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_SHADER_RESOURCE };
                    cmdResourceBarrier(graphicsCmd, barrierCount, barriers2, 0, NULL, 0, NULL);
                }

                // Draw gizmo grid
#if defined(REMOTE_SERVER)
                if (streamServerIsConnected())
                {
                    rtBarriers[0] = { pDepthBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE };
                    cmdResourceBarrier(graphicsCmd, 0, NULL, 0, NULL, 1, rtBarriers);

                    cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "Draw Gizmo Main");

                    GizmoRenderTarget gizmoRT{};
                    gizmoRT.pColorTarget = pScreenRenderTarget;
                    gizmoRT.pDepthTarget = pDepthBuffer;
                    gizmoRT.mMinDepth = 0;
                    gizmoRT.mMaxDepth = 1;
                    gizmoRT.mX = 0.0f;
                    gizmoRT.mY = 0.0f;
                    gizmoRT.mWidth = (float)pScreenRenderTarget->mWidth;
                    gizmoRT.mHeight = (float)pScreenRenderTarget->mHeight;
                    gizmoRT.mClearDepth = false;

                    gizmoDrawOrderRange(graphicsCmd, &gizmoRT, frameIdx, GIZMO_GRID_PRIORITY, GIZMO_GRID_PRIORITY + 1);

                    cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);

                    cmdBindRenderTargets(graphicsCmd, NULL);
                    rtBarriers[0] = { pDepthBuffer, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE };
                    cmdResourceBarrier(graphicsCmd, 0, NULL, 0, NULL, 1, rtBarriers);
                }
#endif

                /***********************************/
                // Resolve transparency
                /***********************************/
                acquireNextImage(pRenderer, pSwapChain, pImageAcquiredSemaphore, NULL, &presentIndex);
                uint32_t       rtBarrierIdx = 0;
                uint32_t       texBarrierIdx = 0;
                TextureBarrier texBarriers[1];
                rtBarriers[rtBarrierIdx++] = { pScreenRenderTarget, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
#if defined(REMOTE_SERVER)
                RenderTarget* finalTarget = pResolvedOITTarget;
                rtBarriers[rtBarrierIdx++] = { pResolvedOITTarget, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET };
#else
                RenderTarget* finalTarget = pSwapChain->ppRenderTargets[presentIndex];
                rtBarriers[rtBarrierIdx++] = { finalTarget, RESOURCE_STATE_PRESENT, RESOURCE_STATE_RENDER_TARGET };

#endif
                texBarriers[0] = { pShadowCollector, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
                texBarrierIdx++;
                rtBarriers[rtBarrierIdx++] = { pDepthBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_READ };
                cmdResourceBarrier(graphicsCmd, 0, NULL, texBarrierIdx, texBarriers, rtBarrierIdx, rtBarriers);

                cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "OIT Compose");
                {
                    BindRenderTargetsDesc bindDesc = {};

                    bindDesc.mRenderTargetCount = 1;
                    bindDesc.mRenderTargets[0].pRenderTarget = finalTarget;
                    bindDesc.mRenderTargets[0].mClearValue = finalTarget->mClearValue;
                    bindDesc.mRenderTargets[0].mLoadAction = LOAD_ACTION_DONTCARE;

                    cmdBindRenderTargets(graphicsCmd, &bindDesc);
                    cmdSetViewport(graphicsCmd, 0.0f, 0.0f, (float)finalTarget->mWidth, (float)finalTarget->mHeight, 0.0f, 1.0f);
                    cmdSetScissor(graphicsCmd, 0, 0, finalTarget->mWidth, finalTarget->mHeight);
                    cmdBindPipeline(graphicsCmd, pPipelineResolveOIT);
                    cmdBindDescriptorSet(graphicsCmd, 0, pDescriptorSetPersistent);
                    cmdBindDescriptorSet(graphicsCmd, frameIdx, pDescriptorSetPerFrame);
                    cmdDraw(graphicsCmd, 3, 0);
                    cmdBindRenderTargets(graphicsCmd, NULL);
                }
                cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);

                // Draw gizmo main
#if defined(REMOTE_SERVER)
                if (streamServerIsConnected())
                {
                    rtBarriers[0] = { pDepthBuffer, RESOURCE_STATE_DEPTH_READ, RESOURCE_STATE_DEPTH_WRITE };
                    cmdResourceBarrier(graphicsCmd, 0, NULL, 0, NULL, 1, rtBarriers);

                    cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "Draw Gizmo Main");

                    GizmoRenderTarget gizmoRT{};
                    gizmoRT.pColorTarget = finalTarget;
                    gizmoRT.pDepthTarget = pDepthBuffer;
                    gizmoRT.mMinDepth = 0;
                    gizmoRT.mMaxDepth = 1;
                    gizmoRT.mX = 0.0f;
                    gizmoRT.mY = 0.0f;
                    gizmoRT.mWidth = (float)finalTarget->mWidth;
                    gizmoRT.mHeight = (float)finalTarget->mHeight;
                    gizmoRT.mClearDepth = true;

                    gizmoDrawOrderRange(graphicsCmd, &gizmoRT, frameIdx, GIZMO_MAIN_PRIORITY, GIZMO_MAIN_PRIORITY + 1);

                    cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);

                    cmdBindRenderTargets(graphicsCmd, NULL);
                    rtBarriers[0] = { pDepthBuffer, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_DEPTH_READ };
                    cmdResourceBarrier(graphicsCmd, 0, NULL, 0, NULL, 1, rtBarriers);
                }
#endif

                {
#if defined(REMOTE_SERVER)
                    BindRenderTargetsDesc bindDesc = {};

                    finalTarget = pSwapChain->ppRenderTargets[presentIndex];
                    rtBarriers[0] = { finalTarget, RESOURCE_STATE_PRESENT, RESOURCE_STATE_RENDER_TARGET };
                    rtBarriers[1] = { pResolvedOITTarget, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
                    cmdResourceBarrier(graphicsCmd, 0, NULL, 0, NULL, 2, rtBarriers);

                    bindDesc.mRenderTargetCount = 1;
                    bindDesc.mRenderTargets[0].pRenderTarget = finalTarget;
                    bindDesc.mRenderTargets[0].mLoadAction = LOAD_ACTION_DONTCARE;

                    cmdBindRenderTargets(graphicsCmd, &bindDesc);
                    cmdSetViewport(graphicsCmd, 0.0f, 0.0f, (float)finalTarget->mWidth, (float)finalTarget->mHeight, 0.0f, 1.0f);
                    cmdSetScissor(graphicsCmd, 0, 0, finalTarget->mWidth, finalTarget->mHeight);
                    cmdBindPipeline(graphicsCmd, pPipelineBlit);
                    cmdBindDescriptorSet(graphicsCmd, frameIdx, pDescriptorSetPerFrame);
                    cmdDraw(graphicsCmd, 3, 0);
                    cmdBindRenderTargets(graphicsCmd, NULL);
#endif
                }

                /***********************************/
                // Draw UI
                /***********************************/
                cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "Draw UI");
                drawGUI(graphicsCmd, finalTarget);
                cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);

                RenderTargetBarrier rtBarrier = { finalTarget, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PRESENT };
                cmdResourceBarrier(graphicsCmd, 0, NULL, 0, NULL, 1, &rtBarrier);

                cmdEndGpuFrameProfile(graphicsCmd, gGraphicsProfileToken);
                endCmd(graphicsCmd);

                FlushResourceUpdateDesc flushUpdateDesc = {};
                flushResourceUpdates(&flushUpdateDesc);

                Semaphore* waitSemaphores[] = { pImageAcquiredSemaphore, flushUpdateDesc.pOutSubmittedSemaphore,
                                                gComputeSemaphores[frameIdx] };
                Semaphore* signalSemaphores[] = { graphicsElem.pSemaphore, pPresentSemaphore };

                QueueSubmitDesc submitDesc = {};
                submitDesc.mCmdCount = 1;
                submitDesc.mSignalSemaphoreCount = TF_ARRAY_COUNT(signalSemaphores);
                submitDesc.ppCmds = &graphicsCmd;
                submitDesc.ppSignalSemaphores = signalSemaphores;
                submitDesc.pSignalFence = graphicsElem.pFence;
                submitDesc.ppWaitSemaphores = waitSemaphores;
                submitDesc.mWaitSemaphoreCount = TF_ARRAY_COUNT(waitSemaphores) - (gAsyncComputeEnabled ? 0 : 1);
                queueSubmit(pGraphicsQueue, &submitDesc);
#ifdef REMOTE_SERVER
                streamFrame(signalSemaphores, 2, &gGraphicsProfileToken);
#endif
                gPrevGraphicsSemaphore = graphicsElem.pSemaphore;

                QueuePresentDesc presentDesc = {};
                presentDesc.mIndex = (uint8_t)presentIndex;
                presentDesc.mWaitSemaphoreCount = 1;
                presentDesc.ppWaitSemaphores = &pPresentSemaphore;
                presentDesc.pSwapChain = pSwapChain;
                presentDesc.mSubmitDone = true;

                queuePresent(pGraphicsQueue, &presentDesc);
                flipProfiler();

#if defined(FORGE_DEBUG) && !defined(AUTOMATED_TESTING)
                pPrevFence = graphicsElem.pFence;
#endif
                gJustLoaded = false;
            }
        }

        ++gFrameCount;
    }

    const char* GetName() { return "39_ParticleSystem"; }

    bool addDescriptorSets()
    {
        // Persistent set
        DescriptorSetDesc setDesc = SRT_SET_DESC(SrtData, Persistent, 1, 0);
        addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetPersistent);

        // cluster lights set
        setDesc = SRT_SET_DESC(ClusterLightsSrtData, PerBatch, 1, 0);
        addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetClusterLightsPerBatch);

        // Per frame set
        setDesc = SRT_SET_DESC(SrtData, PerFrame, gDataBufferCount, 0);
        addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetPerFrame);

        // triangle filtering set set
        setDesc = SRT_SET_DESC(TriangleFilteringSrtData, PerBatch, gDataBufferCount, 0);
        addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetTriangleFilteringPerBatch);

        // Particle per batch set
        setDesc = SRT_SET_DESC(ParticleSrtData, PerBatch, 1, 0);
        addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetParticlePerBatch);

        // visibility buffer shade
        setDesc = SRT_SET_DESC(SrtVisibilityBufferShadeData, PerBatch, 1, 0);
        addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetVisibilityBufferShadePerBatch);

        setDesc = SRT_SET_DESC(SrtShadowFilteringCompData, PerDraw, 2 * gDataBufferCount, 0);
        addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetShadowFilteringPerDraw);

        setDesc = SRT_SET_DESC(SrtShadowPassData, PerDraw, MAX_SHADOW_COUNT * 7 * gDataBufferCount, 0);
        addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetShadowConstantsPerDraw);

        return true;
    }

    void removeDescriptorSets()
    {
        removeDescriptorSet(pRenderer, pDescriptorSetVisibilityBufferShadePerBatch);
        removeDescriptorSet(pRenderer, pDescriptorSetParticlePerBatch);
        removeDescriptorSet(pRenderer, pDescriptorSetClusterLightsPerBatch);
        removeDescriptorSet(pRenderer, pDescriptorSetTriangleFilteringPerBatch);
        removeDescriptorSet(pRenderer, pDescriptorSetShadowConstantsPerDraw);
        removeDescriptorSet(pRenderer, pDescriptorSetShadowFilteringPerDraw);
        removeDescriptorSet(pRenderer, pDescriptorSetPerFrame);
        removeDescriptorSet(pRenderer, pDescriptorSetPersistent);
    }

    void prepareDescriptorSets()
    {
        // Particle ranges
        DescriptorDataRange bitfieldLightRange = { 0, sizeof(uint) * MAX_LIGHT_COUNT, sizeof(uint) };
        DescriptorDataRange particleLightRange = { 0, sizeof(uint) * PARTICLE_DATA_STRIDE * MAX_LIGHT_COUNT, sizeof(uint) };

        // DescriptorDataRange bitfieldShadowRange = { 0, sizeof(uint) * MAX_SHADOW_COUNT, sizeof(uint) };
        DescriptorDataRange particleShadowRange = { 0, sizeof(uint) * PARTICLE_DATA_STRIDE * MAX_SHADOW_COUNT, sizeof(uint) };

        // Persistent descriptor set
        {
            DescriptorData persistentParams[34] = {};
            persistentParams[0].mIndex = SRT_RES_IDX(SrtData, Persistent, gDownsampledDepthBuffer);
            persistentParams[0].ppTextures = &pRenderTargetDownsampleDepth->pTexture;
            persistentParams[1].mIndex = SRT_RES_IDX(SrtData, Persistent, gBitfieldBuffer);
            persistentParams[1].ppBuffers = &pParticleBitfields;
            persistentParams[1].pRanges = &bitfieldLightRange;
            persistentParams[2].mIndex = SRT_RES_IDX(SrtData, Persistent, gDepthBuffer);
            persistentParams[2].ppTextures = &pDepthBuffer->pTexture;
            persistentParams[3].mIndex = SRT_RES_IDX(SrtData, Persistent, gParticleSetsBuffer);
            persistentParams[3].ppBuffers = &pParticleSetsBuffer;
            persistentParams[4].mIndex = SRT_RES_IDX(SrtData, Persistent, gVertexPositionBuffer);
            persistentParams[4].ppBuffers = &pGeom->pVertexBuffers[0];
            persistentParams[5].mIndex = SRT_RES_IDX(SrtData, Persistent, gIndexDataBuffer);
            persistentParams[5].ppBuffers = &pGeom->pIndexBuffer;
            persistentParams[6].mIndex = SRT_RES_IDX(SrtData, Persistent, gMeshConstantsBuffer);
            persistentParams[6].ppBuffers = &pMeshConstantsBuffer;
            persistentParams[7].mIndex = SRT_RES_IDX(SrtData, Persistent, gParticlesDataBuffer);
            persistentParams[7].ppBuffers = &pParticlesBuffer;
            persistentParams[7].pRanges = &particleShadowRange;
            persistentParams[8].mIndex = SRT_RES_IDX(SrtData, Persistent, gVertexTexCoordBuffer);
            persistentParams[8].ppBuffers = &pGeom->pVertexBuffers[1];
            persistentParams[9].mIndex = SRT_RES_IDX(SrtData, Persistent, gVBTex);
            persistentParams[9].ppTextures = &pRenderTargetVBPass->pTexture;
            persistentParams[10].mIndex = SRT_RES_IDX(SrtData, Persistent, gVertexPositionBuffer);
            persistentParams[10].ppBuffers = &pGeom->pVertexBuffers[0];
            persistentParams[11].mIndex = SRT_RES_IDX(SrtData, Persistent, gVertexTexCoordBuffer);
            persistentParams[11].ppBuffers = &pGeom->pVertexBuffers[1];
            persistentParams[12].mIndex = SRT_RES_IDX(SrtData, Persistent, gVertexNormalBuffer);
            persistentParams[12].ppBuffers = &pGeom->pVertexBuffers[2];
            persistentParams[13].mIndex = SRT_RES_IDX(SrtData, Persistent, gShadowMap);
            persistentParams[13].ppTextures = &pRenderTargetShadow->pTexture;
            persistentParams[14].mIndex = SRT_RES_IDX(SrtData, Persistent, gMeshConstantsBuffer);
            persistentParams[14].ppBuffers = &pMeshConstantsBuffer;
            persistentParams[15].mIndex = SRT_RES_IDX(SrtData, Persistent, gDiffuseMaps);
            persistentParams[15].mCount = gMaterialCount;
            persistentParams[15].ppTextures = gDiffuseMapsStorage;
            persistentParams[16].mIndex = SRT_RES_IDX(SrtData, Persistent, gNormalMaps);
            persistentParams[16].mCount = gMaterialCount;
            persistentParams[16].ppTextures = gNormalMapsStorage;
            persistentParams[17].mIndex = SRT_RES_IDX(SrtData, Persistent, gSpecularMaps);
            persistentParams[17].mCount = gMaterialCount;
            persistentParams[17].ppTextures = gSpecularMapsStorage;
            persistentParams[18].mIndex = SRT_RES_IDX(SrtData, Persistent, gLightClustersCount);
            persistentParams[18].ppBuffers = &pLightClustersCount;
            persistentParams[19].mIndex = SRT_RES_IDX(SrtData, Persistent, gLightClusters);
            persistentParams[19].ppBuffers = &pLightClusters;
            persistentParams[20].mIndex = SRT_RES_IDX(SrtData, Persistent, gDepthBuffer);
            persistentParams[20].ppTextures = &pDepthBuffer->pTexture;
            persistentParams[21].mIndex = SRT_RES_IDX(SrtData, Persistent, gInputTexture);
            persistentParams[21].ppTextures = &pScreenRenderTarget->pTexture;
            persistentParams[22].mIndex = SRT_RES_IDX(SrtData, Persistent, gShadowCollector);
            persistentParams[22].ppTextures = &pShadowCollector;
            persistentParams[23].mIndex = SRT_RES_IDX(SrtData, Persistent, gTransparencyListHeads);
            persistentParams[23].ppBuffers = &pTransparencyListHeadBuffer;
            persistentParams[24].mIndex = SRT_RES_IDX(SrtData, Persistent, gParticlesDataBuffer);
            persistentParams[24].ppBuffers = &pParticlesBuffer;
            persistentParams[24].pRanges = &particleLightRange;
            persistentParams[25].mIndex = SRT_RES_IDX(SrtData, Persistent, gTransparencyList);
            persistentParams[25].ppBuffers = &pTransparencyListBuffer;
            persistentParams[26].mIndex = SRT_RES_IDX(SrtData, Persistent, gVBTextureFilter);
            persistentParams[26].ppSamplers = &pSamplerPointClamp;
            persistentParams[27].mIndex = SRT_RES_IDX(SrtData, Persistent, gTextureSampler);
            persistentParams[27].ppSamplers = &pSamplerBilinear;
            persistentParams[28].mIndex = SRT_RES_IDX(SrtData, Persistent, gDepthSampler);
            persistentParams[28].ppSamplers = &pSamplerBilinearClamp;
            persistentParams[29].mIndex = SRT_RES_IDX(SrtData, Persistent, gBilinearClampMiplessSampler);
            persistentParams[29].ppSamplers = &pSamplerBilinearClampMipless;
            persistentParams[30].mIndex = SRT_RES_IDX(SrtData, Persistent, gOITResolveOutput);
            persistentParams[30].ppTextures = &pScreenRenderTarget->pTexture;
            persistentParams[31].mIndex = SRT_RES_IDX(SrtData, Persistent, gShadowCollectorRW);
            persistentParams[31].ppTextures = &pShadowCollector;
            persistentParams[32].mIndex = SRT_RES_IDX(SrtData, Persistent, gPerlinNoise);
            persistentParams[32].ppTextures = &pPerlinNoise;
#if defined(REMOTE_SERVER)
            persistentParams[33].mIndex = SRT_RES_IDX(SrtData, Persistent, gBlitInput);
            persistentParams[33].ppTextures = &pResolvedOITTarget->pTexture;
            updateDescriptorSet(pRenderer, 0, pDescriptorSetPersistent, 34, persistentParams);
#else
            updateDescriptorSet(pRenderer, 0, pDescriptorSetPersistent, 33, persistentParams);
#endif
        }

        // cluster lights bet batch set
        DescriptorData clusterLightsParams[3] = {};
        clusterLightsParams[0].mIndex = SRT_RES_IDX(ClusterLightsSrtData, PerBatch, gLightClustersCountRW);
        clusterLightsParams[0].ppBuffers = &pLightClustersCount;
        clusterLightsParams[1].mIndex = SRT_RES_IDX(ClusterLightsSrtData, PerBatch, gLightClustersRW);
        clusterLightsParams[1].ppBuffers = &pLightClusters;
        clusterLightsParams[2].mIndex = SRT_RES_IDX(ClusterLightsSrtData, PerBatch, gDepthBoundsBufferRW);
        clusterLightsParams[2].ppBuffers = &pDepthBoundsBuffer;

        updateDescriptorSet(pRenderer, 0, pDescriptorSetClusterLightsPerBatch, 3, clusterLightsParams);

        // visibility buffer shade
        DescriptorData visibilityBufferShadeParams[2] = {};
        visibilityBufferShadeParams[0].mIndex = SRT_RES_IDX(SrtVisibilityBufferShadeData, PerBatch, gShadowCollectorDest);
        visibilityBufferShadeParams[0].ppTextures = &pShadowCollector;
        visibilityBufferShadeParams[1].mIndex = SRT_RES_IDX(SrtVisibilityBufferShadeData, PerBatch, gTransparencyListHeadsRW);
        visibilityBufferShadeParams[1].ppBuffers = &pTransparencyListHeadBuffer;
        updateDescriptorSet(pRenderer, 0, pDescriptorSetVisibilityBufferShadePerBatch, 2, visibilityBufferShadeParams);

        // per frame set
        DescriptorData perFrameParams[8] = {};
        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            perFrameParams[0].mIndex = SRT_RES_IDX(SrtData, PerFrame, gFilteredIndexBuffer);
            perFrameParams[0].ppBuffers = &pVisibilityBuffer->ppFilteredIndexBuffer[VIEW_CAMERA];
            perFrameParams[1].mIndex = SRT_RES_IDX(SrtData, PerFrame, gDepthCube);
            perFrameParams[1].ppTextures = &pDepthCube->pTexture;
            perFrameParams[2].mIndex = SRT_RES_IDX(SrtData, PerFrame, gPerFrameConstants);
            perFrameParams[2].ppBuffers = &pPerFrameUniformBuffers[i];
            perFrameParams[3].mIndex = SRT_RES_IDX(SrtData, PerFrame, gPerFrameVBConstants);
            perFrameParams[3].ppBuffers = &pPerFrameVBUniformBuffers[VB_UB_GRAPHICS][i];
            perFrameParams[4].mIndex = SRT_RES_IDX(SrtData, PerFrame, gIndirectDataBuffer);
            perFrameParams[4].ppBuffers = &pVisibilityBuffer->ppIndirectDataBuffer[i];
            perFrameParams[5].mIndex = SRT_RES_IDX(SrtData, PerFrame, gParticleConstantBuffer);
            perFrameParams[5].ppBuffers = &pParticleConstantBuffer[i];
            perFrameParams[6].mIndex = SRT_RES_IDX(SrtData, PerFrame, gVBConstantBuffer);
            perFrameParams[6].ppBuffers = &pVisibilityBuffer->pVBConstantBuffer;
            perFrameParams[7].mIndex = SRT_RES_IDX(SrtData, PerFrame, gFilterDispatchGroupDataBuffer);
            perFrameParams[7].ppBuffers = &pVisibilityBuffer->ppFilterDispatchGroupDataBuffer[i];
            updateDescriptorSet(pRenderer, i, pDescriptorSetPerFrame, 8, perFrameParams);
        }

        // triangle filtering set
        DescriptorData triangleFilteringParams[4] = {};
        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            triangleFilteringParams[0].mIndex = SRT_RES_IDX(TriangleFilteringSrtData, PerBatch, gFilteredIndexBufferRW);
            triangleFilteringParams[0].mCount = NUM_CULLING_VIEWPORTS;
            triangleFilteringParams[0].ppBuffers = &pVisibilityBuffer->ppFilteredIndexBuffer[0];
            triangleFilteringParams[1].mIndex = SRT_RES_IDX(TriangleFilteringSrtData, PerBatch, gIndirectDrawFilteringArgs);
            triangleFilteringParams[1].ppBuffers = &pVisibilityBuffer->ppIndirectDrawArgBuffer[i];
            triangleFilteringParams[2].mIndex = SRT_RES_IDX(TriangleFilteringSrtData, PerBatch, gIndirectDataBufferRW);
            triangleFilteringParams[2].ppBuffers = &pVisibilityBuffer->ppIndirectDataBuffer[i];
            triangleFilteringParams[3].mIndex = SRT_RES_IDX(TriangleFilteringSrtData, PerBatch, gIndirectDrawClearArgsRW);
            triangleFilteringParams[3].ppBuffers = &pVisibilityBuffer->ppIndirectDrawArgBuffer[i];
            updateDescriptorSet(pRenderer, i, pDescriptorSetTriangleFilteringPerBatch, 4, triangleFilteringParams);
        }

        Texture*       filteringTextures[] = { pShadowCollector, pFilteredShadowCollector };
        DescriptorData perDrawParams[2] = {};

        perDrawParams[0].mIndex = SRT_RES_IDX(SrtShadowFilteringCompData, PerDraw, gShadowTexturesRW);
        perDrawParams[0].ppTextures = filteringTextures;
        perDrawParams[0].mCount = 2;

        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            perDrawParams[1].mIndex = SRT_RES_IDX(SrtShadowFilteringCompData, PerDraw, gShadowFilteringConstants);
            perDrawParams[1].ppBuffers = &pShadowFilteringConstantsUniformBuffers[i][0];
            updateDescriptorSet(pRenderer, i * gDataBufferCount, pDescriptorSetShadowFilteringPerDraw, 2, perDrawParams);
            perDrawParams[1].ppBuffers = &pShadowFilteringConstantsUniformBuffers[i][1];
            updateDescriptorSet(pRenderer, i * gDataBufferCount + 1, pDescriptorSetShadowFilteringPerDraw, 2, perDrawParams);
        }

        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            for (uint32_t j = 0; j < SHADOW_CONSTANTS_BUFFERS_COUNT; ++j)
            {
                perDrawParams[0].mIndex = SRT_RES_IDX(SrtShadowPassData, PerDraw, gShadowConstants);
                perDrawParams[0].ppBuffers = &pShadowConstantsBuffers[i][j];
                perDrawParams[0].mCount = 1;
                updateDescriptorSet(pRenderer, i * SHADOW_CONSTANTS_BUFFERS_COUNT + j, pDescriptorSetShadowConstantsPerDraw, 1,
                                    perDrawParams);
            }
        }
    }
    /************************************************************************/
    // Add render targets
    /************************************************************************/
    bool addSwapChain()
    {
        SwapChainDesc swapChainDesc = {};
        swapChainDesc.mWindowHandle = pWindow->handle;
        swapChainDesc.mPresentQueueCount = 1;
        swapChainDesc.ppPresentQueues = &pGraphicsQueue;
        swapChainDesc.mWidth = gAppResolution.x;
        swapChainDesc.mHeight = gAppResolution.y;
        swapChainDesc.mImageCount = getRecommendedSwapchainImageCount(pRenderer, &pWindow->handle);
        swapChainDesc.mColorFormat = getSupportedSwapchainFormat(pRenderer, &swapChainDesc, COLOR_SPACE_SDR_SRGB);
        swapChainDesc.mColorSpace = COLOR_SPACE_SDR_SRGB;

        swapChainDesc.mColorClearValue = { { 1, 1, 1, 1 } };
        swapChainDesc.mEnableVsync = mSettings.mVSyncEnabled;
        ::addSwapChain(pRenderer, &swapChainDesc, &pSwapChain);
        return pSwapChain != NULL;
    }

    void addRenderTargets()
    {
        const uint32_t width = gAppResolution.x;
        const uint32_t height = gAppResolution.y;
        /************************************************************************/
        /************************************************************************/
        ClearValue     optimizedDepthClear = { { 0.0f, 0 } };
        ClearValue     optimizedColorClearWhite = { { 1.0f, 1.0f, 1.0f, 1.0f } };

        /************************************************************************/
        // Main depth buffer
        /************************************************************************/
        uint32_t currentOffsetESRAM = 0;
        ESRAM_BEGIN_ALLOC(pRenderer, "Depth", currentOffsetESRAM);
        // Add depth buffer
        RenderTargetDesc depthRT = {};
        depthRT.mArraySize = 1;
        depthRT.mClearValue = optimizedDepthClear;
        depthRT.mDepth = 1;
        depthRT.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
        depthRT.mFormat = TinyImageFormat_D32_SFLOAT;
        depthRT.mStartState = RESOURCE_STATE_DEPTH_READ;
        depthRT.mHeight = height;
        depthRT.mSampleCount = SAMPLE_COUNT_1;
        depthRT.mSampleQuality = 0;
        depthRT.mWidth = width;
        depthRT.pName = "Depth Buffer RT";
        depthRT.mFlags = TEXTURE_CREATION_FLAG_ESRAM;
        addRenderTarget(pRenderer, &depthRT, &pDepthBuffer);

        ESRAM_CURRENT_OFFSET(pRenderer, depthOffsetESRAM);
        ESRAM_END_ALLOC(pRenderer);

        /************************************************************************/
        // Intermediate render target
        /************************************************************************/
        RenderTargetDesc postProcRTDesc = {};
        postProcRTDesc.mArraySize = 1;
        postProcRTDesc.mClearValue = { { 0.0f, 0.0f, 0.0f, 0.0f } };
        postProcRTDesc.mDepth = 1;
        postProcRTDesc.mMipLevels = 1;
        postProcRTDesc.mDescriptors = DESCRIPTOR_TYPE_RW_TEXTURE | DESCRIPTOR_TYPE_TEXTURE;
        postProcRTDesc.mFormat = TinyImageFormat_R10G10B10A2_UNORM;
        postProcRTDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        postProcRTDesc.mHeight = height;
        postProcRTDesc.mWidth = width;
        postProcRTDesc.mSampleCount = SAMPLE_COUNT_1;
        postProcRTDesc.mSampleQuality = 0;
        postProcRTDesc.mFlags = TEXTURE_CREATION_FLAG_OWN_MEMORY_BIT;
        postProcRTDesc.pName = "Intermediate target";
        addRenderTarget(pRenderer, &postProcRTDesc, &pScreenRenderTarget);

#if defined(REMOTE_SERVER)
        postProcRTDesc.pName = "Resolved OIT target";
        addRenderTarget(pRenderer, &postProcRTDesc, &pResolvedOITTarget);
#endif
        currentOffsetESRAM = max(depthOffsetESRAM, currentOffsetESRAM);

        /************************************************************************/
        // Shadow pass render target
        /************************************************************************/
        ESRAM_BEGIN_ALLOC(pRenderer, "Shadow Map", currentOffsetESRAM);

        RenderTargetDesc shadowRTDesc = {};
        shadowRTDesc.mArraySize = 1;
        shadowRTDesc.mClearValue = optimizedDepthClear;
        shadowRTDesc.mDepth = 1;
        shadowRTDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
        shadowRTDesc.mFormat = TinyImageFormat_D16_UNORM;
        shadowRTDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        shadowRTDesc.mWidth = SHADOWMAP_SIZE;
        shadowRTDesc.mSampleCount = SAMPLE_COUNT_1;
        shadowRTDesc.mSampleQuality = 0;
        shadowRTDesc.mHeight = SHADOWMAP_SIZE;
        shadowRTDesc.pName = "Shadow Map RT";
        shadowRTDesc.mFlags = TEXTURE_CREATION_FLAG_ESRAM;
        addRenderTarget(pRenderer, &shadowRTDesc, &pRenderTargetShadow);

        ESRAM_CURRENT_OFFSET(pRenderer, shadowOffsetESRAM);
        ESRAM_END_ALLOC(pRenderer);

        /************************************************************************/
        // Shadow Collector
        /************************************************************************/
        TextureLoadDesc shadowCollectorLoad = {};
        TextureDesc     shadowCollectorDesc = {};

        shadowCollectorDesc.mArraySize = 1;
        shadowCollectorDesc.mMipLevels = 1;
        shadowCollectorDesc.mDepth = 1;
        shadowCollectorDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE | DESCRIPTOR_TYPE_RW_TEXTURE;
        // R: shadow data, G: distance from occluder, B: distance from camera, A: shadow mask
        shadowCollectorDesc.mFormat = TinyImageFormat_R16_SFLOAT; // TinyImageFormat_R16G16B16A16_SFLOAT;
        shadowCollectorDesc.mHeight = gAppResolution.y;
        shadowCollectorDesc.mWidth = gAppResolution.x;
        shadowCollectorDesc.mSampleCount = SAMPLE_COUNT_1;
        shadowCollectorDesc.mSampleQuality = 0;
        shadowCollectorDesc.mFlags = TEXTURE_CREATION_FLAG_ESRAM;

        ESRAM_BEGIN_ALLOC(pRenderer, "Filtered Shadow Collector", currentOffsetESRAM);

        shadowCollectorDesc.pName = "FilteredShadowCollector";
        shadowCollectorDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
        shadowCollectorLoad.pDesc = &shadowCollectorDesc;
        shadowCollectorLoad.ppTexture = &pFilteredShadowCollector;
        addResource(&shadowCollectorLoad, NULL);

        ESRAM_CURRENT_OFFSET(pRenderer, filteredShadowCollectorOffsetESRAM);
        ESRAM_END_ALLOC(pRenderer);

        currentOffsetESRAM = max(shadowOffsetESRAM, currentOffsetESRAM);
        currentOffsetESRAM = max(filteredShadowCollectorOffsetESRAM, currentOffsetESRAM);

        ESRAM_BEGIN_ALLOC(pRenderer, "Shadow Collector", currentOffsetESRAM);

        shadowCollectorLoad.pDesc->mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        shadowCollectorLoad.pDesc->pName = "ShadowCollector";
        shadowCollectorLoad.ppTexture = &pShadowCollector;
        addResource(&shadowCollectorLoad, NULL);

        ESRAM_CURRENT_OFFSET(pRenderer, shadowCollectorOffsetESRAM);
        ESRAM_END_ALLOC(pRenderer);

        currentOffsetESRAM = max(shadowCollectorOffsetESRAM, currentOffsetESRAM);

        /************************************************************************/
        // Visibility buffer pass render target
        /************************************************************************/
        ESRAM_BEGIN_ALLOC(pRenderer, "VB RT", currentOffsetESRAM);

        RenderTargetDesc vbRTDesc = {};
        vbRTDesc.mArraySize = 1;
        vbRTDesc.mClearValue = optimizedColorClearWhite;
        vbRTDesc.mDepth = 1;
        vbRTDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
        vbRTDesc.mFormat = TinyImageFormat_R8G8B8A8_UNORM;
        vbRTDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        vbRTDesc.mHeight = height;
        vbRTDesc.mSampleCount = SAMPLE_COUNT_1;
        vbRTDesc.mSampleQuality = 0;
        vbRTDesc.mWidth = width;
        vbRTDesc.mFlags = TEXTURE_CREATION_FLAG_ESRAM;
        vbRTDesc.pName = "VB RT";
        addRenderTarget(pRenderer, &vbRTDesc, &pRenderTargetVBPass);

        ESRAM_CURRENT_OFFSET(pRenderer, vbOffsetESRAM);
        ESRAM_END_ALLOC(pRenderer);

        currentOffsetESRAM = max(vbOffsetESRAM, currentOffsetESRAM);

        /************************************************************************/
        // Cube depth faces
        /************************************************************************/
        ESRAM_BEGIN_ALLOC(pRenderer, "Depth Cubemap", currentOffsetESRAM);

        RenderTargetDesc faceDesc = {};
        faceDesc.mArraySize = CUBE_FACE_SIZE * MAX_SHADOW_COUNT;
        faceDesc.mClearValue = optimizedDepthClear;
        faceDesc.mDepth = 1;
        faceDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE | DESCRIPTOR_TYPE_TEXTURE_CUBE | DESCRIPTOR_TYPE_RENDER_TARGET_DEPTH_SLICES;
        faceDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        faceDesc.mWidth = CUBE_SHADOWS_FACE_SIZE;
        faceDesc.mHeight = CUBE_SHADOWS_FACE_SIZE;
        faceDesc.mFormat = TinyImageFormat_D16_UNORM;
        faceDesc.mFlags = TEXTURE_CREATION_FLAG_ESRAM;
        faceDesc.pName = "DepthCubemap";
        faceDesc.mSampleCount = SAMPLE_COUNT_1;
        faceDesc.mSampleQuality = 0;
        addRenderTarget(pRenderer, &faceDesc, &pDepthCube);

        ESRAM_CURRENT_OFFSET(pRenderer, depthCubemapOffsetESRAM);
        ESRAM_END_ALLOC(pRenderer);

        currentOffsetESRAM = max(depthCubemapOffsetESRAM, currentOffsetESRAM);

        /************************************************************************/
        // Downsampled Depth render target
        /************************************************************************/
        RenderTargetDesc downsampledDesc = {};
        downsampledDesc.mArraySize = 1;
        downsampledDesc.mClearValue = { { 0.0f, 0.0f, 0.0f, 0.0f } };
        downsampledDesc.mDepth = 1;
        downsampledDesc.mMipLevels = 1;
        downsampledDesc.mDescriptors = DESCRIPTOR_TYPE_RW_TEXTURE | DESCRIPTOR_TYPE_TEXTURE;
        downsampledDesc.mFormat = TinyImageFormat_R16G16_SFLOAT;
        downsampledDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
        downsampledDesc.mHeight = height / DOWNSAMPLED_DEPTH_DIVISOR;
        downsampledDesc.mWidth = width / DOWNSAMPLED_DEPTH_DIVISOR;
        downsampledDesc.mSampleCount = SAMPLE_COUNT_1;
        downsampledDesc.mSampleQuality = 0;
        downsampledDesc.mFlags = TEXTURE_CREATION_FLAG_OWN_MEMORY_BIT;
        downsampledDesc.pName = "DownsampledDepth";
        addRenderTarget(pRenderer, &downsampledDesc, &pRenderTargetDownsampleDepth);
    }

    void removeRenderTargets()
    {
        removeRenderTarget(pRenderer, pDepthBuffer);
        removeRenderTarget(pRenderer, pRenderTargetVBPass);
        removeRenderTarget(pRenderer, pRenderTargetShadow);
        removeRenderTarget(pRenderer, pScreenRenderTarget);
        removeRenderTarget(pRenderer, pDepthCube);
        removeRenderTarget(pRenderer, pRenderTargetDownsampleDepth);
#if defined(REMOTE_SERVER)
        removeRenderTarget(pRenderer, pResolvedOITTarget);
#endif
    }
    /************************************************************************/
    // Load all the shaders needed for the demo
    /************************************************************************/

    void addShaders()
    {
        ShaderLoadDesc shadowPass = {};
        ShaderLoadDesc shadowPassAlpha = {};

        ShaderLoadDesc vbPass = {};
        ShaderLoadDesc vbPassAlpha = {};

        ShaderLoadDesc clearBuffer = {};
        ShaderLoadDesc triangleCulling = {};
        ShaderLoadDesc clearLights = {};
        ShaderLoadDesc clusterLights = {};
        ShaderLoadDesc clearTexture = {};

        ShaderLoadDesc vbShade = {};
        ShaderLoadDesc filterShadows = {};
        ShaderLoadDesc depthBounds = {};
        ShaderLoadDesc depthClusters = {};
        ShaderLoadDesc downsampleDepth = {};
        ShaderLoadDesc present = {};
        ShaderLoadDesc blit = {};

        shadowPass.mVert.pFileName = "shadow_pass.vert";
        shadowPass.mFrag.pFileName = "shadow_pass.frag";
        shadowPassAlpha.mVert.pFileName = "shadow_pass_alpha.vert";
        shadowPassAlpha.mFrag.pFileName = "shadow_pass_alpha.frag";

        vbPass.mVert.pFileName = "visibilityBuffer_pass.vert";
        vbPass.mFrag.pFileName = "visibilityBuffer_pass.frag";
        vbPassAlpha.mVert.pFileName = "visibilityBuffer_pass_alpha.vert";
        vbPassAlpha.mFrag.pFileName = "visibilityBuffer_pass_alpha.frag";

        // Some vulkan driver doesn't generate glPrimitiveID without a geometry pass (steam deck as 03/30/2023)
        bool addGeometryPassThrough = gGpuSettings.mAddGeometryPassThrough;
        if (addGeometryPassThrough)
        {
            vbPass.mGeom.pFileName = "visibilityBuffer_pass.geom";
            vbPassAlpha.mGeom.pFileName = "visibilityBuffer_pass_alpha.geom";
        }

        vbShade.mVert.pFileName = "visibilityBuffer_shade.vert";
        vbShade.mFrag.pFileName =
            gUseLocalGroupRelaxed ? "visibilityBuffer_shade_SAMPLE_1_relaxed.frag" : "visibilityBuffer_shade_SAMPLE_1.frag";

        // Triangle culling compute shader
        triangleCulling.mComp.pFileName = "triangle_filtering.comp";
        // Clear buffers compute shader
        clearBuffer.mComp.pFileName = "clear_buffers.comp";
        // Clear light clusters compute shader
        clearLights.mComp.pFileName = gUseLocalGroupRelaxed ? "clear_light_clusters_relaxed.comp" : "clear_light_clusters.comp";
        // Cluster lights compute shader
        clusterLights.mComp.pFileName = gUseLocalGroupRelaxed ? "cluster_lights_relaxed.comp" : "cluster_lights.comp";
        // Shadow filtering compute shader
        filterShadows.mComp.pFileName = "shadow_filtering.comp";
        // Texture clearing shader
        clearTexture.mComp.pFileName = "clear_texture.comp";
        // Depth bounds shader
        depthBounds.mComp.pFileName = gUseLocalGroupRelaxed ? "compute_depth_bounds_relaxed.comp" : "compute_depth_bounds.comp";
        // Depth clusters shader
        depthClusters.mComp.pFileName = gUseLocalGroupRelaxed ? "compute_depth_clusters_relaxed.comp" : "compute_depth_clusters.comp";
        // Downsample depth shader
        downsampleDepth.mVert.pFileName = "fsq.vert";
        downsampleDepth.mFrag.pFileName = "downsample_depth.frag";

        // Present shader
        present.mVert.pFileName = "fsq.vert";
        present.mFrag.pFileName = "OitCompose.frag";

        blit.mVert.pFileName = "fsq.vert";
        blit.mFrag.pFileName = "Blit.frag";

        addShader(pRenderer, &shadowPass, &pShaderShadowPass[GEOMSET_OPAQUE]);
        addShader(pRenderer, &shadowPassAlpha, &pShaderShadowPass[GEOMSET_ALPHA_CUTOUT]);
        addShader(pRenderer, &vbPass, &pShaderVisibilityBufferPass[GEOMSET_OPAQUE]);
        addShader(pRenderer, &vbPassAlpha, &pShaderVisibilityBufferPass[GEOMSET_ALPHA_CUTOUT]);
        addShader(pRenderer, &vbShade, &pShaderVisibilityBufferShade);
        addShader(pRenderer, &clearBuffer, &pShaderClearBuffers);
        addShader(pRenderer, &triangleCulling, &pShaderTriangleFiltering);
        addShader(pRenderer, &clearLights, &pShaderClearLightClusters);
        addShader(pRenderer, &clusterLights, &pShaderClusterLights);
        addShader(pRenderer, &present, &pShaderPresent);
        addShader(pRenderer, &filterShadows, &pShaderFilterShadows);
        addShader(pRenderer, &clearTexture, &pShaderCleanTexture);
        addShader(pRenderer, &depthBounds, &pShaderComputeDepthBounds);
        addShader(pRenderer, &depthClusters, &pShaderComputeDepthCluster);
        addShader(pRenderer, &downsampleDepth, &pShaderDownsampleDepth);
        addShader(pRenderer, &blit, &pShaderBlit);

        // particles shaders
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mVert = { "particle.vert" };
            shaderDesc.mFrag = { "particle.frag" };
            addShader(pRenderer, &shaderDesc, &pParticleRenderShader);

            shaderDesc = {};
#if defined(AUTOMATED_TESTING)
            const char* particle_simulate[] = { "particle_simulate_hq.comp", "particle_simulate_low_preset_hq.comp" };
            shaderDesc.mComp = { particle_simulate[(pRenderer->pGpu->mGpuVendorPreset.mPresetLevel <= GPU_PRESET_LOW)] };
#else
            const char* particle_simulate[] = { "particle_simulate.comp", "particle_simulate_low_preset.comp" };
            shaderDesc.mComp = { particle_simulate[(pRenderer->pGpu->mGpuVendorPreset.mPresetLevel <= GPU_PRESET_LOW)] };
#endif

            addShader(pRenderer, &shaderDesc, &pParticleSimulateShader);
        }
    }

    void removeShaders()
    {
        removeShader(pRenderer, pParticleRenderShader);
        removeShader(pRenderer, pParticleSimulateShader);
        removeShader(pRenderer, pShaderShadowPass[GEOMSET_OPAQUE]);
        removeShader(pRenderer, pShaderShadowPass[GEOMSET_ALPHA_CUTOUT]);
        removeShader(pRenderer, pShaderVisibilityBufferPass[GEOMSET_OPAQUE]);
        removeShader(pRenderer, pShaderVisibilityBufferPass[GEOMSET_ALPHA_CUTOUT]);
        removeShader(pRenderer, pShaderVisibilityBufferShade);
        removeShader(pRenderer, pShaderTriangleFiltering);
        removeShader(pRenderer, pShaderClearBuffers);
        removeShader(pRenderer, pShaderClusterLights);
        removeShader(pRenderer, pShaderClearLightClusters);
        removeShader(pRenderer, pShaderFilterShadows);
        removeShader(pRenderer, pShaderPresent);
        removeShader(pRenderer, pShaderCleanTexture);
        removeShader(pRenderer, pShaderComputeDepthBounds);
        removeShader(pRenderer, pShaderComputeDepthCluster);
        removeShader(pRenderer, pShaderDownsampleDepth);
        removeShader(pRenderer, pShaderBlit);
    }

    void addPipelines()
    {
        /************************************************************************/
        // Setup compute pipelines for triangle filtering
        /************************************************************************/
        PipelineDesc pipelineDesc = {};
        PIPELINE_LAYOUT_DESC(pipelineDesc, SRT_LAYOUT_DESC(TriangleFilteringSrtData, Persistent),
                             SRT_LAYOUT_DESC(TriangleFilteringSrtData, PerFrame), SRT_LAYOUT_DESC(TriangleFilteringSrtData, PerBatch),
                             NULL);
        pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
        ComputePipelineDesc& compPipelineSettings = pipelineDesc.mComputeDesc;
        compPipelineSettings.pShaderProgram = pShaderClearBuffers;
        pipelineDesc.pName = "Clear Filtering Buffers";
        addPipeline(pRenderer, &pipelineDesc, &pPipelineClearBuffers);

        // Create the compute pipeline for GPU triangle filtering
        pipelineDesc.pName = "Triangle Filtering";
        compPipelineSettings.pShaderProgram = pShaderTriangleFiltering;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineTriangleFiltering);

        // Setup the clearing light clusters pipeline
        PIPELINE_LAYOUT_DESC(pipelineDesc, SRT_LAYOUT_DESC(ClusterLightsSrtData, Persistent),
                             SRT_LAYOUT_DESC(ClusterLightsSrtData, PerFrame), SRT_LAYOUT_DESC(ClusterLightsSrtData, PerBatch), NULL);
        pipelineDesc.pName = "Clear Light Clusters";
        compPipelineSettings.pShaderProgram = pShaderClearLightClusters;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineClearLightClusters);

        // Setup the compute light clusters pipeline
        pipelineDesc.pName = "Cluster Lights";
        compPipelineSettings.pShaderProgram = pShaderClusterLights;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineClusterLights);

        // Setup the shadowmap filtering pipeline
        PIPELINE_LAYOUT_DESC(pipelineDesc, SRT_LAYOUT_DESC(SrtShadowFilteringCompData, Persistent),
                             SRT_LAYOUT_DESC(SrtShadowFilteringCompData, PerFrame), NULL,
                             SRT_LAYOUT_DESC(SrtShadowFilteringCompData, PerDraw));
        pipelineDesc.pName = "Shadowmap filtering";
        compPipelineSettings.pShaderProgram = pShaderFilterShadows;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineFilterShadows);

        // Setup the texture clearing pipeline
        PIPELINE_LAYOUT_DESC(pipelineDesc, SRT_LAYOUT_DESC(SrtVisibilityBufferShadeData, Persistent),
                             SRT_LAYOUT_DESC(SrtVisibilityBufferShadeData, PerFrame),
                             SRT_LAYOUT_DESC(SrtVisibilityBufferShadeData, PerBatch), NULL);
        pipelineDesc.pName = "Clear texture";
        compPipelineSettings.pShaderProgram = pShaderCleanTexture;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineCleanTexture);

        // Setup the depth bounds pipeline
        PIPELINE_LAYOUT_DESC(pipelineDesc, SRT_LAYOUT_DESC(ClusterLightsSrtData, Persistent),
                             SRT_LAYOUT_DESC(ClusterLightsSrtData, PerFrame), SRT_LAYOUT_DESC(ClusterLightsSrtData, PerBatch), NULL);
        pipelineDesc.pName = "Compute depth bounds";
        compPipelineSettings.pShaderProgram = pShaderComputeDepthBounds;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineComputeDepthBounds);

        // Setup the depth clusters pipeline
        pipelineDesc.pName = "Compute depth clusters";
        compPipelineSettings.pShaderProgram = pShaderComputeDepthCluster;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineComputeDepthCluster);

        /************************************************************************/
        /************************************************************************/
        DepthStateDesc depthStateDesc = {};
        depthStateDesc.mDepthTest = true;
        depthStateDesc.mDepthWrite = true;
        depthStateDesc.mDepthFunc = CMP_GEQUAL;
        DepthStateDesc depthStateDisableDesc = {};

        RasterizerStateDesc rasterizerStateCullNoneDesc = { CULL_MODE_NONE };
        RasterizerStateDesc rasterizerStateCullFrontDesc = { CULL_MODE_FRONT };

        /************************************************************************/
        // Setup the Shadow Pass Pipeline
        /************************************************************************/
        // Setup pipeline settings
        PIPELINE_LAYOUT_DESC(pipelineDesc, SRT_LAYOUT_DESC(SrtShadowPassData, Persistent), SRT_LAYOUT_DESC(SrtShadowPassData, PerFrame),
                             NULL, SRT_LAYOUT_DESC(SrtShadowPassData, PerDraw));
        pipelineDesc.mType = PIPELINE_TYPE_GRAPHICS;
        GraphicsPipelineDesc& shadowPipelineSettings = pipelineDesc.mGraphicsDesc;
        shadowPipelineSettings = { 0 };
        shadowPipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
        shadowPipelineSettings.pDepthState = &depthStateDesc;
        shadowPipelineSettings.mDepthStencilFormat = pRenderTargetShadow->mFormat;
        shadowPipelineSettings.mSampleCount = pRenderTargetShadow->mSampleCount;
        shadowPipelineSettings.mSampleQuality = pRenderTargetShadow->mSampleQuality;

        shadowPipelineSettings.pRasterizerState = &rasterizerStateCullFrontDesc;
        shadowPipelineSettings.pVertexLayout = NULL;
        shadowPipelineSettings.pShaderProgram = pShaderShadowPass[0];
        pipelineDesc.pName = "Shadow Opaque";
        addPipeline(pRenderer, &pipelineDesc, &pPipelineShadowPass[0]);

        shadowPipelineSettings.pRasterizerState = &rasterizerStateCullNoneDesc;
        shadowPipelineSettings.pShaderProgram = pShaderShadowPass[1];
        pipelineDesc.pName = "Shadow AlphaTested";
        addPipeline(pRenderer, &pipelineDesc, &pPipelineShadowPass[1]);

        /************************************************************************/
        // Setup the Visibility Buffer Pass Pipeline
        /************************************************************************/
        // Setup pipeline settings
        GraphicsPipelineDesc& vbPassPipelineSettings = pipelineDesc.mGraphicsDesc;
        vbPassPipelineSettings = { 0 };
        vbPassPipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
        vbPassPipelineSettings.mRenderTargetCount = 1;
        vbPassPipelineSettings.pDepthState = &depthStateDesc;
        vbPassPipelineSettings.pColorFormats = &pRenderTargetVBPass->mFormat;
        vbPassPipelineSettings.mSampleCount = pRenderTargetVBPass->mSampleCount;
        vbPassPipelineSettings.mSampleQuality = pRenderTargetVBPass->mSampleQuality;
        vbPassPipelineSettings.mDepthStencilFormat = pDepthBuffer->mFormat;

        for (uint32_t i = 0; i < NUM_GEOMETRY_SETS; ++i)
        {
            vbPassPipelineSettings.pRasterizerState =
                i == GEOMSET_ALPHA_CUTOUT ? &rasterizerStateCullNoneDesc : &rasterizerStateCullFrontDesc;
            vbPassPipelineSettings.pShaderProgram = pShaderVisibilityBufferPass[i];

#if defined(GFX_EXTENDED_PSO_OPTIONS)
            ExtendedGraphicsPipelineDesc edescs[2] = {};
            edescs[0].type = EXTENDED_GRAPHICS_PIPELINE_TYPE_SHADER_LIMITS;
            initExtendedGraphicsShaderLimits(&edescs[0].shaderLimitsDesc);
            edescs[0].shaderLimitsDesc.maxWavesWithLateAllocParameterCache = 16;

            edescs[1].type = EXTENDED_GRAPHICS_PIPELINE_TYPE_PIXEL_SHADER_OPTIONS;
            edescs[1].pixelShaderOptions.outOfOrderRasterization = PIXEL_SHADER_OPTION_OUT_OF_ORDER_RASTERIZATION_ENABLE_WATER_MARK_7;
            edescs[1].pixelShaderOptions.depthBeforeShader =
                !i ? PIXEL_SHADER_OPTION_DEPTH_BEFORE_SHADER_ENABLE : PIXEL_SHADER_OPTION_DEPTH_BEFORE_SHADER_DEFAULT;

            pipelineDesc.pPipelineExtensions = edescs;
            pipelineDesc.mExtensionCount = sizeof(edescs) / sizeof(edescs[0]);
#endif
            pipelineDesc.pName = GEOMSET_OPAQUE == i ? "VB Opaque" : "VB AlphaTested";
            addPipeline(pRenderer, &pipelineDesc, &pPipelineVisibilityBufferPass[i]);

            pipelineDesc.mExtensionCount = 0;
        }
        /************************************************************************/
        // Setup the resources needed for the Visibility Buffer Shade Pipeline
        /************************************************************************/
        PIPELINE_LAYOUT_DESC(pipelineDesc, SRT_LAYOUT_DESC(SrtVisibilityBufferShadeData, Persistent),
                             SRT_LAYOUT_DESC(SrtVisibilityBufferShadeData, PerFrame),
                             SRT_LAYOUT_DESC(SrtVisibilityBufferShadeData, PerBatch), NULL);
        GraphicsPipelineDesc& vbShadePipelineSettings = pipelineDesc.mGraphicsDesc;
        vbShadePipelineSettings = { 0 };
        vbShadePipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
        vbShadePipelineSettings.mRenderTargetCount = 1;
        vbShadePipelineSettings.pDepthState = &depthStateDisableDesc;
        vbShadePipelineSettings.pRasterizerState = &rasterizerStateCullNoneDesc;

        vbShadePipelineSettings.pShaderProgram = pShaderVisibilityBufferShade;
        vbShadePipelineSettings.mSampleCount = SAMPLE_COUNT_1;
        vbShadePipelineSettings.pColorFormats = &pScreenRenderTarget->mFormat;
        vbShadePipelineSettings.mSampleQuality = pScreenRenderTarget->mSampleQuality;

#if defined(GFX_EXTENDED_PSO_OPTIONS)
        ExtendedGraphicsPipelineDesc edescs[2] = {};
        edescs[0].type = EXTENDED_GRAPHICS_PIPELINE_TYPE_SHADER_LIMITS;
        initExtendedGraphicsShaderLimits(&edescs[0].shaderLimitsDesc);
        // edescs[0].ShaderLimitsDesc.MaxWavesWithLateAllocParameterCache = 22;

        edescs[1].type = EXTENDED_GRAPHICS_PIPELINE_TYPE_PIXEL_SHADER_OPTIONS;
        edescs[1].pixelShaderOptions.outOfOrderRasterization = PIXEL_SHADER_OPTION_OUT_OF_ORDER_RASTERIZATION_ENABLE_WATER_MARK_7;
        edescs[1].pixelShaderOptions.depthBeforeShader = PIXEL_SHADER_OPTION_DEPTH_BEFORE_SHADER_ENABLE;

        pipelineDesc.pPipelineExtensions = edescs;
        pipelineDesc.mExtensionCount = sizeof(edescs) / sizeof(edescs[0]);
#endif
        pipelineDesc.pName = "VB Shade";
        addPipeline(pRenderer, &pipelineDesc, &pPipelineVisibilityBufferShadeSrgb);
        pipelineDesc.mExtensionCount = 0;

        pipelineDesc.mType = PIPELINE_TYPE_GRAPHICS;
        pipelineDesc.mGraphicsDesc.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
        pipelineDesc.mGraphicsDesc.mRenderTargetCount = 1;
        pipelineDesc.mGraphicsDesc.pDepthState = &depthStateDisableDesc;
#if defined(REMOTE_SERVER)
        pipelineDesc.mGraphicsDesc.pColorFormats = &pResolvedOITTarget->mFormat;
#else
        pipelineDesc.mGraphicsDesc.pColorFormats = &pSwapChain->ppRenderTargets[0]->mFormat;
#endif
        pipelineDesc.mGraphicsDesc.mSampleCount = pSwapChain->ppRenderTargets[0]->mSampleCount;
        pipelineDesc.mGraphicsDesc.mSampleQuality = pSwapChain->ppRenderTargets[0]->mSampleQuality;
        pipelineDesc.mGraphicsDesc.pShaderProgram = pShaderPresent;
        pipelineDesc.mGraphicsDesc.pVertexLayout = NULL;
        pipelineDesc.mGraphicsDesc.pRasterizerState = &rasterizerStateCullNoneDesc;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineResolveOIT);

#if defined(REMOTE_SERVER)
        pipelineDesc.mGraphicsDesc.pColorFormats = &pSwapChain->ppRenderTargets[0]->mFormat;
#endif
        pipelineDesc.mGraphicsDesc.pShaderProgram = pShaderBlit;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineBlit);

        TinyImageFormat downsampleDepthFormat = TinyImageFormat_R16G16_SFLOAT;
        pipelineDesc.mType = PIPELINE_TYPE_GRAPHICS;
        pipelineDesc.mGraphicsDesc.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
        pipelineDesc.mGraphicsDesc.mRenderTargetCount = 1;
        pipelineDesc.mGraphicsDesc.pDepthState = &depthStateDisableDesc;
        pipelineDesc.mGraphicsDesc.pColorFormats = &downsampleDepthFormat;
        pipelineDesc.mGraphicsDesc.mSampleCount = SAMPLE_COUNT_1;
        pipelineDesc.mGraphicsDesc.mSampleQuality = 0;
        pipelineDesc.mGraphicsDesc.pShaderProgram = pShaderDownsampleDepth;
        pipelineDesc.mGraphicsDesc.pVertexLayout = NULL;
        pipelineDesc.mGraphicsDesc.pRasterizerState = &rasterizerStateCullNoneDesc;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineDownsampleDepth);

        // particle pipelines
        PIPELINE_LAYOUT_DESC(pipelineDesc, SRT_LAYOUT_DESC(ParticleSrtData, Persistent), SRT_LAYOUT_DESC(ParticleSrtData, PerFrame),
                             SRT_LAYOUT_DESC(ParticleSrtData, PerBatch), NULL);
        rasterizerStateCullNoneDesc = { CULL_MODE_NONE };
        BlendStateDesc nullBlending = {};
        depthStateDesc = {};
        depthStateDesc.mDepthTest = true;
        depthStateDesc.mDepthWrite = false;
        depthStateDesc.mDepthFunc = CMP_GEQUAL;

        pipelineDesc.mType = PIPELINE_TYPE_GRAPHICS;
        pipelineDesc.mGraphicsDesc.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
        pipelineDesc.mGraphicsDesc.mRenderTargetCount = 0;
        pipelineDesc.mGraphicsDesc.pDepthState = &depthStateDesc;
        pipelineDesc.mGraphicsDesc.pBlendState = &nullBlending;
        pipelineDesc.mGraphicsDesc.pRasterizerState = &rasterizerStateCullNoneDesc;
        pipelineDesc.mGraphicsDesc.pShaderProgram = pParticleRenderShader;
        pipelineDesc.mGraphicsDesc.mSampleCount = SAMPLE_COUNT_1;
        pipelineDesc.mGraphicsDesc.mDepthStencilFormat = (TinyImageFormat)pDepthBuffer->mFormat;
        pipelineDesc.mGraphicsDesc.mSampleQuality = pScreenRenderTarget->mSampleQuality;
        addPipeline(pRenderer, &pipelineDesc, &pParticleRenderPipeline);

        pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
        pipelineDesc.mComputeDesc.pShaderProgram = pParticleSimulateShader;
        addPipeline(pRenderer, &pipelineDesc, &pParticleSimulatePipeline);
    }

    void removePipelines()
    {
        removePipeline(pRenderer, pParticleRenderPipeline);
        removePipeline(pRenderer, pParticleSimulatePipeline);
        removePipeline(pRenderer, pPipelineVisibilityBufferShadeSrgb);

        for (uint32_t i = 0; i < NUM_GEOMETRY_SETS; ++i)
            removePipeline(pRenderer, pPipelineVisibilityBufferPass[i]);

        for (uint32_t i = 0; i < NUM_GEOMETRY_SETS; ++i)
            removePipeline(pRenderer, pPipelineShadowPass[i]);

        // Destroy triangle filtering pipelines
        removePipeline(pRenderer, pPipelineClusterLights);
        removePipeline(pRenderer, pPipelineClearLightClusters);
        removePipeline(pRenderer, pPipelineTriangleFiltering);
        removePipeline(pRenderer, pPipelineClearBuffers);
        removePipeline(pRenderer, pPipelineResolveOIT);
        removePipeline(pRenderer, pPipelineFilterShadows);
        removePipeline(pRenderer, pPipelineCleanTexture);
        removePipeline(pRenderer, pPipelineComputeDepthCluster);
        removePipeline(pRenderer, pPipelineComputeDepthBounds);
        removePipeline(pRenderer, pPipelineDownsampleDepth);
        removePipeline(pRenderer, pPipelineBlit);
    }

    void addTriangleFilteringBuffers(Scene* pScene)
    {
        /************************************************************************/
        // Mesh constants
        /************************************************************************/
        uint32_t visibilityBufferFilteredIndexCount[NUM_GEOMETRY_SETS] = {};

        MeshConstants* meshConstants = (MeshConstants*)tf_malloc(gMeshCount * sizeof(MeshConstants));
        // Calculate mesh constants and filter containers
        for (uint32_t i = 0; i < gMeshCount; ++i)
        {
            MaterialFlags materialFlag = pScene->materialFlags[i];
            uint32_t      geomSet = materialFlag & MATERIAL_FLAG_ALPHA_TESTED ? GEOMSET_ALPHA_CUTOUT : GEOMSET_OPAQUE;
            visibilityBufferFilteredIndexCount[geomSet] += (pScene->geom->pDrawArgs + i)->mIndexCount;
            pVBMeshInstances[i].mGeometrySet = geomSet;
            pVBMeshInstances[i].mMeshIndex = i;
            pVBMeshInstances[i].mTriangleCount = (pScene->geom->pDrawArgs + i)->mIndexCount / 3;
            pVBMeshInstances[i].mInstanceIndex = INSTANCE_INDEX_NONE;

            meshConstants[i].indexOffset = pGeom->pDrawArgs[i].mStartIndex;
            meshConstants[i].vertexOffset = pGeom->pDrawArgs[i].mVertexOffset;
            meshConstants[i].materialID = i;
            meshConstants[i].twoSided = (pScene->materialFlags[i] & MATERIAL_FLAG_TWO_SIDED) ? 1 : 0;
        }

        removeResource(pScene->geomData);

        // Init visibility buffer
        VisibilityBufferDesc vbDesc = {};
        vbDesc.mNumFrames = gDataBufferCount;
        vbDesc.mNumBuffers = gDataBufferCount;
        vbDesc.mNumGeometrySets = NUM_GEOMETRY_SETS;
        vbDesc.mNumViews = NUM_CULLING_VIEWPORTS;
        vbDesc.mComputeThreads = VB_COMPUTE_THREADS;
        vbDesc.pMaxIndexCountPerGeomSet = visibilityBufferFilteredIndexCount;
        initVisibilityBuffer(pRenderer, &vbDesc, &pVisibilityBuffer);

        BufferLoadDesc meshConstantDesc = {};
        meshConstantDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER;
        meshConstantDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
        meshConstantDesc.mDesc.mElementCount = gMeshCount;
        meshConstantDesc.mDesc.mStructStride = sizeof(MeshConstants);
        meshConstantDesc.mDesc.mSize = meshConstantDesc.mDesc.mElementCount * meshConstantDesc.mDesc.mStructStride;
        meshConstantDesc.pData = meshConstants;
        meshConstantDesc.ppBuffer = &pMeshConstantsBuffer;
        meshConstantDesc.mDesc.pName = "Mesh Constant Desc";
        addResource(&meshConstantDesc, NULL);

        UpdateVBMeshFilterGroupsDesc updateVBMeshFilterGroupsDesc = {};
        updateVBMeshFilterGroupsDesc.mNumMeshInstance = gMeshCount;
        updateVBMeshFilterGroupsDesc.pVBMeshInstances = pVBMeshInstances;
        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            updateVBMeshFilterGroupsDesc.mFrameIndex = i;
            gVBPreFilterStats[i] = updateVBMeshFilterGroups(pVisibilityBuffer, &updateVBMeshFilterGroupsDesc);
        }

        UpdateVBMeshFilterGroupsDesc updateVBMeshFilterZeroGroupsDesc = {};
        updateVBMeshFilterZeroGroupsDesc.mNumMeshInstance = 0;
        updateVBMeshFilterZeroGroupsDesc.pVBMeshInstances = NULL;
        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            gVBZeroStats[i] = updateVBMeshFilterGroups(pVisibilityBuffer, &updateVBMeshFilterZeroGroupsDesc);
        }

        for (uint32_t frameIdx = 0; frameIdx < gDataBufferCount; ++frameIdx)
        {
            gPerFrame[frameIdx].gDrawCount[GEOMSET_OPAQUE] = gVBPreFilterStats[frameIdx].mGeomsetMaxDrawCounts[GEOMSET_OPAQUE];
            gPerFrame[frameIdx].gDrawCount[GEOMSET_ALPHA_CUTOUT] = gVBPreFilterStats[frameIdx].mGeomsetMaxDrawCounts[GEOMSET_ALPHA_CUTOUT];
        }

        /************************************************************************/
        // Per Frame Constant Buffers
        /************************************************************************/
        uint64_t       size = sizeof(PerFrameConstantsData);
        BufferLoadDesc ubDesc = {};
        ubDesc.mDesc.mSize = size;
        ubDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        ubDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
        ubDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
        ubDesc.pData = NULL;
        ubDesc.mDesc.pName = "Uniform Buffer Desc";

        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            ubDesc.ppBuffer = &pPerFrameUniformBuffers[i];
            addResource(&ubDesc, NULL);
        }

        ubDesc.mDesc.mSize = sizeof(PerFrameVBConstantsData);
        ubDesc.mDesc.pName = "PerFrameVBConstants Uniform Buffer Desc";
        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            ubDesc.ppBuffer = &pPerFrameVBUniformBuffers[VB_UB_COMPUTE][i];
            addResource(&ubDesc, NULL);
            ubDesc.ppBuffer = &pPerFrameVBUniformBuffers[VB_UB_GRAPHICS][i];
            addResource(&ubDesc, NULL);
        }

        waitForAllResourceLoads();
        tf_free(meshConstants);
    }

    void removeTriangleFilteringBuffers()
    {
        /************************************************************************/
        // Mesh constants
        /************************************************************************/
        removeResource(pMeshConstantsBuffer);

        /************************************************************************/
        // Per Frame Constant Buffers
        /************************************************************************/
        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            removeResource(pPerFrameUniformBuffers[i]);
        }

        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            removeResource(pPerFrameVBUniformBuffers[VB_UB_COMPUTE][i]);
            removeResource(pPerFrameVBUniformBuffers[VB_UB_GRAPHICS][i]);
        }
    }

    /************************************************************************/
    // Scene update
    /************************************************************************/
    // Updates uniform data for the given frame index.
    void updateUniformData(uint currentFrameIdx, float deltaTime)
    {
        const uint32_t width = gAppResolution.x;
        const uint32_t height = gAppResolution.y;
        const uint32_t frameIdx = currentFrameIdx;
        PerFrameData*  currentFrame = &gPerFrame[frameIdx];

        CameraMatrix cameraProj = pCamera->getProjectionMatrix();

        /***********************************/
        // Update visibility buffer uniforms
        /***********************************/
        mat4 vbCameraModel = mat4::identity();
        mat4 vbCameraView = pCamera->getViewMatrix().mCamera;

        float4      lightColor = float4(1.0f, 1.0f, 0.9f, 1.0f);
        float       timeOfTheDay = (gSunControl.x + PI) / (2 * PI);
        float       dayNightTransitionMultiplier = 1.f;
        const float dayNightBlendTime = 0.05f;
        float       dayNightSunControl = gSunControl.x;
        // Move light for day / night cycle
        if (gEnableDayNightCycle)
        {
            gSunControl.y = -0.58f;
            gSunControl.x += deltaTime * gDayNightCycleSpeed;
            if (gSunControl.x >= (PI - EPSILON))
            {
                gSunControl.x = -(PI);
            }
        }

        // Nighttime
        if (timeOfTheDay > 0.5)
        {
            dayNightSunControl -= PI;
            // Moon light
            lightColor = float4(0.41f, 0.785f, 1.0f, 0.5f);
        }
        // Animate the blending between day and night with easing curves
        if (timeOfTheDay > 0.5f - dayNightBlendTime && timeOfTheDay < 0.5f + dayNightBlendTime)
        {
            if (timeOfTheDay < 0.5)
                dayNightTransitionMultiplier = (float)pow((abs(timeOfTheDay - 0.5f) / dayNightBlendTime), 0.6f);
            else
                dayNightTransitionMultiplier = (float)pow((abs(timeOfTheDay - 0.5f) / dayNightBlendTime), 4.f);
        }
        if (timeOfTheDay > 1.f - dayNightBlendTime)
            dayNightTransitionMultiplier = (float)pow((1.f - ((timeOfTheDay - (1.f - dayNightBlendTime)) / dayNightBlendTime)), 0.6f);
        if (timeOfTheDay < dayNightBlendTime)
            dayNightTransitionMultiplier = (float)pow(timeOfTheDay / dayNightBlendTime, 4.f);
        lightColor *= dayNightTransitionMultiplier;

        // directional light rotation & translation
        mat4 rotation = mat4::rotationXY(dayNightSunControl, gSunControl.y);
        vec3 lightDir = normalize((inverse(rotation) * vec4(0, 0, 1, 0)).getXYZ());
        mat4 translation = mat4::translation(vec3(0.0f, -9.0f, 0.0f));
        mat4 lightProj = mat4::orthographicLH_ReverseZ(-17.0f, 17.f, -17.0f, 17.0f, -20.f, 20.0f);
        mat4 lightView = rotation * translation;

        float2        twoOverRes = { 2.0f / float(width), 2.0f / float(height) };
        /************************************************************************/
        // Lighting data
        /************************************************************************/
        RenderTarget* finalTarget = pSwapChain->ppRenderTargets[frameIdx];
        currentFrame->gPerFrameUniformData.camPos = (vec4(pCamera->getViewPosition()));
        currentFrame->gPerFrameUniformData.viewMat = transpose(vbCameraView);
        currentFrame->gPerFrameUniformData.invProj = inverse(cameraProj.mCamera);
        currentFrame->gPerFrameUniformData.lightDir = (vec4(lightDir));
        currentFrame->gPerFrameUniformData.timeOfDay = timeOfTheDay;

#if defined(ENABLE_REMOTE_STREAMING)
        if (!streamServerIsConnected())
        {
            gEnableDayNightCycle = false;
#endif
            currentFrame->gPerFrameUniformData.ambientLightIntensity = 0.5f * dayNightTransitionMultiplier;
            currentFrame->gPerFrameUniformData.ambientColors[0] = float4(0.41f, 0.41f, 0.32f, 1.0f);
            currentFrame->gPerFrameUniformData.ambientColors[1] = float4(0.47f, 0.64f, 1.0f, 1.0f);
            currentFrame->gPerFrameUniformData.ambientColors[2] = float4(0.7f, 0.81f, 0.95f, 1.0f);
            currentFrame->gPerFrameUniformData.ambientColors[3] = float4(1.0f, 0.95f, 0.92f, 1.0f);
            currentFrame->gPerFrameUniformData.ambientColors[4] = float4(0.8f, 0.78f, 0.66f, 1.0f);
            currentFrame->gPerFrameUniformData.ambientColors[5] = float4(0.24f, 0.24f, 0.5f, 1.0f);

            currentFrame->gPerFrameUniformData.dayCycleKeyFrames[0][0] = 0.0f;
            currentFrame->gPerFrameUniformData.dayCycleKeyFrames[0][1] = 0.2f;
            currentFrame->gPerFrameUniformData.dayCycleKeyFrames[0][2] = 0.39f;
            currentFrame->gPerFrameUniformData.dayCycleKeyFrames[0][3] = 0.45f;
            currentFrame->gPerFrameUniformData.dayCycleKeyFrames[1][0] = 0.55f;
            currentFrame->gPerFrameUniformData.dayCycleKeyFrames[1][1] = 0.7f;
#if defined(ENABLE_REMOTE_STREAMING)
        }
#endif
        currentFrame->gPerFrameUniformData.twoOverRes = twoOverRes;
        currentFrame->gPerFrameUniformData.esmControl = gESMControl;
        currentFrame->gPerFrameUniformData.downSampleSize.x = pRenderTargetDownsampleDepth->mWidth;
        currentFrame->gPerFrameUniformData.downSampleSize.y = pRenderTargetDownsampleDepth->mHeight;
        currentFrame->gPerFrameUniformData.finalPresentSize.x = finalTarget->mWidth;
        currentFrame->gPerFrameUniformData.finalPresentSize.y = finalTarget->mHeight;
        currentFrame->gPerFrameUniformData.groundMetallic = lerp(0.0f, 0.6f, gGroundWetnessT);
        currentFrame->gPerFrameUniformData.groundRoughness = lerp(1.0f, 0.2f, gGroundWetnessT);

        gGroundWetnessT += deltaTime * gGroundWetnessSpeed;
        if (gGroundWetnessT >= 1.0)
            gGroundWetnessT = 1.0;

        /************************************************************************/
        // Matrix data
        /************************************************************************/

        // Camera view
        currentFrame->gPerFrameVBUniformData.transform[VIEW_CAMERA].vp = camMatMulMat4(&cameraProj, &vbCameraView);
        currentFrame->gPerFrameVBUniformData.transform[VIEW_CAMERA].invVP =
            camMatInverse(&currentFrame->gPerFrameVBUniformData.transform[VIEW_CAMERA].vp);
        currentFrame->gPerFrameVBUniformData.transform[VIEW_CAMERA].projection = cameraProj;
        currentFrame->gPerFrameVBUniformData.transform[VIEW_CAMERA].mvp =
            camMatMulMat4(&currentFrame->gPerFrameVBUniformData.transform[VIEW_CAMERA].vp, &vbCameraModel);

        // Shadow map view
        currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].vp.mCamera = lightProj * lightView;
        currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].invVP =
            camMatInverse(&currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].vp);
        currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].projection.mCamera = lightProj;
        currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].mvp = currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].vp;

        // Point light cubemaps view

        CameraMatrix cubeProj = camMatPerspectiveReverseZ(degToRad(90), 1.0f, CAMERA_NEAR, CAMERA_FAR);
        for (uint32_t i = 0; i < 6; i++)
        {
            mat4     cubeView = mat4::identity();
            uint32_t viewportIdx = 2 + i;

            switch (i)
            {
            case 0: // POSITIVE_X
                cubeView = mat4::rotation(degToRad(90.0f), vec3(0.0f, 1.0f, 0.0f));
                break;
            case 1: // NEGATIVE_X
                cubeView = mat4::rotation(degToRad(-90.0f), vec3(0.0f, 1.0f, 0.0f));
                break;
            case 2: // POSITIVE_Y
                cubeView = mat4::rotation(degToRad(90.0f), vec3(-1.0f, 0.0f, 0.0f));
                break;
            case 3: // NEGATIVE_Y
                cubeView = mat4::rotation(degToRad(-90.0f), vec3(-1.0f, 0.0f, 0.0f));
                break;
            case 4: // POSITIVE_Z
                cubeView = mat4::identity();
                break;
            case 5: // NEGATIVE_Z
                cubeView = mat4::rotation(degToRad(180.0f), vec3(0.0f, 1.0f, 0.0f));
                break;
            }

            cubeView = inverse(cubeView);

            currentFrame->gPerFrameVBUniformData.transform[viewportIdx].vp = camMatMulMat4(&cubeProj, &cubeView);
            currentFrame->gPerFrameVBUniformData.transform[viewportIdx].invVP =
                camMatInverse(&currentFrame->gPerFrameVBUniformData.transform[viewportIdx].vp);
            currentFrame->gPerFrameVBUniformData.transform[viewportIdx].projection = cubeProj;
            currentFrame->gPerFrameVBUniformData.transform[viewportIdx].mvp =
                currentFrame->gPerFrameVBUniformData.transform[viewportIdx].vp;
        }

        /************************************************************************/
        // Culling data
        /************************************************************************/
        currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_SHADOW].sampleCount = SAMPLE_COUNT_1;
        currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_SHADOW].windowSize = { (float)SHADOWMAP_SIZE, (float)SHADOWMAP_SIZE };

        currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_CAMERA].sampleCount = SAMPLE_COUNT_1;
        currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_CAMERA].windowSize = { (float)width, (float)height };

        for (uint32_t i = 2; i < NUM_CULLING_VIEWPORTS; i++)
        {
            currentFrame->gPerFrameVBUniformData.cullingViewports[i].sampleCount = SAMPLE_COUNT_1;
            currentFrame->gPerFrameVBUniformData.cullingViewports[i].windowSize = { CUBE_SHADOWS_FACE_SIZE, CUBE_SHADOWS_FACE_SIZE };
        }

        // Cache eye position in object space for cluster culling on the CPU
        currentFrame->gEyeObjectSpace[VIEW_SHADOW] = (inverse(lightView) * vec4(0, 0, 0, 1)).getXYZ();
        currentFrame->gEyeObjectSpace[VIEW_CAMERA] =
            (inverse(vbCameraView * vbCameraModel) * vec4(0, 0, 0, 1)).getXYZ(); // vec4(0,0,0,en1) is the camera position in eye space
        /************************************************************************/
        // Shading data
        /************************************************************************/
        currentFrame->gPerFrameUniformData.lightColor = lightColor;
        currentFrame->gPerFrameUniformData.outputMode = 0;
        currentFrame->gPerFrameUniformData.CameraPlane = { CAMERA_NEAR, CAMERA_FAR };

        /*********************************************************/
        // Update particle system uniforms
        /*********************************************************/
        mat4     cameraView = pCamera->getViewMatrix().mCamera;
        uint32_t prevFrameIdx = currentFrameIdx == 0 ? (gDataBufferCount - 1) : currentFrameIdx - 1;
        pParticleSystemConstantData[currentFrameIdx].PrevViewProjTransform = pParticleSystemConstantData[prevFrameIdx].ViewProjTransform;
        pParticleSystemConstantData[currentFrameIdx].ViewTransform = cameraView;
        pParticleSystemConstantData[currentFrameIdx].ProjTransform = cameraProj.mCamera;
        pParticleSystemConstantData[currentFrameIdx].ViewProjTransform = cameraProj.mCamera * cameraView;
        pParticleSystemConstantData[currentFrameIdx].InvViewProjTransform =
            inverse(pParticleSystemConstantData[currentFrameIdx].ViewProjTransform);
        pParticleSystemConstantData[currentFrameIdx].CameraPosition = float4((pCamera->getViewPosition()), 1.0f);
        pParticleSystemConstantData[currentFrameIdx].ScreenSize = uint2(gAppResolution.x, gAppResolution.y);
        pParticleSystemConstantData[currentFrameIdx].TimeOfDay = timeOfTheDay;

        for (uint32_t i = 0; i < 4; i++)
        {
            float firefliesX = 3.0f + cosf(gFirefliesWhirlAngles[i]) * gFirefliesFlockRadius;
            float firefliesZ = 6.0f + sinf(gFirefliesWhirlAngles[i]) * gFirefliesFlockRadius;

            static int elevationDirection = 1;
            float      firefliesY = lerp(gFirefliesMinHeight, gFirefliesMaxHeight, ((float)sin(gFirefliesElevationTs[i]) + 1.0f) / 2.0f);

            gFirefliesWhirlAngles[i] += deltaTime * gFirefliesWhirlSpeeds[i];
            gFirefliesElevationTs[i] += deltaTime * gFirefliesElevationSpeeds[i] * elevationDirection;
            if ((gFirefliesElevationTs[i] >= 1.0f && elevationDirection == 1) ||
                (gFirefliesElevationTs[i] <= 0.0f && elevationDirection == -1))
                elevationDirection *= -1;
            pParticleSystemConstantData[currentFrameIdx].SeekPositions[i] = float4(firefliesX, firefliesY, firefliesZ, 1.0f);
        }

        pParticleSystemConstantData[currentFrameIdx].ResetParticles = gJustLoaded ? 1 : 0;
        pParticleSystemConstantData[currentFrameIdx].Time = gCurrTime;
        pParticleSystemConstantData[currentFrameIdx].CameraPlanes = float2(CAMERA_NEAR, CAMERA_FAR);
#if defined(AUTOMATED_TESTING)
        pParticleSystemConstantData[currentFrameIdx].Seed = INT_MAX / 2;
        pParticleSystemConstantData[currentFrameIdx].TimeDelta = 1.0f / 60.0f;
#else
        pParticleSystemConstantData[currentFrameIdx].TimeDelta = deltaTime;
        pParticleSystemConstantData[currentFrameIdx].Seed = randomInt(0, INT_MAX);
#endif
        float dayNightMultiplier = 1.f;
        if (timeOfTheDay > 0.5f)
            dayNightMultiplier = -1.f;
        precomputeSkybox(currentFrame, vec4(lightDir * dayNightMultiplier, 0.0f));
        gCurrTime += deltaTime;
    }

    void triangleFilteringPass(Cmd* cmd, uint32_t frameIndex, ProfileToken profileToken)
    {
        /************************************************************************/
        // Triangle filtering pass
        /************************************************************************/
        TriangleFilteringPassDesc triangleFilteringDesc = {};
        triangleFilteringDesc.pPipelineClearBuffers = pPipelineClearBuffers;
        triangleFilteringDesc.pPipelineTriangleFiltering = pPipelineTriangleFiltering;
        triangleFilteringDesc.pDescriptorSetTriangleFilteringPerBatch = pDescriptorSetTriangleFilteringPerBatch;
        triangleFilteringDesc.mFrameIndex = frameIndex;
        triangleFilteringDesc.mBuffersIndex = frameIndex;
        triangleFilteringDesc.mGpuProfileToken = profileToken;
        if (gDrawVB)
        {
            triangleFilteringDesc.mVBPreFilterStats = gVBPreFilterStats[frameIndex];
        }
        else
        {
            triangleFilteringDesc.mVBPreFilterStats = gVBZeroStats[frameIndex];
        }
        cmdVBTriangleFilteringPass(pVisibilityBuffer, cmd, &triangleFilteringDesc);
    }

    void drawShadowGeometry(Cmd* cmd, uint32_t frameIdx, bool alphaTested, uint32_t cubeIndex, uint32_t particleIndex)
    {
        uint32_t resourceIndex = alphaTested ? 1 : 0;
        uint32_t geomSets[] = { GEOMSET_OPAQUE, GEOMSET_ALPHA_CUTOUT };
        uint2    shadowConsts = { cubeIndex, particleIndex };

        uint32_t         bufferIndex = particleIndex * 7 + cubeIndex;
        BufferUpdateDesc shadowConstantsBufferUpdate = { pShadowConstantsBuffers[frameIdx][bufferIndex] };
        beginUpdateResource(&shadowConstantsBufferUpdate);
        memcpy(shadowConstantsBufferUpdate.pMappedData, &shadowConsts, sizeof(shadowConsts));
        endUpdateResource(&shadowConstantsBufferUpdate);

        cmdBindPipeline(cmd, pPipelineShadowPass[resourceIndex]);
        cmdBindDescriptorSet(cmd, frameIdx * SHADOW_CONSTANTS_BUFFERS_COUNT + bufferIndex, pDescriptorSetShadowConstantsPerDraw);
        uint32_t view = cubeIndex == 0 ? VIEW_SHADOW : VIEW_POINT_SHADOW + particleIndex;
        uint64_t indirectBufferByteOffset = GET_INDIRECT_DRAW_ELEM_INDEX(view, geomSets[resourceIndex], 0) * sizeof(uint32_t);
        Buffer*  pIndirectDrawBuffer = pVisibilityBuffer->ppIndirectDrawArgBuffer[frameIdx];
        cmdExecuteIndirect(cmd, INDIRECT_DRAW_INDEX, 1, pIndirectDrawBuffer, indirectBufferByteOffset, NULL, 0);
    }

    /************************************************************************/
    // Rendering
    /************************************************************************/
    // Render the shadow mapping pass. This pass updates the shadow map texture and the depth cubemap
    void drawShadowMapPass(Cmd* cmd, ProfileToken pGpuProfiler, uint32_t frameIdx)
    {
        BindRenderTargetsDesc bindDesc = {};
        bindDesc.mDepthStencil.mLoadAction = LOAD_ACTION_CLEAR;
        bindDesc.mDepthStencil.mStoreAction = STORE_ACTION_STORE;
        bindDesc.mDepthStencil.pDepthStencil = pRenderTargetShadow;
        bindDesc.mDepthStencil.mClearValue = pRenderTargetShadow->mClearValue;

        // Start render pass and apply load actions
        cmdBindRenderTargets(cmd, &bindDesc);
        cmdSetViewport(cmd, 0.0f, 0.0f, (float)pRenderTargetShadow->mWidth, (float)pRenderTargetShadow->mHeight, 0.0f, 1.0f);
        cmdSetScissor(cmd, 0, 0, pRenderTargetShadow->mWidth, pRenderTargetShadow->mHeight);

        Buffer* pIndexBuffer = pVisibilityBuffer->ppFilteredIndexBuffer[VIEW_SHADOW];
        cmdBindIndexBuffer(cmd, pIndexBuffer, INDEX_TYPE_UINT32, 0);

        /************************************************/
        // Opaque + alpha tested directional shadow map
        /************************************************/
        cmdBeginGpuTimestampQuery(cmd, pGpuProfiler, "Shadow Map");
        for (uint32_t i = 0; i < 2; i++)
        {
            drawShadowGeometry(cmd, frameIdx, i == 1, 0, 0);
        }
        cmdBindRenderTargets(cmd, NULL);
        cmdEndGpuTimestampQuery(cmd, pGpuProfiler);

        /************************************************/
        // Opaque + alpha tested point light shadow maps
        /************************************************/
        // For each shadow casting particle
        cmdBeginGpuTimestampQuery(cmd, pGpuProfiler, "Point Light Shadows");

        bindDesc.mDepthStencil.pDepthStencil = pDepthCube;
        bindDesc.mDepthStencil.mClearValue = pDepthCube->mClearValue;
        bindDesc.mDepthStencil.mUseArraySlice = true;

        for (uint32_t s = 0; s < MAX_SHADOW_COUNT; s++)
        {
            // Bind cubemap face
            for (uint32_t c = 0; c < 6; c++)
            {
                bindDesc.mDepthStencil.mArraySlice = s * CUBE_FACE_SIZE + c;

                cmdBindRenderTargets(cmd, &bindDesc);
                cmdSetViewport(cmd, 0.0f, 0.0f, CUBE_SHADOWS_FACE_SIZE, CUBE_SHADOWS_FACE_SIZE, 0.0f, 1.0f);
                cmdSetScissor(cmd, 0, 0, CUBE_SHADOWS_FACE_SIZE, CUBE_SHADOWS_FACE_SIZE);

                pIndexBuffer = pVisibilityBuffer->ppFilteredIndexBuffer[VIEW_POINT_SHADOW + s];
                cmdBindIndexBuffer(cmd, pIndexBuffer, INDEX_TYPE_UINT32, 0);

                // Draw opaque and alpha tested geometry
                for (uint32_t t = 0; t < 2; t++)
                {
                    drawShadowGeometry(cmd, frameIdx, t == 1, c + 1, s);
                }
            }
        }

        cmdEndGpuTimestampQuery(cmd, pGpuProfiler);
        cmdBindRenderTargets(cmd, NULL);
    }

    // Render the scene to perform the Visibility Buffer pass. In this pass the (filtered) scene geometry is rendered
    // into a 32-bit per pixel render target. This contains triangle information (batch Id and triangle Id) that allows
    // to reconstruct all triangle attributes per pixel. This is faster than a typical Deferred Shading pass, because
    // less memory bandwidth is used.
    void drawVisibilityBufferPass(Cmd* cmd, uint32_t frameIdx)
    {
        // Render target is cleared to (1,1,1,1) because (0,0,0,0) represents the first triangle of the first draw batch
        BindRenderTargetsDesc bindDesc = {};
        bindDesc.mRenderTargetCount = 1;
        bindDesc.mRenderTargets[0].pRenderTarget = pRenderTargetVBPass;
        bindDesc.mRenderTargets[0].mClearValue = pRenderTargetVBPass->mClearValue;
        bindDesc.mRenderTargets[0].mLoadAction = LOAD_ACTION_CLEAR;
        bindDesc.mDepthStencil.pDepthStencil = pDepthBuffer;
        bindDesc.mDepthStencil.mLoadAction = LOAD_ACTION_CLEAR;

        // Start render pass and apply load actions
        cmdBindRenderTargets(cmd, &bindDesc);
        cmdSetViewport(cmd, 0.0f, 0.0f, (float)pRenderTargetVBPass->mWidth, (float)pRenderTargetVBPass->mHeight, 0.0f, 1.0f);
        cmdSetScissor(cmd, 0, 0, pRenderTargetVBPass->mWidth, pRenderTargetVBPass->mHeight);

        Buffer* pIndexBuffer = pVisibilityBuffer->ppFilteredIndexBuffer[VIEW_CAMERA];
        cmdBindIndexBuffer(cmd, pIndexBuffer, INDEX_TYPE_UINT32, 0);

        for (uint32_t i = 0; i < NUM_GEOMETRY_SETS; ++i)
        {
            cmdBindPipeline(cmd, pPipelineVisibilityBufferPass[i]);

            uint64_t indirectBufferByteOffset = GET_INDIRECT_DRAW_ELEM_INDEX(VIEW_CAMERA, i, 0) * sizeof(uint32_t);
            Buffer*  pIndirectDrawBuffer = pVisibilityBuffer->ppIndirectDrawArgBuffer[frameIdx];
            cmdExecuteIndirect(cmd, INDIRECT_DRAW_INDEX, 1, pIndirectDrawBuffer, indirectBufferByteOffset, NULL, 0);
        }
        cmdBindRenderTargets(cmd, NULL);
    }

    // Render a fullscreen triangle to evaluate shading for every pixel. This render step uses the render target generated by
    // DrawVisibilityBufferPass to get the draw / triangle IDs to reconstruct and interpolate vertex attributes per pixel. This method
    // doesn't set any vertex/index buffer because the triangle positions are calculated internally using vertex_id.
    void drawVisibilityBufferShade(Cmd* cmd)
    {
        // Set load actions to clear the screen to black
        BindRenderTargetsDesc bindDesc = {};
        bindDesc.mRenderTargetCount = 1;
        bindDesc.mRenderTargets[0].pRenderTarget = pScreenRenderTarget;
        bindDesc.mRenderTargets[0].mClearValue = pScreenRenderTarget->mClearValue;
        bindDesc.mRenderTargets[0].mLoadAction = LOAD_ACTION_CLEAR;

        cmdBindRenderTargets(cmd, &bindDesc);
        cmdSetViewport(cmd, 0.0f, 0.0f, (float)pScreenRenderTarget->mWidth, (float)pScreenRenderTarget->mHeight, 0.0f, 1.0f);
        cmdSetScissor(cmd, 0, 0, pScreenRenderTarget->mWidth, pScreenRenderTarget->mHeight);

        cmdBindPipeline(cmd, pPipelineVisibilityBufferShadeSrgb);
        cmdBindDescriptorSet(cmd, 0, pDescriptorSetVisibilityBufferShadePerBatch);
        // A single triangle is rendered without specifying a vertex buffer (triangle positions are calculated internally using vertex_id)
        cmdDraw(cmd, 3, 0);

        cmdBindRenderTargets(cmd, NULL);
    }

    void downsampleDepthBuffer(Cmd* cmd)
    {
        BindRenderTargetsDesc bindDesc = {};
        bindDesc.mRenderTargetCount = 1;
        bindDesc.mRenderTargets[0].pRenderTarget = pRenderTargetDownsampleDepth;

        RenderTargetBarrier rtBarrier = { pRenderTargetDownsampleDepth, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET };
        cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 1, &rtBarrier);
        cmdBindRenderTargets(cmd, &bindDesc);
        cmdSetViewport(cmd, 0, 0, (float)pRenderTargetDownsampleDepth->mWidth, (float)pRenderTargetDownsampleDepth->mHeight, 0.0f, 1.0f);
        cmdSetScissor(cmd, 0, 0, pRenderTargetDownsampleDepth->mWidth, pRenderTargetDownsampleDepth->mHeight);
        cmdBindPipeline(cmd, pPipelineDownsampleDepth);
        cmdDraw(cmd, 3, 0);
        cmdBindRenderTargets(cmd, NULL);
        rtBarrier = { pRenderTargetDownsampleDepth, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_SHADER_RESOURCE };
        cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 1, &rtBarrier);
    }

    void computeDepthBounds(Cmd* cmd)
    {
        downsampleDepthBuffer(cmd);

        uint2 dispatchSize =
            uint2((uint32_t)ceil((float)pRenderTargetDownsampleDepth->mWidth / pShaderComputeDepthBounds->mNumThreadsPerGroup[0]),
                  (uint32_t)ceil((float)pRenderTargetDownsampleDepth->mHeight / pShaderComputeDepthBounds->mNumThreadsPerGroup[1]));

        cmdBindPipeline(cmd, pPipelineComputeDepthBounds);
        cmdBindDescriptorSet(cmd, 0, pDescriptorSetClusterLightsPerBatch);
        cmdDispatch(cmd, dispatchSize.x, dispatchSize.y, 1);

        BufferBarrier bb = { pDepthBoundsBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        cmdResourceBarrier(cmd, 1, &bb, 0, NULL, 0, NULL);

        dispatchSize = uint2(
            (uint32_t)ceil((float)pDepthBuffer->mWidth / (pShaderComputeDepthCluster->mNumThreadsPerGroup[0] * DEPTH_ClUSTERS_KERNEL_SIZE)),
            (uint32_t)ceil((float)pDepthBuffer->mHeight /
                           (pShaderComputeDepthCluster->mNumThreadsPerGroup[1] * DEPTH_ClUSTERS_KERNEL_SIZE)));
        cmdBindPipeline(cmd, pPipelineComputeDepthCluster);
        cmdDispatch(cmd, dispatchSize.x, dispatchSize.y, 1);
    }

    // Executes a compute shader to clear (reset) the the light clusters on the GPU
    void clearLightClusters(Cmd* cmd)
    {
        cmdBindPipeline(cmd, pPipelineClearLightClusters);
        cmdBindDescriptorSet(cmd, 0, pDescriptorSetClusterLightsPerBatch);
        cmdDispatch(cmd, 1, 1, 1);
    }

    // Executes a compute shader that computes the light clusters on the GPU
    void computeLightClusters(Cmd* cmd)
    {
        uint32_t dispatchCount = (uint32_t)ceil(sqrt((float)MAX_LIGHT_COUNT));

        cmdBindPipeline(cmd, pPipelineClusterLights);
        cmdBindDescriptorSet(cmd, 0, pDescriptorSetClusterLightsPerBatch);
        cmdDispatch(cmd, dispatchCount, dispatchCount, 1);
    }

    // Draw GUI / 2D elements
    void drawGUI(Cmd* cmd, RenderTarget* pRenderTarget)
    {
        RenderTarget* pUiRt = cmdBeginDrawingUserInterface(cmd, pSwapChain, pRenderTarget);

        gFrameTimeDraw.mFontColor = 0xff00ffff;
#if defined(ANDROID) || defined(IOS)
        gFrameTimeDraw.mFontSize = 10.0f;
        gFrameTimeDraw.mFontID = gFontID;
#else
        gFrameTimeDraw.mFontSize = 14.0f;
        gFrameTimeDraw.mFontID = gFontID;
#endif

        cmdDrawCpuProfile(cmd, float2(8.0f, 15.0f), &gFrameTimeDraw);
        cmdDrawGpuProfile(cmd, float2(8.0f, 100.0f), gGraphicsProfileToken, &gFrameTimeDraw);
        cmdDrawGpuProfile(cmd, float2(8.0f, 700.0f), gComputeProfileToken, &gFrameTimeDraw);

        cmdDrawUserInterface(cmd, pUiRt, gGraphicsProfileToken);

        cmdEndDrawingUserInterface(cmd, pSwapChain);
    }

    // Skybox preparation funcs
    /************************************************************************/
    vec3 exp3(vec3 val) { return vec3(expf(val.x), expf(val.y), expf(val.z)); }
    vec3 mulVec3(vec3 a, vec3 b) { return vec3(a.x * b.x, a.y * b.y, a.z * b.z); }

    void precomputeSkybox(PerFrameData* currentFrame, vec4 lightDir)
    {
        if (!gDrawSkyBox)
        {
            currentFrame->gPerFrameUniformData.perezA = f4MakeScalar(0);
            currentFrame->gPerFrameUniformData.perezB = f4MakeScalar(0);
            currentFrame->gPerFrameUniformData.perezC = f4MakeScalar(0);
            currentFrame->gPerFrameUniformData.perezD = f4MakeScalar(0);
            currentFrame->gPerFrameUniformData.perezE = f4MakeScalar(0);
            return;
        }

        float       skyTint = lerp(2.5f, 5.0f, powf((lightDir.y + 1.0f) / 2.0f, 8.0f));
        const float horizonBlend = 1.0;
        const float sunIntensity = 4.5;
        float       t = skyTint;
        float       sunDot = dot(-lightDir.getXYZ(), vec3(0, 1, 0));
        float       thetaS = acosf(saturate(sunDot));
        // vec3 skyTintColor = RGBToXYZ(f3Tov3(gAppSettings.mLightColor.getXYZ()));
        // float totalXYZ = skyTintColor.x + skyTintColor.y + skyTintColor.z;
        // vec2 skyTintXY = totalXYZ > 0.0f ? vec2(skyTintColor.x / totalXYZ, skyTintColor.y / totalXYZ) : vec2(0.3127f, 0.3290f);
        float       chi = (4.0f / 9.0f - t / 120.0f) * (PI - 2.0f * thetaS);
        float       Yz = ((4.0453f * t - 4.9710f) * tanf(chi) - 0.2155f * t + 2.4192f); //* gAppSettings.mLightColor.w;

        float theta2 = thetaS * thetaS;
        float theta3 = theta2 * thetaS;
        float T = t;
        float T2 = t * t;

        float xz = (((0.00165f * theta3 - 0.00375f * theta2 + 0.00209f * thetaS + 0.0f) * T2 +
                     (-0.02903f * theta3 + 0.06377f * theta2 - 0.03202f * thetaS + 0.00394f) * T +
                     (0.11693f * theta3 - 0.21196f * theta2 + 0.06052f * thetaS + 0.25886f)));

        float yz = (((0.00275f * theta3 - 0.00610f * theta2 + 0.00317f * thetaS + 0.0f) * T2 +
                     (-0.04214f * theta3 + 0.08970f * theta2 - 0.04153f * thetaS + 0.00516f) * T +
                     (0.15346f * theta3 - 0.26756f * theta2 + 0.06670f * thetaS + 0.26688f)));

        vec3 Yz3 = vec3(Yz, xz, yz);

        vec3 A = vec3(0.1787f * t - 1.4630f, -0.0193f * t - 0.2592f, -0.0167f * t - 0.2608f) * horizonBlend;
        vec3 B = vec3(-0.3554f * t + 0.4275f, -0.0665f * t + 0.0008f, -0.0950f * t + 0.0092f);
        vec3 C = vec3(-0.0227f * t + 5.3251f, -0.0004f * t + 0.2125f, -0.0079f * t + 0.2102f);
        vec3 D = vec3(0.1206f * t - 2.5771f, -0.0641f * t - 0.8989f, -0.0441f * t - 1.6537f) * sunIntensity;
        vec3 E = vec3(-0.0670f * t + 0.3703f, -0.0033f * t + 0.0452f, -0.0109f * t + 0.0529f);

        vec3 zeroThetaS = mulVec3((vec3(1.f) + mulVec3(A, exp3(B / cosf(0.f)))),
                                  (vec3(1.f) + mulVec3(C, exp3(D * thetaS)) + E * cosf(thetaS) * cosf(thetaS)));
        Yz3 = vec3(Yz3.x / zeroThetaS.x, Yz3.y / zeroThetaS.y, Yz3.z / zeroThetaS.z);

        // Shift towards red on sunset
        float sunsetFactor = saturate(1.f - powf(abs(thetaS - PI / 2.f), 2.0f));
        Yz3.y = (Yz3.y + 0.03f * sunsetFactor);
        // Make night sky darker
        if (sunDot < 0.f)
            Yz3.x = (Yz3.x * saturate(1.1f + sunDot));

        currentFrame->gPerFrameUniformData.perezA = (vec4(A, Yz3.x));
        currentFrame->gPerFrameUniformData.perezB = (vec4(B, Yz3.y));
        currentFrame->gPerFrameUniformData.perezC = (vec4(C, Yz3.z));
        currentFrame->gPerFrameUniformData.perezD = (vec4(D, 1.f));
        currentFrame->gPerFrameUniformData.perezE = (vec4(E, 1.f));
    }
};
DEFINE_APPLICATION_MAIN(Particle_System)
