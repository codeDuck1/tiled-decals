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

#define FRAME_ITERATION     (uint32_t(gFrameCount) & 1)
#define GI_INTERMEDIATES    pIntermediateTexturesGI
#define GI_RESERVOIRS       pReservoirsGI
#define GI_HISTORY          pHistoryTextures
#define POST_BLUR_ITERATION (i % 2)
// Gizmo system
#if defined(REMOTE_SERVER)
#include "../../../../Common_3/Application/Interfaces/IGizmo.h"
#include "../../../../../Custom-Middleware/PixelPuzzle_2/PixelPuzzle_2.h"
#endif

// fsl
#define NO_FSL_DEFINITIONS
#include "../../../../Common_3/Graphics/FSL/defaults.h"
#include "../../../../Common_3/Graphics/FSL/fsl_srt.h"
#include "../../../../Common_3/Utilities/Math/ShaderUtilities.h"
#include "Shaders/FSL/ShaderDefs.h.fsl"
#include "Shaders/FSL/VolumetricHelper.h.fsl"
#include "Shaders/FSL/VolumetricSampling.h.fsl"
#include "./Shaders/FSL/Volumetric.srt.h"
#include "./Shaders/FSL/Global.srt.h"
#include "./Shaders/FSL/LightClusters.srt.h"
#include "./Shaders/FSL/Particle.srt.h"
#include "./Shaders/FSL/ShadowFiltering.srt.h"
#include "./Shaders/FSL/ShadowPass.srt.h"
#include "./Shaders/FSL/TriangleFiltering.srt.h"
#include "./Shaders/FSL/VisibilityBufferShade.srt.h"
#if defined(ENABLE_RTGI)
#include "./Shaders/FSL/RTGI/Rt.srt.h"
#endif
#if defined(ENABLE_RTGI)
#include "../../../../Common_3/Graphics/Interfaces/IRay.h"
#endif
#include "./Shaders/FSL/PBR.srt.h"

#include "../../../../Common_3/Utilities/Interfaces/IMemory.h" // Must be the last include in a cpp file

#define SCENE_SCALE                 1.0f
#define EPSILON                     (1.e-4f)
#define MIN_BINDLESS_TEXTURES_COUNT 1024
#if defined(ANDROID)
#define RESOLUTION_FACTOR 0.5f
#else
#define RESOLUTION_FACTOR 1.0f
#endif

#define DEFAULT_PARTICLE_SETS_COUNT 19
#define PARTICLE_TEXTURES_COUNT     8
#define STATS_COLLECTION_FREQUENCY  30

#define pack2Floats(x, y)           (half(x).sh | (half(y).sh << 16))

#define SHADOWMAP_SIZE              2048
#define TOP_DOWN_MAP_SIZE           512

#define FOREACH_SETTING(X)       \
    X(BindlessSupported, 1)      \
    X(AddGeometryPassThrough, 0) \
    X(UseRelaxedThreadGroups, 0) \
    X(FogQuality, 1)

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

bool gUsingTextureAtlasFallback = false;
bool gUsingPrimitiveIDFallback = false;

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
Buffer*      pParticlesBuffer = NULL;
Buffer*      pParticleBitfields = NULL;
Buffer*      pParticleSetsBuffer = NULL;
Buffer*      pTransparencyListBuffer = NULL;
Buffer*      pTransparencyListHeadBuffer = NULL;
// Default ParticleSets that are uploaded once to start the simulation and never touched again
ParticleSet* pDefaultParticleSets = NULL;
uint32_t*    pDefaultBitfields = NULL;

// Particle textures
Texture* ppParticleTextures[MAX_PARTICLE_TEXTURES_COUNT] = { NULL };
uint32_t gParticleTextureCount = 0;
Texture* pPerlinNoise = NULL;
Texture* pCurlNoise = NULL;
bool     gCurlNoisePrecomputed = false;
char*    pTexturePaths;

Texture* ppIESTextures[MAX_IES_PROFILES] = { NULL };
uint32_t gIESTextureCount = 0;

// Depth cubemap for shadows
RenderTarget* pDepthCube = NULL;

// Rain
RenderTarget* pTopDownDepth = NULL;

Texture* gNullTextureResource = NULL;

/******************************************************/
// Wind
/******************************************************/
uint   gWindCondition = WIND_CALM;
float2 gWindDirection = { 1.0f, 0.0f };
float2 gTargetWindDirection = gWindDirection;
float  gWindGustPeriodMin = 10.0f;
float  gWindGustPeriodMax = 15.0f;
float  gWindGustDurationMin = 3.0f;
float  gWindGustDurationMax = 6.0f;
float  gWindGustBaseIncrease = 0.0f;
float  gWindGustPeriod = gWindGustPeriodMin;
float  gWindGustDuration = gWindGustDurationMin;
float  gWindGustTimer = 0.0f;
bool   gSimplexNoiseTurbulence = false;
bool   gRandomizeWind = false;
float  gWindDirectionTimer = 0.0f;
float  gWindDirectionTimeToChange = 6.0f;
float  gWindDirectionMaxChangePerDurationDeg = 90.0f;
float  gWindDirectionDurationMin = 6.0f;
float  gWindDirectionDurationMax = 10.0f;
float  gWindDirectionDuration = gWindDirectionDurationMin;
float  gWindDirectionInterpolator = gWindDirectionTimeToChange;

/******************************************************/
// Volumetric Fog
/******************************************************/
bool           gEnableVolumetricFog = true;
const uint32_t gVolumetricCompShaderCount = 4;
uint32_t       gTemporalIndex = 0;
float          gHaltonSequence[TEMPORAL_HISTORY_COUNT];
float          gHaltonOffset = -1.8f;
float          gPrevHaltonOffset = NAN;
mat4           gPrevMVPMat;
mat4           gPrevView;

VolumetricMaterial makeVolumetricMaterial(float4 scattering, float extinction, float density, float noiseScale, float noiseStrength,
                                          float phase)
{
    VolumetricMaterial result;
    result.scattering = scattering;
    result.extinction = extinction;
    result.density = density;
    result.noiseScale = noiseScale;
    result.noiseStrength = noiseStrength;
    result.phase = phase;
    return result;
}

enum class FogQualityPreset
{
    Low = 0,
    Medium = 1
};
FogQualityPreset gFogQualityPreset = FogQualityPreset::Medium;

const char* gVolumetricFogSamplingStr[3] = { "None", "Bicubic", "Trilinear" };

DescriptorSet* pDescriptorSetVolumetricResources = NULL;
Shader*        pShaderOptionalGather = NULL;
Shader*        pShaderEvaluateFroxelsNoLights = NULL;
Shader*        pShaderEvaluateFroxelsLightsOn = NULL;
Shader*        pShaderRayMarchFroxels = NULL;
Shader*        pShaderGenerateNoise = NULL;
Pipeline*      pPipelineSeparateGatherMaterial = NULL;
Pipeline*      pPipelineEvaluateFroxelsNoLights = NULL;
Pipeline*      pPipelineEvaluateFroxelsLightsOn = NULL;
Pipeline*      pPipelineRayMarchFroxels = NULL;
Pipeline*      pPipelineGenerateNoise = NULL;

Buffer*  pVolumetricConstantBuffers[gDataBufferCount] = { NULL };
Buffer*  pVolumetricSeparateMaterialBuffer;
Texture* pVolumetricLitMaterialTexture[2];
Texture* pVolumetricScreenSpaceScatterTexture;
Texture* pVolumetricNoiseTexture;
Texture* pVolumetricHistoryAndShadowTexture;

float              gHeightFogHeight = 18.82f;
VolumetricMaterial gHeightFogMaterial = makeVolumetricMaterial(float4(0.12f, 0.14f, 0.18f, 1.0f), 0.35f, 0.14f, 18.1f, 0.8f, 1.0f);

float              gLowLyingHeight = 3.45f;
float              gLowLyingHeightFallOff = 1.0f;
float              gLowLyingGradientStart = 1.9f;
float              gLowLyingGradientLength = 0.75f;
float              gLowLyingGradientStrength = 2.4f;
VolumetricMaterial gLowLyingFogMaterial = makeVolumetricMaterial(float4(0.15f, 0.159f, 0.169f, 1.0f), 0.35f, 0.25f, 15.0f, 0.2f, 1.0f);

float gNoiseOffset = 0.0f;
float gNoiseSpeed = 0.05f;
float gNoiseSeed = 37.73f;
float gNoiseStrength = 1.64f;
float gAmbientStrength = 0.03f;
float gVolumetricGiStrength = 1.0f;
float gVolumetricDitherStrength = 0.1f;
float gVolumetricDitherDistance = 7.0f;
bool  gComputeNoiseTexture = true;
bool  gSeparateGatherMaterialPass = false;
bool  gUseTemporalFiltering = true;
bool  gUseHistoryCount = true;
bool  gUseLighting = true;
bool  gSampleLightCluster = false;
bool  gSampleGI = true;
bool  gUseWorldSpaceDither = false;
bool  gUseTileableNoise = true;
uint  gVolumetricFilteringMode = VOLUMETRIC_FILTERING_NONE;

float gPreviousNoiseSeed = gNoiseSeed;
float gPreviousNoiseStrength = gNoiseStrength;
bool  gPreviousUseTileableNoise = gUseTileableNoise;

/******************************************************/
// Shadowmap filtering
/******************************************************/
Pipeline* pPipelineFilterShadows = NULL;
Shader*   pShaderFilterShadows = NULL;

bool   gEnableDayNightCycle = true;
float  gDayNightCycleSpeed = 0.1f;
float2 gSunControl = { -1.556f, -0.58f };
float  gESMControl = 225.0f;

bool gUseEnvironmentDiffuse = true;
bool gUseEnvironmentSpecular = true;

uint32_t gShadowPushConstsIndex = 0;
uint32_t gShadowFilteringPushConstsIndex = 0;

UIWindowDesc gWindowDesc;
bool         gEnableUIRendering = true;
float4       gTextColor = { 1, 1, 1, 1 };

bool gShowUI = true;

// True on the first frame
bool gJustLoaded = true;
bool gAsyncComputeEnabled = DEFAULT_ASYNC_COMPUTE;
// True after 10 seconds since the start of the app
bool gParticlesLoaded = false;
// True 4 seconds after changing the light direction
bool gFirefliesLoaded = false;

#ifdef ENABLE_REMOTE_STREAMING
RemoteSceneLighting gRemoteSceneLighting = {};
uint64_t            gRemoteSceneLightingChanged = (uint64_t)-1;
uint64_t            gPointLightDataChanged = (uint64_t)-1;
#endif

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
Semaphore*        pImageAcquiredSemaphore[gDataBufferCount] = { NULL };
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
DescriptorSet* pDescriptorSetPBRPersistent = NULL;
DescriptorSet* pDescriptorSetPBRPerBatch = NULL;
DescriptorSet* pDescriptorSetCubemapPerFrame = NULL;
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
Shader*        pShaderVisibilityBufferShadeRTGI = NULL;
Pipeline*      pPipelineVisibilityBufferShadeSrgb = NULL;
Pipeline*      pPipelineVisibilityBufferShadeSrgbRTGI = NULL;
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
Sampler*         pSamplerBilinearRepeat = NULL;
/************************************************************************/
// Vertex buffers for the scene
/************************************************************************/
Geometry*        pGeom = NULL;
GeometryData*    pGeoData = NULL;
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

#define SHADOW_CONSTANTS_BUFFERS_COUNT (2 + 6 * MAX_SHADOW_COUNT)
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
Buffer*      pPointLights = NULL;
Buffer*      pLightClustersCount = NULL;
Buffer*      pLightClusters = NULL;
uint64_t     gFrameCount = 0;
size_t       gMeshCount = 0;
size_t       gTextureCount = 0;
FontDrawDesc gFrameTimeDraw;
uint32_t     gFontID = 0;
float        gCurrTime = 0.0f;
bool         gGIEnabled = true;

/************************************************************************/
ICamera*     pCamera = NULL;
/************************************************************************/
// CPU staging data
/************************************************************************/
PerFrameData gPerFrame[gDataBufferCount] = {};

/************************************************************************/
// Camera walking
/************************************************************************/
uint         gCameraPoints;
float        gTotalElpasedTime;
static float gCameraWalkingTime = 0.0f;
float3*      gCameraPathData;

#define MARKER_STR_LENGTH 256
struct ExportedAnimationMarker
{
    uint frameIndex = 0;
    char markerName[MARKER_STR_LENGTH + 1] = {};
};

const char*             gCameraScriptStr[4] = { "first.txt", "second.txt", "third.txt", "fourth.txt" };
uint                    gSelectedCameraScript = 0;
bool                    gRunExportedAnimation = false;
bool                    gPreviousRunExportedAnimation = false;
uint32_t                gExportedFrameCount;
float                   gExportedFrameDuration;
float                   gExportedAnimationDuration;
uint32_t                gExportedMarkerCount;
uint32_t                gCurrentMarkerIndex = 0;
ExportedAnimationMarker gExportedMarkers[32];
float3*                 gExportedCameraPositions;
float3*                 gExportedCameraRotationsXYZ;

bool  gCameraWalking = false;
float gCameraWalkingSpeed = 2.0;

bool gRayTracingSupported = false;
bool gDrawVB = true;
bool gDrawSkyBox = true;

#if defined(ENABLE_RTGI)
/************************************************************************/
// Global Illumination
/************************************************************************/
enum TraceSize
{
    FULL = 0,
    HALF = 1,
    QUARTER = 2
};

// APIs
Raytracing* pRaytracing = NULL;

// Resources
Buffer* pGIConstants[gDataBufferCount] = {};

Texture* pBlueNoise = NULL;
Texture* pIntermediateTexturesGI[INTERMEDIATE_TEXTURES_COUNT] = {};
Texture* pReservoirsGI[2] = {};
Texture* pHistoryTextures[2] = {};
Texture* pProbeVolumesL0[CASCADE_COUNT] = {};
Texture* pProbeVolumesL1[CASCADE_L1_TEXTURES_COUNT] = {};
Buffer*  pGPUHashKeys = NULL;
Buffer*  pGPUHashValues = NULL;

// Debug resources
RenderTarget* pRenderTargetDebugGI = NULL;

// FFX SSSR for Ray March
Texture* pDepthHierarchy = NULL;
Buffer*  pAtomicSPD = NULL;

Buffer* pRayCount = NULL;
Buffer* pDispatchArgs = NULL;

// Geometry offsets per instance

Buffer* pLightGridCount = NULL;
Buffer* pLightGrid = NULL;

AccelerationStructure* pSanMiguelBLAS = NULL;
AccelerationStructure* pSceneTLAS = NULL;

TraceSize gTraceSize = TraceSize::HALF;

bool gRadianceHashEnabled = true;
bool gSecondBounceEnabled = true;
bool gResampleEnabled = true;
bool gDebugGIComposite = false;
bool gCompositeSpecular = true;
bool gPostBlur = true;
bool gDrawDebugTargets = false;
bool gIndirectPointLights = true;

// Structs
GIConstantData gUniformDataGI[gDataBufferCount];

// Descriptors
DescriptorSet* pDescriptorRayTracePerBatch = { NULL };

// Passes
Shader*   pShaderComputeGIInputs = nullptr;
Pipeline* pPipelineComputeGIInputs = nullptr;

Shader*   pShaderRayGen = nullptr;
Pipeline* pPipelineRayGen = nullptr;

Shader*   pShaderShadeHits = nullptr;
Pipeline* pPipelineShadeHits = nullptr;

Shader*   pShaderDebugGI = nullptr;
Pipeline* pPipelineDebugGI = nullptr;

Shader*   pShaderTemporalResample = nullptr;
Pipeline* pPipelineTemporalResample = nullptr;

Shader*   pShaderResample = nullptr;
Pipeline* pPipelineResample = nullptr;

Shader*   pShaderPrefilter = nullptr;
Pipeline* pPipelinePrefilter = nullptr;

Shader*   pShaderHistoryFix = nullptr;
Pipeline* pPipelineHistoryFix = nullptr;

Shader*   pShaderPostBlur[2] = {};
Pipeline* pPipelinePostBlur[2] = {};

Shader*   pShaderClearHash = nullptr;
Pipeline* pPipelineClearHash = nullptr;

Shader*   pShaderRadianceHash = nullptr;
Pipeline* pPipelineRadianceHash = nullptr;

Shader*   pShaderResolveRadianceHash = nullptr;
Pipeline* pPipelineResolveRadianceHash = nullptr;

Shader*   pShaderSPD = nullptr;
Pipeline* pPipelineSPD = nullptr;

Shader*   pShaderPreTrace = nullptr;
Pipeline* pPipelinePreTrace = nullptr;

Shader*   pShaderDispatchArgs = nullptr;
Pipeline* pPipelineDispatchArgs = nullptr;

Shader*   pShaderReprojectHits = nullptr;
Pipeline* pPipelineReprojectHits = nullptr;

Shader*   pShaderWritePrevCol = nullptr;
Pipeline* pPipelineWritePrevCol = nullptr;

Shader*   pShaderLightGrid = nullptr;
Pipeline* pPipelineLightGrid = nullptr;

// Cascades
Shader*      pShaderTraceProbes[CASCADE_COUNT] = {};
Pipeline*    pPipelineTraceProbes[CASCADE_COUNT] = {};
// UI
UIWindowDesc gDebugTexturesWindowDesc;
float        gDebugTextureScale = 0.4f;
float        gPrevDebugTextureScale = 0.4f;
#endif

/************************************************************************/
// PBR
/************************************************************************/
Texture* pTextureBRDFIntegrationMap = NULL;

Shader*   pShaderIrradiance = NULL;
Pipeline* pPipelineIrradiance = NULL;
Texture*  pTextureIrradianceMap = NULL;

Shader*   pShaderSpecular = NULL;
Pipeline* pPipelineSpecular = NULL;
Texture*  pTextureSpecularMap = NULL;

Buffer* pUniformBufferSpecularConfig[SPECULAR_MIPS] = { NULL };
Buffer* pFaceVBUniformBuffers[CUBE_FACE_SIZE];

Shader*   pShaderCubemapPass[NUM_GEOMETRY_SETS] = {};
Pipeline* pPipelineCubemapPass[NUM_GEOMETRY_SETS] = {};

Shader*   pShaderCubemapShade = NULL;
Pipeline* pPipelineCubemapShade = NULL;

RenderTarget* pEnvCubeColor = NULL;
RenderTarget* pEnvCubeNormal = NULL;
RenderTarget* pEnvCubeDepth = NULL;

Texture* pShadedCubemap = NULL;

bool pShouldRenderEnvCube = true;

Texture* pEnvCube = NULL;

Shader*   pShaderBRDFIntegration = NULL;
Pipeline* pPipelineBRDFIntegration = NULL;

/************************************************************************/
// Gizmo system
/************************************************************************/
#if defined(REMOTE_SERVER)
Gizmo* pGizmo = NULL;
Gizmo* pGizmoBoundSpawn = NULL;
Gizmo* pGizmoBoundVisibility = NULL;
Gizmo* pGizmoGrid = NULL;

float3 gGizmoPosition, gGizmoPositionSpawn, gGizmoPositionVisibility;
quat   gGizmoRotation, gGizmoRotationSpawn, gGizmoRotationVisibility;
float3 gGizmoBound, gGizmoBoundSpawn, gGizmoBoundVisibility;
#define GIZMO_MAIN_PRIORITY          0
#define GIZMO_GRID_PRIORITY          2

#define GIZMO_SERIALIZED_BUFFER_SIZE 1024
uint8_t gGizmoSerializedBuffer[GIZMO_SERIALIZED_BUFFER_SIZE];
#endif

bool loadCameraAnimation(const char* pFileName, uint32_t& outNumCameraPoints, float3** pOutCameraPoints, float3** pEulerXYZRotation,
                         uint32_t& outNumMarkers, ExportedAnimationMarker* pAnimationMarkers)
{
    FileStream fh = {};
    if (!fsOpenStreamFromPath(RD_OTHER_FILES, pFileName, FM_READ, &fh))
    {
        LOGF(LogLevel::eERROR, "Failed to open the camera path file. Function %s failed with error: %s", FS_ERR_CTX.func,
             getFSErrCodeString(FS_ERR_CTX.code));
        return false;
    }

    // Read whole file..
    ssize_t fhSize = fsGetStreamFileSize(&fh);
    char*   pBuffer = (char*)tf_malloc(sizeof(char) * fhSize);
    fsReadFromStream(&fh, pBuffer, sizeof(char) * fhSize);
    fsCloseStream(&fh);

    char  currentLineStr[MARKER_STR_LENGTH] = {};
    char* fileCursor = pBuffer;
    char* fileEnd = pBuffer + fhSize;

    // first line contains the number of keyframes
    if (bufferedGetLine(currentLineStr, &fileCursor, fileEnd))
    {
        outNumCameraPoints = atoi(currentLineStr);
    }
    else
    {
        LOGF(eERROR, "Failed to parse camerPos.txt.");
        return false;
    }

    uint32_t     currentMarkerIndex = 0;
    const char*  markerPrefix = "marker: ";
    const size_t markerOffset = strlen(markerPrefix);
    float3*      pCameraPoints = (float3*)tf_malloc(sizeof(float3) * outNumCameraPoints);
    float3*      pCameraRot = (float3*)tf_malloc(sizeof(float3) * outNumCameraPoints);
    uint         attribIndex = 0;
    float3       currentVector;
    uint         frameIndex = 0;

    while (bufferedGetLine(currentLineStr, &fileCursor, fileEnd))
    {
        char* lineCursor = currentLineStr;

        // parse attributes
        if (!(strncmp(currentLineStr, markerPrefix, markerOffset) == 0))
        {
            for (uint32_t j = 0; j < 3; ++j)
            {
                if (lineCursor)
                {
                    currentVector[j] = (float)strtof(lineCursor, &lineCursor);
                    lineCursor += strspn(lineCursor, ", ");
                }
            }
            // Parse camera position
            if (attribIndex % 2 == 0)
            {
                pCameraPoints[frameIndex] = currentVector;
                attribIndex++;
            }
            // Parse camera rotation
            else
            {
                quat   rotationXYZ = euluerRadToQuat(currentVector);
                vec3   defaultViewDir = float3(0.0f, 0.0f, -1.0f);
                float3 lookAt = quatRotateVector(rotationXYZ, defaultViewDir);
                pCameraRot[frameIndex] = lookAt;
                frameIndex++;
                attribIndex = 0;
            }
        }
        // Parse marker line
        else
        {
            pAnimationMarkers[currentMarkerIndex].frameIndex = frameIndex;
            strncpy(pAnimationMarkers[currentMarkerIndex].markerName, currentLineStr + markerOffset, MARKER_STR_LENGTH - markerOffset);
            pAnimationMarkers[currentMarkerIndex].markerName[MARKER_STR_LENGTH] = '\0';
            currentMarkerIndex++;
        }
    }

    tf_free(pBuffer);
    *pOutCameraPoints = pCameraPoints;
    *pEulerXYZRotation = pCameraRot;
    outNumMarkers = currentMarkerIndex;
    return true;
}

/************************************************************************/
// Gradient
/************************************************************************/
Shader*       pShaderGradient = NULL;
Pipeline*     pPipelineGradient = NULL;
RenderTarget* pGradientsRT = NULL;
Buffer*       pGradientsVertexBuffer = NULL;

typedef struct GradientVertex
{
    float4 mPosition;
    float4 mColor;
} GradientVertex;

#ifndef REMOTE_SERVER
#define MAX_GRADIENTS_COUNT         MAX_PARTICLE_SET_COUNT
#define MAX_GRADIENT_KEYFRAME_COUNT 16
#endif

typedef struct ALIGNAS(16) GradientData
{
    uint32_t mGradientColors[MAX_GRADIENT_KEYFRAME_COUNT];
    float    mGradientKeyframes[MAX_GRADIENT_KEYFRAME_COUNT];
    uint32_t mGradientKeyframeCount;
} GradientData;

GradientData gGradientsData[2 * MAX_GRADIENTS_COUNT] = {};

/************************************************************************/
// Packaging
/************************************************************************/
Package* pPackage = {};

size_t gAllTexturesCount = 0;

/************************************************************************/
// PostFX
/************************************************************************/
#if defined(REMOTE_SERVER)
PixelPuzzle_2 gPixelPuzzle = {};
CameraPreset  gCameraPreset = {};
#endif

class Particle_System: public IApp
{
public:
    Particle_System() {}

    void initializeVolumetric();
    void addVolumetricResources();
    void addVolumetricShaders();
    void addVolumetricDescriptorSet();
    void addVolumetricPipeline();
    void prepareVolumetricDescriptorSet();
    void removeVolumetricPipeline();
    void removeVolumetricDescriptorSet();
    void removeVolumetricShaders();
    void removeVolumetricResources();

    void computeVolumetricScattering(Cmd* cmd, ProfileToken token, uint32_t frameIdx);

    bool Init()
    {
        // Camera Walking
        loadCameraPath("cameraPath.txt", gCameraPoints, &gCameraPathData);

        gCameraPoints = (uint)29084 / 2;
        gExportedFrameDuration = 0.08f;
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

        if (pRenderer->pGpu->mMaxBoundTextures < MIN_BINDLESS_TEXTURES_COUNT)
        {
            gUsingTextureAtlasFallback = true;
        }

        if (pRenderer->pGpu->mPrimitiveIdSupported == false)
        {
            gUsingPrimitiveIDFallback = true;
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

        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            initSemaphore(pRenderer, &pImageAcquiredSemaphore[i]);
        }
        initSemaphore(pRenderer, &pPresentSemaphore);

#if defined(ENABLE_RTGI)
        gRayTracingSupported = pRenderer->pGpu->mRayQuerySupported;
        if (gRayTracingSupported)
            initRaytracing(pRenderer, &pRaytracing);
#endif
        /************************************************************************/
        // Initialize helper interfaces (resource loader, profiler)
        /************************************************************************/
        ResourceLoaderDesc resLoaderDesc = gDefaultResourceLoaderDesc;
        resLoaderDesc.mSingleThreaded = true;
        initResourceLoaderInterface(pRenderer, &resLoaderDesc);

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

        // Initialize volumetric fog
        initializeVolumetric();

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
                                      true,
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

        // Sampler
        SamplerDesc bilinearRepeatDesc = { FILTER_LINEAR,       FILTER_LINEAR,       MIPMAP_MODE_LINEAR,
                                           ADDRESS_MODE_REPEAT, ADDRESS_MODE_REPEAT, ADDRESS_MODE_REPEAT };

        addSampler(pRenderer, &trilinearDesc, &pSamplerTrilinearAniso);
        addSampler(pRenderer, &bilinearDesc, &pSamplerBilinear);
        addSampler(pRenderer, &pointDesc, &pSamplerPointClamp);
        addSampler(pRenderer, &bilinearClampDesc, &pSamplerBilinearClamp);
        addSampler(pRenderer, &bilinearMiplessClampDesc, &pSamplerBilinearClampMipless);
        addSampler(pRenderer, &bilinearRepeatDesc, &pSamplerBilinearRepeat);
        addSampler(pRenderer, &pointSamplerBorderDesc, &pPointClampBorderSampler);

        {
            TextureDesc texDesc = {};
            texDesc.mArraySize = 1;
            texDesc.mDepth = 1;
            texDesc.mFormat = TinyImageFormat_B8G8R8A8_SRGB;
            texDesc.mWidth = 1;
            texDesc.mHeight = 2;
            texDesc.mMipLevels = 1;
            texDesc.mSampleCount = SAMPLE_COUNT_1;
            texDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
            texDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
            texDesc.pName = "null_texture";

            TextureLoadDesc loadDesc = {};
            loadDesc.pDesc = &texDesc;
            loadDesc.ppTexture = &gNullTextureResource;
            addResource(&loadDesc, NULL);
        }

        /************************************************************************/
        // Load the scene
        /************************************************************************/
        pPackage = LoadGeometry();
        if (pPackage == NULL)
        {
            return false;
        }
        // Finish the resource loading process since the next code depends on the loaded resources
        waitForAllResourceLoads();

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

        pDefaultParticleSets = (ParticleSet*)tf_malloc(MAX_PARTICLE_SET_COUNT * sizeof(ParticleSet));
        pDefaultBitfields = (uint32_t*)tf_malloc(sizeof(uint32_t) * gMaxParticlesCount);
        memset((void*)pDefaultParticleSets, 0, MAX_PARTICLE_SET_COUNT * sizeof(ParticleSet));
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

        BufferLoadDesc lightLoadDesc = {};
        lightLoadDesc.pData = NULL;
        lightLoadDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER;
        lightLoadDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
        lightLoadDesc.mDesc.mStructStride = sizeof(LightData);
        lightLoadDesc.mDesc.mElementCount = MAX_POINT_LIGHTS;
        lightLoadDesc.mDesc.mSize = lightLoadDesc.mDesc.mStructStride * (uint64_t)lightLoadDesc.mDesc.mElementCount;
        lightLoadDesc.mDesc.pName = "PointLightBuffer";
        lightLoadDesc.ppBuffer = &pPointLights;
        lightLoadDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
        addResource(&lightLoadDesc, NULL);

        BufferLoadDesc gradientsVertexLoadDesc = {};
        gradientsVertexLoadDesc.pData = NULL;
        gradientsVertexLoadDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_VERTEX_BUFFER;
        gradientsVertexLoadDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
        gradientsVertexLoadDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
        gradientsVertexLoadDesc.mDesc.mSize = 6 * MAX_GRADIENTS_COUNT * MAX_GRADIENT_KEYFRAME_COUNT * sizeof(GradientVertex);
        gradientsVertexLoadDesc.mDesc.pName = "GradientsVertexBuffer";
        gradientsVertexLoadDesc.ppBuffer = &pGradientsVertexBuffer;
        gradientsVertexLoadDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
        addResource(&gradientsVertexLoadDesc, NULL);
        // pGradientsVertexBuffer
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

#ifdef REMOTE_SERVER
        pTexturePaths = (char*)tf_malloc(MAX_PARTICLE_TEXTURES_COUNT * FS_MAX_PATH);
#endif

        TextureLoadDesc perlinDesc = {};
        perlinDesc.pFileName = "PerlinNoise.tex";
        perlinDesc.ppTexture = &pPerlinNoise;
        addResource(&perlinDesc, NULL);

        TextureDesc curlDesc = {};
        curlDesc.mArraySize = 1;
        curlDesc.mMipLevels = 1;
        curlDesc.mWidth = CURL_TEXTURE_DIMENSION;
        curlDesc.mHeight = CURL_TEXTURE_DIMENSION;
        curlDesc.mDepth = CURL_TEXTURE_DIMENSION;
        curlDesc.mFormat = TinyImageFormat_R8G8B8A8_UNORM;
        curlDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
        curlDesc.mDescriptors = DESCRIPTOR_TYPE_RW_TEXTURE | DESCRIPTOR_TYPE_TEXTURE;
        curlDesc.mSampleCount = SAMPLE_COUNT_1;
        curlDesc.mFlags = TEXTURE_CREATION_FLAG_FORCE_3D;
        TextureLoadDesc curlLoadDesc = {};
        curlLoadDesc.pDesc = &curlDesc;
        curlLoadDesc.ppTexture = &pCurlNoise;
        addResource(&curlLoadDesc, NULL);

        // IES Profiles
        TextureDesc placeholderTextureDesc = {};
        placeholderTextureDesc.mArraySize = 1;
        placeholderTextureDesc.mMipLevels = 1;
        placeholderTextureDesc.mWidth = 1;
        placeholderTextureDesc.mHeight = 1;
        placeholderTextureDesc.mDepth = 1;
        placeholderTextureDesc.mFormat = TinyImageFormat_R16_SFLOAT;
        placeholderTextureDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
        placeholderTextureDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
        placeholderTextureDesc.mSampleCount = SAMPLE_COUNT_1;
        placeholderTextureDesc.mFlags = TEXTURE_CREATION_FLAG_FORCE_2D;
        const char* iesTextureNames[] = { "IES/lib1.tex", "IES/lib2.tex", "IES/lib3.tex", "IES/lib4.tex", "IES/lib5.tex", "IES/lib6.tex" };
        TextureLoadDesc iesLoadDesc = {};
        for (uint32_t i = 0; i < MAX_IES_PROFILES; i++)
        {
            if (i < sizeof(iesTextureNames) / sizeof(char*))
            {
                iesLoadDesc.pFileName = iesTextureNames[i];
                iesLoadDesc.ppTexture = &ppIESTextures[gIESTextureCount++];
                addResource(&iesLoadDesc, NULL);
            }
            else
            {
                // Placeholder
                iesLoadDesc = {};
                iesLoadDesc.pDesc = &placeholderTextureDesc;
                iesLoadDesc.ppTexture = &ppIESTextures[gIESTextureCount++];
                addResource(&iesLoadDesc, NULL);
            }
        }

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

        // Create PBR resources
        TextureLoadDesc brdfIntegrationLoadDesc = {};
        TextureDesc     brdfIntegrationDesc = {};
        brdfIntegrationDesc.mWidth = BRDF_INTEGRATION_SIZE;
        brdfIntegrationDesc.mHeight = BRDF_INTEGRATION_SIZE;
        brdfIntegrationDesc.mDepth = 1;
        brdfIntegrationDesc.mArraySize = 1;
        brdfIntegrationDesc.mMipLevels = 1;
        brdfIntegrationDesc.mFormat = TinyImageFormat_R16G16_SFLOAT;
        brdfIntegrationDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
        brdfIntegrationDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE | DESCRIPTOR_TYPE_RW_TEXTURE;
        brdfIntegrationDesc.mSampleCount = SAMPLE_COUNT_1;
        brdfIntegrationLoadDesc.pDesc = &brdfIntegrationDesc;
        brdfIntegrationLoadDesc.ppTexture = &pTextureBRDFIntegrationMap;
        addResource(&brdfIntegrationLoadDesc, NULL);

        TextureDesc irrImgDesc = {};
        irrImgDesc.mArraySize = 6;
        irrImgDesc.mDepth = 1;
        irrImgDesc.mFormat = TinyImageFormat_R16G16B16A16_SFLOAT;
        irrImgDesc.mHeight = IRRADIANCE_SIZE;
        irrImgDesc.mWidth = IRRADIANCE_SIZE;
        irrImgDesc.mMipLevels = 1;
        irrImgDesc.mSampleCount = SAMPLE_COUNT_1;
        irrImgDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
        irrImgDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE_CUBE | DESCRIPTOR_TYPE_RW_TEXTURE;
        irrImgDesc.pName = "irrImgBuff";

        TextureLoadDesc irrLoadDesc = {};
        irrLoadDesc.pDesc = &irrImgDesc;
        irrLoadDesc.ppTexture = &pTextureIrradianceMap;
        addResource(&irrLoadDesc, NULL);

        TextureDesc specImgDesc = {};
        specImgDesc.mArraySize = 6;
        specImgDesc.mDepth = 1;
        specImgDesc.mFormat = TinyImageFormat_R16G16B16A16_SFLOAT;
        specImgDesc.mHeight = SPECULAR_SIZE;
        specImgDesc.mWidth = SPECULAR_SIZE;
        specImgDesc.mMipLevels = SPECULAR_MIPS;
        specImgDesc.mSampleCount = SAMPLE_COUNT_1;
        specImgDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
        specImgDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE_CUBE | DESCRIPTOR_TYPE_RW_TEXTURE;
        specImgDesc.pName = "specImgBuff";

        TextureLoadDesc specImgLoadDesc = {};
        specImgLoadDesc.pDesc = &specImgDesc;
        specImgLoadDesc.ppTexture = &pTextureSpecularMap;
        addResource(&specImgLoadDesc, NULL);

        TextureDesc shadedCubemapDesc = {};
        shadedCubemapDesc.mArraySize = 6;
        shadedCubemapDesc.mDepth = 1;
        shadedCubemapDesc.mFormat = TinyImageFormat_R16G16B16A16_SFLOAT;
        shadedCubemapDesc.mHeight = ENV_CUBE_FACE_SIZE;
        shadedCubemapDesc.mWidth = ENV_CUBE_FACE_SIZE;
        shadedCubemapDesc.mMipLevels = 1;
        shadedCubemapDesc.mSampleCount = SAMPLE_COUNT_1;
        shadedCubemapDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
        shadedCubemapDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE_CUBE | DESCRIPTOR_TYPE_RW_TEXTURE;
        shadedCubemapDesc.pName = "shadedCubemap";

        TextureLoadDesc shadedCubemapLoadDesc = {};
        shadedCubemapLoadDesc.pDesc = &shadedCubemapDesc;
        shadedCubemapLoadDesc.ppTexture = &pShadedCubemap;
        addResource(&shadedCubemapLoadDesc, NULL);

        SpecularConfig data[8] = {};
        for (uint32_t i = 0; i < SPECULAR_MIPS; i++)
        {
            data[i].roughness = (float)i / (float)(SPECULAR_MIPS - 1);
            data[i].mipSize = SPECULAR_SIZE >> i;
            BufferLoadDesc specularDataBufferDesc = {};
            specularDataBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            specularDataBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
            specularDataBufferDesc.mDesc.mSize = sizeof(SpecularConfig);
            specularDataBufferDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
            specularDataBufferDesc.pData = &data[i];
            specularDataBufferDesc.ppBuffer = &pUniformBufferSpecularConfig[i];
            addResource(&specularDataBufferDesc, NULL);
        }

        /************************************************************************/
        // Add volumetric resources
        /************************************************************************/
        addVolumetricResources();

        /************************************************************************/
        // Environment Cube
        /************************************************************************/

        ClearValue optimizedDepthClear = { { 0.0f, 0 } };
        ClearValue optimizedColorClearWhite = { { 1.0f, 1.0f, 1.0f, 1.0f } };

        RenderTargetDesc faceDesc = {};
        faceDesc.mArraySize = CUBE_FACE_SIZE;
        faceDesc.mClearValue = optimizedColorClearWhite;
        faceDesc.mDepth = 1;
        faceDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE | DESCRIPTOR_TYPE_TEXTURE_CUBE | DESCRIPTOR_TYPE_RENDER_TARGET_ARRAY_SLICES;
        faceDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
        faceDesc.mWidth = ENV_CUBE_FACE_SIZE;
        faceDesc.mHeight = ENV_CUBE_FACE_SIZE;
        faceDesc.mFormat = TinyImageFormat_R8G8B8A8_UNORM;
        faceDesc.mFlags = TEXTURE_CREATION_FLAG_ESRAM;
        faceDesc.mFlags |= TEXTURE_CREATION_FLAG_TEXTURE_COMPATABILITY;
        faceDesc.pName = "EnvColorCubemap";
        faceDesc.mSampleCount = SAMPLE_COUNT_1;
        faceDesc.mSampleQuality = 0;
        addRenderTarget(pRenderer, &faceDesc, &pEnvCubeColor);

        faceDesc = {};
        faceDesc.mArraySize = CUBE_FACE_SIZE;
        faceDesc.mClearValue = optimizedColorClearWhite;
        faceDesc.mDepth = 1;
        faceDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE | DESCRIPTOR_TYPE_TEXTURE_CUBE | DESCRIPTOR_TYPE_RENDER_TARGET_ARRAY_SLICES;
        faceDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
        faceDesc.mWidth = ENV_CUBE_FACE_SIZE;
        faceDesc.mHeight = ENV_CUBE_FACE_SIZE;
        faceDesc.mFormat = TinyImageFormat_R8G8_UNORM;
        faceDesc.mFlags = TEXTURE_CREATION_FLAG_ESRAM;
        faceDesc.mFlags |= TEXTURE_CREATION_FLAG_TEXTURE_COMPATABILITY;
        faceDesc.pName = "EnvNormalCubemap";
        faceDesc.mSampleCount = SAMPLE_COUNT_1;
        faceDesc.mSampleQuality = 0;
        addRenderTarget(pRenderer, &faceDesc, &pEnvCubeNormal);

        faceDesc = {};
        faceDesc.mArraySize = CUBE_FACE_SIZE;
        faceDesc.mClearValue = optimizedDepthClear;
        faceDesc.mDepth = 1;
        faceDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE | DESCRIPTOR_TYPE_TEXTURE_CUBE | DESCRIPTOR_TYPE_RENDER_TARGET_DEPTH_SLICES;
        faceDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
        faceDesc.mWidth = ENV_CUBE_FACE_SIZE;
        faceDesc.mHeight = ENV_CUBE_FACE_SIZE;
        faceDesc.mFormat = TinyImageFormat_D16_UNORM;
        faceDesc.mFlags = TEXTURE_CREATION_FLAG_ESRAM;
        faceDesc.mFlags |= TEXTURE_CREATION_FLAG_TEXTURE_COMPATABILITY;
        faceDesc.pName = "EnvDepthCubemap";
        faceDesc.mSampleCount = SAMPLE_COUNT_1;
        faceDesc.mSampleQuality = 0;
        addRenderTarget(pRenderer, &faceDesc, &pEnvCubeDepth);

        /************************************************************************/
        // Setup the fps camera for navigating through the scene
        /************************************************************************/
#if defined(REMOTE_SERVER)
        GizmoSystemDesc gizmoSystemDesc{};
        gizmoSystemDesc.mFrameCount = gDataBufferCount;
        gizmoSystemDesc.pRenderer = pRenderer;
        gizmoSystemDesc.pCache = NULL;
        initGizmoSystem(&gizmoSystemDesc);
#endif
#if defined(ENABLE_REMOTE_STREAMING)
        vec3 startPosition(9.722f, 9.111f, 5.097f);
        addCameraPreset(startPosition);
        pCamera = initDynamicCamera(gCameraPreset);

        gPixelPuzzle.initialize(gGraphicsProfileToken, gDataBufferCount, true);
        gPixelPuzzle.Init(pRenderer);
#else
        vec3 startPosition(8.765f, 4.544f, 12.593f);
        vec3 startLookAt = vec3(0.0f, 4.0f, 1.0f);

        CameraMotionParameters camParams;
        camParams.acceleration = 100;
        camParams.braking = 800;
        camParams.maxSpeed = 4;
        pCamera = initFpsCamera(startPosition, startLookAt);
        pCamera->setMotionParameters(camParams);
#endif

        // App Actions
        AddCustomInputBindings();
        initScreenshotCapturer(pRenderer, pGraphicsQueue, GetName());
        return true;
    }

#if defined(REMOTE_SERVER)
    void addCameraPreset(vec3 startPos)
    {
        CameraMotionParameters cmp{ 50.0f, 100.0f, 800.0f };
        vec3                   lookAt{ 0.0f, 4.0f, 1.0f };

        CameraSettings camSettings = {};
        camSettings.focalLen = 17.0f;
        camSettings.aperture = 53.f;
        camSettings.shutterSpeed = 250.0f;
        camSettings.focusDistance = 3.0f;
        camSettings.sensorWidth = 36.0f;
        camSettings.sensorHeight = 24.0f;
        camSettings.fStop = 11.0f;
        camSettings.ISO = 100.0f;
        camSettings.exposureType = EXPOSURE_TYPE_NONE;

        PostFXSettings postFXSettings = {};
        postFXSettings.colorFilters = { 1.0f, 1.0f, 1.0f };
        postFXSettings.colorSpace = POST_FX_COLOR_SPACE_RGB;
        postFXSettings.stages = POST_FX_STAGE_NONE;
        postFXSettings.colorSaturation = 1.0f;
        postFXSettings.maxSensorCOC = 0.2f;
        postFXSettings.grainAmount = 0.01f;

        gCameraPreset = {};
        gCameraPreset.camMotion = cmp;
        gCameraPreset.startLookAt = lookAt;
        gCameraPreset.startPosition = startPos;
        gCameraPreset.postFXSettings = postFXSettings;
        gCameraPreset.camSettings = camSettings;
    }
#endif

#if !defined(ENABLE_REMOTE_STREAMING)
    void initDefaultParticleSets(ParticleSet* pParticleSets, uint32_t* pBitfields)
    {
        const uint32_t maxParticles[] = { 10000, 200000, 4000000, 200000 };
        uint32_t       bitfieldOffset = MAX_SHADOW_COUNT;

        gGradientsData[0].mGradientKeyframeCount = 2;
        gGradientsData[0].mGradientKeyframes[0] = 0.f;
        gGradientsData[0].mGradientKeyframes[1] = 1.f;
        gGradientsData[0].mGradientColors[0] = packUnorm4x8(float4(1.0f, 0.76f, 0.35f, 1.0f));
        gGradientsData[0].mGradientColors[1] = packUnorm4x8(float4(0.5f, 1.0f, 0.21f, 1.0f));

        ParticleSet* firefliesSet = &pParticleSets[0];
        firefliesSet->AlivePeriod = pack2Floats(0.7f, 0.1f);
        firefliesSet->CurlOffsetInfluence = uint2(pack2Floats(0.0f, 0.0f), pack2Floats(0.0f, 0.5f));
        firefliesSet->CurlPanScale = uint2(pack2Floats(0.0f, 0.0f), pack2Floats(0.0f, 1.0f));
        firefliesSet->Color = packUnorm4x8(float4(0, 0, 0, 1.0f));
        firefliesSet->GradientIdxAndFade = uint(packUnorm4x8(float4(0.f, 0.f, 0.1f, 0.9f))); // gradient 0 idx
        firefliesSet->LightPulseAndOffset = pack2Floats(1.0f, 0.2f);
        firefliesSet->WindInfluenceLightRadius = pack2Floats(0.5f, 0.5f);
        firefliesSet->MinAndMaxSize = pack2Floats(0.01f, 0.02f);
        firefliesSet->MinMaxInitialAge = pack2Floats(5.0f, 10.0f);
        firefliesSet->MinMaxStartSpeed = pack2Floats(0.05f, 1.0f);
        firefliesSet->ParticleSetBitfield = PARTICLE_BITFIELD_TYPE_FIREFLIES | PARTICLE_BITFIELD_APPLY_WIND |
                                            PARTICLE_BITFIELD_LIGHTING_MODE_LIGHT | PARTICLE_BITFIELD_APPLY_CURL;
        firefliesSet->ParticlesPerSecond = 1000.0f;
        firefliesSet->Position = uint2(pack2Floats(1.48f, 6.50f), pack2Floats(5.31f, 8.5f));
        firefliesSet->SpawnVolumeAndType = uint2(pack2Floats(10.25f, 4.88f), pack2Floats(8.0f, PARTICLE_SPAWN_VOLUME_TYPE_BOX));
        firefliesSet->StartIdx = bitfieldOffset;
        firefliesSet->TextureIndices = (3 << 16) | 3;
        firefliesSet->VelocityStretchAndMaxSpeed = pack2Floats(3.0f, 0.5f);
        firefliesSet->StartVelocity = uint2(pack2Floats(0.0f, 0.5f), pack2Floats(0.0f, 1.0f));
        firefliesSet->Rotation = uint2(pack2Floats(0.0f, 0.0f), pack2Floats(0.0f, 1.0f));
        bitfieldOffset = MAX_SHADOW_COUNT + MAX_LIGHT_COUNT;

        ParticleSet* rainSet = &pParticleSets[1];
        rainSet->ParticleSetBitfield = PARTICLE_BITFIELD_COLLIDE_WITH_SCENE | PARTICLE_BITFIELD_TYPE_RAIN | PARTICLE_BITFIELD_APPLY_WIND;
        rainSet->Color = packUnorm4x8(float4(0.8f, 0.8f, 1.0f, 0.7f));
        rainSet->GradientIdxAndFade = uint(packUnorm4x8(float4(1.0f, 0.f, 0.f, 1.f))); // gradient -1 idx
        rainSet->MinMaxInitialAge = pack2Floats(6.0f, 6.0f);
        rainSet->ParticlesPerSecond = maxParticles[1] / 6.0f;
        rainSet->MinAndMaxSize = pack2Floats(0.002f, 0.0025f);
        rainSet->VelocityStretchAndMaxSpeed = pack2Floats(1.0f, 3.5f);
        rainSet->TextureIndices = (3 << 16) | 1;
        rainSet->AnimationTiles = (8 << 16) | 4;
        rainSet->StartIdx = bitfieldOffset;
        rainSet->AlivePeriod = pack2Floats(0.0f, 0.3f);
        rainSet->MinMaxStartSpeed = pack2Floats(0.0f, 0.4f);
        rainSet->SplashSizeAnimationSpeed = pack2Floats(0.064f, 6.0f);
        rainSet->WindInfluenceLightRadius = pack2Floats(1.0f, 0.0f);
        bitfieldOffset += maxParticles[1];

        pParticleSets[2] = pParticleSets[1];
        rainSet = &pParticleSets[2];
        rainSet->ParticlesPerSecond = maxParticles[2] / 6.0f;
        rainSet->AlivePeriod = pack2Floats(0.3f, 0.7f);
        rainSet->StartIdx = bitfieldOffset;
        bitfieldOffset += maxParticles[2];

        pParticleSets[3] = pParticleSets[1];
        rainSet = &pParticleSets[3];
        rainSet->ParticlesPerSecond = maxParticles[3] / 6.0f;
        rainSet->AlivePeriod = pack2Floats(0.0f, 0.4f);
        rainSet->StartIdx = bitfieldOffset;

        memset((void*)pBitfields, 0, sizeof(uint32_t) * gMaxParticlesCount);
        bitfieldOffset = MAX_SHADOW_COUNT;
        for (uint32_t i = 0; i < 4; i++)
        {
            for (uint32_t j = bitfieldOffset; j < bitfieldOffset + maxParticles[i]; j++)
            {
                pBitfields[j] = PARTICLE_BITFIELD_REQUIRES_INIT | i;
            }
            bitfieldOffset += maxParticles[i];
        }
    }
#endif

    Package* LoadGeometry()
    {
        HiresTimer sceneLoadTimer;
        initHiresTimer(&sceneLoadTimer);

        PackageLoadDesc packageLoadDesc = {};
        if (gUsingTextureAtlasFallback)
        {
            packageLoadDesc.packageName = "SanMiguelPak.fallback.buny";
        }
        else
        {
            packageLoadDesc.packageName = "SanMiguelPak.buny";
        }
        packageLoadDesc.loadGeoData = false;
        packageLoadDesc.loadTexData = true;
        packageLoadDesc.pGeometryBuffer = NULL;
        packageLoadDesc.pGeometryBufferLayout = NULL;
        if (!gRayTracingSupported)
            packageLoadDesc.geometryLoadFlags = GEOMETRY_LOAD_FLAG_SHADOWED; // To compute CPU clusters
        else
            packageLoadDesc.geometryLoadFlags = GEOMETRY_LOAD_FLAG_SHADOWED | GEOMETRY_LOAD_FLAG_RAYTRACING_INPUT;
        packageLoadDesc.pOnGeometryLoaded = NULL;
        packageLoadDesc.pOnGeometryLoadedUserData = NULL;
        packageLoadDesc.createAtlas = gUsingTextureAtlasFallback;
        packageLoadDesc.ppOutPackage = &pPackage;
        if (!addResourcesFromPackage(&packageLoadDesc, gNullTextureResource))
        {
            LOGF(LogLevel::eERROR, "Failed to load package.");
            return NULL;
        }

        LOGF(LogLevel::eINFO, "Load scene : %f ms", getHiresTimerUSec(&sceneLoadTimer, true) / 1000.0f);

        const uint32_t    sceneGeoIndex = 0;
        GeometryLoadDesc* pLoadDesc = &pPackage->pGeoData[sceneGeoIndex];
        pLoadDesc->ppGeometry = &pGeom;
        pLoadDesc->ppGeometryData = &pGeoData;
        SyncToken waitToken = {};
        addResource(pLoadDesc, &waitToken);
#if defined(ENABLE_RTGI)
        if (gRayTracingSupported)
        {
            // SPD Atomic
            {
                uint32_t       zero = 0;
                BufferLoadDesc bufferDesc = {};
                bufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_RW_BUFFER | DESCRIPTOR_TYPE_BUFFER;
                bufferDesc.mDesc.mElementCount = 1;
                bufferDesc.mDesc.mStructStride = sizeof(uint32_t);
                bufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
                bufferDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
                bufferDesc.mDesc.mSize = sizeof(uint32_t);
                bufferDesc.mDesc.pName = "SPDAtomic";
                bufferDesc.mDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
                bufferDesc.pData = &zero;
                bufferDesc.ppBuffer = &pAtomicSPD;
                addResource(&bufferDesc, &waitToken);
            }
            // Ray Count
            {
                uint32_t       zero2[2] = { 0, 0 };
                BufferLoadDesc bufferDesc = {};
                bufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_RW_BUFFER | DESCRIPTOR_TYPE_BUFFER;
                bufferDesc.mDesc.mElementCount = 2;
                bufferDesc.mDesc.mStructStride = sizeof(uint32_t);
                bufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
                bufferDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
                bufferDesc.mDesc.mSize = sizeof(uint32_t) * 2;
                bufferDesc.mDesc.pName = "RayCount";
                bufferDesc.mDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
                bufferDesc.pData = zero2;
                bufferDesc.ppBuffer = &pRayCount;
                addResource(&bufferDesc, &waitToken);
            }
            // Dispatch Args
            {
                BufferLoadDesc bufferDesc = {};
                bufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_RW_BUFFER | DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_INDIRECT_BUFFER;
                bufferDesc.mDesc.mElementCount = 3;
                bufferDesc.mDesc.mStructStride = sizeof(uint32_t);
                bufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
                bufferDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_NONE;
                bufferDesc.mDesc.mStartState = RESOURCE_STATE_INDIRECT_ARGUMENT;
                bufferDesc.mDesc.mSize = sizeof(uint32_t) * 3;
                bufferDesc.mDesc.pName = "DispatchArgs";
                bufferDesc.pData = NULL;
                bufferDesc.ppBuffer = &pDispatchArgs;
                addResource(&bufferDesc, NULL);
            }
        }
#endif
        waitForToken(&waitToken);

        gMeshCount = pPackage->pTextureMetadata->mMeshCount;
        gTextureCount = pPackage->pTextureMetadata->mTextureCount;

        pVBMeshInstances = (VBMeshInstance*)tf_calloc(gMeshCount, sizeof(VBMeshInstance));

        waitForAllResourceLoads();

        gAllTexturesCount = gMeshCount * TEXTURES_PER_MESH;

        addTriangleFilteringBuffers();
#if defined(ENABLE_RTGI)
        if (gRayTracingSupported)
        {
            addGIResources();
            /************************************************************************/
            // 02 Creation Acceleration Structure
            /************************************************************************/
            AccelerationStructureDesc         asDesc = {};
            AccelerationStructureGeometryDesc geomDescs[1024] = {};

            for (uint32_t i = 0; i < pPackage->pTextureMetadata->mMeshCount; i++)
            {
                IndirectDrawIndexArguments& drawArg = pGeom->pDrawArgs[i];

                geomDescs[i].mFlags = ACCELERATION_STRUCTURE_GEOMETRY_FLAG_OPAQUE;
                geomDescs[i].pVertexBuffer = pGeom->pVertexBuffers[0];
                geomDescs[i].mVertexCount = (uint32_t)pGeom->mVertexCount;
                geomDescs[i].mVertexStride = pGeom->mVertexStrides[0];
                geomDescs[i].mVertexFormat = TinyImageFormat_R32G32B32_SFLOAT;
                geomDescs[i].pIndexBuffer = pGeom->pIndexBuffer;
                geomDescs[i].mIndexCount = drawArg.mIndexCount;
                geomDescs[i].mIndexOffset = drawArg.mStartIndex * sizeof(uint32_t);
                geomDescs[i].mIndexType = INDEX_TYPE_UINT32;
            }

            asDesc.mBottom.mDescCount = pGeom->mDrawArgCount;
            asDesc.mBottom.pGeometryDescs = geomDescs;
            asDesc.mType = ACCELERATION_STRUCTURE_TYPE_BOTTOM;
            asDesc.mFlags = ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
            addAccelerationStructure(pRaytracing, &asDesc, &pSanMiguelBLAS);

            // The transformation matrices for the instances
            mat4 modelMat = mat4::scale(vec3(SCENE_SCALE));

            // Construct descriptions for Acceleration Structures Instances
            AccelerationStructureInstanceDesc instanceDesc = {};
            instanceDesc.mFlags = ACCELERATION_STRUCTURE_INSTANCE_FLAG_NONE;
            instanceDesc.mInstanceContributionToHitGroupIndex = 0;
            instanceDesc.mInstanceID = 0;
            instanceDesc.mInstanceMask = 1;
            memcpy(instanceDesc.mTransform, &modelMat, sizeof(float[12]));
            instanceDesc.pBottomAS = pSanMiguelBLAS;

            asDesc = {};
            asDesc.mType = ACCELERATION_STRUCTURE_TYPE_TOP;
            asDesc.mFlags = ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
            asDesc.mTop.mDescCount = 1;
            asDesc.mTop.pInstanceDescs = &instanceDesc;
            addAccelerationStructure(pRaytracing, &asDesc, &pSceneTLAS);

            GpuCmdRingElement elem = getNextGpuCmdRingElement(&gGraphicsCmdRing, true, 1);
            resetCmdPool(pRenderer, elem.pCmdPool);

            // Build Acceleration Structures
            RaytracingBuildASDesc buildASDesc = {};
            buildASDesc.pAccelerationStructure = pSanMiguelBLAS;
            buildASDesc.mIssueRWBarrier = true;
            beginCmd(elem.pCmds[0]);
            cmdBuildAccelerationStructure(elem.pCmds[0], pRaytracing, &buildASDesc);

            buildASDesc = {};
            buildASDesc.pAccelerationStructure = pSceneTLAS;
            cmdBuildAccelerationStructure(elem.pCmds[0], pRaytracing, &buildASDesc);

            endCmd(elem.pCmds[0]);

            QueueSubmitDesc submitDesc = {};
            submitDesc.mCmdCount = 1;
            submitDesc.ppCmds = elem.pCmds;
            submitDesc.pSignalFence = elem.pFence;
            submitDesc.mSubmitDone = true;
            queueSubmit(pGraphicsQueue, &submitDesc);
            waitForFences(pRenderer, 1, &elem.pFence);

            removeAccelerationStructureScratch(pRaytracing, pSanMiguelBLAS);
            removeAccelerationStructureScratch(pRaytracing, pSceneTLAS);
        }
#endif

        removeResource(pGeoData);

        return pPackage;
    }

    void Exit()
    {
#ifdef REMOTE_SERVER
        exitStreamServer();
#endif

#ifdef REMOTE_SERVER
        tf_free(pTexturePaths);
#endif

        exitScreenshotCapturer();

#ifdef REMOTE_SERVER
        exitGizmoSystem();
#endif

#if defined(REMOTE_SERVER)
        gPixelPuzzle.Exit();
#endif

        exitCamera(pCamera);

        tf_free(gCameraPathData);
        tf_free(gExportedCameraPositions);
        tf_free(gExportedCameraRotationsXYZ);

        removeTriangleFilteringBuffers();
#if defined(ENABLE_RTGI)
        if (gRayTracingSupported)
            removeGIResources();
#endif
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
        removeResource(pCurlNoise);
        removeResource(pPointLights);
        removeResource(pGradientsVertexBuffer);
        for (uint32_t i = 0; i < gIESTextureCount; i++)
        {
            if (ppIESTextures[i])
                removeResource(ppIESTextures[i]);
        }
        removeResource(pTextureSpecularMap);
        removeResource(pTextureIrradianceMap);
        removeResource(pTextureBRDFIntegrationMap);
        removeResource(pShadedCubemap);
        for (uint32_t i = 0; i < SPECULAR_MIPS; i++)
        {
            removeResource(pUniformBufferSpecularConfig[i]);
        }
        for (uint32_t i = 0; i < CUBE_FACE_SIZE; ++i)
        {
            removeResource(pFaceVBUniformBuffers[i]);
        }
        removeRenderTarget(pRenderer, pEnvCubeColor);
        removeRenderTarget(pRenderer, pEnvCubeNormal);
        removeRenderTarget(pRenderer, pEnvCubeDepth);

        // Volumetric resources
        removeVolumetricResources();

        exitGpuProfiler(gGraphicsProfileToken);
        exitGpuProfiler(gComputeProfileToken);
        exitProfiler();

        exitUserInterface();
        exitFontSystem();

        /************************************************************************/
        // Remove loaded scene
        /************************************************************************/

        removeResource(gNullTextureResource);

        // Destroy scene buffers
#if defined(FORGE_DEBUG) && !defined(AUTOMATED_TESTING)
        bdestroy(&gParticleStatsText);
#endif
        removeResource(pGeom);
        tf_free(pVBMeshInstances);

        tf_free(pDefaultParticleSets);
        tf_free(pDefaultBitfields);

        removeResourcesFromPackage(pPackage);

        /************************************************************************/
        /************************************************************************/
        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            exitSemaphore(pRenderer, pImageAcquiredSemaphore[i]);
        }
        exitSemaphore(pRenderer, pPresentSemaphore);

        exitGpuCmdRing(pRenderer, &gGraphicsCmdRing);
        exitGpuCmdRing(pRenderer, &gComputeCmdRing);
        exitQueue(pRenderer, pGraphicsQueue);
        exitQueue(pRenderer, pComputeQueue);

#if defined(ENABLE_RTGI)
        if (gRayTracingSupported)
        {
            removeAccelerationStructure(pRaytracing, pSceneTLAS);
            removeAccelerationStructure(pRaytracing, pSanMiguelBLAS);
        }
#endif
        removeSampler(pRenderer, pSamplerBilinearClampMipless);
        removeSampler(pRenderer, pSamplerTrilinearAniso);
        removeSampler(pRenderer, pSamplerBilinear);
        removeSampler(pRenderer, pSamplerPointClamp);
        removeSampler(pRenderer, pSamplerBilinearClamp);
        removeSampler(pRenderer, pPointClampBorderSampler);
        removeSampler(pRenderer, pSamplerBilinearRepeat);

        exitVisibilityBuffer(pVisibilityBuffer);
        exitRootSignature(pRenderer);
        exitResourceLoaderInterface(pRenderer);
#if defined(ENABLE_RTGI)
        if (gRayTracingSupported)
            exitRaytracing(pRenderer, pRaytracing);
#endif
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
            loadProfilerUI(mSettings.mWidth, mSettings.mHeight);

            // Setup the UI components
            gWindowDesc = {};
            gWindowDesc.mStartPos = vec2(mSettings.mWidth * 0.01f, mSettings.mHeight * 0.2f);
            gWindowDesc.mStartSize = vec2(600, 600);
            gWindowDesc.pWindowTitle = GetName();
            gWindowDesc.mFlags = UI_WINDOW_TITLE | UI_WINDOW_SCALABLE | UI_WINDOW_MOVABLE | UI_WINDOW_MINIMIZABLE | UI_WINDOW_BORDER;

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

            luaVarDesc.pLabel = "Run Exported Animation";
            luaVarDesc.mWidgetType = WIDGET_TYPE_CHECKBOX;
            luaVarDesc.pBool = &gRunExportedAnimation;
            luaRegisterWidgetVariable(&luaVarDesc);

            luaVarDesc.pLabel = "Cinematic Camera walking: Speed";
            luaVarDesc.mWidgetType = WIDGET_TYPE_SLIDER_FLOAT;
            luaVarDesc.pFloat = &gCameraWalkingSpeed;
            luaRegisterWidgetVariable(&luaVarDesc);

            luaVarDesc.pLabel = "Enable async compute";
            luaVarDesc.mWidgetType = WIDGET_TYPE_CHECKBOX;
            luaVarDesc.pBool = &gAsyncComputeEnabled;
            luaRegisterWidgetVariable(&luaVarDesc);
#if defined(ENABLE_RTGI)
            if (gRayTracingSupported)
            {
                luaVarDesc.pLabel = "Draw Debug Targets";
                luaVarDesc.pBool = &gDrawDebugTargets;
                luaRegisterWidgetVariable(&luaVarDesc);
                luaVarDesc.pLabel = "Enable GI";
                luaVarDesc.pBool = &gGIEnabled;
                luaRegisterWidgetVariable(&luaVarDesc);
                luaVarDesc.pLabel = "Indirect Point Lights";
                luaVarDesc.pBool = &gIndirectPointLights;
                luaRegisterWidgetVariable(&luaVarDesc);
                {
                    luaVarDesc.mWidgetType = WIDGET_TYPE_DROPDOWN;
                    luaVarDesc.pLabel = "Trace size";
                    luaVarDesc.pUint = (uint32_t*)&gTraceSize;
                    luaRegisterWidgetVariable(&luaVarDesc);
                }

                luaVarDesc.mWidgetType = WIDGET_TYPE_CHECKBOX;
                luaVarDesc.pLabel = "Composite indirect only";
                luaVarDesc.pBool = &gDebugGIComposite;
                luaRegisterWidgetVariable(&luaVarDesc);
                luaVarDesc.pLabel = "Radiance hash";
                luaVarDesc.pBool = &gRadianceHashEnabled;
                luaRegisterWidgetVariable(&luaVarDesc);
                luaVarDesc.pLabel = "Second Bounce";
                luaVarDesc.pBool = &gSecondBounceEnabled;
                luaRegisterWidgetVariable(&luaVarDesc);
                luaVarDesc.pLabel = "Reservoir resampling";
                luaVarDesc.pBool = &gResampleEnabled;
                luaRegisterWidgetVariable(&luaVarDesc);
                luaVarDesc.pLabel = "Composite Specular GI";
                luaVarDesc.pBool = &gCompositeSpecular;
                luaRegisterWidgetVariable(&luaVarDesc);
                luaVarDesc.pLabel = "Post blur";
                luaVarDesc.pBool = &gPostBlur;
                luaRegisterWidgetVariable(&luaVarDesc);
            }
#endif
            luaVarDesc.pLabel = "Use Environment Diffuse";
            luaVarDesc.mWidgetType = WIDGET_TYPE_CHECKBOX;
            luaVarDesc.pBool = &gUseEnvironmentDiffuse;
            luaRegisterWidgetVariable(&luaVarDesc);

            luaVarDesc.pLabel = "Use Environment Specular";
            luaVarDesc.mWidgetType = WIDGET_TYPE_CHECKBOX;
            luaVarDesc.pBool = &gUseEnvironmentSpecular;
            luaRegisterWidgetVariable(&luaVarDesc);

            if (!addSwapChain())
                return false;
            addRenderTargets();
#if defined(ENABLE_RTGI)
            if (gRayTracingSupported)
            {
                addGIResourcesScreenSize();
                setupDebugTexturesWindow();
            }
#endif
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

        prepareDescriptorSets();

        if (pReloadDesc->mType & (RELOAD_TYPE_SHADER | RELOAD_TYPE_RENDERTARGET))
        {
            addPipelines();
        }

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
        particleDesc.pRainTopDownMap = pTopDownDepth->pTexture;
        particleDesc.pShadowMap = pRenderTargetShadow->pTexture;
        particleDesc.pCurlNoiseTexture = pCurlNoise;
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
        particleDesc.mTopDownMapIndex = SRT_RES_IDX(SrtData, Persistent, gRainTopDownMap);
        particleDesc.mParticlesDataBufferIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gParticlesDataBufferRW);
        particleDesc.mTransparencyListIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gTransparencyListRW);
        particleDesc.mBitfieldBufferIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gBitfieldBufferRW);
        particleDesc.mParticleSetBufferIndex = SRT_RES_IDX(SrtData, Persistent, gParticleSetsBuffer);
        particleDesc.mParticlesToRasterizeIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gParticlesToRasterizeRW);
        particleDesc.mTransparencyListHeadsIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gTransparencyListHeadsRW);
        particleDesc.mParticleRenderIndirectDataIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gParticleRenderIndirectDataRW);
        particleDesc.mStatsBufferIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gParticleStatsBufferRW);
        particleDesc.mShadowMapIndex = SRT_RES_IDX(SrtData, Persistent, gShadowMap);
        particleDesc.mShadedSceneIndex = SRT_RES_IDX(SrtData, Persistent, gShadedScene);
        particleDesc.mCurlNoiseIndex = SRT_RES_IDX(ParticleSrtData, PerBatch, gCurlNoiseRW);

        particleDesc.pParticleRenderPipeline = pParticleRenderPipeline;
        particleDesc.pParticleSimulatePipeline = pParticleSimulatePipeline;

        initParticleSystem(&particleDesc);

        precomputeCurl();
        markGradientTextureObsolete();

        UserInterfaceLoadDesc uiLoad = {};
        uiLoad.mColorFormat = pSwapChain->ppRenderTargets[0]->mFormat;
        uiLoad.mWidth = mSettings.mWidth;
        uiLoad.mHeight = mSettings.mHeight;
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

        gizmoSetTransform(pGizmo, &gGizmoPosition, &gGizmoRotation, &gGizmoBound);
        gizmoSetTransform(pGizmoBoundSpawn, &gGizmoPositionSpawn, &gGizmoRotationSpawn, &gGizmoBoundSpawn);
        gizmoSetTransform(pGizmoBoundVisibility, &gGizmoPositionVisibility, &gGizmoRotationVisibility, &gGizmoBoundVisibility);
#endif
        return true;
    }

    void Unload(ReloadDesc* pReloadDesc)
    {
        waitQueueIdle(pGraphicsQueue);
        waitQueueIdle(pComputeQueue);

#ifdef REMOTE_SERVER
        exitStreamServer();
#endif
        exitParticleSystem();

        unloadFontSystem(pReloadDesc->mType);
        unloadUserInterface(pReloadDesc->mType);

#if defined(REMOTE_SERVER)
        removeGizmo(pGizmoGrid);
        removeGizmo(pGizmoBoundVisibility);
        removeGizmo(pGizmoBoundSpawn);
        removeGizmo(pGizmo);
        unloadGizmoSystem(pReloadDesc->mType);
#endif

        if (pReloadDesc->mType & (RELOAD_TYPE_SHADER | RELOAD_TYPE_RENDERTARGET))
        {
            removePipelines();
        }

        if (pReloadDesc->mType & (RELOAD_TYPE_RESIZE | RELOAD_TYPE_RENDERTARGET))
        {
            removeRenderTargets();

            removeResource(pLightClusters);
            removeResource(pLightClustersCount);
            removeResource(pTransparencyListBuffer);
            removeResource(pTransparencyListHeadBuffer);
#if defined(ENABLE_RTGI)
            if (gRayTracingSupported)
                removeGIResourcesScreenSize();
#endif
            removeSwapChain(pRenderer, pSwapChain);

            unloadProfilerUI();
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

            uiCheckbox("Show Interface (F2)", &gShowUI);

            uiCheckbox("Enable async compute", &gAsyncComputeEnabled);

            uiLayoutAutoRows(1);
            uiCheckbox("Enable day cycle", &gEnableDayNightCycle);
            if (UI_WIDGET_IS_VISIBLE(uiCollapsingHeaderBegin("Sun controls", true)))
            {
                uiSliderFloat2(&gSunControl, float2(-PI), float2(PI), float2(0.001f));
                uiLayoutAutoRows(2);
                uiLabel("Day cycle speed", ALIGN_LEFT);
                uiSliderFloat(&gDayNightCycleSpeed, 0.0f, 1.0f, 0.01f);

                uiLabel("Exported Camera Script:", ALIGN_LEFT);
                gSelectedCameraScript =
                    UI_WIDGET_GET_SELECTED(uiDropdown(gCameraScriptStr, TF_ARRAY_COUNT(gCameraScriptStr), gSelectedCameraScript));
                uiLayoutAutoRows(1);
                uiCheckbox("Cinematic Camera walking", &gCameraWalking);
                uiCheckbox("Run exported animation", &gRunExportedAnimation);
                uiLayoutAutoRows(2);
                uiLabel("Cinematic Camera walking: Speed", ALIGN_LEFT);
                uiSliderFloat(&gCameraWalkingSpeed, 0.0f, 20.0f, 0.01f);

                uiCollapsingHeaderEnd();
            }

            if (UI_WIDGET_IS_VISIBLE(uiCollapsingHeaderBegin("Volumetric fog", true)))
            {
                uiLayoutAutoRows(1);
                uiCheckbox("Enable Volumetric Fog", &gEnableVolumetricFog);
                uiCheckbox("Separate Material Pass", &gSeparateGatherMaterialPass);
                uiCheckbox("Temporal filtering", &gUseTemporalFiltering);
                uiCheckbox("Use history count", &gUseHistoryCount);

                if (UI_WIDGET_IS_VISIBLE(uiCollapsingHeaderBegin("Lighting", true)))
                {
                    uiLayoutAutoRows(1);
                    uiCheckbox("Turn Lighting", &gUseLighting);
                    uiCheckbox("Sample Light Cluster", &gSampleLightCluster);
                    uiCheckbox("Sample GI", &gSampleGI);
                    uiLayoutAutoRows(2);
                    uiLabel("GI Strength", ALIGN_LEFT);
                    uiSliderFloat(&gVolumetricGiStrength, 0.0f, 10.0f, 0.01f);
                    uiLabel("Ambient Strength", ALIGN_LEFT);
                    uiSliderFloat(&gAmbientStrength, 0.0f, 1.0f, 0.01f);
                    uiLabel("Light Leaking Offset", ALIGN_LEFT);
                    uiSliderFloat(&gHaltonOffset, -3.0f, 3.0f, 0.01f);
                    uiCollapsingHeaderEnd();
                }

                if (UI_WIDGET_IS_VISIBLE(uiCollapsingHeaderBegin("Noise generation", true)))
                {
                    uiLayoutAutoRows(2);
                    uiCheckbox("Use tileable noise", &gUseTileableNoise);
                    uiCheckbox("World Space Dither", &gUseWorldSpaceDither);
                    uiLabel("Sampling Mode", ALIGN_LEFT);
                    gVolumetricFilteringMode = UI_WIDGET_GET_SELECTED(
                        uiDropdown(gVolumetricFogSamplingStr, TF_ARRAY_COUNT(gVolumetricFogSamplingStr), gVolumetricFilteringMode));
                    uiLabel("Noise Seed", ALIGN_LEFT);
                    uiSliderFloat(&gNoiseSeed, 0.0f, 100.0f, 0.01f);
                    uiLabel("Noise Strength", ALIGN_LEFT);
                    uiSliderFloat(&gNoiseStrength, 0.0f, 10.0f, 0.01f);
                    uiLabel("Noise offset", ALIGN_LEFT);
                    uiSliderFloat(&gNoiseOffset, 0.0f, 1000.0f, 0.01f);
                    uiLabel("Noise speed", ALIGN_LEFT);
                    uiSliderFloat(&gNoiseSpeed, 0.0f, 1.0f, 0.001f);
                    uiLabel("Dither strength", ALIGN_LEFT);
                    uiSliderFloat(&gVolumetricDitherStrength, 0.0f, 5.0f, 0.001f);
                    uiLabel("Dither distance", ALIGN_LEFT);
                    uiSliderFloat(&gVolumetricDitherDistance, 0.0f, 40.0f, 0.1f);

                    uiCollapsingHeaderEnd();
                }

                if (UI_WIDGET_IS_VISIBLE(uiCollapsingHeaderBegin("HeightFog fog", true)))
                {
                    uiLayoutAutoRows(2);
                    uiLabel("Height fog height", ALIGN_LEFT);
                    uiSliderFloat(&gHeightFogHeight, -10.0f, 30.0f, 0.01f);

                    uiLayoutAutoRows(4);
                    uiLabel("Height fog color", ALIGN_LEFT);
                    uiSliderFloat3(&gHeightFogMaterial.scattering.getXYZ(), float3(0.0f, 0.0f, 0.0f), float3(1.0f, 1.0f, 1.0f),
                                   float3(0.01f, 0.01f, 0.01f));

                    uiLayoutAutoRows(2);
                    uiLabel("Height fog extinction", ALIGN_LEFT);
                    uiSliderFloat(&gHeightFogMaterial.extinction, 0.0f, 1.0f, 0.01f);

                    uiLabel("Height fog density", ALIGN_LEFT);
                    uiSliderFloat(&gHeightFogMaterial.density, 0.0f, 1.0f, 0.01f);

                    uiLabel("Height fog noise scale", ALIGN_LEFT);
                    uiSliderFloat(&gHeightFogMaterial.noiseScale, 0.0f, 300.0f, 0.01f);

                    uiLabel("Height fog noise strength", ALIGN_LEFT);
                    uiSliderFloat(&gHeightFogMaterial.noiseStrength, 0.0f, 3.0f, 0.01f);

                    // unused
                    // uiLabel("Height Fog Phase", ALIGN_LEFT);
                    // uiSliderFloat(&gHeightFogMaterial.phase, 0.0f, 1.0f, 0.01f);

                    uiCollapsingHeaderEnd();
                }

                if (UI_WIDGET_IS_VISIBLE(uiCollapsingHeaderBegin("Lowlying Fog", true)))
                {
                    uiLayoutAutoRows(2);
                    uiLabel("Low lying fog height", ALIGN_LEFT);
                    uiSliderFloat(&gLowLyingHeight, -10.0f, 10.0f, 0.01f);

                    uiLabel("Low lying fallOff", ALIGN_LEFT);
                    uiSliderFloat(&gLowLyingHeightFallOff, 0.0f, 1.0f, 0.01f);

                    uiLayoutAutoRows(4);
                    uiLabel("Low lying fog color", ALIGN_LEFT);
                    uiSliderFloat3(&gLowLyingFogMaterial.scattering.getXYZ(), float3(0.0f, 0.0f, 0.0f), float3(1.0f, 1.0f, 1.0f),
                                   float3(0.01f, 0.01f, 0.01f));

                    uiLayoutAutoRows(2);
                    uiLabel("Low lying extinction", ALIGN_LEFT);
                    uiSliderFloat(&gLowLyingFogMaterial.extinction, 0.0f, 1.0f, 0.01f);

                    uiLabel("Low lying density", ALIGN_LEFT);
                    uiSliderFloat(&gLowLyingFogMaterial.density, 0.0f, 1.0f, 0.01f);

                    uiLabel("Low lying noise scale", ALIGN_LEFT);
                    uiSliderFloat(&gLowLyingFogMaterial.noiseScale, 0.0f, 300.0f, 0.01f);

                    uiLabel("Low lying noise strength", ALIGN_LEFT);
                    uiSliderFloat(&gLowLyingFogMaterial.noiseStrength, 0.0f, 1.0f, 0.01f);

                    // unused
                    // uiLabel("Low lying Phase", ALIGN_LEFT);
                    // uiSliderFloat(&gLowLyingFogMaterial.phase, 0.0f, 1.0f, 0.01f);

                    uiLabel("Low lying gradient start", ALIGN_LEFT);
                    uiSliderFloat(&gLowLyingGradientStart, -10.0f, 10.0f, 0.01f);

                    uiLabel("Low lying gradient length", ALIGN_LEFT);
                    uiSliderFloat(&gLowLyingGradientLength, 0.0f, 5.0f, 0.01f);

                    uiLabel("Low lying gradient strength", ALIGN_LEFT);
                    uiSliderFloat(&gLowLyingGradientStrength, 0.0f, 20.0f, 0.01f);
                    uiCollapsingHeaderEnd();
                }

                uiCollapsingHeaderEnd();
            }

            if (UI_WIDGET_IS_VISIBLE(uiCollapsingHeaderBegin("Wind controls", true)))
            {
                uiLayoutAutoRows(2);
                uiLabel("Wind Condition", ALIGN_LEFT);
                uiSliderUint(&gWindCondition, 0, WIND_COUNT - 1, 1);
                uiLayoutAutoRows(3);
                uiLabel("Wind Direction", ALIGN_LEFT);
                uiSliderFloat2(&gWindDirection, float2(-1.0f), float2(1.0f), float2(0.1f));
                uiLayoutAutoRows(3);
                uiLabel("Wind Gust Period", ALIGN_LEFT);
                uiSliderFloat(&gWindGustPeriodMin, 0.0f, 120.0f, 0.1f);
                uiSliderFloat(&gWindGustPeriodMax, 0.0f, 120.0f, 0.1f);
                uiLayoutAutoRows(3);
                uiLabel("Wind Gust Duration", ALIGN_LEFT);
                uiSliderFloat(&gWindGustDurationMin, 0.0f, 120.0f, 0.1f);
                uiSliderFloat(&gWindGustDurationMax, 0.0f, 120.0f, 0.1f);
                uiLayoutAutoRows(2);
                uiLabel("Wind Gust Base Speed Increase", ALIGN_LEFT);
                uiSliderFloat(&gWindGustBaseIncrease, 0.0f, 113.5f, 0.1f); // 113.5 m/s is the fastest recorded wind.

                uiLayoutAutoRows(1);
                uiCheckbox("Turbulence(3D Simplex Noise)", &gSimplexNoiseTurbulence);

                uiLayoutAutoRows(1);
                uiCheckbox("Randomize Wind Direction", &gRandomizeWind);
                uiLayoutAutoRows(2);
                uiLabel("Redirect Duration", ALIGN_LEFT);
                uiSliderFloat(&gWindDirectionTimeToChange, 0.0f, 120.0f, 1.0f);
                uiLayoutAutoRows(2);
                uiLabel("Max Rotation Change", ALIGN_LEFT);
                uiSliderFloat(&gWindDirectionMaxChangePerDurationDeg, 0.0f, 360.0f, 1.0f);
                uiLayoutAutoRows(3);
                uiLabel("Wind Change Period", ALIGN_LEFT);
                uiSliderFloat(&gWindDirectionDurationMin, 0.0f, 120.0f, 1.0f);
                uiSliderFloat(&gWindDirectionDurationMax, 0.0f, 120.0f, 1.0f);

                uiCollapsingHeaderEnd();
            }

            uiLayoutAutoRows(2);
            uiCheckbox("Use Environment Diffuse", &gUseEnvironmentDiffuse);
            uiCheckbox("Use Environment Specular", &gUseEnvironmentSpecular);

#if defined(ENABLE_RTGI)
            if (gRayTracingSupported)
            {
                uiLayoutAutoRows(1);
                uiCheckbox("Enable GI", &gGIEnabled);
                if (UI_WIDGET_IS_VISIBLE(uiCollapsingHeaderBegin("GI controls", true)))
                {
                    uiCheckbox("Draw Debug Targets", &gDrawDebugTargets);
                    uiCheckbox("Composite Debug GI", &gDebugGIComposite);
                    uiCheckbox("Indirect Point Lights", &gIndirectPointLights);
                    {
                        static const char* traceSizeNames[] = { "Full", "Half", "Quarter" };
                        uiLayoutAutoRows(2);
                        uiLabel("Trace size", ALIGN_LEFT);
                        uint32_t traceSize = UI_WIDGET_GET_SELECTED(uiDropdown(traceSizeNames, 3, gTraceSize));
                        if (traceSize != (uint32_t)gTraceSize)
                        {
                            gTraceSize = (TraceSize)traceSize;

                            ReloadDesc reloadDescriptor;
                            reloadDescriptor.mType = RELOAD_TYPE_RESIZE;
                            requestReload(&reloadDescriptor);
                        }

                        uiCheckbox("Radiance hash", &gRadianceHashEnabled);
                        uiCheckbox("Second Bounce", &gSecondBounceEnabled);
                        uiCheckbox("Reservoir resampling", &gResampleEnabled);
                        uiCheckbox("Composite Specular GI", &gCompositeSpecular);
                        uiCheckbox("Post blur", &gPostBlur);
                    }

                    uiCollapsingHeaderEnd();
                }
            }
#endif
        }
        uiEndWidgetWindow();

#if defined(ENABLE_RTGI)
        // Debug Textures Scale
        if (gDrawDebugTargets && gRayTracingSupported)
        {
            if (UI_WINDOW_IS_VISIBLE(uiBeginWidgetWindow(&gDebugTexturesWindowDesc)))
            {
                // Need to call this to live update the debug texture
                uiForceReferesh();
                static float2 screenSize = { (float)pRenderTargetVBPass->mWidth, (float)pRenderTargetVBPass->mHeight };
                static float2 texSize = screenSize * gDebugTextureScale;

                if (gPrevDebugTextureScale != gDebugTextureScale)
                {
                    screenSize = { (float)pRenderTargetVBPass->mWidth, (float)pRenderTargetVBPass->mHeight };
                    texSize = screenSize * gDebugTextureScale;
                    gPrevDebugTextureScale = gDebugTextureScale;
                }

                uiLayoutSpaceBegin(LAYOUT_STATIC, texSize.y, 1);
                uiLayoutSpacePush(vec2(0, 0), texSize);
                uiDebugTexture(pRenderTargetDebugGI->pTexture, texSize);
                uiLayoutSpaceEnd();
                uiLayoutAutoRows(2);
                uiLabel("Texture Scale", ALIGN_LEFT);
                uiSliderFloat(&gDebugTextureScale, 0.0f, 0.9f, 0.01f);
            }
            uiEndWidgetWindow();
        }
#endif
    }

    void Update(float deltaTime)
    {
        // Make screenshot testing deterministic and simulate at a stable 60 FPS
#if defined(AUTOMATED_TESTING) && !defined(REMOTE_SERVER)
        deltaTime = 0.016f;
        if (gCurrTime >= 10.0f)
        {
            gParticlesLoaded = true;
        }
        if (gCurrTime >= 11.0f)
        {
            gSunControl.x = 2.0f;
        }
        if (gCurrTime >= 15.0f)
        {
            gFirefliesLoaded = true;
        }
#endif

#if defined(REMOTE_SERVER)
        gPixelPuzzle.setCameraPreset(gCameraPreset);
        gPixelPuzzle.Update(deltaTime);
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
            if (inputGetValue(0, CUSTOM_TOGGLE_INTERFACE))
            {
                gShowUI = !gShowUI;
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

                    gCameraWalking = remoteCameraInput.mToggleCameraWalking;
                    if (!gCameraWalking)
                    {
                        gCameraPreset.camMotion = remoteCameraInput.camMotion;
                        gCameraPreset.camInputMapping = remoteCameraInput.camInputMapping;
                        gCameraPreset.camSettings = remoteCameraInput.camSettings;
                        gCameraPreset.postFXSettings = remoteCameraInput.postFXSettings;
                        gCameraPreset.startLookAt = remoteCameraInput.startLookAt;
                        gCameraPreset.startPosition = remoteCameraInput.startPosition;
                        pCamera->setCameraPreset(gCameraPreset);
                    }
                }
            }

            if (streamServerReceiveData(REMOTE_STREAM_DATA_TYPE_TEXTURES, pTexturePaths, MAX_PARTICLE_TEXTURES_COUNT * FS_MAX_PATH))
            {
                // This message is only received once, when the client connects
                waitQueueIdle(pGraphicsQueue);
                TextureLoadDesc particleTexLoad = {};
                particleTexLoad.mCreationFlag = TEXTURE_CREATION_FLAG_SRGB;

                for (uint32_t i = 0; i < PARTICLE_TEXTURES_COUNT; i++)
                {
                    if (ppParticleTextures[i])
                        removeResource(ppParticleTextures[i]);
                }
                gParticleTextureCount = 0;

                char* texturePath = pTexturePaths;
                while (strlen(texturePath) > 0 && gParticleTextureCount < MAX_PARTICLE_TEXTURES_COUNT)
                {
                    particleTexLoad.pFileName = texturePath;
                    particleTexLoad.ppTexture = &ppParticleTextures[gParticleTextureCount++];
                    addResource(&particleTexLoad, NULL);

                    texturePath += strlen(texturePath) + 1;
                }
                waitForAllResourceLoads();

                DescriptorData params = {};
                params.mIndex = SRT_RES_IDX(SrtData, Persistent, ParticleTextures);
                params.ppTextures = ppParticleTextures;
                params.mCount = gParticleTextureCount;
                updateDescriptorSet(pRenderer, 0, pDescriptorSetPersistent, 1, &params);
            }

            if (streamServerReceiveData(REMOTE_STREAM_DATA_TYPE_SCENE_LIGHTING, &gRemoteSceneLighting, sizeof(RemoteSceneLighting)))
            {
                gRemoteSceneLightingChanged = gFrameCount;
            }
            if (streamServerReceiveBuffer(REMOTE_STREAM_BUFFER_TYPE_POINT_LIGHTS, pPointLights, false))
            {
                gPointLightDataChanged = gFrameCount;
            }
            if (gFrameCount - gRemoteSceneLightingChanged < gDataBufferCount || gFrameCount - gPointLightDataChanged < gDataBufferCount)
            {
                PerFrameConstantsData* localLightingData = &gPerFrame[gFrameCount % gDataBufferCount].gPerFrameUniformData;
                for (uint32_t i = 0; i < DAY_CYCLE_KEY_FRAME_COUNT; i++)
                {
                    localLightingData->indirectLightingColors[i] = gRemoteSceneLighting.mIndirectLightColors[i];
                    localLightingData->dayCycleKeyFrames[i / 4][i % 4] = gRemoteSceneLighting.mKeyFrames[i];
                }
                localLightingData->indirectLightIntensity = gRemoteSceneLighting.mIndirectLightIntensity;
                if (UnpackNumPointLightShadows(localLightingData->pointLightMiscDataPacked) < gRemoteSceneLighting.mNumPointLightShadows)
                {
                    gPointLightDataChanged = gFrameCount;
                }
                uint8_t dirtyPointLightField = gFrameCount - gPointLightDataChanged < gDataBufferCount
                                                   ? 0xff
                                                   : UnpackPointLightDirtyField(localLightingData->pointLightMiscDataPacked);
                localLightingData->pointLightMiscDataPacked = PackPointLightMiscData(
                    gRemoteSceneLighting.mNumPointLights, gRemoteSceneLighting.mNumPointLightShadows, dirtyPointLightField);

                gDayNightCycleSpeed = gRemoteSceneLighting.mDayNightCycleSpeed;
                gSunControl = gRemoteSceneLighting.mSunControl;
            }
            if (gFrameCount - gPointLightDataChanged >= gDataBufferCount && gFrameCount - gPointLightDataChanged < 2 * gDataBufferCount)
            {
                PerFrameConstantsData* localLightingData = &gPerFrame[gFrameCount % gDataBufferCount].gPerFrameUniformData;
                localLightingData->pointLightMiscDataPacked =
                    PackPointLightMiscData(gRemoteSceneLighting.mNumPointLights, gRemoteSceneLighting.mNumPointLightShadows, 0);
            }

            RemoteSceneEnvironment remoteEnvironmentData = {};
            if (streamServerReceiveData(REMOTE_STREAM_DATA_TYPE_SCENE_ENVIRONMENT, &remoteEnvironmentData, sizeof(RemoteSceneEnvironment)))
            {
                gWindCondition = remoteEnvironmentData.mWindCondition;
                gWindDirection = remoteEnvironmentData.mWindDirection;
                gWindGustPeriodMin = remoteEnvironmentData.mWindGustPeriodMin;
                gWindGustPeriodMax = remoteEnvironmentData.mWindGustPeriodMax;
                gWindGustDurationMin = remoteEnvironmentData.mWindGustDurationMin;
                gWindGustDurationMax = remoteEnvironmentData.mWindGustDurationMax;
                gWindGustBaseIncrease = remoteEnvironmentData.mWindGustBaseIncrease;

                gSimplexNoiseTurbulence = remoteEnvironmentData.mSimplexNoiseTurbulence;

                gRandomizeWind = remoteEnvironmentData.mRandomizeWind;
                gWindDirectionTimeToChange = remoteEnvironmentData.mWindDirectionTimeToChange;
                gWindDirectionMaxChangePerDurationDeg = remoteEnvironmentData.mWindDirectionMaxChangePerDurationDeg;
                gWindDirectionDurationMin = remoteEnvironmentData.mWindDirectionDurationMin;
                gWindDirectionDurationMax = remoteEnvironmentData.mWindDirectionDurationMax;
            }

            streamServerReceiveBuffer(REMOTE_STREAM_BUFFER_TYPE_PARTICLE_SETS, pParticleSetsBuffer, true);
            streamServerReceiveBuffer(REMOTE_STREAM_BUFFER_TYPE_PARTICLE_BITFIELDS, pParticleBitfields, true);
            streamServerReceiveBuffer(REMOTE_STREAM_BUFFER_TYPE_GRADIENTS, gGradientsData, sizeof(gGradientsData));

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

#if defined(REMOTE_SERVER)
            cinematicPostFx(currentCameraFrame);
#endif

            float3 newPos = (lerp((gCameraPathData[2 * currentCameraFrame]), (gCameraPathData[2 * (currentCameraFrame + 1)]), remind));
            pCamera->moveTo((newPos)*SCENE_SCALE);

            float3 newLookat =
                (lerp((gCameraPathData[2 * currentCameraFrame + 1]), (gCameraPathData[2 * (currentCameraFrame + 1) + 1]), remind));
            pCamera->lookAt((newLookat)*SCENE_SCALE);
        }

        // Blender animation
        if (gRunExportedAnimation != gPreviousRunExportedAnimation)
        {
            gCameraWalkingTime = 0;
            gCurrentMarkerIndex = 0;
            gPreviousRunExportedAnimation = gRunExportedAnimation;
            if (gRunExportedAnimation == true)
            {
                gShowUI = false;
                tf_free(gExportedCameraPositions);
                tf_free(gExportedCameraRotationsXYZ);
                loadCameraAnimation(gCameraScriptStr[gSelectedCameraScript], gExportedFrameCount, &gExportedCameraPositions,
                                    &gExportedCameraRotationsXYZ, gExportedMarkerCount, (ExportedAnimationMarker*)&gExportedMarkers);
                gExportedAnimationDuration = (float)gExportedFrameCount * gExportedFrameDuration;
            }
        }

        if (gRunExportedAnimation)
        {
            if (gExportedAnimationDuration - (gExportedFrameDuration * gCameraWalkingSpeed) <= gCameraWalkingTime)
            {
                gSelectedCameraScript = (gSelectedCameraScript + 1) % TF_ARRAY_COUNT(gCameraScriptStr);
                gCameraWalkingTime = 0.0f;
                gCurrentMarkerIndex = 0;
                tf_free(gExportedCameraPositions);
                tf_free(gExportedCameraRotationsXYZ);
                loadCameraAnimation(gCameraScriptStr[gSelectedCameraScript], gExportedFrameCount, &gExportedCameraPositions,
                                    &gExportedCameraRotationsXYZ, gExportedMarkerCount, (ExportedAnimationMarker*)&gExportedMarkers);
                gExportedAnimationDuration = (float)gExportedFrameCount * gExportedFrameDuration;
            }

            gCameraWalkingTime += deltaTime * gCameraWalkingSpeed;
            uint32_t currentCameraFrame = (uint32_t)(gCameraWalkingTime / gExportedFrameDuration);
            float    remind = gCameraWalkingTime - (float)currentCameraFrame * gExportedFrameDuration;

            if (gCurrentMarkerIndex < gExportedMarkerCount && gExportedMarkers[gCurrentMarkerIndex].frameIndex <= currentCameraFrame)
            {
                if (strcmp(gExportedMarkers[gCurrentMarkerIndex].markerName, "TimeOfDayStart") == 0)
                {
                    gEnableDayNightCycle = true;
                    gDayNightCycleSpeed = 0.61f;
                }
                if (strcmp(gExportedMarkers[gCurrentMarkerIndex].markerName, "TimeOfDayStop") == 0)
                {
                    gEnableDayNightCycle = false;
                }
                gCurrentMarkerIndex++;
            }

#if defined(REMOTE_SERVER) && defined(ANDROID)
            cinematicPostFx(currentCameraFrame);
#endif

            float3 newPos =
                (lerp((gExportedCameraPositions[currentCameraFrame]), (gExportedCameraPositions[currentCameraFrame + 1]), remind));
            // todo replace with quaternion lerp
            float3 newLookat =
                (lerp((gExportedCameraRotationsXYZ[currentCameraFrame]), (gExportedCameraRotationsXYZ[currentCameraFrame + 1]), remind));
            newLookat = newPos + newLookat;

            pCamera->moveTo(newPos);
            pCamera->lookAt(newLookat);
        }

        updateCameraProjection();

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

#if defined(ENABLE_RTGI)
            if (gRayTracingSupported)
            {
                BufferUpdateDesc bufferUpdate = { pGIConstants[frameIdx] };
                beginUpdateResource(&bufferUpdate);
                memcpy(bufferUpdate.pMappedData, &gUniformDataGI[frameIdx], sizeof(gUniformDataGI[frameIdx]));
                endUpdateResource(&bufferUpdate);
            }
#endif

            Cmd* graphicsCmd = graphicsElem.pCmds[0];
            beginCmd(graphicsCmd);
            cmdBeginGpuFrameProfile(graphicsCmd, gGraphicsProfileToken);
            cmdBindDescriptorSet(graphicsCmd, 0, pDescriptorSetPersistent);
            cmdBindDescriptorSet(graphicsCmd, frameIdx, pDescriptorSetPerFrame);

            // Prepare gradient data
            checkAndUpdateGradientBuffer(graphicsCmd, frameIdx);

            /************************/
            // Triangle filtering
            /************************/
            if (!gAsyncComputeEnabled)
            {
                triangleFilteringPass(graphicsCmd, frameIdx, gGraphicsProfileToken);
            }

            BufferBarrier bufBarriers[] = {
                { pTransparencyListBuffer, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
                { pTransparencyListHeadBuffer, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
            };
            cmdResourceBarrier(graphicsCmd, 2, bufBarriers, 0, NULL, 0, NULL);

            // Clear shadow collector
            cmdBindPipeline(graphicsCmd, pPipelineCleanTexture);
            cmdBindDescriptorSet(graphicsCmd, 0, pDescriptorSetVisibilityBufferShadePerBatch);
            cmdDispatch(graphicsCmd, (uint32_t)ceil((float)gAppResolution.x / TEXTURE_CLEAR_THREAD_COUNT),
                        (uint32_t)ceil((float)gAppResolution.y / TEXTURE_CLEAR_THREAD_COUNT), 1);

            /************************/
            // Draw Pass
            /************************/
            {
                const uint32_t      rtBarriersCount = 6;
                RenderTargetBarrier rtBarriers[rtBarriersCount] = {
                    { pScreenRenderTarget, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
                    { pDepthBuffer, RESOURCE_STATE_DEPTH_READ, RESOURCE_STATE_DEPTH_WRITE },
                    { pRenderTargetVBPass, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
                    { pRenderTargetShadow, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE },
                    { pDepthCube, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE },
                    { pTopDownDepth, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE }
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
                // PBR maps
                /***********************************/
                cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "Environment map");

                {
                    // Runs just once
                    drawVisibilityBufferCube(graphicsCmd, gGraphicsProfileToken);
                    // Runs every frame, TODO: make these async?
                    cmdBindDescriptorSet(graphicsCmd, frameIdx, pDescriptorSetPerFrame);

                    shadeCubemap(graphicsCmd, gGraphicsProfileToken);
                    computePBRMaps(graphicsCmd, gGraphicsProfileToken);
                }
                cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);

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
                    rtBarriers[5] = { pTopDownDepth, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE };

                    BufferBarrier bBarriers[5] = {
                        { pLightClustersCount, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
                        { pLightClusters, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
                        { pDepthBoundsBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS },
                        { pParticleBitfields, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
                        { pParticlesBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS }
                    };
                    cmdResourceBarrier(graphicsCmd, 5, bBarriers, 0, NULL, 6, rtBarriers);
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
#if defined(ENABLE_RTGI)
                if (gRayTracingSupported && gGIEnabled)
                {
                    computeGI(graphicsCmd);
                }
#endif
                /***********************************/
                // Volumetric rendering
                /***********************************/
                bool volumetricFogEnabled =
                    gEnableVolumetricFog && (gHeightFogMaterial.density > 0.0f || gLowLyingFogMaterial.density > 0.0f);
                if (volumetricFogEnabled)
                {
                    computeVolumetricScattering(graphicsCmd, gGraphicsProfileToken, frameIdx);
                }

                /***********************************/
                // VB shading
                /***********************************/
                cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "VB Shading Pass");
                {
                    drawVisibilityBufferShade(graphicsCmd);
                }
                cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);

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
                if (streamServerIsConnected() && !gCameraWalking)
                {
                    rtBarriers[0] = { pDepthBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE };
                    cmdResourceBarrier(graphicsCmd, 0, NULL, 0, NULL, 1, rtBarriers);

                    cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "Draw Gizmo Grid");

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
                acquireNextImage(pRenderer, pSwapChain, pImageAcquiredSemaphore[frameIdx], NULL, &presentIndex);
                uint32_t rtBarrierIdx = 0;
                rtBarriers[rtBarrierIdx++] = { pScreenRenderTarget, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
#if defined(REMOTE_SERVER)
                RenderTarget* finalTarget = pResolvedOITTarget;
                rtBarriers[rtBarrierIdx++] = { pResolvedOITTarget, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET };
#else
                RenderTarget* finalTarget = pSwapChain->ppRenderTargets[presentIndex];
                rtBarriers[rtBarrierIdx++] = { finalTarget, RESOURCE_STATE_PRESENT, RESOURCE_STATE_RENDER_TARGET };

#endif
                rtBarriers[rtBarrierIdx++] = { pDepthBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_READ };
                cmdResourceBarrier(graphicsCmd, 0, NULL, 0, NULL, rtBarrierIdx, rtBarriers);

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

#if defined(REMOTE_SERVER)
                if (streamServerIsConnected())
                {
                    /***********************************/
                    // PostFX
                    /***********************************/
                    cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "PostFX Pass");
                    {
                        RenderTargetBarrier preRTBarriers[] = {
                            { pResolvedOITTarget, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE },
                            { pDepthBuffer, RESOURCE_STATE_DEPTH_READ, RESOURCE_STATE_PIXEL_SHADER_RESOURCE }
                        };

                        cmdResourceBarrier(graphicsCmd, 0, NULL, 0, NULL, TF_ARRAY_COUNT(preRTBarriers), preRTBarriers);

                        gPixelPuzzle.Draw(graphicsCmd);

                        RenderTargetBarrier postRTBarriers[] = {
                            { pResolvedOITTarget, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
                            { pDepthBuffer, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_READ }
                        };

                        cmdResourceBarrier(graphicsCmd, 0, NULL, 0, NULL, TF_ARRAY_COUNT(postRTBarriers), postRTBarriers);
                    }
                    cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);

                    if (!gCameraWalking)
                    {
                        // Draw gizmo main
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
                    cmdBindDescriptorSet(graphicsCmd, 0, pDescriptorSetPersistent);
                    cmdBindDescriptorSet(graphicsCmd, frameIdx, pDescriptorSetPerFrame);
                    cmdDraw(graphicsCmd, 3, 0);
                    cmdBindRenderTargets(graphicsCmd, NULL);
#endif
                }

                /***********************************/
                // Draw UI
                /***********************************/
                if (gShowUI)
                {
                    cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "Draw UI");
                    drawGUI(graphicsCmd, finalTarget);
                    cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);
                }

                RenderTargetBarrier rtBarrier = { finalTarget, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PRESENT };
                cmdResourceBarrier(graphicsCmd, 0, NULL, 0, NULL, 1, &rtBarrier);

                cmdEndGpuFrameProfile(graphicsCmd, gGraphicsProfileToken);
                endCmd(graphicsCmd);

                FlushResourceUpdateDesc flushUpdateDesc = {};
                flushResourceUpdates(&flushUpdateDesc);

                Semaphore* waitSemaphores[] = { pImageAcquiredSemaphore[frameIdx], flushUpdateDesc.pOutSubmittedSemaphore,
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

        addVolumetricDescriptorSet();

#if defined(ENABLE_RTGI)
        if (gRayTracingSupported)
        {
            // Ray Tracing
            setDesc = SRT_SET_DESC_LARGE_RW(SrtRayTrace, PerBatch, 1, 0);
            addDescriptorSet(pRenderer, &setDesc, &pDescriptorRayTracePerBatch);
        }
#endif

#if defined(REMOTE_SERVER)
        gPixelPuzzle.addDescriptorSets();
#endif

        setDesc = SRT_SET_DESC(PBRSrtData, Persistent, 1, 0);
        addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetPBRPersistent);

        setDesc = SRT_SET_DESC(PBRSrtData, PerBatch, SPECULAR_MIPS, 0);
        addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetPBRPerBatch);

        setDesc = SRT_SET_DESC(SrtData, PerFrame, CUBE_FACE_SIZE, 0);
        addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetCubemapPerFrame);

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

        removeVolumetricDescriptorSet();

#if defined(ENABLE_RTGI)
        if (gRayTracingSupported)
            removeDescriptorSet(pRenderer, pDescriptorRayTracePerBatch);
#endif

#if defined(REMOTE_SERVER)
        gPixelPuzzle.removeDescriptorSets();
#endif
        removeDescriptorSet(pRenderer, pDescriptorSetPBRPersistent);
        removeDescriptorSet(pRenderer, pDescriptorSetPBRPerBatch);
        removeDescriptorSet(pRenderer, pDescriptorSetCubemapPerFrame);
    }

    void prepareDescriptorSets()
    {
        // Particle ranges
        DescriptorDataRange bitfieldLightRange = { 0, sizeof(uint) * MAX_LIGHT_COUNT, sizeof(uint) };
        DescriptorDataRange particleLightRange = { 0, sizeof(uint) * PARTICLE_DATA_STRIDE * MAX_LIGHT_COUNT, sizeof(uint) };

        // DescriptorDataRange bitfieldShadowRange = { 0, sizeof(uint) * MAX_SHADOW_COUNT, sizeof(uint) };
        DescriptorDataRange particleShadowRange = { 0, sizeof(uint) * PARTICLE_DATA_STRIDE * MAX_SHADOW_COUNT, sizeof(uint) };
        uint32_t            idx = 0;
        // Persistent descriptor set
        {
            DescriptorData persistentParams[48] = {};
            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gDownsampledDepthBuffer);
            persistentParams[idx++].ppTextures = &pRenderTargetDownsampleDepth->pTexture;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gBitfieldBuffer);
            persistentParams[idx].ppBuffers = &pParticleBitfields;
            persistentParams[idx++].pRanges = &bitfieldLightRange;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gDepthBuffer);
            persistentParams[idx++].ppTextures = &pDepthBuffer->pTexture;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gParticleSetsBuffer);
            persistentParams[idx++].ppBuffers = &pParticleSetsBuffer;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gVertexPositionBuffer);
            persistentParams[idx++].ppBuffers = &pGeom->pVertexBuffers[0];

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gIndexDataBuffer);
            persistentParams[idx++].ppBuffers = &pGeom->pIndexBuffer;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gMeshConstantsBuffer);
            persistentParams[idx++].ppBuffers = &pMeshConstantsBuffer;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gParticlesDataBuffer);
            persistentParams[idx].ppBuffers = &pParticlesBuffer;
            persistentParams[idx++].pRanges = &particleShadowRange;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gVertexTexCoordBuffer);
            persistentParams[idx++].ppBuffers = &pGeom->pVertexBuffers[1];

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gVBTex);
            persistentParams[idx++].ppTextures = &pRenderTargetVBPass->pTexture;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gVertexPositionBuffer);
            persistentParams[idx++].ppBuffers = &pGeom->pVertexBuffers[0];

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gVertexTexCoordBuffer);
            persistentParams[idx++].ppBuffers = &pGeom->pVertexBuffers[1];

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gVertexNormalBuffer);
            persistentParams[idx++].ppBuffers = &pGeom->pVertexBuffers[2];

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gShadowMap);
            persistentParams[idx++].ppTextures = &pRenderTargetShadow->pTexture;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gMeshConstantsBuffer);
            persistentParams[idx++].ppBuffers = &pMeshConstantsBuffer;

            if (gUsingTextureAtlasFallback)
            {
                persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gAtlasTextures);
                persistentParams[idx].mCount = (uint32_t)pPackage->mAtlasCount;
                persistentParams[idx++].ppTextures = pPackage->ppAtlasTextures;
            }
            else
            {
                persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gAllTextures);
                persistentParams[idx].mCount = (uint32_t)gAllTexturesCount;
                persistentParams[idx++].ppTextures = pPackage->ppAllTextures;
            }

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gLightClustersCount);
            persistentParams[idx++].ppBuffers = &pLightClustersCount;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gLightClusters);
            persistentParams[idx++].ppBuffers = &pLightClusters;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gDepthCube);
            persistentParams[idx++].ppTextures = &pDepthCube->pTexture;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gGradientsTexture);
            persistentParams[idx++].ppTextures = &pGradientsRT->pTexture;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gInputTexture);
            persistentParams[idx++].ppTextures = &pScreenRenderTarget->pTexture;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gTransparencyListHeads);
            persistentParams[idx++].ppBuffers = &pTransparencyListHeadBuffer;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gParticlesDataBuffer);
            persistentParams[idx].ppBuffers = &pParticlesBuffer;
            persistentParams[idx++].pRanges = &particleLightRange;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gTransparencyList);
            persistentParams[idx++].ppBuffers = &pTransparencyListBuffer;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gPointClampSampler);
            persistentParams[idx++].ppSamplers = &pSamplerPointClamp;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gTextureSampler);
            persistentParams[idx++].ppSamplers = &pSamplerBilinear;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gBilinearClampSampler);
            persistentParams[idx++].ppSamplers = &pSamplerBilinearClamp;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gBilinearRepeatSampler);
            persistentParams[idx++].ppSamplers = &pSamplerBilinearRepeat;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gBilinearClampMiplessSampler);
            persistentParams[idx++].ppSamplers = &pSamplerBilinearClampMipless;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gPerlinNoise);
            persistentParams[idx++].ppTextures = &pPerlinNoise;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gCurlNoise);
            persistentParams[idx++].ppTextures = &pCurlNoise;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gPointLightBuffer);
            persistentParams[idx++].ppBuffers = &pPointLights;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gIESTextures);
            persistentParams[idx].ppTextures = ppIESTextures;
            persistentParams[idx++].mCount = gIESTextureCount;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gBRDFIntegrationMap);
            persistentParams[idx++].ppTextures = &pTextureBRDFIntegrationMap;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gIrradianceMap);
            persistentParams[idx++].ppTextures = &pTextureIrradianceMap;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gSpecularMap);
            persistentParams[idx++].ppTextures = &pTextureSpecularMap;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gCubemapColor);
            persistentParams[idx++].ppTextures = &pEnvCubeColor->pTexture;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gCubemapDepth);
            persistentParams[idx++].ppTextures = &pEnvCubeDepth->pTexture;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gCubemapNormal);
            persistentParams[idx++].ppTextures = &pEnvCubeNormal->pTexture;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gShadedCubemap);
            persistentParams[idx++].ppTextures = &pShadedCubemap;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gShadedCubemapRW);
            persistentParams[idx++].ppTextures = &pShadedCubemap;

            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gVolumetricFogTexture);
            persistentParams[idx++].ppTextures = &pVolumetricScreenSpaceScatterTexture;

#if defined(ENABLE_RTGI)
            if (gRayTracingSupported)
            {
                persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gBlueNoise);
                persistentParams[idx++].ppTextures = &pBlueNoise;

                persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gRTGIResult);
                persistentParams[idx++].ppTextures = &FILTERED_RESULT;

                persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gProbeVolumesL0Read);
                persistentParams[idx].ppTextures = pProbeVolumesL0;
                persistentParams[idx++].mCount = CASCADE_COUNT;

                persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gProbeVolumesL1Read);
                persistentParams[idx].ppTextures = pProbeVolumesL1;
                persistentParams[idx++].mCount = CASCADE_L1_TEXTURES_COUNT;
            }
#endif

#if defined(REMOTE_SERVER)
            persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gBlitInput);
            persistentParams[idx++].ppTextures = &pResolvedOITTarget->pTexture;

            if (gUsingTextureAtlasFallback)
            {
                persistentParams[idx].mIndex = SRT_RES_IDX(SrtData, Persistent, gAtlasPlacementsBuffer);
                persistentParams[idx].mCount = 1;
                persistentParams[idx++].ppBuffers = &pPackage->pAtlasPlacementsBuffer;
            }
#endif
            updateDescriptorSet(pRenderer, 0, pDescriptorSetPersistent, idx, persistentParams);
        }
        idx = 0;
        // cluster lights bet batch set
        DescriptorData clusterLightsParams[5] = {};
        clusterLightsParams[idx].mIndex = SRT_RES_IDX(ClusterLightsSrtData, PerBatch, gLightClustersCountRW);
        clusterLightsParams[idx++].ppBuffers = &pLightClustersCount;

        clusterLightsParams[idx].mIndex = SRT_RES_IDX(ClusterLightsSrtData, PerBatch, gLightClustersRW);
        clusterLightsParams[idx++].ppBuffers = &pLightClusters;

        clusterLightsParams[idx].mIndex = SRT_RES_IDX(ClusterLightsSrtData, PerBatch, gDepthBoundsBufferRW);
        clusterLightsParams[idx++].ppBuffers = &pDepthBoundsBuffer;

#if defined(ENABLE_RTGI)
        if (gRayTracingSupported)
        {
            clusterLightsParams[idx].mIndex = SRT_RES_IDX(ClusterLightsSrtData, PerBatch, gLightGridCount);
            clusterLightsParams[idx++].ppBuffers = &pLightGridCount;

            clusterLightsParams[idx].mIndex = SRT_RES_IDX(ClusterLightsSrtData, PerBatch, gLightGrid);
            clusterLightsParams[idx++].ppBuffers = &pLightGrid;
        }
        else
        {
            // TODO: do a null resource of every type to bind where unneeded
            clusterLightsParams[idx].mIndex = SRT_RES_IDX(ClusterLightsSrtData, PerBatch, gLightGridCount);
            clusterLightsParams[idx++].ppBuffers = &pLightClustersCount;
        }
#endif
        updateDescriptorSet(pRenderer, 0, pDescriptorSetClusterLightsPerBatch, idx, clusterLightsParams);

        idx = 0;
        // visibility buffer shade
        DescriptorData visibilityBufferShadeParams[1] = {};
        visibilityBufferShadeParams[idx].mIndex = SRT_RES_IDX(SrtVisibilityBufferShadeData, PerBatch, gTransparencyListHeadsRW);
        visibilityBufferShadeParams[idx++].ppBuffers = &pTransparencyListHeadBuffer;
        updateDescriptorSet(pRenderer, 0, pDescriptorSetVisibilityBufferShadePerBatch, idx, visibilityBufferShadeParams);

        // per frame set
        DescriptorData perFrameParams[8] = {};
        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            idx = 0;
            perFrameParams[idx].mIndex = SRT_RES_IDX(SrtData, PerFrame, gFilteredIndexBuffer);
            perFrameParams[idx++].ppBuffers = &pVisibilityBuffer->ppFilteredIndexBuffer[VIEW_CAMERA];

            perFrameParams[idx].mIndex = SRT_RES_IDX(SrtData, PerFrame, gFilterDispatchGroupDataBuffer);
            perFrameParams[idx++].ppBuffers = &pVisibilityBuffer->ppFilterDispatchGroupDataBuffer[i];

            perFrameParams[idx].mIndex = SRT_RES_IDX(SrtData, PerFrame, gPerFrameConstants);
            perFrameParams[idx++].ppBuffers = &pPerFrameUniformBuffers[i];

            perFrameParams[idx].mIndex = SRT_RES_IDX(SrtData, PerFrame, gPerFrameVBConstants);
            perFrameParams[idx++].ppBuffers = &pPerFrameVBUniformBuffers[VB_UB_GRAPHICS][i];

            perFrameParams[idx].mIndex = SRT_RES_IDX(SrtData, PerFrame, gIndirectDataBuffer);
            perFrameParams[idx++].ppBuffers = &pVisibilityBuffer->ppIndirectDataBuffer[i];

            perFrameParams[idx].mIndex = SRT_RES_IDX(SrtData, PerFrame, gParticleConstantBuffer);
            perFrameParams[idx++].ppBuffers = &pParticleConstantBuffer[i];

            perFrameParams[idx].mIndex = SRT_RES_IDX(SrtData, PerFrame, gVBConstantBuffer);
            perFrameParams[idx++].ppBuffers = &pVisibilityBuffer->pVBConstantBuffer;
#if defined(ENABLE_RTGI)
            if (gRayTracingSupported)
            {
                perFrameParams[idx].mIndex = SRT_RES_IDX(SrtData, PerFrame, gGIUniformBuffer);
                perFrameParams[idx++].ppBuffers = &pGIConstants[i];
            }
#endif
            updateDescriptorSet(pRenderer, i, pDescriptorSetPerFrame, idx, perFrameParams);
        }

        // triangle filtering set
        DescriptorData triangleFilteringParams[4] = {};
        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            idx = 0;
            triangleFilteringParams[idx].mIndex = SRT_RES_IDX(TriangleFilteringSrtData, PerBatch, gFilteredIndexBufferRW);
            triangleFilteringParams[idx].mCount = NUM_CULLING_VIEWPORTS;
            triangleFilteringParams[idx++].ppBuffers = &pVisibilityBuffer->ppFilteredIndexBuffer[0];

            triangleFilteringParams[idx].mIndex = SRT_RES_IDX(TriangleFilteringSrtData, PerBatch, gIndirectDrawFilteringArgs);
            triangleFilteringParams[idx++].ppBuffers = &pVisibilityBuffer->ppIndirectDrawArgBuffer[i];

            triangleFilteringParams[idx].mIndex = SRT_RES_IDX(TriangleFilteringSrtData, PerBatch, gIndirectDataBufferRW);
            triangleFilteringParams[idx++].ppBuffers = &pVisibilityBuffer->ppIndirectDataBuffer[i];

            triangleFilteringParams[idx].mIndex = SRT_RES_IDX(TriangleFilteringSrtData, PerBatch, gIndirectDrawClearArgsRW);
            triangleFilteringParams[idx++].ppBuffers = &pVisibilityBuffer->ppIndirectDrawArgBuffer[i];

            updateDescriptorSet(pRenderer, i, pDescriptorSetTriangleFilteringPerBatch, idx, triangleFilteringParams);
        }

        DescriptorData perDrawParams[2] = {};
        /*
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
        */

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

        for (uint32_t i = 0; i < CUBE_FACE_SIZE; ++i)
        {
            perFrameParams[0] = {};
            perFrameParams[0].mIndex = SRT_RES_IDX(SrtData, PerFrame, gPerFrameVBConstants);
            perFrameParams[0].ppBuffers = &pFaceVBUniformBuffers[i];

            perFrameParams[1] = {};
            perFrameParams[1].mIndex = SRT_RES_IDX(SrtData, PerFrame, gIndirectDataBuffer);
            perFrameParams[1].ppBuffers = &pVisibilityBuffer->ppIndirectDataBuffer[0];

            updateDescriptorSet(pRenderer, i, pDescriptorSetCubemapPerFrame, 2, perFrameParams);
        }

        DescriptorData pbrParams[2] = {};
        pbrParams[0].mIndex = SRT_RES_IDX(PBRSrtData, PerBatch, gDestTextureIrradiance);
        pbrParams[0].ppTextures = &pTextureIrradianceMap;

        updateDescriptorSet(pRenderer, 0, pDescriptorSetPBRPerBatch, 1, pbrParams);

        for (uint32_t i = 0; i < SPECULAR_MIPS; i++)
        {
            pbrParams[0] = {};
            pbrParams[0].mIndex = SRT_RES_IDX(PBRSrtData, PerBatch, gDestTextureSpecular);
            pbrParams[0].ppTextures = &pTextureSpecularMap;
            pbrParams[0].mUAVMipSlice = (uint16_t)i;
            pbrParams[1].mIndex = SRT_RES_IDX(PBRSrtData, PerBatch, gSpecularConfig);
            pbrParams[1].ppBuffers = &pUniformBufferSpecularConfig[i];
            updateDescriptorSet(pRenderer, i, pDescriptorSetPBRPerBatch, 2, pbrParams);
        }

        prepareVolumetricDescriptorSet();

#if defined(ENABLE_RTGI)
        if (gRayTracingSupported)
        {
            idx = 0;
            // RTGI
            DescriptorData params[14] = {};

            params[idx].mIndex = SRT_RES_IDX(SrtRayTrace, PerBatch, gRtScene);
            params[idx++].ppAccelerationStructures = &pSceneTLAS;

            params[idx].mIndex = SRT_RES_IDX(SrtRayTrace, PerBatch, gHashKeys);
            params[idx++].ppBuffers = &pGPUHashKeys;

            params[idx].mIndex = SRT_RES_IDX(SrtRayTrace, PerBatch, gHashValues);
            params[idx++].ppBuffers = &pGPUHashValues;

            params[idx].mIndex = SRT_RES_IDX(SrtRayTrace, PerBatch, gAtomicSPD);
            params[idx++].ppBuffers = &pAtomicSPD;

            params[idx].mIndex = SRT_RES_IDX(SrtRayTrace, PerBatch, gRayCount);
            params[idx++].ppBuffers = &pRayCount;

            params[idx].mIndex = SRT_RES_IDX(SrtRayTrace, PerBatch, gDispatchArgs);
            params[idx++].ppBuffers = &pDispatchArgs;

            params[idx].mIndex = SRT_RES_IDX(SrtRayTrace, PerBatch, gIntermediates);
            params[idx].ppTextures = pIntermediateTexturesGI;
            params[idx++].mCount = INTERMEDIATE_TEXTURES_COUNT;

            params[idx].mIndex = SRT_RES_IDX(SrtRayTrace, PerBatch, gReservoirs);
            params[idx].ppTextures = pReservoirsGI;
            params[idx++].mCount = 2;

            params[idx].mIndex = SRT_RES_IDX(SrtRayTrace, PerBatch, gHistory);
            params[idx].ppTextures = pHistoryTextures;
            params[idx++].mCount = 2;

            params[idx].mIndex = SRT_RES_IDX(SrtRayTrace, PerBatch, gDepthHierarchy);
            params[idx].ppTextures = &pDepthHierarchy;
            params[idx++].mBindMipChain = true;

            params[idx].mIndex = SRT_RES_IDX(SrtRayTrace, PerBatch, gProbeVolumesL0);
            params[idx].ppTextures = pProbeVolumesL0;
            params[idx++].mCount = CASCADE_COUNT;

            params[idx].mIndex = SRT_RES_IDX(SrtRayTrace, PerBatch, gProbeVolumesL1);
            params[idx].ppTextures = pProbeVolumesL1;
            params[idx++].mCount = CASCADE_L1_TEXTURES_COUNT;

            params[idx].mIndex = SRT_RES_IDX(SrtRayTrace, PerBatch, gLightGridCount);
            params[idx++].ppBuffers = &pLightGridCount;

            params[idx].mIndex = SRT_RES_IDX(SrtRayTrace, PerBatch, gLightGrid);
            params[idx++].ppBuffers = &pLightGrid;

            updateDescriptorSet(pRenderer, 0, pDescriptorRayTracePerBatch, idx, params);
        }
#endif

#if defined(REMOTE_SERVER)
        gPixelPuzzle.prepareDescriptorSets(pResolvedOITTarget, pDepthBuffer, NULL);
#endif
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
        postProcRTDesc.mFlags |= TEXTURE_CREATION_FLAG_TEXTURE_COMPATABILITY;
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
        shadowRTDesc.mFlags |= TEXTURE_CREATION_FLAG_TEXTURE_COMPATABILITY;
        addRenderTarget(pRenderer, &shadowRTDesc, &pRenderTargetShadow);

        ESRAM_CURRENT_OFFSET(pRenderer, shadowOffsetESRAM);
        ESRAM_END_ALLOC(pRenderer);

        currentOffsetESRAM = max(shadowOffsetESRAM, currentOffsetESRAM);

        ESRAM_BEGIN_ALLOC(pRenderer, "Top down map", currentOffsetESRAM);

        shadowRTDesc.mWidth = TOP_DOWN_MAP_SIZE;
        shadowRTDesc.mHeight = TOP_DOWN_MAP_SIZE;
        shadowRTDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
        shadowRTDesc.pName = "Top Down Rain Map";
        shadowRTDesc.mFlags = TEXTURE_CREATION_FLAG_NONE;
        shadowRTDesc.mFlags |= TEXTURE_CREATION_FLAG_TEXTURE_COMPATABILITY;
        addRenderTarget(pRenderer, &shadowRTDesc, &pTopDownDepth);

        ESRAM_CURRENT_OFFSET(pRenderer, topDownESRam);
        ESRAM_END_ALLOC(pRenderer);

        currentOffsetESRAM = max(topDownESRam, currentOffsetESRAM);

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
        vbRTDesc.mFlags |= TEXTURE_CREATION_FLAG_DCC | TEXTURE_CREATION_FLAG_TEXTURE_COMPATABILITY;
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
        faceDesc.mFlags |= TEXTURE_CREATION_FLAG_TEXTURE_COMPATABILITY;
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
        downsampledDesc.mFlags |= TEXTURE_CREATION_FLAG_TEXTURE_COMPATABILITY;
        downsampledDesc.pName = "DownsampledDepth";
        addRenderTarget(pRenderer, &downsampledDesc, &pRenderTargetDownsampleDepth);

#if defined(REMOTE_SERVER)
        gPixelPuzzle.addRenderTargets(width, height, pResolvedOITTarget->mFormat, SAMPLE_COUNT_1);
#endif

        /************************************************************************/
        // Gradients Render Target
        /************************************************************************/
        const uint32_t gradientsWidth = 32;

        RenderTargetDesc gradientsDesc = {};
        gradientsDesc.pName = "GradientsRT";
        gradientsDesc.mArraySize = 1;
        gradientsDesc.mClearValue = { { 0.0f, 0.0f, 0.0f, 0.0f } };
        gradientsDesc.mDepth = 1;
        gradientsDesc.mMipLevels = 1;
        gradientsDesc.mDescriptors = DESCRIPTOR_TYPE_RW_TEXTURE | DESCRIPTOR_TYPE_TEXTURE;
        gradientsDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        gradientsDesc.mFormat = TinyImageFormat_R8G8B8A8_UNORM;
        gradientsDesc.mHeight = MAX_GRADIENTS_COUNT;
        gradientsDesc.mWidth = gradientsWidth;
        gradientsDesc.mSampleCount = SAMPLE_COUNT_1;
        gradientsDesc.mSampleQuality = 0;
        gradientsDesc.mFlags = TEXTURE_CREATION_FLAG_OWN_MEMORY_BIT;
        gradientsDesc.mFlags |= TEXTURE_CREATION_FLAG_TEXTURE_COMPATABILITY;
        addRenderTarget(pRenderer, &gradientsDesc, &pGradientsRT);
    }

    void removeRenderTargets()
    {
        removeRenderTarget(pRenderer, pGradientsRT);
        removeRenderTarget(pRenderer, pDepthBuffer);
        removeRenderTarget(pRenderer, pRenderTargetVBPass);
        removeRenderTarget(pRenderer, pRenderTargetShadow);
        removeRenderTarget(pRenderer, pScreenRenderTarget);
        removeRenderTarget(pRenderer, pDepthCube);
        removeRenderTarget(pRenderer, pRenderTargetDownsampleDepth);
        removeRenderTarget(pRenderer, pTopDownDepth);
#if defined(REMOTE_SERVER)
        removeRenderTarget(pRenderer, pResolvedOITTarget);
        gPixelPuzzle.removeRenderTargets();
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
        ShaderLoadDesc vbShadeRTGI = {};
        ShaderLoadDesc filterShadows = {};
        ShaderLoadDesc depthBounds = {};
        ShaderLoadDesc depthClusters = {};
        ShaderLoadDesc downsampleDepth = {};
        ShaderLoadDesc present = {};
        ShaderLoadDesc gradient = {};
        ShaderLoadDesc blit = {};

        ShaderLoadDesc irradianceShaderDesc = {};
        ShaderLoadDesc specularShaderDesc = {};

        ShaderLoadDesc cubemapOpaqueShaderDesc = {};
        ShaderLoadDesc cubemapAlphaShaderDesc = {};

        ShaderLoadDesc cubemapShadeShaderDesc = {};

        ShaderLoadDesc brdfIntegrationShaderDesc = {};

        shadowPass.mVert.pFileName = "shadow_pass.vert";
        shadowPass.mFrag.pFileName = "shadow_pass.frag";
        shadowPassAlpha.mVert.pFileName = "shadow_pass_alpha.vert";
        shadowPassAlpha.mFrag.pFileName = "shadow_pass_alpha.frag";

        if (gUsingTextureAtlasFallback)
        {
            shadowPassAlpha.mFrag.pFileName = "shadow_pass_alpha_atlas.frag";
        }

        vbPass.mVert.pFileName = gUsingPrimitiveIDFallback ? "visibilityBuffer_pass_primid.vert" : "visibilityBuffer_pass.vert";
        vbPass.mFrag.pFileName = gUsingPrimitiveIDFallback ? "visibilityBuffer_pass_primid.frag" : "visibilityBuffer_pass.frag";
        vbPassAlpha.mVert.pFileName =
            gUsingPrimitiveIDFallback ? "visibilityBuffer_pass_alpha_primid.vert" : "visibilityBuffer_pass_alpha.vert";
        vbPassAlpha.mFrag.pFileName =
            gUsingPrimitiveIDFallback ? "visibilityBuffer_pass_alpha_primid.frag" : "visibilityBuffer_pass_alpha.frag";

        if (gUsingTextureAtlasFallback)
        {
            vbPassAlpha.mFrag.pFileName =
                gUsingPrimitiveIDFallback ? "visibilityBuffer_pass_alpha_atlas_primid.frag" : "visibilityBuffer_pass_alpha_atlas.frag";
        }

        // Some vulkan driver doesn't generate glPrimitiveID without a geometry pass (steam deck as 03/30/2023)
        bool addGeometryPassThrough = gGpuSettings.mAddGeometryPassThrough;
        if (addGeometryPassThrough)
        {
            vbPass.mGeom.pFileName = "visibilityBuffer_pass.geom";
            vbPassAlpha.mGeom.pFileName = "visibilityBuffer_pass_alpha.geom";
        }

        vbShade.mVert.pFileName = "visibilityBuffer_shade.vert";

        const char* relaxed = gUseLocalGroupRelaxed ? "_relaxed" : "";
        const char* textureAtlasFallback = gUsingTextureAtlasFallback ? "_atlas" : "";
        char        shaderName[512], shaderNameRTGI[512];

        snprintf(shaderName, sizeof(shaderName), "visibilityBuffer_shade%s_SAMPLE_1%s.frag", textureAtlasFallback, relaxed);
        vbShade.mFrag.pFileName = shaderName;

        snprintf(shaderNameRTGI, sizeof(shaderNameRTGI), "visibilityBuffer_shade%s_SAMPLE_1%s_rtgi.frag", textureAtlasFallback, relaxed);
        vbShadeRTGI.mVert = vbShade.mVert;
        vbShadeRTGI.mFrag.pFileName = shaderNameRTGI;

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

        // Present shader
        gradient.mVert.pFileName = "gradient.vert";
        gradient.mFrag.pFileName = "gradient.frag";

        blit.mVert.pFileName = "fsq.vert";
        blit.mFrag.pFileName = "Blit.frag";

        irradianceShaderDesc.mComp.pFileName = "PBR_ComputeIrradianceMap.comp";
        specularShaderDesc.mComp.pFileName = "PBR_ComputeSpecularMap.comp";

        cubemapOpaqueShaderDesc.mFrag.pFileName = "CubemapBasePassOpaque.frag";
        cubemapOpaqueShaderDesc.mVert.pFileName = "CubemapBasePass.vert";

        cubemapAlphaShaderDesc.mFrag.pFileName = "CubemapBasePassAlpha.frag";
        cubemapAlphaShaderDesc.mVert.pFileName = "CubemapBasePass.vert";

        cubemapShadeShaderDesc.mComp.pFileName = "CubemapShade.comp";

        brdfIntegrationShaderDesc.mComp.pFileName = "PBR_BRDFIntegration.comp";

        addShader(pRenderer, &shadowPass, &pShaderShadowPass[GEOMSET_OPAQUE]);
        addShader(pRenderer, &shadowPassAlpha, &pShaderShadowPass[GEOMSET_ALPHA_CUTOUT]);
        addShader(pRenderer, &vbPass, &pShaderVisibilityBufferPass[GEOMSET_OPAQUE]);
        addShader(pRenderer, &vbPassAlpha, &pShaderVisibilityBufferPass[GEOMSET_ALPHA_CUTOUT]);
        addShader(pRenderer, &vbShade, &pShaderVisibilityBufferShade);
#if defined(ENABLE_RTGI)
        addShader(pRenderer, &vbShadeRTGI, &pShaderVisibilityBufferShadeRTGI);
#endif
        addShader(pRenderer, &clearBuffer, &pShaderClearBuffers);
        addShader(pRenderer, &triangleCulling, &pShaderTriangleFiltering);
        addShader(pRenderer, &clearLights, &pShaderClearLightClusters);
        addShader(pRenderer, &clusterLights, &pShaderClusterLights);
        addShader(pRenderer, &present, &pShaderPresent);
        addShader(pRenderer, &gradient, &pShaderGradient);
        addShader(pRenderer, &filterShadows, &pShaderFilterShadows);
        addShader(pRenderer, &clearTexture, &pShaderCleanTexture);
        addShader(pRenderer, &depthBounds, &pShaderComputeDepthBounds);
        addShader(pRenderer, &depthClusters, &pShaderComputeDepthCluster);
        addShader(pRenderer, &downsampleDepth, &pShaderDownsampleDepth);
        addShader(pRenderer, &blit, &pShaderBlit);
        addShader(pRenderer, &irradianceShaderDesc, &pShaderIrradiance);
        addShader(pRenderer, &specularShaderDesc, &pShaderSpecular);
        addShader(pRenderer, &cubemapShadeShaderDesc, &pShaderCubemapShade);
        addShader(pRenderer, &brdfIntegrationShaderDesc, &pShaderBRDFIntegration);
        addShader(pRenderer, &cubemapOpaqueShaderDesc, &pShaderCubemapPass[GEOMSET_OPAQUE]);
        addShader(pRenderer, &cubemapAlphaShaderDesc, &pShaderCubemapPass[GEOMSET_ALPHA_CUTOUT]);

        addVolumetricShaders();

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
#if defined(ENABLE_RTGI)
        if (gRayTracingSupported)
            addGIShaders();
#endif

#if defined(REMOTE_SERVER)
        gPixelPuzzle.addShaders();
#endif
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
        removeShader(pRenderer, pShaderGradient);
        removeShader(pRenderer, pShaderCleanTexture);
        removeShader(pRenderer, pShaderComputeDepthBounds);
        removeShader(pRenderer, pShaderComputeDepthCluster);
        removeShader(pRenderer, pShaderDownsampleDepth);
        removeShader(pRenderer, pShaderBlit);

        removeVolumetricShaders();

#if defined(ENABLE_RTGI)
        removeShader(pRenderer, pShaderVisibilityBufferShadeRTGI);
        if (gRayTracingSupported)
        {
            // Remove GI
            removeShader(pRenderer, pShaderLightGrid);
            removeShader(pRenderer, pShaderComputeGIInputs);
            removeShader(pRenderer, pShaderDebugGI);
            removeShader(pRenderer, pShaderSPD);
            removeShader(pRenderer, pShaderPreTrace);
            removeShader(pRenderer, pShaderDispatchArgs);
            removeShader(pRenderer, pShaderRayGen);
            removeShader(pRenderer, pShaderClearHash);
            removeShader(pRenderer, pShaderRadianceHash);
            removeShader(pRenderer, pShaderResolveRadianceHash);
            removeShader(pRenderer, pShaderTemporalResample);
            removeShader(pRenderer, pShaderResample);
            removeShader(pRenderer, pShaderPrefilter);
            removeShader(pRenderer, pShaderHistoryFix);
            removeShader(pRenderer, pShaderPostBlur[0]);
            removeShader(pRenderer, pShaderPostBlur[1]);

            for (uint32_t i = 0; i < CASCADE_COUNT; ++i)
                removeShader(pRenderer, pShaderTraceProbes[i]);
#if 0
            removeShader(pRenderer, pShaderShadeHits);
            removeShader(pRenderer, pShaderCopyDepth);
            removeShader(pRenderer, pShaderReprojectHits);
            removeShader(pRenderer, pShaderWritePrevCol);
#endif
        }
#endif

#if defined(REMOTE_SERVER)
        gPixelPuzzle.removeShaders();
#endif
        removeShader(pRenderer, pShaderIrradiance);
        removeShader(pRenderer, pShaderSpecular);
        removeShader(pRenderer, pShaderCubemapPass[GEOMSET_OPAQUE]);
        removeShader(pRenderer, pShaderCubemapPass[GEOMSET_ALPHA_CUTOUT]);
        removeShader(pRenderer, pShaderCubemapShade);
        removeShader(pRenderer, pShaderBRDFIntegration);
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
#if defined(ENABLE_RTGI)
        pipelineDesc.pName = "VB Shade RTGI";
        pipelineDesc.mGraphicsDesc.pShaderProgram = pShaderVisibilityBufferShadeRTGI;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineVisibilityBufferShadeSrgbRTGI);
#endif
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

        PIPELINE_LAYOUT_DESC(pipelineDesc, SRT_LAYOUT_DESC(SrtData, Persistent), SRT_LAYOUT_DESC(SrtData, PerFrame),
                             SRT_LAYOUT_DESC(PBRSrtData, PerBatch), NULL);
        pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
        pipelineDesc.mComputeDesc.pShaderProgram = pShaderIrradiance;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineIrradiance);

        pipelineDesc.mComputeDesc.pShaderProgram = pShaderSpecular;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineSpecular);

        pipelineDesc.mComputeDesc.pShaderProgram = pShaderCubemapShade;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineCubemapShade);

        pipelineDesc.mComputeDesc.pShaderProgram = pShaderBRDFIntegration;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineBRDFIntegration);

        // Cubemap rendering pipeline
        pipelineDesc.mType = PIPELINE_TYPE_GRAPHICS;
        GraphicsPipelineDesc& cubemapPassPipelineSettings = pipelineDesc.mGraphicsDesc;
        cubemapPassPipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
        cubemapPassPipelineSettings.mRenderTargetCount = 2;
        cubemapPassPipelineSettings.pDepthState = &depthStateDesc;

        TinyImageFormat colorFormats[2] = { pEnvCubeColor->mFormat, pEnvCubeNormal->mFormat };
        cubemapPassPipelineSettings.pColorFormats = colorFormats;

        cubemapPassPipelineSettings.mSampleCount = SAMPLE_COUNT_1;
        cubemapPassPipelineSettings.mSampleQuality = 0;
        cubemapPassPipelineSettings.mDepthStencilFormat = pEnvCubeDepth->mFormat;

        for (uint32_t i = 0; i < NUM_GEOMETRY_SETS; ++i)
        {
            cubemapPassPipelineSettings.pShaderProgram = pShaderCubemapPass[i];
            cubemapPassPipelineSettings.pRasterizerState =
                i == GEOMSET_ALPHA_CUTOUT ? &rasterizerStateCullNoneDesc : &rasterizerStateCullFrontDesc;

            pipelineDesc.pName = GEOMSET_OPAQUE == i ? "CubemapOpaque" : "CubemapAlphaTested";
            addPipeline(pRenderer, &pipelineDesc, &pPipelineCubemapPass[i]);
        }

        // particle pipelines
        PIPELINE_LAYOUT_DESC(pipelineDesc, SRT_LAYOUT_DESC(ParticleSrtData, Persistent), SRT_LAYOUT_DESC(ParticleSrtData, PerFrame),
                             SRT_LAYOUT_DESC(ParticleSrtData, PerBatch), NULL);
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

        addVolumetricPipeline();

#if defined(ENABLE_RTGI)
        if (gRayTracingSupported)
            addGIPipelines();
#endif

#if defined(REMOTE_SERVER)
        gPixelPuzzle.addPipelines();
#endif

        // gradient pipeline
        PIPELINE_LAYOUT_DESC(pipelineDesc, NULL, NULL, NULL, NULL);
        rasterizerStateCullNoneDesc = { CULL_MODE_NONE };
        depthStateDesc = {};
        depthStateDesc.mDepthTest = false;
        depthStateDesc.mDepthWrite = false;
        depthStateDesc.mDepthFunc = CMP_ALWAYS;

        VertexLayout vertexLayout{};
        vertexLayout.mBindingCount = 1;
        vertexLayout.mBindings[0].mStride = sizeof(GradientVertex);
        vertexLayout.mBindings[0].mRate = VERTEX_BINDING_RATE_VERTEX;
        vertexLayout.mAttribCount = 2;
        vertexLayout.mAttribs[0].mSemantic = SEMANTIC_POSITION;
        vertexLayout.mAttribs[0].mFormat = TinyImageFormat_R32G32B32A32_SFLOAT;
        vertexLayout.mAttribs[0].mBinding = 0;
        vertexLayout.mAttribs[0].mLocation = 0;
        vertexLayout.mAttribs[0].mOffset = 0;
        vertexLayout.mAttribs[1].mSemantic = SEMANTIC_COLOR;
        vertexLayout.mAttribs[1].mFormat = TinyImageFormat_R32G32B32A32_SFLOAT;
        vertexLayout.mAttribs[1].mBinding = 0;
        vertexLayout.mAttribs[1].mLocation = 1;
        vertexLayout.mAttribs[1].mOffset = sizeof(float4);

        pipelineDesc.mType = PIPELINE_TYPE_GRAPHICS;
        pipelineDesc.mGraphicsDesc.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
        pipelineDesc.mGraphicsDesc.mRenderTargetCount = 1;
        pipelineDesc.mGraphicsDesc.pColorFormats = &pGradientsRT->mFormat;
        pipelineDesc.mGraphicsDesc.pDepthState = NULL;
        pipelineDesc.mGraphicsDesc.pBlendState = NULL;
        pipelineDesc.mGraphicsDesc.pRasterizerState = &rasterizerStateCullNoneDesc;
        pipelineDesc.mGraphicsDesc.pShaderProgram = pParticleRenderShader;
        pipelineDesc.mGraphicsDesc.mDepthStencilFormat = TinyImageFormat_UNDEFINED;
        pipelineDesc.mGraphicsDesc.mSampleCount = SAMPLE_COUNT_1;
        pipelineDesc.mGraphicsDesc.mSampleQuality = pGradientsRT->mSampleQuality;
        pipelineDesc.mGraphicsDesc.pVertexLayout = &vertexLayout;
        pipelineDesc.mGraphicsDesc.pShaderProgram = pShaderGradient;
        addPipeline(pRenderer, &pipelineDesc, &pPipelineGradient);
    }

    void removePipelines()
    {
        removePipeline(pRenderer, pPipelineGradient);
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

        removeVolumetricPipeline();

#if defined(ENABLE_RTGI)
        removePipeline(pRenderer, pPipelineVisibilityBufferShadeSrgbRTGI);
        if (gRayTracingSupported)
        {
            // Remove GI Pipelines
            removePipeline(pRenderer, pPipelineDebugGI);
            removePipeline(pRenderer, pPipelineLightGrid);
            removePipeline(pRenderer, pPipelineComputeGIInputs);
            removePipeline(pRenderer, pPipelineSPD);
            removePipeline(pRenderer, pPipelineDispatchArgs);
            removePipeline(pRenderer, pPipelinePreTrace);
            removePipeline(pRenderer, pPipelineRayGen);
            removePipeline(pRenderer, pPipelineClearHash);
            removePipeline(pRenderer, pPipelineRadianceHash);
            removePipeline(pRenderer, pPipelineResolveRadianceHash);
            removePipeline(pRenderer, pPipelineTemporalResample);
            removePipeline(pRenderer, pPipelineResample);
            removePipeline(pRenderer, pPipelinePrefilter);
            removePipeline(pRenderer, pPipelineHistoryFix);
            removePipeline(pRenderer, pPipelinePostBlur[0]);
            removePipeline(pRenderer, pPipelinePostBlur[1]);

            for (uint32_t i = 0; i < CASCADE_COUNT; ++i)
                removePipeline(pRenderer, pPipelineTraceProbes[i]);
#if 0
            removePipeline(pRenderer, pPipelineReprojectHits);
            removePipeline(pRenderer, pPipelineShadeHits);
            removePipeline(pRenderer, pPipelineCopyDepth);
            removePipeline(pRenderer, pPipelineWritePrevCol);
#endif
        }
#endif

#if defined(REMOTE_SERVER)
        gPixelPuzzle.removePipelines();
#endif
        removePipeline(pRenderer, pPipelineIrradiance);
        removePipeline(pRenderer, pPipelineSpecular);
        removePipeline(pRenderer, pPipelineCubemapShade);
        removePipeline(pRenderer, pPipelineCubemapPass[GEOMSET_OPAQUE]);
        removePipeline(pRenderer, pPipelineCubemapPass[GEOMSET_ALPHA_CUTOUT]);
        removePipeline(pRenderer, pPipelineBRDFIntegration);
    }

    void addTriangleFilteringBuffers()
    {
        /************************************************************************/
        // Mesh constants
        /************************************************************************/
        uint32_t visibilityBufferFilteredIndexCount[NUM_GEOMETRY_SETS] = {};

        MeshConstants* meshConstants = (MeshConstants*)tf_malloc(gMeshCount * sizeof(MeshConstants));
        // Calculate mesh constants and filter containers
        for (uint32_t i = 0; i < gMeshCount; ++i)
        {
            uint16_t matFlag = pPackage->pTextureMetadata->pMaterialProps[i].mFlags;
            uint32_t geomSet = matFlag & (MATERIAL_FLAG_ALPHA_TESTED | MATERIAL_FLAG_TRANSPARENT) ? GEOMSET_ALPHA_CUTOUT : GEOMSET_OPAQUE;
            visibilityBufferFilteredIndexCount[geomSet] += (pGeom->pDrawArgs + i)->mIndexCount;
            pVBMeshInstances[i].mGeometrySet = geomSet;
            pVBMeshInstances[i].mMeshIndex = i;
            pVBMeshInstances[i].mTriangleCount = (pGeom->pDrawArgs + i)->mIndexCount / 3;
            pVBMeshInstances[i].mInstanceIndex = INSTANCE_INDEX_NONE;

            meshConstants[i].indexOffset = pGeom->pDrawArgs[i].mStartIndex;
            meshConstants[i].vertexOffset = pGeom->pDrawArgs[i].mVertexOffset;
            meshConstants[i].materialID_flags = ((matFlag & FLAG_MASK) << FLAG_LOW_BIT) | ((i & MATERIAL_ID_MASK) << MATERIAL_ID_LOW_BIT);
            meshConstants[i].specEmissiveStrength = pPackage->pTextureMetadata->pMaterialProps[i].mSpecEmissiveStrength;
            meshConstants[i].baseColor = pPackage->pTextureMetadata->pMaterialProps[i].mBaseColor;
        }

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
        meshConstantDesc.mDesc.mElementCount = (uint32_t)gMeshCount;
        meshConstantDesc.mDesc.mStructStride = sizeof(MeshConstants);
        meshConstantDesc.mDesc.mSize = meshConstantDesc.mDesc.mElementCount * meshConstantDesc.mDesc.mStructStride;
        meshConstantDesc.pData = meshConstants;
        meshConstantDesc.ppBuffer = &pMeshConstantsBuffer;
        meshConstantDesc.mDesc.pName = "Mesh Constant Desc";
        addResource(&meshConstantDesc, NULL);

        UpdateVBMeshFilterGroupsDesc updateVBMeshFilterGroupsDesc = {};
        updateVBMeshFilterGroupsDesc.mNumMeshInstance = (uint32_t)gMeshCount;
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

        ubDesc = {};
        ubDesc.mDesc.pName = "PerFaceVBConstants Uniform Buffer Desc";
        ubDesc.mDesc.mSize = sizeof(PerFrameVBConstantsData);
        ubDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        ubDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
        ubDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;

        CameraMatrix cubeProj = camMatPerspectiveReverseZ(degToRad(90), 1.0f, CAMERA_NEAR, CAMERA_FAR);

        PerFrameVBConstantsData data[CUBE_FACE_SIZE];
        for (uint32_t i = 0; i < CUBE_FACE_SIZE; ++i)
        {
            data[i] = {};
            mat4 cubeView = mat4::identity();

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

            cubeView = inverse(mat4::translation(ENV_MAP_ORIGIN) * cubeView);

            data[i].transform[VIEW_CAMERA].vp = camMatMulMat4(&cubeProj, &cubeView);
            data[i].transform[VIEW_CAMERA].invVP = camMatInverse(&data[i].transform[VIEW_CAMERA].vp);
            data[i].transform[VIEW_CAMERA].projection = cubeProj;
            data[i].transform[VIEW_CAMERA].mvp = data[i].transform[VIEW_CAMERA].vp;

            ubDesc.pData = &data[i];
            ubDesc.ppBuffer = &pFaceVBUniformBuffers[i];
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

    void updateCameraProjection()
    {
        const uint32_t width = gAppResolution.x;
        const uint32_t height = gAppResolution.y;
        const float    aspectRatioInv = (float)height / width;
#if defined(REMOTE_SERVER)
        const float horizontalFov = gPixelPuzzle.getHorizontalFOV();
#else
        const float horizontalFov = PI / 2.0f;
#endif
        CameraProjectionParameters params{};
        params.mAspectInverse = aspectRatioInv;
        params.mZFar = CAMERA_FAR;
        params.mZNear = CAMERA_NEAR;
        params.mFovxRadians = horizontalFov;
        pCamera->setProjectionParameters(params);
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
        mat4 vbCameraView = pCamera->getViewMatrix().mMatrices[MONO_CAMERA_VIEW_INDEX];

        float4      lightColor = float4(1.0f, 1.0f, 0.9f, 1.0f);
        float       timeOfTheDay = (gSunControl.x + PI) / (2 * PI);
        float       dayNightTransitionMultiplier = 1.f;
        // Since we basically turn off the light at sunset and sunrise to move the light direction,
        // the scene becomes very dark. To counter that, we increase indirect light.
        float       transitionAdjuster = 0.0f;
        const float maxTransitionAdjuster = 0.15f;
        const float sunsetBlendTime = 0.05f;
        const float sunriseBlendTime = 0.1f;
        float       dayNightSunControl = gSunControl.x;
        float       shadowControl;
        float       sunControlZeroToOne = (float)fmod(gSunControl.x + PI, PI) / PI;
        shadowControl = lerp(-PI / 2 + -PI / 4, -PI / 2 + PI / 4, abs(sunControlZeroToOne));
        // Move light for day / night cycle
#ifdef ENABLE_REMOTE_STREAMING
        if (gEnableDayNightCycle && (!streamServerIsConnected()))
#else
        if (gEnableDayNightCycle)
#endif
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
        if (timeOfTheDay > 0.5f - sunsetBlendTime && timeOfTheDay < 0.5f + sunsetBlendTime)
        {
            if (timeOfTheDay < 0.5)
            {
                dayNightTransitionMultiplier = (float)pow((abs(timeOfTheDay - 0.5f) / sunsetBlendTime), 0.6f);
                transitionAdjuster = lerp(0.0f, maxTransitionAdjuster, 1.0f - (0.5f - timeOfTheDay) / sunsetBlendTime);
            }
            else
            {
                dayNightTransitionMultiplier = (float)pow((abs(timeOfTheDay - 0.5f) / sunsetBlendTime), 4.f);
                transitionAdjuster = lerp(maxTransitionAdjuster, 0.0f, (timeOfTheDay - 0.5f) / sunsetBlendTime);
            }
        }
        if (timeOfTheDay > 1.f - sunriseBlendTime)
        {
            dayNightTransitionMultiplier = (float)pow((1.f - ((timeOfTheDay - (1.f - sunriseBlendTime)) / sunriseBlendTime)), 0.6f);
            transitionAdjuster = lerp(0.0f, maxTransitionAdjuster, 1.0f - (1.0f - timeOfTheDay) / sunriseBlendTime);
        }
        if (timeOfTheDay < sunriseBlendTime)
        {
            dayNightTransitionMultiplier = (float)pow(timeOfTheDay / sunriseBlendTime, 4.f);
            transitionAdjuster = lerp(maxTransitionAdjuster, 0.0f, timeOfTheDay / sunriseBlendTime);
        }
        lightColor *= dayNightTransitionMultiplier;

        // directional light rotation & translation
        mat4 rotation = mat4::rotationXY(dayNightSunControl, gSunControl.y);
        mat4 shadowRotatin = mat4::rotationXY(shadowControl, gSunControl.y);
        vec3 lightDir = normalize((inverse(rotation) * vec4(0, 0, 1, 0)).getXYZ());
        vec3 lightPos = vec3(0.0f, 9.0f, 0.0f);
        mat4 translation = mat4::translation(-lightPos);

        float frustumHalfSize = 18.0f;
        float moveStep = frustumHalfSize * 2.f / SHADOWMAP_SIZE;
        mat4  lightProj = mat4::orthographicLH_ReverseZ(-frustumHalfSize, frustumHalfSize, -frustumHalfSize, frustumHalfSize, -20.f, 30.0f);
        mat4  lightView = shadowRotatin * translation;

        // Improve shadow movement
        {
            vec4 originWorld = vec4(0.0f, 0.0f, 0.0f, 1.0f);
            vec4 originClip = shadowRotatin * originWorld;
            // Convert to texel space, snap, convert back
            originClip.x = originClip.x - (float)fmod(originClip.x, moveStep);
            originClip.y = originClip.y - (float)fmod(originClip.y, moveStep);
            originClip = inverse(lightView) * originClip;
            lightPos -= originClip.getXYZ();
            translation = mat4::translation(-lightPos);
            lightView = rotation * translation;
        }

        float2 twoOverRes = { 2.0f / float(width), 2.0f / float(height) };
        /************************************************************************/
        // Lighting data
        /************************************************************************/

        // return time of the day in normal value
        timeOfTheDay -= 18.f / 24.f;
        if (timeOfTheDay < 0.f)
        {
            timeOfTheDay = 1.f + timeOfTheDay;
        }

        RenderTarget* finalTarget = pSwapChain->ppRenderTargets[frameIdx];
        currentFrame->gPerFrameUniformData.camPos = (vec4(pCamera->getViewPosition()));
        currentFrame->gPerFrameUniformData.viewMat = transpose(vbCameraView);
        currentFrame->gPerFrameUniformData.invProj = inverse(cameraProj.mMatrices[MONO_CAMERA_VIEW_INDEX]);
        currentFrame->gPerFrameUniformData.lightDir = (vec4(lightDir));
        currentFrame->gPerFrameUniformData.timeOfDay = timeOfTheDay;
        currentFrame->gPerFrameUniformData.indirectLightIntensity = dayNightTransitionMultiplier;
        currentFrame->gPerFrameUniformData.indirectLightAdjuster = transitionAdjuster;

        currentFrame->gPerFrameUniformData.useEnvDiffuse = gUseEnvironmentDiffuse;
        currentFrame->gPerFrameUniformData.useEnvSpecular = gUseEnvironmentSpecular;
        // Since we're convolving temporally, we want to "start" our sample count correctly then go towards
        // an exponential moving average
        currentFrame->gPerFrameUniformData.convolutionAlpha = 1.f / ((float)min(gFrameCount, ENV_MAP_CONVOLUTION_FRAMES) + 1.f);

#if defined(ENABLE_REMOTE_STREAMING)
        if (!streamServerIsConnected())
        {
            gEnableDayNightCycle = false;
#endif
            currentFrame->gPerFrameUniformData.indirectLightingColors[0] = float4(0.41f, 0.41f, 0.32f, 1.0f);
            currentFrame->gPerFrameUniformData.indirectLightingColors[1] = float4(0.47f, 0.64f, 1.0f, 1.0f);
            currentFrame->gPerFrameUniformData.indirectLightingColors[2] = float4(0.7f, 0.81f, 0.95f, 1.0f);
            currentFrame->gPerFrameUniformData.indirectLightingColors[3] = float4(1.0f, 0.95f, 0.92f, 1.0f);
            currentFrame->gPerFrameUniformData.indirectLightingColors[4] = float4(0.8f, 0.78f, 0.66f, 1.0f);
            currentFrame->gPerFrameUniformData.indirectLightingColors[5] = float4(0.24f, 0.24f, 0.5f, 1.0f);

            currentFrame->gPerFrameUniformData.dayCycleKeyFrames[0][0] = 0.0f;
            currentFrame->gPerFrameUniformData.dayCycleKeyFrames[0][1] = 0.2f;
            currentFrame->gPerFrameUniformData.dayCycleKeyFrames[0][2] = 0.39f;
            currentFrame->gPerFrameUniformData.dayCycleKeyFrames[0][3] = 0.45f;
            currentFrame->gPerFrameUniformData.dayCycleKeyFrames[1][0] = 0.55f;
            currentFrame->gPerFrameUniformData.dayCycleKeyFrames[1][1] = 0.7f;
            currentFrame->gPerFrameUniformData.dayCycleKeyFrames[1][2] = 1.1f;
            currentFrame->gPerFrameUniformData.dayCycleKeyFrames[1][3] = 1.1f;
#if defined(ENABLE_REMOTE_STREAMING)
        }
#endif
        currentFrame->gPerFrameUniformData.twoOverRes = twoOverRes;
        currentFrame->gPerFrameUniformData.esmControl = gESMControl;
        currentFrame->gPerFrameUniformData.nearPlane = CAMERA_NEAR;
        currentFrame->gPerFrameUniformData.farPlane = CAMERA_FAR;
        currentFrame->gPerFrameUniformData.downSampleSize.x = pRenderTargetDownsampleDepth->mWidth;
        currentFrame->gPerFrameUniformData.downSampleSize.y = pRenderTargetDownsampleDepth->mHeight;
        currentFrame->gPerFrameUniformData.finalPresentSize.x = finalTarget->mWidth;
        currentFrame->gPerFrameUniformData.finalPresentSize.y = finalTarget->mHeight;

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
        currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].vp.mMatrices[MONO_CAMERA_VIEW_INDEX] = lightProj * lightView;
        currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].invVP =
            camMatInverse(&currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].vp);
        currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].projection.mMatrices[MONO_CAMERA_VIEW_INDEX] = lightProj;
        currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].mvp = currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].vp;

        // Point light cubemaps view

        CameraMatrix cubeProj = camMatPerspectiveReverseZ(degToRad(90), 1.0f, CAMERA_NEAR, CAMERA_FAR);
        for (uint32_t i = 0; i < 6; i++)
        {
            mat4     cubeView = mat4::identity();
            uint32_t viewportIdx = VIEW_POINT_SHADOW + i;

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

        // Top down view for rain
        CameraMatrix topDownProj = camMatOrthographicReverseZ(-20, 20, -20, 20, 0.1f, 100.0f);
        vec3         cameraPos = pCamera->getViewPosition();
        mat4         topDownView =
            mat4::rotation(degToRad(-90.0f), vec3(-1.0f, 0.0f, 0.0f)).setTranslation(vec3(cameraPos.x, cameraPos.y + 15.0f, cameraPos.z));
        topDownView = inverse(topDownView);
        currentFrame->gPerFrameVBUniformData.transform[VIEW_TOP_DOWN].vp = camMatMulMat4(&topDownProj, &topDownView);
        currentFrame->gPerFrameVBUniformData.transform[VIEW_TOP_DOWN].invVP =
            camMatInverse(&currentFrame->gPerFrameVBUniformData.transform[VIEW_TOP_DOWN].vp);
        currentFrame->gPerFrameVBUniformData.transform[VIEW_TOP_DOWN].projection = topDownProj;
        currentFrame->gPerFrameVBUniformData.transform[VIEW_TOP_DOWN].mvp =
            currentFrame->gPerFrameVBUniformData.transform[VIEW_TOP_DOWN].vp;

        /************************************************************************/
        // Culling data
        /************************************************************************/
        currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_SHADOW].sampleCount = SAMPLE_COUNT_1;
        currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_SHADOW].windowSize = { (float)SHADOWMAP_SIZE, (float)SHADOWMAP_SIZE };

        currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_TOP_DOWN].sampleCount = SAMPLE_COUNT_1;
        currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_TOP_DOWN].windowSize = { (float)TOP_DOWN_MAP_SIZE,
                                                                                            (float)TOP_DOWN_MAP_SIZE };

        currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_CAMERA].sampleCount = SAMPLE_COUNT_1;
        currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_CAMERA].windowSize = { (float)width, (float)height };

        currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_POINT_SHADOW].sampleCount = SAMPLE_COUNT_1;
        currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_POINT_SHADOW].windowSize = { CUBE_SHADOWS_FACE_SIZE,
                                                                                                CUBE_SHADOWS_FACE_SIZE };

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
        currentFrame->gPerFrameUniformData.frameIdx = uint32_t(gFrameCount);

        /************************************************************************/
        // Volumetric sampling data
        /************************************************************************/
        bool     volumetricFogEnabled = gEnableVolumetricFog && (gHeightFogMaterial.density > 0.0f || gLowLyingFogMaterial.density > 0.0f);
        uint32_t froxelWidth = gFogQualityPreset == FogQualityPreset::Low ? FROXEL_WIDTH_LOW : FROXEL_WIDTH_MEDIUM;
        uint32_t froxelHeight = gFogQualityPreset == FogQualityPreset::Low ? FROXEL_HEIGHT_LOW : FROXEL_HEIGHT_MEDIUM;
        uint32_t froxelDepth = gFogQualityPreset == FogQualityPreset::Low ? FROXEL_DEPTH_LOW : FROXEL_DEPTH_MEDIUM;
        float    firstSliceDepth = gFogQualityPreset == FogQualityPreset::Low ? FIRST_SLICE_LOW : FIRST_SLICE_MEDIUM;
        float    depthExponent = gFogQualityPreset == FogQualityPreset::Low ? DEPTH_EXPONENT_LOW : DEPTH_EXPONENT_MEDIUM;
        currentFrame->gPerFrameUniformData.enableVolumetricFog = volumetricFogEnabled;
        currentFrame->gPerFrameUniformData.volumetricFroxelWidth = froxelWidth;
        currentFrame->gPerFrameUniformData.volumetricFroxelHeight = froxelHeight;
        currentFrame->gPerFrameUniformData.volumetricFroxelDepth = froxelDepth;
        currentFrame->gPerFrameUniformData.volumetricFirstSliceDepth = firstSliceDepth;
        currentFrame->gPerFrameUniformData.volumetricDepthExponent = depthExponent;
        currentFrame->gPerFrameUniformData.volumetricDitherStrength = gVolumetricDitherStrength;
        currentFrame->gPerFrameUniformData.volumetricDitherDistance = gVolumetricDitherDistance;
        currentFrame->gPerFrameUniformData.useWorldSpaceDither = gUseWorldSpaceDither ? 1 : 0;
        currentFrame->gPerFrameUniformData.volumetricSamplingMode = gVolumetricFilteringMode;
        currentFrame->gPerFrameUniformData.screenWidth = float(gAppResolution.x);
        currentFrame->gPerFrameUniformData.screenHeight = float(gAppResolution.y);

        /*********************************************************/
        // Update particle system uniforms
        /*********************************************************/
        mat4     cameraView = pCamera->getViewMatrix().mMatrices[MONO_CAMERA_VIEW_INDEX];
        uint32_t prevFrameIdx = currentFrameIdx == 0 ? (gDataBufferCount - 1) : currentFrameIdx - 1;
        pParticleSystemConstantData[currentFrameIdx].PrevViewProjTransform = pParticleSystemConstantData[prevFrameIdx].ViewProjTransform;
        pParticleSystemConstantData[currentFrameIdx].ViewTransform = cameraView;
        pParticleSystemConstantData[currentFrameIdx].ProjTransform = cameraProj.mMatrices[MONO_CAMERA_VIEW_INDEX];
        pParticleSystemConstantData[currentFrameIdx].ViewProjTransform = cameraProj.mMatrices[MONO_CAMERA_VIEW_INDEX] * cameraView;
        pParticleSystemConstantData[currentFrameIdx].InvViewProjTransform =
            inverse(pParticleSystemConstantData[currentFrameIdx].ViewProjTransform);
        pParticleSystemConstantData[currentFrameIdx].CameraPosition = float4((pCamera->getViewPosition()), 1.0f);
        pParticleSystemConstantData[currentFrameIdx].ScreenSize = uint2(gAppResolution.x, gAppResolution.y);
        pParticleSystemConstantData[currentFrameIdx].TimeOfDay = timeOfTheDay;

        // Global Wind State
        {
            {
                gWindGustTimer += deltaTime;

                // Wrap time into [0, period)
                if (gWindGustTimer >= gWindGustPeriod)
                {
                    gWindGustTimer = 0.0f;
                    gWindGustPeriod = lerp(gWindGustPeriodMin, gWindGustPeriodMax, randomFloat01());
                    gWindGustDuration = lerp(gWindGustDurationMin, gWindGustDurationMax, randomFloat01());
                }

                float windGustStrength = 0.0f;
                if (gWindGustDuration > 0.0f && gWindGustTimer <= gWindGustDuration)
                {
                    float t = gWindGustTimer / gWindGustDuration;
                    windGustStrength = sinf(t * PI);
                }

                float2 windDirection = normalize(gWindDirection);

                if (gRandomizeWind)
                {
                    gWindDirectionTimer += deltaTime;

                    if (gWindDirectionTimer >= gWindDirectionDuration)
                    {
                        gWindDirection = gTargetWindDirection;
                        windDirection = normalize(gWindDirection);

                        gWindDirectionInterpolator = gWindDirectionTimeToChange;
                        gWindDirectionTimer = 0.0f;
                        gWindDirectionDuration = lerp(gWindDirectionDurationMin, gWindDirectionDurationMax, randomFloat01());

                        float rotationRange = gWindDirectionMaxChangePerDurationDeg;
                        {
                            float angle = randomFloat01() * 2.0f * rotationRange - rotationRange;
                            angle = degToRad(angle);
                            float cosA = cosf(angle);
                            float sinA = sinf(angle);

                            float2 result;
                            result.x = cosA * windDirection.x + sinA * windDirection.y;
                            result.y = -sinA * windDirection.x + cosA * windDirection.y;
                            gTargetWindDirection = normalize(result);
                        }
                    }

                    windDirection = normalize(lerp(gTargetWindDirection, windDirection, gWindDirectionInterpolator));
                    gWindDirectionInterpolator -= deltaTime;
                    gWindDirectionInterpolator = max(gWindDirectionInterpolator, 0.0f);
                }
                else
                {
                    gWindDirectionTimer = 0.0f;
                    gWindDirectionTimeToChange = 1.0f;
                    gWindDirectionMaxChangePerDurationDeg = 120.0f;
                    gWindDirectionDurationMin = 3.0f;
                    gWindDirectionDurationMax = 5.0f;
                    gWindDirectionDuration = gWindDirectionDurationMin;
                    gWindDirectionInterpolator = gWindDirectionTimeToChange;
                }

                pParticleSystemConstantData[currentFrameIdx].WindCondition = gWindCondition;
                pParticleSystemConstantData[currentFrameIdx].WindDirection = windDirection;
                pParticleSystemConstantData[currentFrameIdx].WindGustStrength = windGustStrength;
                pParticleSystemConstantData[currentFrameIdx].BaseWindGustIncrease = gWindGustBaseIncrease;
                pParticleSystemConstantData[currentFrameIdx].UseSimplexNoiseTurbulence = gSimplexNoiseTurbulence;
            }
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
        if (timeOfTheDay <= 0.25 || timeOfTheDay >= 0.75)
            dayNightMultiplier = -1.f;
        precomputeSkybox(currentFrame, vec4(lightDir * dayNightMultiplier, 0.0f));

#if defined(ENABLE_RTGI)
        if (gRayTracingSupported)
        {
            float   aspectRatio = (float)width / (float)height;
            uint8_t prevIndex = (frameIdx + gDataBufferCount - 1) % gDataBufferCount;
            gUniformDataGI[frameIdx].prevViewProj =
                gPerFrame[prevIndex].gPerFrameVBUniformData.transform[VIEW_CAMERA].vp.mMatrices[MONO_CAMERA_VIEW_INDEX];
            gUniformDataGI[frameIdx].prevInvViewProj =
                inverse(gPerFrame[prevIndex].gPerFrameVBUniformData.transform[VIEW_CAMERA].vp.mMatrices[MONO_CAMERA_VIEW_INDEX]);
            gUniformDataGI[frameIdx].prevView = gUniformDataGI[prevIndex].view;
            gUniformDataGI[frameIdx].prevCamPos = gPerFrame[prevIndex].gPerFrameUniformData.camPos;
            gUniformDataGI[frameIdx].deltaCamPos = (vec4(pCamera->getViewPosition())) - gPerFrame[prevIndex].gPerFrameUniformData.camPos;
            gUniformDataGI[frameIdx].view = vbCameraView;
            gUniformDataGI[frameIdx].proj =
                currentFrame->gPerFrameVBUniformData.transform[VIEW_CAMERA].projection.mMatrices[MONO_CAMERA_VIEW_INDEX];
            gUniformDataGI[frameIdx].viewProj =
                currentFrame->gPerFrameVBUniformData.transform[VIEW_CAMERA].vp.mMatrices[MONO_CAMERA_VIEW_INDEX];
            gUniformDataGI[frameIdx].invView = inverse(vbCameraView);
            gUniformDataGI[frameIdx].invProj =
                inverse(currentFrame->gPerFrameVBUniformData.transform[VIEW_CAMERA].projection.mMatrices[MONO_CAMERA_VIEW_INDEX]);
            // Modulating frame index to keep within a reasonable range for precision
            gUniformDataGI[frameIdx].frameIdx = uint32_t(gFrameCount % (1 << 16));
            gUniformDataGI[frameIdx].secondBounceEnabled = uint32_t(gSecondBounceEnabled);
            gUniformDataGI[frameIdx].reservoirResampleEnabled = uint32_t(gResampleEnabled);
            gUniformDataGI[frameIdx].giEnabled = uint32_t(gGIEnabled && gRayTracingSupported);
            gUniformDataGI[frameIdx].indirectPointLights = uint32_t(gIndirectPointLights);

            uint2 texDims = GetTraceDims();
            gUniformDataGI[frameIdx].texDims = texDims;
            gUniformDataGI[frameIdx].texDimsReciprocal = float2(1.f, 1.f) / float2((float)texDims.x, (float)texDims.y);
            gUniformDataGI[frameIdx].screenDimsReciprocal = (float2(1.f, 1.f) / float2((float)width, (float)height));
            gUniformDataGI[frameIdx].resScale = gTraceSize;
            gUniformDataGI[frameIdx].resScaleWindow = 1 << gTraceSize;

            gUniformDataGI[frameIdx].frustumHashSettings =
                float4(FRUSTUM_HASH_HEIGHT * aspectRatio, FRUSTUM_HASH_HEIGHT, FRUSTUM_HASH_DEPTH, FRUSTUM_HASH_NORMAL);

            gUniformDataGI[frameIdx].screenDims = uint2(width, height);

            currentFrame->gPerFrameUniformData.traceResScale = gTraceSize;
            currentFrame->gPerFrameUniformData.compositeSpecular = uint32_t(gCompositeSpecular);
            currentFrame->gPerFrameUniformData.modeRTGI = uint32_t(gGIEnabled && gRayTracingSupported) * (uint32_t(gDebugGIComposite) + 1);
            currentFrame->gPerFrameUniformData.minGrid =
                pParticleSystemConstantData[currentFrameIdx].CameraPosition - float4(GRID_X, GRID_Y, GRID_Z, 0.f) * CELL_SIZE / 2.f;
            currentFrame->gPerFrameUniformData.maxGrid =
                pParticleSystemConstantData[currentFrameIdx].CameraPosition + float4(GRID_X, GRID_Y, GRID_Z, 0.f) * CELL_SIZE / 2.f;
        }
#endif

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

    void drawShadowGeometry(Cmd* cmd, uint32_t frameIdx, bool alphaTested, uint32_t cubeIndex, uint32_t lightIndex)
    {
        uint32_t resourceIndex = alphaTested ? 1 : 0;
        uint32_t geomSets[] = { GEOMSET_OPAQUE, GEOMSET_ALPHA_CUTOUT };
        uint2    shadowConsts = { cubeIndex, lightIndex };

        uint32_t         bufferIndex = cubeIndex + lightIndex * 6;
        BufferUpdateDesc shadowConstantsBufferUpdate = { pShadowConstantsBuffers[frameIdx][bufferIndex] };
        beginUpdateResource(&shadowConstantsBufferUpdate);
        memcpy(shadowConstantsBufferUpdate.pMappedData, &shadowConsts, sizeof(shadowConsts));
        endUpdateResource(&shadowConstantsBufferUpdate);

        cmdBindPipeline(cmd, pPipelineShadowPass[resourceIndex]);
        cmdBindDescriptorSet(cmd, frameIdx * SHADOW_CONSTANTS_BUFFERS_COUNT + bufferIndex, pDescriptorSetShadowConstantsPerDraw);
        uint32_t view = cubeIndex < 2 ? VIEW_SHADOW : (VIEW_POINT_SHADOW + lightIndex);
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
            PerFrameConstantsData* perFrameData = &gPerFrame[gFrameCount % gDataBufferCount].gPerFrameUniformData;
            if (s < UnpackNumPointLightShadows(perFrameData->pointLightMiscDataPacked) &&
                !UnpackIsPointLightDirty(perFrameData->pointLightMiscDataPacked, s))
            {
                continue;
            }

            // Bind cubemap face
            for (uint32_t c = 0; c < CUBE_FACE_SIZE; c++)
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
                    drawShadowGeometry(cmd, frameIdx, t == 1, c + 2, s);
                }
            }
        }

        cmdEndGpuTimestampQuery(cmd, pGpuProfiler);
        cmdBindRenderTargets(cmd, NULL);

        // Top down map
        cmdBeginGpuTimestampQuery(cmd, pGpuProfiler, "Top down rain map");
        {
            bindDesc.mDepthStencil.mArraySlice = 0;
            bindDesc.mDepthStencil.pDepthStencil = pTopDownDepth;
            bindDesc.mDepthStencil.mUseArraySlice = false;
            cmdBindRenderTargets(cmd, &bindDesc);

            cmdSetViewport(cmd, 0.0f, 0.0f, TOP_DOWN_MAP_SIZE, TOP_DOWN_MAP_SIZE, 0.0f, 1.0f);
            cmdSetScissor(cmd, 0, 0, TOP_DOWN_MAP_SIZE, TOP_DOWN_MAP_SIZE);

            pIndexBuffer = pVisibilityBuffer->ppFilteredIndexBuffer[VIEW_SHADOW];
            cmdBindIndexBuffer(cmd, pIndexBuffer, INDEX_TYPE_UINT32, 0);
            for (uint32_t t = 0; t < 2; t++)
            {
                drawShadowGeometry(cmd, frameIdx, t == 1, 1, 0);
            }
        }
        cmdEndGpuTimestampQuery(cmd, pGpuProfiler);
    }

    // This needs to run just once, a single visibility buffer cubemap is rendered, and later used for "relighting" when needed
    void drawVisibilityBufferCube(Cmd* cmd, ProfileToken pGpuProfiler)
    {
        if (pShouldRenderEnvCube == false)
        {
            return;
        }
        computeBRDFIntegrationMap(cmd);

        cmdBeginGpuTimestampQuery(cmd, pGpuProfiler, "VB Cubemap");

        /************************************************************************/
        // Setup Cubemap Pass Pipeline
        /************************************************************************/

        RenderTargetBarrier rtBarrier[3];
        rtBarrier[0] = { pEnvCubeColor, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET };
        rtBarrier[1] = { pEnvCubeNormal, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET };
        rtBarrier[2] = { pEnvCubeDepth, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE };

        cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 3, rtBarrier);

        BindRenderTargetsDesc bindDesc = {};

        bindDesc.mRenderTargetCount = 2;
        bindDesc.mRenderTargets[0].pRenderTarget = pEnvCubeColor;
        bindDesc.mRenderTargets[0].mClearValue = pEnvCubeColor->mClearValue;
        bindDesc.mRenderTargets[0].mLoadAction = LOAD_ACTION_CLEAR;
        bindDesc.mRenderTargets[0].mUseArraySlice = true;

        bindDesc.mRenderTargets[1].pRenderTarget = pEnvCubeNormal;
        bindDesc.mRenderTargets[1].mClearValue = pEnvCubeNormal->mClearValue;
        bindDesc.mRenderTargets[1].mLoadAction = LOAD_ACTION_CLEAR;
        bindDesc.mRenderTargets[1].mUseArraySlice = true;

        bindDesc.mDepthStencil.pDepthStencil = pEnvCubeDepth;
        bindDesc.mDepthStencil.mClearValue = pEnvCubeDepth->mClearValue;
        bindDesc.mDepthStencil.mLoadAction = LOAD_ACTION_CLEAR;
        bindDesc.mDepthStencil.mUseArraySlice = true;

        // Bind cubemap face
        for (uint32_t i = 0; i < CUBE_FACE_SIZE; i++)
        {
            cmdBindDescriptorSet(cmd, i, pDescriptorSetCubemapPerFrame);

            bindDesc.mRenderTargets[0].mArraySlice = i;
            bindDesc.mRenderTargets[1].mArraySlice = i;
            bindDesc.mDepthStencil.mArraySlice = i;

            cmdBindRenderTargets(cmd, &bindDesc);
            cmdSetViewport(cmd, 0.0f, 0.0f, ENV_CUBE_FACE_SIZE, ENV_CUBE_FACE_SIZE, 0.0f, 1.0f);
            cmdSetScissor(cmd, 0, 0, ENV_CUBE_FACE_SIZE, ENV_CUBE_FACE_SIZE);

            cmdBindIndexBuffer(cmd, pGeom->pIndexBuffer, INDEX_TYPE_UINT32, 0);

            char label[15];
            snprintf(label, sizeof(label), "Cubemap Face %u", i);
            cmdBeginGpuTimestampQuery(cmd, pGpuProfiler, label);

            cmdBindPipeline(cmd, pPipelineCubemapPass[GEOMSET_OPAQUE]);
            for (uint32_t j = 0; j < gMeshCount; ++j)
            {
                uint16_t matFlag = pPackage->pTextureMetadata->pMaterialProps[j].mFlags;
                uint32_t geomSet =
                    matFlag & (MATERIAL_FLAG_ALPHA_TESTED | MATERIAL_FLAG_TRANSPARENT) ? GEOMSET_ALPHA_CUTOUT : GEOMSET_OPAQUE;

                if (geomSet == GEOMSET_OPAQUE)
                {
                    IndirectDrawIndexArguments* args = pGeom->pDrawArgs + j;
                    cmdDrawIndexed(cmd, args->mIndexCount, args->mStartIndex, args->mVertexOffset);
                }
            }

            cmdBindPipeline(cmd, pPipelineCubemapPass[GEOMSET_ALPHA_CUTOUT]);
            for (uint32_t j = 0; j < gMeshCount; ++j)
            {
                uint16_t matFlag = pPackage->pTextureMetadata->pMaterialProps[j].mFlags;
                uint32_t geomSet =
                    matFlag & (MATERIAL_FLAG_ALPHA_TESTED | MATERIAL_FLAG_TRANSPARENT) ? GEOMSET_ALPHA_CUTOUT : GEOMSET_OPAQUE;

                if (geomSet == GEOMSET_ALPHA_CUTOUT)
                {
                    IndirectDrawIndexArguments* args = pGeom->pDrawArgs + j;
                    cmdDrawIndexed(cmd, args->mIndexCount, args->mStartIndex, args->mVertexOffset);
                }
            }

            cmdEndGpuTimestampQuery(cmd, pGpuProfiler);
        }

        cmdEndGpuTimestampQuery(cmd, pGpuProfiler);

        cmdBindRenderTargets(cmd, NULL);

        rtBarrier[0] = { pEnvCubeColor, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_SHADER_RESOURCE };
        rtBarrier[1] = { pEnvCubeNormal, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_SHADER_RESOURCE };
        rtBarrier[2] = { pEnvCubeDepth, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE };

        cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 3, rtBarrier);

        pShouldRenderEnvCube = false;
    }

    uint32_t computeDispatchSize(uint32_t threadCount, uint32_t numThreads) { return (threadCount + numThreads - 1) / numThreads; }

    void shadeCubemap(Cmd* cmd, ProfileToken pGpuProfiler)
    {
        if (!gUseEnvironmentDiffuse && !gUseEnvironmentSpecular)
        {
            return;
        }
        cmdBindPipeline(cmd, pPipelineCubemapShade);
        cmdBeginGpuTimestampQuery(cmd, pGpuProfiler, "Shade cubemap");

        TextureBarrier barrier = { pShadedCubemap, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
        cmdResourceBarrier(cmd, 0, NULL, 1, &barrier, 0, NULL);

        uint32_t groupX = computeDispatchSize(ENV_CUBE_FACE_SIZE, 8);
        uint32_t groupY = computeDispatchSize(ENV_CUBE_FACE_SIZE, 8);
        cmdDispatch(cmd, groupX, groupY, 6);

        barrier = { pShadedCubemap, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
        cmdResourceBarrier(cmd, 0, NULL, 1, &barrier, 0, NULL);

        cmdEndGpuTimestampQuery(cmd, pGpuProfiler);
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

            if (gUsingPrimitiveIDFallback)
            {
                cmdExecuteIndirect(cmd, INDIRECT_DRAW, 1, pIndirectDrawBuffer, indirectBufferByteOffset, NULL, 0);
            }
            else
            {
                cmdExecuteIndirect(cmd, INDIRECT_DRAW_INDEX, 1, pIndirectDrawBuffer, indirectBufferByteOffset, NULL, 0);
            }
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

#if defined(ENABLE_RTGI)
        if (gGIEnabled && gRayTracingSupported)
            cmdBindPipeline(cmd, pPipelineVisibilityBufferShadeSrgbRTGI);
        else
#endif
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
        {
            uint32_t dispatchCount = (uint32_t)ceil(sqrt((float)MAX_LIGHT_COUNT));

            cmdBindPipeline(cmd, pPipelineClusterLights);
            cmdBindDescriptorSet(cmd, 0, pDescriptorSetClusterLightsPerBatch);
            cmdDispatch(cmd, dispatchCount, dispatchCount, 1);
        }
    }

    // Draw GUI / 2D elements
    void drawGUI(Cmd* cmd, RenderTarget* pRenderTarget)
    {
        if (!gEnableUIRendering)
        {
            return;
        }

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

    void computePBRMaps(Cmd* pCmd, ProfileToken profileToken)
    {
        if (!gUseEnvironmentDiffuse && !gUseEnvironmentSpecular)
        {
            return;
        }
        TextureBarrier barriers[2];
        barriers[0] = { pTextureIrradianceMap, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
        barriers[1] = { pTextureSpecularMap, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
        cmdResourceBarrier(pCmd, 0, NULL, 2, barriers, 0, NULL);

        if (gUseEnvironmentDiffuse)
        {
            // Compute irradiance
            {
                cmdBindDescriptorSet(pCmd, 0, pDescriptorSetPBRPerBatch);
                cmdBindPipeline(pCmd, pPipelineIrradiance);

                cmdBeginGpuTimestampQuery(pCmd, profileToken, "Convolve irradiance");

                const uint32_t* pThreadGroupSize = pShaderIrradiance->mNumThreadsPerGroup;
                cmdDispatch(pCmd, IRRADIANCE_SIZE / pThreadGroupSize[0], IRRADIANCE_SIZE / pThreadGroupSize[1], 6);

                cmdEndGpuTimestampQuery(pCmd, profileToken);
            }
        }

        if (gUseEnvironmentSpecular)
        {
            // Compute specular
            {
                cmdBindPipeline(pCmd, pPipelineSpecular);

                cmdBeginGpuTimestampQuery(pCmd, profileToken, "Convolve specular");
                for (uint32_t i = 0; i < SPECULAR_MIPS; ++i)
                {
                    cmdBindDescriptorSet(pCmd, i, pDescriptorSetPBRPerBatch);
                    const uint32_t* pThreadGroupSize = pShaderSpecular->mNumThreadsPerGroup;
                    cmdDispatch(pCmd, max(1u, (SPECULAR_SIZE >> i) / pThreadGroupSize[0]),
                                max(1u, (SPECULAR_SIZE >> i) / pThreadGroupSize[1]), 6);
                }

                cmdEndGpuTimestampQuery(pCmd, profileToken);
            }
        }

        barriers[0] = { pTextureIrradianceMap, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
        barriers[1] = { pTextureSpecularMap, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
        cmdResourceBarrier(pCmd, 0, NULL, 2, barriers, 0, NULL);
    }

    void computeBRDFIntegrationMap(Cmd* pCmd)
    {
        DescriptorData params[1] = {};

        params[0].mIndex = SRT_RES_IDX(PBRSrtData, PerBatch, gDestTextureBRDF);
        params[0].ppTextures = &pTextureBRDFIntegrationMap;
        updateDescriptorSet(pRenderer, 0, pDescriptorSetPBRPerBatch, 1, params);

        cmdBindPipeline(pCmd, pPipelineBRDFIntegration);
        cmdBindDescriptorSet(pCmd, 0, pDescriptorSetPBRPerBatch);

        const uint32_t* pThreadGroupSize = pShaderBRDFIntegration->mNumThreadsPerGroup;
        cmdDispatch(pCmd, BRDF_INTEGRATION_SIZE / pThreadGroupSize[0], BRDF_INTEGRATION_SIZE / pThreadGroupSize[1], pThreadGroupSize[2]);

        TextureBarrier srvBarrier[1] = { { pTextureBRDFIntegrationMap, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE } };
        cmdResourceBarrier(pCmd, 0, NULL, 1, srvBarrier, 0, NULL);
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

    void precomputeCurl()
    {
        if (gCurlNoisePrecomputed)
        {
            return;
        }

        Shader*        pShader;
        ShaderLoadDesc shaderDesc = {};
        shaderDesc.mComp.pFileName = "curl_precompute.comp";
        addShader(pRenderer, &shaderDesc, &pShader);

        PipelineDesc pipelineDesc = {};
        PIPELINE_LAYOUT_DESC(pipelineDesc, SRT_LAYOUT_DESC(ParticleSrtData, Persistent), SRT_LAYOUT_DESC(ParticleSrtData, PerFrame),
                             SRT_LAYOUT_DESC(ParticleSrtData, PerBatch), NULL);
        pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
        pipelineDesc.mComputeDesc.pShaderProgram = pShader;
        pipelineDesc.pName = "Precompute Curl Noise";
        Pipeline* pPipeline;
        addPipeline(pRenderer, &pipelineDesc, &pPipeline);

        GpuCmdRingElement computeElem = getNextGpuCmdRingElement(&gComputeCmdRing, true, 1);
        FenceStatus       fenceStatus;
        getFenceStatus(pRenderer, computeElem.pFence, &fenceStatus);
        if (fenceStatus == FENCE_STATUS_INCOMPLETE)
            waitForFences(pRenderer, 1, &computeElem.pFence);
        resetCmdPool(pRenderer, computeElem.pCmdPool);
        Cmd* cmd = computeElem.pCmds[0];

        beginCmd(cmd);
        cmdBindPipeline(cmd, pPipeline);
        cmdBindDescriptorSet(cmd, 0, pDescriptorSetPersistent);
        cmdBindDescriptorSet(cmd, 0, pDescriptorSetParticlePerBatch);
        cmdDispatch(cmd, CURL_TEXTURE_DIMENSION / 4, CURL_TEXTURE_DIMENSION / 4, CURL_TEXTURE_DIMENSION / 4);
        TextureBarrier barrier = { pCurlNoise, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE };
        cmdResourceBarrier(cmd, 0, NULL, 1, &barrier, 0, NULL);
        endCmd(cmd);

        QueueSubmitDesc submitDesc = {};
        submitDesc.mCmdCount = 1;
        submitDesc.mSubmitDone = true;
        submitDesc.ppCmds = &cmd;
        submitDesc.pSignalFence = computeElem.pFence;
        queueSubmit(pComputeQueue, &submitDesc);

        waitForFences(pRenderer, 1, &computeElem.pFence);

        removePipeline(pRenderer, pPipeline);
        removeShader(pRenderer, pShader);

        gCurlNoisePrecomputed = true;
    }

    // Gradients preparation funcs
    /************************************************************************/

    void markGradientTextureObsolete() { memset(gGradientsData + MAX_GRADIENTS_COUNT, 0, sizeof(GradientData) * MAX_GRADIENTS_COUNT); }

    void checkAndUpdateGradientBuffer(Cmd* cmd, uint32_t frameIdx)
    {
        UNREF_PARAM(frameIdx);
        if (frameIdx != 0)
        {
            return; // skip other frames to keep using only one vertex buffer
        }

        const uint32_t newIdx = 0;
        const uint32_t oldIdx = MAX_GRADIENTS_COUNT;

        bool isUpdateGradient[MAX_GRADIENTS_COUNT];
        bool hasChanges = false;
        for (uint32_t i = 0; i < MAX_GRADIENTS_COUNT; i++)
        {
            isUpdateGradient[i] = false;
            uint32_t newGradientIdx = newIdx + i;
            uint32_t oldGradientIdx = oldIdx + i;
            if (gGradientsData[oldGradientIdx].mGradientKeyframeCount != gGradientsData[newGradientIdx].mGradientKeyframeCount)
            {
                isUpdateGradient[i] = true;
                hasChanges = true;
                continue;
            }

            if (memcmp(gGradientsData[oldGradientIdx].mGradientColors, gGradientsData[newGradientIdx].mGradientColors,
                       sizeof(uint32_t) * MAX_GRADIENT_KEYFRAME_COUNT) != 0)
            {
                isUpdateGradient[i] = true;
                hasChanges = true;
                continue;
            }

            if (memcmp(gGradientsData[oldGradientIdx].mGradientKeyframes, gGradientsData[newGradientIdx].mGradientKeyframes,
                       sizeof(float) * MAX_GRADIENT_KEYFRAME_COUNT) != 0)
            {
                isUpdateGradient[i] = true;
                hasChanges = true;
            }
        }

        if (!hasChanges)
            return;

        memcpy(gGradientsData + MAX_GRADIENTS_COUNT, gGradientsData, sizeof(GradientData) * MAX_GRADIENTS_COUNT);
        uint32_t countVertices = 0;

        GradientVertex   vertex{};
        BufferUpdateDesc verticesBuffer = { pGradientsVertexBuffer, 0, pGradientsVertexBuffer->mSize };
        beginUpdateResource_Buffer(&verticesBuffer);
        GradientVertex* vertices = (GradientVertex*)verticesBuffer.pMappedData;
        for (uint32_t i = 0; i < MAX_GRADIENTS_COUNT; i++)
        {
            if (!isUpdateGradient[i])
                continue;

            uint32_t newGradientIdx = newIdx + i;

            int32_t countKeyframes = (int32_t)gGradientsData[newGradientIdx].mGradientKeyframeCount;
            float   top = (1.0f / pGradientsRT->mHeight) * i * 2.f - 1.f;
            float   bottom = (1.0f / pGradientsRT->mHeight) * (i + 1) * 2.f - 1.f;
            for (int32_t i2 = 0; i2 < countKeyframes - 1; i2++)
            {
                float currX = gGradientsData[newGradientIdx].mGradientKeyframes[i2] * 2.f - 1.f;
                float nextX = gGradientsData[newGradientIdx].mGradientKeyframes[i2 + 1] * 2.f - 1.f;

                float4 currColor = unpackUnorm4x8(gGradientsData[newGradientIdx].mGradientColors[i2]);
                float4 nextColor = unpackUnorm4x8(gGradientsData[newGradientIdx].mGradientColors[i2 + 1]);

                vertex.mColor = currColor;
                vertex.mPosition = f4Make(currX, bottom, 0, 1.f);
                vertices[countVertices] = vertex;
                vertex.mPosition = f4Make(currX, top, 0, 1.f);
                vertices[countVertices + 1] = vertex;
                vertex.mColor = nextColor;
                vertex.mPosition = f4Make(nextX, top, 0, 1.f);
                vertices[countVertices + 2] = vertex;

                vertex.mColor = currColor;
                vertex.mPosition = f4Make(currX, bottom, 0, 1.f);
                vertices[countVertices + 3] = vertex;
                vertex.mColor = nextColor;
                vertex.mPosition = f4Make(nextX, top, 0, 1.f);
                vertices[countVertices + 4] = vertex;
                vertex.mColor = nextColor;
                vertex.mPosition = f4Make(nextX, bottom, 0, 1.f);
                vertices[countVertices + 5] = vertex;
                countVertices += 6;
            }
        }
        endUpdateResource_Buffer(&verticesBuffer);

        if (!countVertices)
            return;

        cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Gradients Update");
        RenderTargetBarrier rtBarrier = { pGradientsRT, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET };
        cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 1, &rtBarrier);

        BindRenderTargetsDesc bindRenderTargets = { 0 };
        bindRenderTargets.mRenderTargetCount = 1;
        bindRenderTargets.mRenderTargets[0].pRenderTarget = pGradientsRT;
        bindRenderTargets.mRenderTargets[0].mLoadAction = LOAD_ACTION_LOAD;
        bindRenderTargets.mDepthStencil.pDepthStencil = NULL;

        cmdBindRenderTargets(cmd, &bindRenderTargets);
        cmdSetViewport(cmd, 0, 0, (float)pGradientsRT->mWidth, (float)pGradientsRT->mHeight, 0.f, 1.f);
        cmdSetScissor(cmd, 0, 0, pGradientsRT->mWidth, pGradientsRT->mHeight);

        uint32_t stride = sizeof(GradientVertex);
        cmdBindPipeline(cmd, pPipelineGradient);
        cmdBindVertexBuffer(cmd, 1, &pGradientsVertexBuffer, &stride, 0);
        cmdDraw(cmd, countVertices, 0);

        cmdBindRenderTargets(cmd, NULL);

        rtBarrier = { pGradientsRT, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
        cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 1, &rtBarrier);

        cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
    }

#if defined(ENABLE_RTGI)
    //--------------------------------------------------------------------------------------------
    // Global Illumination
    //--------------------------------------------------------------------------------------------
    uint2 GetTraceDims() { return uint2(gAppResolution.x >> gTraceSize, gAppResolution.y >> gTraceSize); }
    // Resource and Render Passes Creation
    /************************************************************************/
    void  addGIResourcesScreenSize()
    {
        uint2 traceDims = GetTraceDims();

        // Intermediate textures
        for (uint32_t i = 0; i < INTERMEDIATE_TEXTURES_COUNT; i++)
        {
            char        name[20];
            TextureDesc texDesc = {};
            texDesc.mArraySize = 1;
            texDesc.mDepth = 1;
            texDesc.mFormat = TinyImageFormat_R32G32_UINT;
            texDesc.mWidth = traceDims.x;
            texDesc.mHeight = traceDims.y;
            texDesc.mMipLevels = 1;
            texDesc.mSampleCount = SAMPLE_COUNT_1;
            if (i == 0)
            {
                texDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE | DESCRIPTOR_TYPE_RW_TEXTURE;
                texDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
            }
            else
            {
                texDesc.mDescriptors = DESCRIPTOR_TYPE_RW_TEXTURE;
                texDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
            }

            TextureLoadDesc loadDesc = {};
            snprintf(name, 20, "Intermediate %d", i);
            texDesc.pName = name;
            loadDesc.pDesc = &texDesc;
            loadDesc.ppTexture = &pIntermediateTexturesGI[i];
            addResource(&loadDesc, NULL);
        }

        // Reservoirs
        for (uint32_t i = 0; i < 2; i++)
        {
            char        name[20];
            TextureDesc texDesc = {};
            texDesc.mArraySize = 1;
            texDesc.mDepth = 1;
            texDesc.mFormat = TinyImageFormat_R32G32B32A32_UINT;
            texDesc.mWidth = traceDims.x;
            texDesc.mHeight = traceDims.y;
            texDesc.mMipLevels = 1;
            texDesc.mSampleCount = SAMPLE_COUNT_1;
            texDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
            texDesc.mDescriptors = DESCRIPTOR_TYPE_RW_TEXTURE;

            TextureLoadDesc loadDesc = {};
            snprintf(name, 20, "Reservoirs %d", i);
            texDesc.pName = name;
            loadDesc.pDesc = &texDesc;
            loadDesc.ppTexture = &pReservoirsGI[i];
            addResource(&loadDesc, NULL);
        }

        // History textures
        for (uint32_t i = 0; i < 2; i++)
        {
            char        name[20];
            TextureDesc texDesc = {};
            texDesc.mArraySize = 1;
            texDesc.mDepth = 1;
            texDesc.mFormat = TinyImageFormat_R8_UINT;
            texDesc.mWidth = traceDims.x;
            texDesc.mHeight = traceDims.y;
            texDesc.mMipLevels = 1;
            texDesc.mSampleCount = SAMPLE_COUNT_1;
            texDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
            texDesc.mDescriptors = DESCRIPTOR_TYPE_RW_TEXTURE;

            TextureLoadDesc loadDesc = {};
            snprintf(name, 20, "History %d", i);
            texDesc.pName = name;
            loadDesc.pDesc = &texDesc;
            loadDesc.ppTexture = &pHistoryTextures[i];
            addResource(&loadDesc, NULL);
        }

        // Depth Hierarchy
        {
            TextureDesc texDesc = {};
            texDesc.mArraySize = 1;
            texDesc.mDepth = 1;
            texDesc.mFormat = TinyImageFormat_R32_SFLOAT;
            texDesc.mWidth = traceDims.x >> 1;
            texDesc.mHeight = traceDims.y >> 1;
            texDesc.mMipLevels = static_cast<uint32_t>(log2(texDesc.mWidth > texDesc.mHeight ? texDesc.mWidth : texDesc.mHeight)) + 1;
            texDesc.mSampleCount = SAMPLE_COUNT_1;
            texDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
            texDesc.mDescriptors = DESCRIPTOR_TYPE_RW_TEXTURE | DESCRIPTOR_TYPE_TEXTURE;
            texDesc.pName = "Depth Hierarchy";

            TextureLoadDesc loadDesc = {};
            loadDesc.pDesc = &texDesc;
            loadDesc.ppTexture = &pDepthHierarchy;
            addResource(&loadDesc, NULL);
        }

        // Debug GI Render Target
        {
            RenderTargetDesc rtDesc = {};
            rtDesc.mArraySize = 1;
            rtDesc.mClearValue = { { 0.0f, 0.0f, 0.0f, 1.0f } };
            rtDesc.mDepth = 1;
            rtDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
            rtDesc.mHeight = traceDims.y;
            rtDesc.mWidth = traceDims.x;
            rtDesc.mFormat = TinyImageFormat_R8G8B8A8_UNORM;
            rtDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
            rtDesc.mSampleCount = SAMPLE_COUNT_1;
            rtDesc.mSampleQuality = pSwapChain->ppRenderTargets[0]->mSampleQuality;

            rtDesc.pName = "Debug GI";
            addRenderTarget(pRenderer, &rtDesc, &pRenderTargetDebugGI);
        }
    }
    void addGIResources()
    {
        // GI Constants
        {
            BufferLoadDesc bufferDesc = {};
            bufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            bufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
            bufferDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
            bufferDesc.mDesc.mSize = sizeof(GIConstantData);
            bufferDesc.mDesc.pName = "Ray Gen Uniform";
            bufferDesc.pData = NULL;
            for (uint32_t i = 0; i < gDataBufferCount; ++i)
            {
                bufferDesc.ppBuffer = &pGIConstants[i];
                addResource(&bufferDesc, NULL);
            }
        }
        // GPU Hash Keys
        {
            BufferLoadDesc bufferDesc = {};
            bufferDesc.mDesc.mSize = GPU_HASH_SIZE * sizeof(uint32_t);
            bufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
            bufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
            bufferDesc.mDesc.mFirstElement = 0;
            bufferDesc.mDesc.mElementCount = GPU_HASH_SIZE;
            bufferDesc.mDesc.mStructStride = sizeof(uint32_t);
            bufferDesc.mDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
            bufferDesc.pData = NULL;
            bufferDesc.mDesc.pName = "GPU Hash Keys";
            bufferDesc.ppBuffer = &pGPUHashKeys;
            addResource(&bufferDesc, NULL);
        }
        // GPU Hash Values
        {
            BufferLoadDesc bufferDesc = {};
            bufferDesc.mDesc.mSize = GPU_HASH_ITEMS_PER_VAL * GPU_HASH_SIZE * sizeof(uint32_t);
            bufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
            bufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
            bufferDesc.mDesc.mFirstElement = 0;
            bufferDesc.mDesc.mElementCount = GPU_HASH_ITEMS_PER_VAL * GPU_HASH_SIZE;
            bufferDesc.mDesc.mStructStride = sizeof(uint32_t);
            bufferDesc.mDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
            bufferDesc.pData = NULL;
            bufferDesc.mDesc.pName = "GPU Hash Vals";
            bufferDesc.ppBuffer = &pGPUHashValues;
            addResource(&bufferDesc, NULL);
        }
        // Cascade Textures
        {
            // L0
            char name[20];
            for (uint32_t i = 0; i < CASCADE_COUNT; ++i)
            {
                snprintf(name, 20, "CascadeL0 %d", i);
                TextureDesc texDesc = {};
                texDesc.mArraySize = 1;
                texDesc.mFormat = TinyImageFormat_R8G8B8A8_UNORM;
                texDesc.mHeight = CASCADE_SIZE;
                texDesc.mWidth = CASCADE_SIZE;
                texDesc.mDepth = CASCADE_SIZE;
                texDesc.mMipLevels = 1;
                texDesc.mSampleCount = SAMPLE_COUNT_1;
                texDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
                texDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE | DESCRIPTOR_TYPE_RW_TEXTURE;
                texDesc.pName = name;
                TextureLoadDesc loadDesc = {};
                loadDesc.pDesc = &texDesc;
                loadDesc.ppTexture = &pProbeVolumesL0[i];
                addResource(&loadDesc, NULL);
            }

            // L1
            for (uint32_t i = 0; i < CASCADE_L1_TEXTURES_COUNT; ++i)
            {
                snprintf(name, 20, "CascadeL1 %d ch %d", i / CASCADE_L1_CHANNELS_COUNT, i % CASCADE_L1_CHANNELS_COUNT);
                TextureDesc texDesc = {};
                texDesc.mArraySize = 1;
                texDesc.mFormat = TinyImageFormat_R8G8B8A8_UNORM;
                texDesc.mHeight = CASCADE_SIZE;
                texDesc.mWidth = CASCADE_SIZE;
                texDesc.mDepth = CASCADE_SIZE;
                texDesc.mMipLevels = 1;
                texDesc.mSampleCount = SAMPLE_COUNT_1;
                texDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
                texDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE | DESCRIPTOR_TYPE_RW_TEXTURE;
                texDesc.pName = name;
                TextureLoadDesc loadDesc = {};
                loadDesc.pDesc = &texDesc;
                loadDesc.ppTexture = &pProbeVolumesL1[i];
                addResource(&loadDesc, NULL);
            }
        }

        // Blue Noise
        {
            // Sprites texture
            TextureLoadDesc textureDesc = {};
            textureDesc.ppTexture = &pBlueNoise;
            textureDesc.pFileName = "blueNoise.tex";
            addResource(&textureDesc, NULL);
        }
        // Light Grid Counter
        {
            BufferLoadDesc lightGridCountBufferDesc = {};
            lightGridCountBufferDesc.mDesc.mSize = GRID_CELL_COUNT * sizeof(uint32_t);
            lightGridCountBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
            lightGridCountBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
            lightGridCountBufferDesc.mDesc.mFirstElement = 0;
            lightGridCountBufferDesc.mDesc.mElementCount = GRID_CELL_COUNT;
            lightGridCountBufferDesc.mDesc.mStructStride = sizeof(uint32_t);
            lightGridCountBufferDesc.pData = NULL;
            lightGridCountBufferDesc.mDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
            lightGridCountBufferDesc.mDesc.pName = "Light Grid Count Buffer Desc";
            lightGridCountBufferDesc.ppBuffer = &pLightGridCount;
            lightGridCountBufferDesc.mForceReset = true;
            addResource(&lightGridCountBufferDesc, NULL);
        }
        // Light Grid
        {
            BufferLoadDesc lightGridDataBufferDesc = {};
            lightGridDataBufferDesc.mDesc.mElementCount = MAX_LIGHTS_PER_CELL * GRID_CELL_COUNT;
            lightGridDataBufferDesc.mDesc.mStructStride = sizeof(uint32_t);
            lightGridDataBufferDesc.mDesc.mSize = lightGridDataBufferDesc.mDesc.mElementCount * lightGridDataBufferDesc.mDesc.mStructStride;
            lightGridDataBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
            lightGridDataBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
            lightGridDataBufferDesc.mDesc.mFirstElement = 0;
            lightGridDataBufferDesc.mDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
            lightGridDataBufferDesc.pData = NULL;
            lightGridDataBufferDesc.mDesc.pName = "Light Grid Data Buffer Desc";
            lightGridDataBufferDesc.ppBuffer = &pLightGrid;
            addResource(&lightGridDataBufferDesc, NULL);
        }
    }

    // Deallocation
    /************************************************************************/
    void removeGIResourcesScreenSize()
    {
        for (uint32_t i = 0; i < INTERMEDIATE_TEXTURES_COUNT; ++i)
        {
            removeResource(pIntermediateTexturesGI[i]);
        }
        for (uint32_t i = 0; i < 2; ++i)
        {
            removeResource(pReservoirsGI[i]);
        }
        for (uint32_t i = 0; i < 2; ++i)
        {
            removeResource(pHistoryTextures[i]);
        }
        removeResource(pDepthHierarchy);
        removeRenderTarget(pRenderer, pRenderTargetDebugGI);
    }
    void removeGIResources()
    {
        for (uint32_t i = 0; i < gDataBufferCount; ++i)
        {
            removeResource(pGIConstants[i]);
        }
        removeResource(pBlueNoise);
        removeResource(pGPUHashKeys);
        removeResource(pGPUHashValues);
        removeResource(pAtomicSPD);
        removeResource(pRayCount);
        removeResource(pDispatchArgs);
        removeResource(pLightGridCount);
        removeResource(pLightGrid);
        for (uint32_t i = 0; i < CASCADE_COUNT; i++)
        {
            removeResource(pProbeVolumesL0[i]);
        }
        for (uint32_t i = 0; i < CASCADE_L1_TEXTURES_COUNT; i++)
        {
            removeResource(pProbeVolumesL1[i]);
        }
    }

    void addGIShaders()
    {
        // Debug GI
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mVert.pFileName = "fsq.vert";
            shaderDesc.mFrag.pFileName = "DebugGI.frag";
            addShader(pRenderer, &shaderDesc, &pShaderDebugGI);
        }
        // Light Grid
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "LightGrid.comp";
            addShader(pRenderer, &shaderDesc, &pShaderLightGrid);
        }
        // Compute GI Inputs
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "ComputeGIInputs.comp";
            addShader(pRenderer, &shaderDesc, &pShaderComputeGIInputs);
        }

        // Depth Hierarchy
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "DepthSPD.comp";
            addShader(pRenderer, &shaderDesc, &pShaderSPD);
        }

        // Ray March
        {
            ShaderLoadDesc shaderDesc = {};
#if defined(RAY_MARCHING_ENABLED)
            shaderDesc.mComp.pFileName = "PreTrace_RayMarch.comp";
#else
            shaderDesc.mComp.pFileName = "PreTrace.comp";
#endif
            addShader(pRenderer, &shaderDesc, &pShaderPreTrace);
        }

        // Dispatch Args
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "PrepareDispatchArgs.comp";
            addShader(pRenderer, &shaderDesc, &pShaderDispatchArgs);
        }

        // RayGen
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "RayGen.comp";
            addShader(pRenderer, &shaderDesc, &pShaderRayGen);
        }

#if 0
        // Shade Hits
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "ShadeHits.comp";
            addShader(pRenderer, &shaderDesc, &pShaderShadeHits);
        }
#endif

        // Clear Hash
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "ClearGpuHash.comp";
            addShader(pRenderer, &shaderDesc, &pShaderClearHash);
        }

        // Radiance Hash
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "RadianceHash.comp";
            addShader(pRenderer, &shaderDesc, &pShaderRadianceHash);
        }

        // Resolve radiance Hash
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "ResolveRadianceHash.comp";
            addShader(pRenderer, &shaderDesc, &pShaderResolveRadianceHash);
        }

        // Temporal resample
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "TemporalResample.comp";
            addShader(pRenderer, &shaderDesc, &pShaderTemporalResample);
        }

        // Resample
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "Resample.comp";
            addShader(pRenderer, &shaderDesc, &pShaderResample);
        }

        // Prefilter
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "Prefilter.comp";
            addShader(pRenderer, &shaderDesc, &pShaderPrefilter);
        }

        // HistoryFix
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "HistoryFix.comp";
            addShader(pRenderer, &shaderDesc, &pShaderHistoryFix);
        }

        // Post Blur
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "PostBlur0.comp";
            addShader(pRenderer, &shaderDesc, &pShaderPostBlur[0]);

            shaderDesc = {};
            shaderDesc.mComp.pFileName = "PostBlur1.comp";
            addShader(pRenderer, &shaderDesc, &pShaderPostBlur[1]);
        }

        // Cascades
        {
            char name[20];
            for (uint32_t i = 0; i < CASCADE_COUNT; i++)
            {
                snprintf(name, 20, "TraceProbes%d.comp", i);
                ShaderLoadDesc shaderDesc = {};
                shaderDesc.mComp.pFileName = name;
                addShader(pRenderer, &shaderDesc, &pShaderTraceProbes[i]);
            }
        }
#if 0

        // Copy Depth
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "CopyDepth.comp";
            addShader(pRenderer, &shaderDesc, &pShaderCopyDepth);
        }

        // Reproject Hits
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "ReprojectHits.comp";
            addShader(pRenderer, &shaderDesc, &pShaderReprojectHits);
        }
        // Write Prev Col
        {
            ShaderLoadDesc shaderDesc = {};
            shaderDesc.mComp.pFileName = "WritePrevCol.comp";
            addShader(pRenderer, &shaderDesc, &pShaderWritePrevCol);
        }

#endif
    }

    void addGIPipelines()
    {
        RasterizerStateDesc rasterizerStateCullNoneDesc = { CULL_MODE_NONE };
        PipelineDesc        pipelineDesc = {};
        PIPELINE_LAYOUT_DESC(pipelineDesc, SRT_LAYOUT_DESC(SrtRayTrace, Persistent), SRT_LAYOUT_DESC(SrtRayTrace, PerFrame),
                             SRT_LAYOUT_DESC(SrtRayTrace, PerBatch), NULL);

        // Compute GI inputs
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderComputeGIInputs;
            addPipeline(pRenderer, &pipelineDesc, &pPipelineComputeGIInputs);
        }

        // Depth Hierarchy generation with FFX SPD
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderSPD;
            addPipeline(pRenderer, &pipelineDesc, &pPipelineSPD);
        }

        // Pre trace with optional ray marching
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderPreTrace;
            addPipeline(pRenderer, &pipelineDesc, &pPipelinePreTrace);
        }

        // Dispatch Args
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderDispatchArgs;
            addPipeline(pRenderer, &pipelineDesc, &pPipelineDispatchArgs);
        }

        // RayGen
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderRayGen;
            addPipeline(pRenderer, &pipelineDesc, &pPipelineRayGen);
        }

#if 0
        // Shade Hits
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderShadeHits;
            addPipeline(pRenderer, &pipelineDesc, &pPipelineShadeHits);
        }
#endif

        // Clear GPU Hash
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderClearHash;
            addPipeline(pRenderer, &pipelineDesc, &pPipelineClearHash);
        }

        // Radiance Hash
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderRadianceHash;
            addPipeline(pRenderer, &pipelineDesc, &pPipelineRadianceHash);
        }

        // Resolve radiance Hash
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderResolveRadianceHash;
            addPipeline(pRenderer, &pipelineDesc, &pPipelineResolveRadianceHash);
        }

        // Temporal resample
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderTemporalResample;
            addPipeline(pRenderer, &pipelineDesc, &pPipelineTemporalResample);
        }

        // Resample
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderResample;
            addPipeline(pRenderer, &pipelineDesc, &pPipelineResample);
        }

        // Prefilter
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderPrefilter;
            addPipeline(pRenderer, &pipelineDesc, &pPipelinePrefilter);
        }

        // History fix
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderHistoryFix;
            addPipeline(pRenderer, &pipelineDesc, &pPipelineHistoryFix);
        }

        // Post Blur
        { { pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
        ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
        computePipelineSettings.pShaderProgram = pShaderPostBlur[0];
        addPipeline(pRenderer, &pipelineDesc, &pPipelinePostBlur[0]);
    }
    {
        pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
        ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
        computePipelineSettings.pShaderProgram = pShaderPostBlur[1];
        addPipeline(pRenderer, &pipelineDesc, &pPipelinePostBlur[1]);
    }
}
// Light Grid
{
    pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
    ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
    computePipelineSettings.pShaderProgram = pShaderLightGrid;
    addPipeline(pRenderer, &pipelineDesc, &pPipelineLightGrid);
}
// Trace Probes
{
    pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
    ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
    for (uint32_t i = 0; i < CASCADE_COUNT; i++)
    {
        computePipelineSettings.pShaderProgram = pShaderTraceProbes[i];
        addPipeline(pRenderer, &pipelineDesc, &pPipelineTraceProbes[i]);
    }
}
#if 0

        // Copy Depth
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderCopyDepth;
            addPipeline(pRenderer, &pipelineDesc, &pPipelineCopyDepth);
        }

        // Reproject Hits
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderReprojectHits;
            addPipeline(pRenderer, &pipelineDesc, &pPipelineReprojectHits);
        }

        // Write Prev Color
        {
            pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
            ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
            computePipelineSettings.pShaderProgram = pShaderWritePrevCol;
            addPipeline(pRenderer, &pipelineDesc, &pPipelineWritePrevCol);
        }

#endif
// Debug GI
{
    pipelineDesc.mType = PIPELINE_TYPE_GRAPHICS;
    GraphicsPipelineDesc& pipelineSettings = pipelineDesc.mGraphicsDesc;
    pipelineSettings = { 0 };
    pipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
    pipelineSettings.pRasterizerState = &rasterizerStateCullNoneDesc;
    pipelineSettings.mRenderTargetCount = 1;
    pipelineSettings.pColorFormats = &pRenderTargetDebugGI->mFormat;
    pipelineSettings.mSampleCount = pSwapChain->ppRenderTargets[0]->mSampleCount;
    pipelineSettings.mSampleQuality = pSwapChain->ppRenderTargets[0]->mSampleQuality;
    pipelineSettings.pShaderProgram = pShaderDebugGI;
    addPipeline(pRenderer, &pipelineDesc, &pPipelineDebugGI);
}
}

// Render Passes
/************************************************************************/

void computeGI(Cmd* cmd)
{
    cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "RTGI");
    // Resource Transition
    {
        TextureBarrier tBarrier;
        tBarrier = { FILTERED_RESULT, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
        cmdResourceBarrier(cmd, 0, NULL, 1, &tBarrier, 0, NULL);
    }

    // Preparation
    {
        cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Preparation");

        cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Compute Light Grid");
        computeLightGrid(cmd);
        cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);

        cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Compute GI Inputs");
        computeGIInputs(cmd);
        cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);

#if defined(RAY_MARCHING_ENABLED)
        cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Compute Depth Hierarchy");
        computeDepthHierarchy(cmd);
        cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
#endif

        cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
    }

    // Sampling
    {
        cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Sampling");

        cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Ray March");
        rayMarch(cmd);
        cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);

        cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Prepare Dispatch Args Ray Gen");
        prepareDispatchArgs(cmd);
        cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);

        cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Trace Probes");
        traceProbes(cmd);
        cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);

        cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Ray Gen");
        rayGen(cmd);
        cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);

        cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
    }

    // Denoising
    {
        cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Denoising");

        if (gRadianceHashEnabled)
        {
            cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Clear for radiance hash");
            clearHash(cmd);
            cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);

            cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Populate radiance hash");
            applyRadianceHash(cmd);
            cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
        }

        {
            cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Temporal resample");
            temporalResample(cmd);
            cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
        }

        {
            cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Resample");
            resample(cmd);
            cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
        }

        {
            cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Clear for frustum hash");
            clearHash(cmd);
            cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
        }

        {
            cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Prefilter");
            prefilter(cmd);
            cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
        }

        {
            cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "History fix");
            historyFix(cmd);
            cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
        }

        if (gPostBlur)
        {
            cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Post blur");
            postBlur(cmd);
            cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
        }

        cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
    }

    // Resource Transition
    {
        TextureBarrier tBarrier;
        tBarrier = { FILTERED_RESULT, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
        cmdResourceBarrier(cmd, 0, NULL, 1, &tBarrier, 0, NULL);
    }
    // --------------------
    // Debug
    cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Debug GI");
    debugGI(cmd);
    cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);

    cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
}

void computeLightGrid(Cmd* cmd)
{
    if (gIndirectPointLights)
    {
        uint32_t dispatchCount = (uint32_t)(MAX_LIGHT_COUNT / 256);
        cmdBindPipeline(cmd, pPipelineLightGrid);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        cmdDispatch(cmd, dispatchCount, 1, 1);
    }
}

void computeGIInputs(Cmd* cmd)
{
    // Execution
    {
        cmdBindPipeline(cmd, pPipelineComputeGIInputs);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        uint2    traceDims = GetTraceDims();
        uint32_t groupX = computeDispatchSize(traceDims.x, 8);
        uint32_t groupY = computeDispatchSize(traceDims.y, 8);
        cmdDispatch(cmd, groupX, groupY, 1);
    }
}
void computeDepthHierarchy(Cmd* cmd)
{
    // Resource Transition
    {
        TextureBarrier barrier[1] = { { pDepthHierarchy, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS } };
        cmdResourceBarrier(cmd, 0, NULL, 1, barrier, 0, NULL);
    }

    // Execution
    {
        cmdBindPipeline(cmd, pPipelineSPD);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        uint2    traceDims = GetTraceDims();
        uint32_t groupX = computeDispatchSize(traceDims.x, 64);
        uint32_t groupY = computeDispatchSize(traceDims.y, 64);
        cmdDispatch(cmd, groupX, groupY, 1);
    }

    // Resource Transition
    {
        TextureBarrier barrier[1] = { { pDepthHierarchy, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE } };
        cmdResourceBarrier(cmd, 0, NULL, 1, barrier, 0, NULL);
    }
}
void traceProbes(Cmd* cmd)
{
    if (!gSecondBounceEnabled)
    {
        return;
    }

    // Resource Transition
    for (int i = 0; i < CASCADE_COUNT; ++i)
    {
        TextureBarrier tBarriers[4];

        tBarriers[0] = { pProbeVolumesL0[i], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };

        tBarriers[1] = { pProbeVolumesL1[i * CASCADE_L1_CHANNELS_COUNT + 0], RESOURCE_STATE_SHADER_RESOURCE,
                         RESOURCE_STATE_UNORDERED_ACCESS };
        tBarriers[2] = { pProbeVolumesL1[i * CASCADE_L1_CHANNELS_COUNT + 1], RESOURCE_STATE_SHADER_RESOURCE,
                         RESOURCE_STATE_UNORDERED_ACCESS };
        tBarriers[3] = { pProbeVolumesL1[i * CASCADE_L1_CHANNELS_COUNT + 2], RESOURCE_STATE_SHADER_RESOURCE,
                         RESOURCE_STATE_UNORDERED_ACCESS };

        cmdResourceBarrier(cmd, 0, NULL, 4, tBarriers, 0, NULL);
    }

    // Execution
    for (int i = 0; i < CASCADE_COUNT; ++i)
    {
        cmdBindPipeline(cmd, pPipelineTraceProbes[i]);

        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);

        const uint32_t groupX = computeDispatchSize(CASCADE_SIZE, 4);
        const uint32_t groupY = computeDispatchSize(CASCADE_SIZE, 4);
        const uint32_t groupZ = computeDispatchSize(CASCADE_SIZE, 4);
        cmdDispatch(cmd, groupX, groupY, groupZ);
    }

    // Resource Transition
    for (int i = 0; i < CASCADE_COUNT; ++i)
    {
        TextureBarrier tBarriers[4];

        tBarriers[0] = { pProbeVolumesL0[i], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };

        tBarriers[1] = { pProbeVolumesL1[i * CASCADE_L1_CHANNELS_COUNT + 0], RESOURCE_STATE_UNORDERED_ACCESS,
                         RESOURCE_STATE_SHADER_RESOURCE };
        tBarriers[2] = { pProbeVolumesL1[i * CASCADE_L1_CHANNELS_COUNT + 1], RESOURCE_STATE_UNORDERED_ACCESS,
                         RESOURCE_STATE_SHADER_RESOURCE };
        tBarriers[3] = { pProbeVolumesL1[i * CASCADE_L1_CHANNELS_COUNT + 2], RESOURCE_STATE_UNORDERED_ACCESS,
                         RESOURCE_STATE_SHADER_RESOURCE };

        cmdResourceBarrier(cmd, 0, NULL, 4, tBarriers, 0, NULL);
    }
}

void rayMarch(Cmd* cmd)
{
    // Resource Transition
    {
        TextureBarrier barrier[1] = { { PREFETCHED_GBUFFER, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS } };
        cmdResourceBarrier(cmd, 0, NULL, 1, barrier, 0, NULL);
    }

    // Execution
    {
        cmdBindPipeline(cmd, pPipelinePreTrace);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        uint2    traceDims = GetTraceDims();
        uint32_t groupX = computeDispatchSize(traceDims.x, 8);
        uint32_t groupY = computeDispatchSize(traceDims.y, 8);
        cmdDispatch(cmd, groupX, groupY, 1);
    }
}

void prepareDispatchArgs(Cmd* cmd)
{
    // Resource Transition
    {
        const uint32_t tBarrNum = 2;
        uint32_t       tBarrCounter = 0;
        TextureBarrier tBarriers[tBarrNum];
        tBarriers[tBarrCounter++] = { RAYGEN_OUTPUT, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        tBarriers[tBarrCounter++] = { RAYLIST, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        const uint32_t barrNum = 2;
        uint32_t       barrCounter = 0;
        BufferBarrier  barriers[barrNum];
        barriers[barrCounter++] = { pRayCount, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        barriers[barrCounter++] = { pDispatchArgs, RESOURCE_STATE_INDIRECT_ARGUMENT, RESOURCE_STATE_UNORDERED_ACCESS };
        cmdResourceBarrier(cmd, barrNum, barriers, tBarrNum, tBarriers, 0, NULL);
    }

    // Execution
    {
        cmdBindPipeline(cmd, pPipelineDispatchArgs);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        cmdDispatch(cmd, 1, 1, 1);
    }
}

void rayGen(Cmd* cmd)
{
    // Resource Transition
    {
        const uint32_t barrNum = 2;
        uint32_t       barrCounter = 0;
        BufferBarrier  barriers[barrNum];
        barriers[barrCounter++] = { pRayCount, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        barriers[barrCounter++] = { pDispatchArgs, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT };
        cmdResourceBarrier(cmd, barrNum, barriers, 0, NULL, 0, NULL);
    }

    // Execution
    {
        cmdBindPipeline(cmd, pPipelineRayGen);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        cmdExecuteIndirect(cmd, INDIRECT_DISPATCH, 1, pDispatchArgs, 0, NULL, 0);
    }

    // Resource Transition
    {
        TextureBarrier tBarriers[1] = { { RAYGEN_OUTPUT, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS } };
        cmdResourceBarrier(cmd, 0, NULL, 1, tBarriers, 0, NULL);
    }
}

void clearHash(Cmd* cmd)
{
    // Execution
    {
        cmdBindPipeline(cmd, pPipelineClearHash);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        const uint32_t groupX = computeDispatchSize(GPU_HASH_SIZE, 64);
        cmdDispatch(cmd, groupX, 1, 1);
    }

    // Resource Transition
    {
        const uint32_t barrNum = 2;
        uint32_t       barrCounter = 0;
        BufferBarrier  barriers[barrNum];
        barriers[barrCounter++] = { pGPUHashKeys, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        barriers[barrCounter++] = { pGPUHashValues, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };

        cmdResourceBarrier(cmd, barrNum, barriers, 0, NULL, 0, NULL);
    }
}

void applyRadianceHash(Cmd* cmd)
{
    // Resource Transition
    {
        const uint32_t tBarrNum = 1;
        uint32_t       tBarrCounter = 0;
        TextureBarrier tBarriers[tBarrNum];
        tBarriers[tBarrCounter++] = { RAYGEN_OUTPUT, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };

        cmdResourceBarrier(cmd, 0, NULL, tBarrNum, tBarriers, 0, NULL);
    }

    uint2    traceDims = GetTraceDims();
    uint32_t groupX = computeDispatchSize(traceDims.x, 8);
    uint32_t groupY = computeDispatchSize(traceDims.y, 8);

    // Populate hash
    {
        cmdBindPipeline(cmd, pPipelineRadianceHash);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        cmdDispatch(cmd, groupX, groupY, 1);
    }

    // Resource Transition
    {
        const uint32_t barrNum = 2;
        uint32_t       barrCounter = 0;
        BufferBarrier  barriers[barrNum];
        barriers[barrCounter++] = { pGPUHashKeys, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        barriers[barrCounter++] = { pGPUHashValues, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };

        cmdResourceBarrier(cmd, barrNum, barriers, 0, NULL, 0, NULL);
    }

    // Resolve hash
    {
        cmdBindPipeline(cmd, pPipelineResolveRadianceHash);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        cmdDispatch(cmd, groupX, groupY, 1);
    }
}

void temporalResample(Cmd* cmd)
{
    // Resource Transition
    {
        TextureBarrier tBarriers[3];
        tBarriers[0] = { RAYGEN_OUTPUT, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        tBarriers[1] = { LAST_RESERVOIRS, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        tBarriers[2] = { LAST_PREFETCHED_GBUFFER, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };

        cmdResourceBarrier(cmd, 0, NULL, 3, tBarriers, 0, NULL);
    }

    // Execution
    {
        cmdBindPipeline(cmd, pPipelineTemporalResample);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        uint2    traceDims = GetTraceDims();
        uint32_t groupX = computeDispatchSize(traceDims.x, 8);
        uint32_t groupY = computeDispatchSize(traceDims.y, 8);
        cmdDispatch(cmd, groupX, groupY, 1);
    }
}

void resample(Cmd* cmd)
{
    // Resource Transition
    {
        TextureBarrier tBarriers[4];
        tBarriers[0] = { RAYGEN_OUTPUT, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        tBarriers[1] = { LAST_FRAME, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        tBarriers[2] = { LAST_PREFETCHED_GBUFFER, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        tBarriers[3] = { INPUT_HISTORY, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };

        cmdResourceBarrier(cmd, 0, NULL, 4, tBarriers, 0, NULL);
    }

    // Execution
    {
        cmdBindPipeline(cmd, pPipelineResample);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        uint2    traceDims = GetTraceDims();
        uint32_t groupX = computeDispatchSize(traceDims.x, 8);
        uint32_t groupY = computeDispatchSize(traceDims.y, 8);
        cmdDispatch(cmd, groupX, groupY, 1);
    }
}

void prefilter(Cmd* cmd)
{
    // Resource Transition
    {
        TextureBarrier tBarriers[1];
        tBarriers[0] = { LAST_FRAME_INTERMEDIATE, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };

        cmdResourceBarrier(cmd, 0, NULL, 1, tBarriers, 0, NULL);
    }

    // Execution
    {
        cmdBindPipeline(cmd, pPipelinePrefilter);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        uint2    traceDims = GetTraceDims();
        uint32_t groupX = computeDispatchSize(traceDims.x, 8);
        uint32_t groupY = computeDispatchSize(traceDims.y, 8);
        cmdDispatch(cmd, groupX, groupY, 1);
    }

    // Resource Transition
    {
        TextureBarrier tBarriers[2];
        tBarriers[0] = { SPATIAL_WEIGHTS, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        tBarriers[1] = { HISTORY_FIX_INPUT, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };

        cmdResourceBarrier(cmd, 0, NULL, 2, tBarriers, 0, NULL);
    }
}

void historyFix(Cmd* cmd)
{
    // Resource Transition
    {
        BufferBarrier bBarriers[2];
        bBarriers[0] = { pGPUHashKeys, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        bBarriers[1] = { pGPUHashValues, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };

        TextureBarrier tBarriers[1];
        tBarriers[0] = { FILTERED_RESULT, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };

        cmdResourceBarrier(cmd, 2, bBarriers, 1, tBarriers, 0, NULL);
    }

    // Execution
    {
        cmdBindPipeline(cmd, pPipelineHistoryFix);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        uint2    traceDims = GetTraceDims();
        uint32_t groupX = computeDispatchSize(traceDims.x, 8);
        uint32_t groupY = computeDispatchSize(traceDims.y, 8);
        cmdDispatch(cmd, groupX, groupY, 1);
    }
}

void postBlur(Cmd* cmd)
{
    uint2    traceDims = GetTraceDims();
    uint32_t groupX = computeDispatchSize(traceDims.x, 8);
    uint32_t groupY = computeDispatchSize(traceDims.y, 8);
    // Running post blurs twice so that it goes back to the original target
    for (int i = 0; i < 2; i++)
    {
        // Resource Transition
        {
            TextureBarrier tBarriers[1];
            tBarriers[0] = { POST_BLUR_SOURCE, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
            cmdResourceBarrier(cmd, 0, NULL, 1, tBarriers, 0, NULL);
        }
        cmdBindPipeline(cmd, pPipelinePostBlur[i % 2]);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        cmdDispatch(cmd, groupX, groupY, 1);
    }
}

#if 0
void shadeHits(Cmd* cmd)
{
    // Resource Transition
    {
        const uint32_t tBarrNum = 1;
        uint32_t       tBarrCounter = 0;
        TextureBarrier tBarriers[tBarrNum];
        tBarriers[tBarrCounter++] = { pIntermediateGI1, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };

        const uint32_t barrNum = 2;
        uint32_t       barrCounter = 0;
        BufferBarrier  barriers[barrNum];
        barriers[barrCounter++] = { pRayCount, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        barriers[barrCounter++] = { pDispatchArgs, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT };
        cmdResourceBarrier(cmd, barrNum, barriers, tBarrNum, tBarriers, 0, NULL);
    }

    // Execution
    {
        cmdBindPipeline(cmd, pPipelineShadeHits);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        cmdExecuteIndirect(cmd, INDIRECT_DISPATCH, 1, pDispatchArgs, 0, NULL, 0);
    }
}


void reprojectHits(Cmd* cmd)
{
    // Resource Transition
    {
        const uint32_t tBarrNum = 2;
        uint32_t       tBarrCounter = 0;
        TextureBarrier tBarriers[tBarrNum];
        tBarriers[tBarrCounter++] = { pIntermediateGI1, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
        tBarriers[tBarrCounter++] = { pIntermediateGI2, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };

        cmdResourceBarrier(cmd, 0, NULL, tBarrNum, tBarriers, 0, NULL);
    }

    // Execution
    {
        cmdBindPipeline(cmd, pPipelineReprojectHits);
        cmdBindDescriptorSet(cmd, 0, pDescriptorRayTracePerBatch);
        const uint32_t numThreads = 8;
        const uint32_t groupX = round_up(pNormalTexture->mWidth, numThreads) / numThreads;
        const uint32_t groupY = round_up(pNormalTexture->mHeight, numThreads) / numThreads;
        cmdDispatch(cmd, groupX, groupY, 1);
    }
}
#endif
void debugGI(Cmd* cmd)
{
    // Resource Transition
    {
        const uint32_t      rtBarrNum = 1;
        uint32_t            rtBarrCounter = 0;
        RenderTargetBarrier rtBarriers[rtBarrNum];
        rtBarriers[rtBarrCounter++] = { pRenderTargetDebugGI, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET };

        cmdResourceBarrier(cmd, 0, NULL, 0, NULL, rtBarrNum, rtBarriers);
    }

    // Execution
    {
        cmdBindPipeline(cmd, pPipelineDebugGI);

        BindRenderTargetsDesc bindRenderTargets = {};
        bindRenderTargets.mRenderTargetCount = 1;
        bindRenderTargets.mRenderTargets[0] = { pRenderTargetDebugGI, LOAD_ACTION_CLEAR };
        cmdBindRenderTargets(cmd, &bindRenderTargets);
        cmdSetViewport(cmd, 0.0f, 0.0f, (float)pRenderTargetDebugGI->mWidth, (float)pRenderTargetDebugGI->mHeight, 0.0f, 1.0f);
        cmdSetScissor(cmd, 0, 0, pRenderTargetDebugGI->mWidth, pRenderTargetDebugGI->mHeight);

        cmdDraw(cmd, 3, 0);

        cmdBindRenderTargets(cmd, NULL);
    }
    // Resource Transition
    {
        const uint32_t      rtBarrNum = 1;
        uint32_t            rtBarrCounter = 0;
        RenderTargetBarrier rtBarriers[rtBarrNum];
        rtBarriers[rtBarrCounter++] = { pRenderTargetDebugGI, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };

        cmdResourceBarrier(cmd, 0, NULL, 0, NULL, rtBarrNum, rtBarriers);
    }
}

void setupDebugTexturesWindow()
{
    float2 screenSize = { (float)pRenderTargetVBPass->mWidth, (float)pRenderTargetVBPass->mHeight };
    float2 texSize = screenSize * gDebugTextureScale;

    gDebugTexturesWindowDesc = {};
    gDebugTexturesWindowDesc.mStartPos = vec2(0.0f, screenSize.y - texSize.y - 50.f);
    gDebugTexturesWindowDesc.mStartSize = vec2(600.0f, 550.0f);
    gDebugTexturesWindowDesc.pWindowTitle = "Debug RTs";
    gDebugTexturesWindowDesc.mFlags =
        UI_WINDOW_TITLE | UI_WINDOW_SCALABLE | UI_WINDOW_MOVABLE | UI_WINDOW_MINIMIZABLE | UI_WINDOW_BORDER | UI_WINDOW_INIT_HEIGHT_FIT;

    // register Lua
    {
        LuaWidgetVariableDesc luaVarDesc = {};
        luaVarDesc.mWidgetType = WIDGET_TYPE_SLIDER_FLOAT;
        luaVarDesc.pLabel = "Texture Scale";
        luaVarDesc.pFloat = &gDebugTextureScale;
        luaRegisterWidgetVariable(&luaVarDesc);
    }
}
#endif
#if defined(REMOTE_SERVER)
void cinematicPostFx(uint32_t currentCameraFrame)
{
    static float originalCameraWalkingSpeed = -1.0f;
    float        focusDistance = 10.0f;
    float        focalLen = 22.f;
    float        aperture = 1.0f;
    float        saturation = 0.5f;

    const float3 noFilter = { 1.0f, 1.0f, 1.0f };
    const float3 warmFilter = { 1.2f, 0.9f, 0.6f };
    const float  lowMaxCOC = 0.5f;
    const float  highMaxCOC = 0.2f;

    float3 colorFilters = { 0.8f, 1.0f, 1.2f };
    float  maxSensorCOC = lowMaxCOC;

    if (originalCameraWalkingSpeed < 0.0f)
    {
        originalCameraWalkingSpeed = gCameraWalkingSpeed;
    }

    // act 1
    // slightly desaturated, cooler tones and wider FOV to emphasize
    // confines of the corridor. Slower speed to start with.
    if (currentCameraFrame < 1000)
    {
        gCameraWalkingSpeed = originalCameraWalkingSpeed * 0.6f;
    }

    // act 2
    // upstars balcony
    // speed up again and add a warm color filter. return saturation to 1.
    // bring in DOF to focus on items on the balcony
    else if (currentCameraFrame >= 1000 && currentCameraFrame < 1300)
    {
        float t = (float)(currentCameraFrame - 1000) / 300.0f;
        focusDistance = lerp(10.0f, 4.0f, t);
        colorFilters = lerp({ 0.8f, 1.0f, 1.2f }, warmFilter, t);
        maxSensorCOC = lerp(lowMaxCOC, highMaxCOC, t);
        saturation = lerp(0.6f, 1.0f, t);
        // focalLen = lerp(17.0f, 21.0f, t);
        aperture = lerp(1.0f, 53.0f, t);

        gCameraWalkingSpeed = lerp(originalCameraWalkingSpeed * 0.6f, originalCameraWalkingSpeed, t);
    }
    // continue act 2
    else if (currentCameraFrame >= 1300 && currentCameraFrame < 3200)
    {
        focusDistance = 4.0f;
        colorFilters = warmFilter;
        maxSensorCOC = highMaxCOC;
        saturation = 1.0f;
        // focalLen = 21.0f;
        aperture = 53.0f;

        gCameraWalkingSpeed = originalCameraWalkingSpeed;
    }
    // act 3
    // slow down, and bring attention to the tree. decrease aperture
    // and increase focus distance
    else if (currentCameraFrame >= 3200 && currentCameraFrame < 3500)
    {
        float t = (float)(currentCameraFrame - 3200) / 300.0f;
        focusDistance = lerp(4.0f, 10.0f, t);
        colorFilters = lerp(warmFilter, noFilter, t);
        maxSensorCOC = highMaxCOC;
        saturation = 1.0f;
        // focalLen = 21.0f;
        aperture = lerp(53.0f, 15.0f, t);

        gCameraWalkingSpeed = lerp(originalCameraWalkingSpeed, originalCameraWalkingSpeed * 0.2f, t);
    }
    // act 4
    // walking down stairs looking at photos
    else if (currentCameraFrame >= 3500 && currentCameraFrame < 3900)
    {
        float t = (float)(currentCameraFrame - 3500) / 400.0f;
        focusDistance = lerp(10.0f, 3.0f, t);
        colorFilters = noFilter;
        maxSensorCOC = highMaxCOC;
        saturation = 1.0f;
        // focalLen = 21.0f;
        aperture = lerp(15.0f, 40.0f, t);

        gCameraWalkingSpeed = lerp(originalCameraWalkingSpeed * 0.2f, originalCameraWalkingSpeed * 0.6f, t);
    }
    // continue act 4
    else if (currentCameraFrame >= 3900 && currentCameraFrame < 5100)
    {
        focusDistance = 3.0f;
        colorFilters = noFilter;
        maxSensorCOC = highMaxCOC;
        saturation = 1.0f;
        // focalLen = 21.0f;
        aperture = 40.0f;

        gCameraWalkingSpeed = originalCameraWalkingSpeed * 0.6f;
    }
    // continue act 4
    else if (currentCameraFrame >= 5100 && currentCameraFrame < 5400)
    {
        float t = (float)(currentCameraFrame - 5100) / 300.0f;
        focusDistance = lerp(3.0f, 10.0f, t);
        colorFilters = noFilter;
        maxSensorCOC = lerp(highMaxCOC, lowMaxCOC, t);
        saturation = 1.0f;
        // focalLen = 21.0f;
        aperture = lerp(53.0f, 15.0f, t);
    }
    // continue act 4
    else if (currentCameraFrame >= 5400 && currentCameraFrame < 5700)
    {
        float t = (float)(currentCameraFrame - 5400) / 300.0f;
        focusDistance = lerp(10.0f, 4.0f, t);
        colorFilters = noFilter;
        maxSensorCOC = lerp(lowMaxCOC, highMaxCOC, t);
        saturation = 1.0f;
        aperture = lerp(15.0f, 53.0f, t);

        gCameraWalkingSpeed = lerp(originalCameraWalkingSpeed * 0.6f, originalCameraWalkingSpeed * 0.3f, t);
    }
    // act 5: past stairs through courtyard
    else if (currentCameraFrame >= 5700 && currentCameraFrame < 6200)
    {
        float t = (float)(currentCameraFrame - 5700) / 500.0f;
        focusDistance = lerp(4.0f, 10.0f, t);
        colorFilters = lerp(noFilter, warmFilter, t);
        maxSensorCOC = lerp(highMaxCOC, lowMaxCOC, t);
        saturation = 1.0f;
        aperture = lerp(53.0f, 10.f, t);
        gCameraWalkingSpeed = lerp(originalCameraWalkingSpeed * 0.3f, originalCameraWalkingSpeed, t);
    }
    // continue act 5
    else if (currentCameraFrame >= 6200 && currentCameraFrame < 7500)
    {
        focusDistance = 10.0f;
        colorFilters = warmFilter;
        maxSensorCOC = lowMaxCOC;
        saturation = 1.0f;
        aperture = 10.f;
    }
    // act 6: pan around the tree
    else if (currentCameraFrame >= 7500 && currentCameraFrame < 7700)
    {
        float t = (float)(currentCameraFrame - 7500) / 200.0f;
        focusDistance = 10.0f;
        colorFilters = warmFilter;
        maxSensorCOC = lerp(lowMaxCOC, highMaxCOC, t);
        saturation = 1.0f;
        aperture = lerp(10.f, 53.f, t);
    }
    // continue act 6
    else if (currentCameraFrame >= 7700 && currentCameraFrame < 8200)
    {
        float t = (float)(currentCameraFrame - 7700) / 500.0f;
        focusDistance = lerp(10.0f, 3.0f, t);
        colorFilters = warmFilter;
        maxSensorCOC = highMaxCOC;
        saturation = 1.0f;
        aperture = 53.0f;
    }
    // continue act 6
    else if (currentCameraFrame >= 8200 && currentCameraFrame < 8900)
    {
        float t = (float)(currentCameraFrame - 8200) / 700.0f;
        focusDistance = lerp(3.0f, 8.0f, t);
        colorFilters = warmFilter;
        maxSensorCOC = highMaxCOC;
        saturation = 1.0f;
        aperture = 53.0f;
    }
    // continue act 6
    else if (currentCameraFrame >= 8900 && currentCameraFrame < 9800)
    {
        float t = (float)(currentCameraFrame - 8900) / 900.0f;
        focusDistance = lerp(8.0f, 3.0f, t);
        colorFilters = warmFilter;
        maxSensorCOC = highMaxCOC;
        saturation = 1.0f;
        aperture = 53.0f;
    }
    // act 7
    // transition to B&W when passing behind banner
    else if (currentCameraFrame >= 9800 && currentCameraFrame < 10000)
    {
        float t = (float)(currentCameraFrame - 9800) / 200.0f;
        focusDistance = lerp(9.0f, 10.0f, t);
        colorFilters = lerp(warmFilter, noFilter, t);
        maxSensorCOC = lerp(highMaxCOC, lowMaxCOC, t);
        saturation = lerp(1.0f, 0.f, t);
        aperture = lerp(53.0f, 10.0f, t);
    }
    // continue act 7
    else if (currentCameraFrame >= 10000 && currentCameraFrame < 11000)
    {
        focusDistance = 10.0f;
        colorFilters = noFilter;
        maxSensorCOC = 0.5f;
        saturation = 0.f;
        aperture = 10.0f;
    }
    // act 8
    // focus on fountain
    else if (currentCameraFrame >= 11000 && currentCameraFrame < 11300)
    {
        float t = (float)(currentCameraFrame - 11000) / 300.0f;
        focusDistance = lerp(9.0f, 5.0f, t);
        colorFilters = noFilter;
        maxSensorCOC = lerp(lowMaxCOC, highMaxCOC, t);
        saturation = 0.f;
        aperture = lerp(10.0f, 53.0f, t);
    }
    // act 9
    // backwards towards hall
    else if (currentCameraFrame >= 11300 && currentCameraFrame < 12250)
    {
        float t = (float)(currentCameraFrame - 11300) / 950.0f;
        focusDistance = lerp(5.0f, 4.0f, t);
        colorFilters = noFilter;
        maxSensorCOC = highMaxCOC;
        saturation = lerp(0.0f, 1.0f, t);
        aperture = 53.0f;
    }
    // continue act 9
    else if (currentCameraFrame >= 12250 && currentCameraFrame < 12500)
    {
        focusDistance = 4.0f;
        colorFilters = noFilter;
        maxSensorCOC = highMaxCOC;
        saturation = 1.0f;
        aperture = 53.0f;
    }
    // act 10
    // focus on all in courtyard
    else if (currentCameraFrame >= 12500 && currentCameraFrame < 12900)
    {
        float t = (float)(currentCameraFrame - 12500) / 400.0f;
        focusDistance = lerp(4.0f, 10.0f, t);
        colorFilters = noFilter;
        maxSensorCOC = lerp(highMaxCOC, lowMaxCOC, t);
        saturation = 1.0f;
        aperture = lerp(53.0f, 15.0f, t);
    }
    // continue act 10
    else if (currentCameraFrame >= 12900 && currentCameraFrame < 14000)
    {
        focusDistance = 10.0f;
        colorFilters = noFilter;
        maxSensorCOC = lowMaxCOC;
        saturation = 1.0f;
        aperture = 15.0f;
    }
    // transition to start state for the loop
    else if (currentCameraFrame >= 14000 && currentCameraFrame < 14300)
    {
        float t = (float)(currentCameraFrame - 14000) / 300.0f;
        focusDistance = 10.0f;
        colorFilters = lerp(noFilter, { 0.8f, 1.0f, 1.2f }, t);
        maxSensorCOC = lerp(highMaxCOC, lowMaxCOC, t);
        saturation = lerp(1.0f, 0.6f, t);
        aperture = lerp(53.0f, 1.0f, t);

        gCameraWalkingSpeed = lerp(originalCameraWalkingSpeed * 0.6f, originalCameraWalkingSpeed, t);
    }
    // maintain start state until loop begins
    else
    {
        focusDistance = 10.0f;
        colorFilters = { 0.8f, 1.0f, 1.2f };
        maxSensorCOC = lowMaxCOC;
        saturation = 0.6f;
        aperture = 1.0f;
    }
    gCameraPreset.camSettings.focusDistance = focusDistance;
    gCameraPreset.camSettings.focalLen = focalLen;
    gCameraPreset.camSettings.aperture = aperture;
    gCameraPreset.camSettings.sensorWidth = 36.0f;
    gCameraPreset.camSettings.sensorHeight = 24.0f;
    gCameraPreset.camSettings.ISO = 100.0f;
    gCameraPreset.postFXSettings.colorFilters = colorFilters;
    gCameraPreset.postFXSettings.colorSaturation = saturation;
    gCameraPreset.postFXSettings.maxSensorCOC = maxSensorCOC;
    gCameraPreset.postFXSettings.stages = POST_FX_STAGE_DOF | POST_FX_STAGE_COLOR_FILTERS;
}
#endif
}
;

// --------- Volumetric

float haltonSequence(int index, int base)
{
    float result = 0.0f;
    float f = 1.0f / base;
    int   i = index;
    while (i > 0.0f)
    {
        result += f * (i % base);
        i /= base;
        f /= base;
    }
    return result;
}

void computeHaltonSequence()
{
    for (uint i = 0; i < TEMPORAL_HISTORY_COUNT; i++)
    {
        // I prefer to use negative offset to reduce fog leaking through walls
        // reducing the strenth of the coefficient can reduce jagged edges when moving the camera
        float haltonScale = 1.0f;
        gHaltonSequence[i] = haltonScale * haltonSequence(i, 2) + gHaltonOffset;
    }
}

void Particle_System::initializeVolumetric()
{
    gFogQualityPreset = static_cast<FogQualityPreset>(gGpuSettings.mFogQuality);
    gSampleGI = gFogQualityPreset == FogQualityPreset::Low ? false : true;
}

void Particle_System::addVolumetricResources()
{
    uint32_t       froxelWidth = gFogQualityPreset == FogQualityPreset::Low ? FROXEL_WIDTH_LOW : FROXEL_WIDTH_MEDIUM;
    uint32_t       froxelHeight = gFogQualityPreset == FogQualityPreset::Low ? FROXEL_HEIGHT_LOW : FROXEL_HEIGHT_MEDIUM;
    uint32_t       froxelDepth = gFogQualityPreset == FogQualityPreset::Low ? FROXEL_DEPTH_LOW : FROXEL_DEPTH_MEDIUM;
    // Uniform buffer
    uint64_t       size = sizeof(VolumetricConstantData);
    BufferLoadDesc ubDesc = {};
    ubDesc.mDesc.mSize = size;
    ubDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    ubDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
    ubDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
    ubDesc.pData = NULL;
    ubDesc.mDesc.pName = "VolumetricUniformBuffer";

    for (uint32_t i = 0; i < gDataBufferCount; ++i)
    {
        ubDesc.ppBuffer = &pVolumetricConstantBuffers[i];
        addResource(&ubDesc, NULL);
    }

    // Volumetric gather, ~8mb (optional)
    BufferLoadDesc gatherMaterialBuffer = {};
    gatherMaterialBuffer.mDesc.mDescriptors = DESCRIPTOR_TYPE_RW_BUFFER | DESCRIPTOR_TYPE_BUFFER;
    gatherMaterialBuffer.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
    gatherMaterialBuffer.mDesc.mFirstElement = 0;
    gatherMaterialBuffer.mDesc.mStructStride = sizeof(VolumetricMaterialPacked);
    gatherMaterialBuffer.mDesc.mElementCount = froxelWidth * froxelHeight * froxelDepth;
    gatherMaterialBuffer.mDesc.mSize = gatherMaterialBuffer.mDesc.mStructStride * (uint64_t)gatherMaterialBuffer.mDesc.mElementCount;
    gatherMaterialBuffer.mDesc.mFlags = BUFFER_CREATION_FLAG_NONE;
    gatherMaterialBuffer.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
    gatherMaterialBuffer.mDesc.pName = "VolumetricGatherBuffer";
    gatherMaterialBuffer.pData = NULL;

    gatherMaterialBuffer.ppBuffer = &pVolumetricSeparateMaterialBuffer;
    addResource(&gatherMaterialBuffer, NULL);

    // Compute Light, 2 * (3mb or ~8mb)
    TextureDesc litMaterialTextureDesc = {};
    litMaterialTextureDesc.mArraySize = 1;
    litMaterialTextureDesc.mFormat = TinyImageFormat_R16G16B16A16_SFLOAT;
    litMaterialTextureDesc.mWidth = froxelWidth;
    litMaterialTextureDesc.mHeight = froxelHeight;
    litMaterialTextureDesc.mDepth = froxelDepth;
    litMaterialTextureDesc.mMipLevels = 1;
    litMaterialTextureDesc.mSampleCount = SAMPLE_COUNT_1;
    litMaterialTextureDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
    litMaterialTextureDesc.mDescriptors = DESCRIPTOR_TYPE_RW_TEXTURE | DESCRIPTOR_TYPE_TEXTURE;

    TextureLoadDesc litMaterialLoadDesc = {};
    litMaterialTextureDesc.pName = "LitMaterialTexture0";
    litMaterialLoadDesc.pDesc = &litMaterialTextureDesc;
    litMaterialLoadDesc.ppTexture = &pVolumetricLitMaterialTexture[0];
    addResource(&litMaterialLoadDesc, NULL);
    litMaterialTextureDesc.pName = "LitMaterialTexture1";
    litMaterialLoadDesc.ppTexture = &pVolumetricLitMaterialTexture[1];
    addResource(&litMaterialLoadDesc, NULL);

    // Screen space scatter, ~(3mb or 8mb)
    TextureDesc scatterTextureDesc = {};
    scatterTextureDesc.mArraySize = 1;
    scatterTextureDesc.mFormat = TinyImageFormat_R16G16B16A16_SFLOAT;
    scatterTextureDesc.mWidth = froxelWidth;
    scatterTextureDesc.mHeight = froxelHeight;
    scatterTextureDesc.mDepth = froxelDepth;
    scatterTextureDesc.mMipLevels = 1;
    scatterTextureDesc.mSampleCount = SAMPLE_COUNT_1;
    scatterTextureDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
    scatterTextureDesc.mDescriptors = DESCRIPTOR_TYPE_RW_TEXTURE | DESCRIPTOR_TYPE_TEXTURE;
    scatterTextureDesc.pName = "VolumetricScatterTexture";

    TextureLoadDesc scaterLoadDesc = {};
    scaterLoadDesc.pDesc = &scatterTextureDesc;
    scaterLoadDesc.ppTexture = &pVolumetricScreenSpaceScatterTexture;
    addResource(&scaterLoadDesc, NULL);

    // History and shadow, ~(400ko or 1mb)
    TextureDesc historyAndShadowDesc = {};
    historyAndShadowDesc.mArraySize = 1;
    historyAndShadowDesc.mFormat = TinyImageFormat_R8_UINT;
    historyAndShadowDesc.mWidth = froxelWidth;
    historyAndShadowDesc.mHeight = froxelHeight;
    historyAndShadowDesc.mDepth = froxelDepth;
    historyAndShadowDesc.mMipLevels = 1;
    historyAndShadowDesc.mSampleCount = SAMPLE_COUNT_1;
    historyAndShadowDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
    historyAndShadowDesc.mDescriptors = DESCRIPTOR_TYPE_RW_TEXTURE | DESCRIPTOR_TYPE_TEXTURE;
    historyAndShadowDesc.pName = "HistoryAndShadow";

    TextureLoadDesc histoireAndShadowLoadDesc = {};
    histoireAndShadowLoadDesc.pDesc = &historyAndShadowDesc;
    histoireAndShadowLoadDesc.mForceReset = true;
    histoireAndShadowLoadDesc.ppTexture = &pVolumetricHistoryAndShadowTexture;
    addResource(&histoireAndShadowLoadDesc, NULL);

    // Noise texture, ~ 65Kb
    TextureDesc noiseTextureDesc = {};
    noiseTextureDesc.mArraySize = 1;
    noiseTextureDesc.mFormat = TinyImageFormat_R8_UNORM;
    noiseTextureDesc.mWidth = NOISE_TEXTURE_WIDTH;
    noiseTextureDesc.mHeight = NOISE_TEXTURE_HEIGHT;
    noiseTextureDesc.mDepth = NOISE_TEXTURE_DEPTH;
    noiseTextureDesc.mMipLevels = 1;
    noiseTextureDesc.mSampleCount = SAMPLE_COUNT_1;
    noiseTextureDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
    noiseTextureDesc.mDescriptors = DESCRIPTOR_TYPE_RW_TEXTURE | DESCRIPTOR_TYPE_TEXTURE;
    noiseTextureDesc.pName = "VolumetricNoiseTexture";

    TextureLoadDesc noiseLoadDesc = {};
    noiseLoadDesc.pDesc = &noiseTextureDesc;
    noiseLoadDesc.ppTexture = &pVolumetricNoiseTexture;
    addResource(&noiseLoadDesc, NULL);
}

void Particle_System::removeVolumetricResources()
{
    removeResource(pVolumetricSeparateMaterialBuffer);
    removeResource(pVolumetricScreenSpaceScatterTexture);
    removeResource(pVolumetricLitMaterialTexture[0]);
    removeResource(pVolumetricLitMaterialTexture[1]);
    removeResource(pVolumetricHistoryAndShadowTexture);
    removeResource(pVolumetricNoiseTexture);
    for (uint32_t i = 0; i < gDataBufferCount; ++i)
    {
        removeResource(pVolumetricConstantBuffers[i]);
    }
}

void Particle_System::addVolumetricShaders()
{
    bool           lowPreset = gFogQualityPreset == FogQualityPreset::Low;
    ShaderLoadDesc shaderDesc = {};
    shaderDesc.mComp.pFileName = lowPreset ? "volumetric_optional_gather_low.comp" : "volumetric_optional_gather_medium.comp";
    addShader(pRenderer, &shaderDesc, &pShaderOptionalGather);

    shaderDesc.mComp.pFileName =
        lowPreset ? "volumetric_evaluate_froxels_low_no_lights.comp" : "volumetric_evaluate_froxels_medium_no_lights.comp";
    addShader(pRenderer, &shaderDesc, &pShaderEvaluateFroxelsNoLights);

    shaderDesc.mComp.pFileName =
        lowPreset ? "volumetric_evaluate_froxels_low_lights_on.comp" : "volumetric_evaluate_froxels_medium_lights_on.comp";
    addShader(pRenderer, &shaderDesc, &pShaderEvaluateFroxelsLightsOn);

    shaderDesc.mComp.pFileName = lowPreset ? "volumetric_ray_march_froxels_low.comp" : "volumetric_ray_march_froxels_medium.comp";
    addShader(pRenderer, &shaderDesc, &pShaderRayMarchFroxels);

    shaderDesc.mComp.pFileName = "volumetric_generate_noise.comp";
    addShader(pRenderer, &shaderDesc, &pShaderGenerateNoise);
}

void Particle_System::addVolumetricDescriptorSet()
{
    DescriptorSetDesc setDesc = SRT_SET_DESC(VolumetricSrtData, PerBatch, gVolumetricCompShaderCount * gDataBufferCount, 0);
    addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetVolumetricResources);
}

void Particle_System::addVolumetricPipeline()
{
    PipelineDesc pipelineDesc = {};
    PIPELINE_LAYOUT_DESC(pipelineDesc, SRT_LAYOUT_DESC(SrtData, Persistent), SRT_LAYOUT_DESC(SrtData, PerFrame),
                         SRT_LAYOUT_DESC(VolumetricSrtData, PerBatch), NULL);
    pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
    ComputePipelineDesc& compPipelineSettings = pipelineDesc.mComputeDesc;
    compPipelineSettings.pShaderProgram = pShaderOptionalGather;
    pipelineDesc.pName = "GatherMaterial";
    addPipeline(pRenderer, &pipelineDesc, &pPipelineSeparateGatherMaterial);

    compPipelineSettings.pShaderProgram = pShaderEvaluateFroxelsNoLights;
    pipelineDesc.pName = "EvaluateFroxelsNoLights";
    addPipeline(pRenderer, &pipelineDesc, &pPipelineEvaluateFroxelsNoLights);

    compPipelineSettings.pShaderProgram = pShaderEvaluateFroxelsLightsOn;
    pipelineDesc.pName = "EvaluateFroxelsLightsOn";
    addPipeline(pRenderer, &pipelineDesc, &pPipelineEvaluateFroxelsLightsOn);

    compPipelineSettings.pShaderProgram = pShaderRayMarchFroxels;
    pipelineDesc.pName = "RayMarchFroxels";
    addPipeline(pRenderer, &pipelineDesc, &pPipelineRayMarchFroxels);

    compPipelineSettings.pShaderProgram = pShaderGenerateNoise;
    pipelineDesc.pName = "GenerateNoise";
    addPipeline(pRenderer, &pipelineDesc, &pPipelineGenerateNoise);
}

void Particle_System::prepareVolumetricDescriptorSet()
{
    for (uint32_t i = 0; i < gDataBufferCount; ++i)
    {
        uint32_t       index = 0;
        DescriptorData resourceParams[9] = {};
        resourceParams[index].mIndex = SRT_RES_IDX(VolumetricSrtData, PerBatch, gVolumetricConstant);
        // per frame
        resourceParams[index++].ppBuffers = &pVolumetricConstantBuffers[i];
        resourceParams[index].mIndex = SRT_RES_IDX(VolumetricSrtData, PerBatch, gGatherMaterialBuffer);
        resourceParams[index++].ppBuffers = &pVolumetricSeparateMaterialBuffer;
        resourceParams[index].mIndex = SRT_RES_IDX(VolumetricSrtData, PerBatch, gLitMaterialTexture);
        // ping pong texture
        resourceParams[index++].ppTextures = &pVolumetricLitMaterialTexture[i % 2];
        resourceParams[index].mIndex = SRT_RES_IDX(VolumetricSrtData, PerBatch, gVolumetricScreenSpaceScatter);
        resourceParams[index++].ppTextures = &pVolumetricScreenSpaceScatterTexture;
        resourceParams[index].mIndex = SRT_RES_IDX(VolumetricSrtData, PerBatch, gPrecomputeNoiseTexture);
        resourceParams[index++].ppTextures = &pVolumetricNoiseTexture;
        resourceParams[index].mIndex = SRT_RES_IDX(VolumetricSrtData, PerBatch, gPreviousLitTexture);
        // ping pong texture
        resourceParams[index++].ppTextures = &pVolumetricLitMaterialTexture[(i + 1) % 2];
        resourceParams[index].mIndex = SRT_RES_IDX(VolumetricSrtData, PerBatch, gLitMaterialTextureRead);
        // ping pong texture
        resourceParams[index++].ppTextures = &pVolumetricLitMaterialTexture[i % 2];
        resourceParams[index].mIndex = SRT_RES_IDX(VolumetricSrtData, PerBatch, gHistoryAndShadowTexture);
        resourceParams[index++].ppTextures = &pVolumetricHistoryAndShadowTexture;
        resourceParams[index].mIndex = SRT_RES_IDX(VolumetricSrtData, PerBatch, gNoiseTexture);
        resourceParams[index++].ppTextures = &pVolumetricNoiseTexture;

        uint32_t descriptOffset = i * gVolumetricCompShaderCount;
        updateDescriptorSet(pRenderer, descriptOffset + 0, pDescriptorSetVolumetricResources, 9, resourceParams);
        updateDescriptorSet(pRenderer, descriptOffset + 1, pDescriptorSetVolumetricResources, 9, resourceParams);
        updateDescriptorSet(pRenderer, descriptOffset + 2, pDescriptorSetVolumetricResources, 9, resourceParams);
        updateDescriptorSet(pRenderer, descriptOffset + 3, pDescriptorSetVolumetricResources, 9, resourceParams);
    }
}

void Particle_System::removeVolumetricShaders()
{
    removeShader(pRenderer, pShaderOptionalGather);
    removeShader(pRenderer, pShaderEvaluateFroxelsNoLights);
    removeShader(pRenderer, pShaderEvaluateFroxelsLightsOn);
    removeShader(pRenderer, pShaderRayMarchFroxels);
    removeShader(pRenderer, pShaderGenerateNoise);
}

void Particle_System::removeVolumetricPipeline()
{
    removePipeline(pRenderer, pPipelineSeparateGatherMaterial);
    removePipeline(pRenderer, pPipelineEvaluateFroxelsNoLights);
    removePipeline(pRenderer, pPipelineEvaluateFroxelsLightsOn);
    removePipeline(pRenderer, pPipelineRayMarchFroxels);
    removePipeline(pRenderer, pPipelineGenerateNoise);
}

void Particle_System::removeVolumetricDescriptorSet() { removeDescriptorSet(pRenderer, pDescriptorSetVolumetricResources); }

void Particle_System::computeVolumetricScattering(Cmd* cmd, ProfileToken token, uint32_t frameIdx)
{
    uint32_t descriptorOffset = frameIdx * gVolumetricCompShaderCount;
    // first frame we write to pVolumetricLitMaterialTexture[0] and read from pVolumetricLitMaterialTexture[1]
    uint32_t texturePingPongIndex = frameIdx % 2;

    uint32_t froxelWidth = gFogQualityPreset == FogQualityPreset::Low ? FROXEL_WIDTH_LOW : FROXEL_WIDTH_MEDIUM;
    uint32_t froxelHeight = gFogQualityPreset == FogQualityPreset::Low ? FROXEL_HEIGHT_LOW : FROXEL_HEIGHT_MEDIUM;
    uint32_t froxelDepth = gFogQualityPreset == FogQualityPreset::Low ? FROXEL_DEPTH_LOW : FROXEL_DEPTH_MEDIUM;

    VolumetricConstantData uniformData;
    CameraMatrix           viewMat = pCamera->getViewMatrix();
    gNoiseOffset = float(fmod(gNoiseOffset + gNoiseSpeed * 0.1, 19.9));
    uniformData.mvp = gPerFrame[frameIdx].gPerFrameVBUniformData.transform[VIEW_CAMERA].mvp.mMatrices[MONO_CAMERA_VIEW_INDEX];
    uniformData.invView = camMatInverse(&viewMat).mMatrices[MONO_CAMERA_VIEW_INDEX];
    uniformData.prevMVP = gPrevMVPMat;
    uniformData.prevView = gPrevView;
    gPrevMVPMat = uniformData.mvp;
    gPrevView = viewMat.mMatrices[MONO_CAMERA_VIEW_INDEX];

    float fovx = pCamera->getProjectionParameters().mFovxRadians;
    float aspect = pCamera->getProjectionParameters().mAspectInverse;
    float scaleX = tanf(fovx * 0.5f);
    // the aspect ratio scale the projection transform on the Y axis
    float scaleY = scaleX * aspect;
    uniformData.fovScaleX = scaleX;
    uniformData.fovScaleY = scaleY;
    uniformData.invFovScaleX = 1.0f / scaleX;
    uniformData.invFovScaleY = 1.0f / scaleY;

    uniformData.heightFogHeight = gHeightFogHeight;
    uniformData.heightFogMaterial = gHeightFogMaterial;
    uniformData.lowLyingHeight = gLowLyingHeight;
    uniformData.lowLyingHeightFallOff = gLowLyingHeightFallOff;
    uniformData.lowLyingMaterial = gLowLyingFogMaterial;
    uniformData.lowLyingGradientStart = gLowLyingGradientStart;
    uniformData.lowLyingGradientLength = gLowLyingGradientLength;
    uniformData.lowLyingGradientStrength = gLowLyingGradientStrength;

    uniformData.noiseSampleOffset = gNoiseOffset;
    uniformData.temporalIndex = gTemporalIndex;
    uniformData.useSeparateGather = gSeparateGatherMaterialPass ? 1 : 0;
    uniformData.useTemporalFiltering = gUseTemporalFiltering ? 1 : 0;
    uniformData.useHistoryCount = gUseHistoryCount ? 1 : 0;
    uniformData.ditherStrength = gVolumetricDitherStrength;

    uniformData.tileableNoise = gUseTileableNoise ? 1 : 0;
    uniformData.noiseSeed = gNoiseSeed;
    uniformData.noiseStrength = gNoiseStrength;

    uniformData.useLighting = gUseLighting;
    uniformData.sampleLightCluster = gSampleLightCluster;
    uniformData.sampleGI = gSampleGI;
    uniformData.ambientStrength = gSampleGI ? gAmbientStrength : max(gAmbientStrength, 0.1f);
    uniformData.giStrength = gVolumetricGiStrength;

    gComputeNoiseTexture |= (gPreviousNoiseSeed != gNoiseSeed) || (gPreviousUseTileableNoise != gUseTileableNoise) ||
                            (gPreviousNoiseStrength != gNoiseStrength);

    if (gPrevHaltonOffset != gHaltonOffset)
    {
        computeHaltonSequence();
        gPrevHaltonOffset = gHaltonOffset;
    }

    for (uint32_t i = 0; i < TEMPORAL_HISTORY_COUNT / 4; i++)
    {
        uint32_t index = i * 4;
        uniformData.haltonSequence[i] =
            float4(gHaltonSequence[index], gHaltonSequence[index + 1], gHaltonSequence[index + 2], gHaltonSequence[index + 3]);
    }

    BufferUpdateDesc update = { pVolumetricConstantBuffers[frameIdx] };
    beginUpdateResource(&update);
    memcpy(update.pMappedData, &uniformData, sizeof(VolumetricConstantData));
    endUpdateResource(&update);

    if (gComputeNoiseTexture)
    {
        cmdBeginGpuTimestampQuery(cmd, token, "Volumetric GenerateNoise");

        TextureBarrier noiseWriteBarrier = { pVolumetricNoiseTexture, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
        cmdResourceBarrier(cmd, 0, NULL, 1, &noiseWriteBarrier, 0, NULL);

        uint32_t* pThreadGroupSize = pShaderGenerateNoise->mNumThreadsPerGroup;
        uint32_t  dispatchX = (uint32_t)ceil((float)NOISE_TEXTURE_WIDTH / (float)pThreadGroupSize[0]);
        uint32_t  dispatchY = (uint32_t)ceil((float)NOISE_TEXTURE_HEIGHT / (float)pThreadGroupSize[1]);
        uint32_t  dispatchZ = (uint32_t)ceil((float)NOISE_TEXTURE_DEPTH / (float)pThreadGroupSize[2]);

        cmdBindPipeline(cmd, pPipelineGenerateNoise);
        cmdBindDescriptorSet(cmd, descriptorOffset + gVolumetricCompShaderCount - 1, pDescriptorSetVolumetricResources);
        cmdDispatch(cmd, dispatchX, dispatchY, dispatchZ);

        TextureBarrier noiseReadBarrier = { pVolumetricNoiseTexture, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
        cmdResourceBarrier(cmd, 0, NULL, 1, &noiseReadBarrier, 0, NULL);

        gComputeNoiseTexture = false;
        gPreviousUseTileableNoise = gUseTileableNoise;
        gPreviousNoiseSeed = gNoiseSeed;
        gPreviousNoiseStrength = gNoiseStrength;
        cmdEndGpuTimestampQuery(cmd, token);
    }

    if (gSeparateGatherMaterialPass)
    {
        cmdBeginGpuTimestampQuery(cmd, token, "Volumetric GatherMaterial");
        {
            BufferBarrier gatherWriteBarrier = { pVolumetricSeparateMaterialBuffer, RESOURCE_STATE_SHADER_RESOURCE,
                                                 RESOURCE_STATE_UNORDERED_ACCESS };
            cmdResourceBarrier(cmd, 1, &gatherWriteBarrier, 0, NULL, 0, NULL);

            uint32_t* pThreadGroupSize = pShaderOptionalGather->mNumThreadsPerGroup;
            uint32_t  dispatchX = (uint32_t)ceil((float)froxelWidth / (float)pThreadGroupSize[0]);
            uint32_t  dispatchY = (uint32_t)ceil((float)froxelHeight / (float)pThreadGroupSize[1]);
            uint32_t  dispatchZ = (uint32_t)ceil((float)froxelDepth / (float)pThreadGroupSize[2]);

            cmdBindPipeline(cmd, pPipelineSeparateGatherMaterial);
            cmdBindDescriptorSet(cmd, descriptorOffset + 0, pDescriptorSetVolumetricResources);
            cmdDispatch(cmd, dispatchX, dispatchY, dispatchZ);

            BufferBarrier gatherReadBarrier = { pVolumetricSeparateMaterialBuffer, RESOURCE_STATE_UNORDERED_ACCESS,
                                                RESOURCE_STATE_SHADER_RESOURCE };
            cmdResourceBarrier(cmd, 1, &gatherReadBarrier, 0, NULL, 0, NULL);
        }
        cmdEndGpuTimestampQuery(cmd, token);
    }

    cmdBeginGpuTimestampQuery(cmd, token, "Volumetric Lighting");
    {
        TextureBarrier litMaterialWriteBarrier = { pVolumetricLitMaterialTexture[texturePingPongIndex], RESOURCE_STATE_SHADER_RESOURCE,
                                                   RESOURCE_STATE_UNORDERED_ACCESS };
        cmdResourceBarrier(cmd, 0, NULL, 1, &litMaterialWriteBarrier, 0, NULL);

        Shader*   lightingShader = gUseLighting ? pShaderEvaluateFroxelsLightsOn : pShaderEvaluateFroxelsNoLights;
        Pipeline* ligthingPipeline = gUseLighting ? pPipelineEvaluateFroxelsLightsOn : pPipelineEvaluateFroxelsNoLights;

        uint32_t* pThreadGroupSize = lightingShader->mNumThreadsPerGroup;
        uint32_t  dispatchX = (uint32_t)ceil((float)froxelWidth / (float)pThreadGroupSize[0]);
        uint32_t  dispatchY = (uint32_t)ceil((float)froxelHeight / (float)pThreadGroupSize[1]);
        uint32_t  dispatchZ = (uint32_t)ceil((float)froxelDepth / (float)pThreadGroupSize[2]);

        cmdBindPipeline(cmd, ligthingPipeline);
        cmdBindDescriptorSet(cmd, descriptorOffset + 1, pDescriptorSetVolumetricResources);
        cmdDispatch(cmd, dispatchX, dispatchY, dispatchZ);

        TextureBarrier litMaterialReadBarrier = { pVolumetricLitMaterialTexture[texturePingPongIndex], RESOURCE_STATE_UNORDERED_ACCESS,
                                                  RESOURCE_STATE_SHADER_RESOURCE };
        cmdResourceBarrier(cmd, 0, NULL, 1, &litMaterialReadBarrier, 0, NULL);
    }
    cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);

    cmdBeginGpuTimestampQuery(cmd, token, "Volumetric RayMarching");
    {
        TextureBarrier screenSpaceScatterWriteBarrier = { pVolumetricScreenSpaceScatterTexture, RESOURCE_STATE_SHADER_RESOURCE,
                                                          RESOURCE_STATE_UNORDERED_ACCESS };
        cmdResourceBarrier(cmd, 0, NULL, 1, &screenSpaceScatterWriteBarrier, 0, NULL);

        uint32_t* pThreadGroupSize = pShaderRayMarchFroxels->mNumThreadsPerGroup;
        uint32_t  dispatchX = (uint32_t)ceil((float)froxelWidth / (float)pThreadGroupSize[0]);
        uint32_t  dispatchY = (uint32_t)ceil((float)froxelHeight / (float)pThreadGroupSize[1]);
        uint32_t  dispatchZ = 1;

        cmdBindPipeline(cmd, pPipelineRayMarchFroxels);
        cmdBindDescriptorSet(cmd, descriptorOffset + 2, pDescriptorSetVolumetricResources);
        cmdDispatch(cmd, dispatchX, dispatchY, dispatchZ);

        TextureBarrier screenSpaceReadBarrier = { pVolumetricScreenSpaceScatterTexture, RESOURCE_STATE_UNORDERED_ACCESS,
                                                  RESOURCE_STATE_SHADER_RESOURCE };
        cmdResourceBarrier(cmd, 0, NULL, 1, &screenSpaceReadBarrier, 0, NULL);
    }
    cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
    gTemporalIndex = (gTemporalIndex + 1) % TEMPORAL_HISTORY_COUNT;
}

DEFINE_APPLICATION_MAIN(Particle_System)
