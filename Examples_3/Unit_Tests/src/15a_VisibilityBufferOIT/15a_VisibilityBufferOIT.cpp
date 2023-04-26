/*
 * Copyright (c) 2017-2023 The Forge Interactive Inc.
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

#include "../../../../Common_3/Utilities/ThirdParty/OpenSource/bstrlib/bstrlib.h"
#include "../../../../Common_3/Utilities/ThirdParty/OpenSource/Nothings/stb_ds.h"

#include "../../../../Common_3/Graphics/Interfaces/IGraphics.h"
#include "../../../../Common_3/Application/Interfaces/IProfiler.h"
#include "../../../../Common_3/Game/Interfaces/IScripting.h"
#include "../../../../Common_3/Utilities/RingBuffer.h"
#include "../../../../Common_3/Utilities/Interfaces/ILog.h"
#include "../../../../Common_3/Utilities/Interfaces/IFileSystem.h"
#include "../../../../Common_3/Utilities/Interfaces/IThread.h"
#include "../../../../Common_3/Utilities/Interfaces/ITime.h"
#include "../../../../Common_3/Application/Interfaces/ICameraController.h"
#include "../../../../Common_3/Application/Interfaces/IApp.h"
#include "../../../../Common_3/Application/Interfaces/IInput.h"
#include "../../../../Common_3/Application/Interfaces/IUI.h"
#include "../../../../Common_3/Application/Interfaces/IFont.h"
#include "../../../../Common_3/Utilities/RingBuffer.h"

#include "../../../../Common_3/Renderer/Interfaces/IVisibilityBuffer.h"

#include "../../../../Common_3/Resources/AnimationSystem/Animation/SkeletonBatcher.h"
#include "../../../../Common_3/Resources/AnimationSystem/Animation/AnimatedObject.h"
#include "../../../../Common_3/Resources/AnimationSystem/Animation/Animation.h"
#include "../../../../Common_3/Resources/AnimationSystem/Animation/Clip.h"
#include "../../../../Common_3/Resources/AnimationSystem/Animation/ClipController.h"
#include "../../../../Common_3/Resources/AnimationSystem/Animation/Rig.h"

#include "Geometry.h"

#if defined(XBOX)
#include "../../../Xbox/Common_3/Graphics/Direct3D12/Direct3D12X.h"
#include "../../../Xbox/Common_3/Graphics/IESRAMManager.h"
#define BEGINALLOCATION(X, O) esramBeginAllocation(pRenderer->mDx.pESRAMManager, X, O)
#define ALLOCATIONOFFSET() esramGetCurrentOffset(pRenderer->mDx.pESRAMManager)
#define ENDALLOCATION(X) esramEndAllocation(pRenderer->mDx.pESRAMManager)
#else
#define BEGINALLOCATION(X, O)
#define ALLOCATIONOFFSET() 0u
#define ENDALLOCATION(X)
#endif

#include "../../../../Common_3/Utilities/Interfaces/IMemory.h"

#define FOREACH_SETTING(X) \
	X(BindlessSupported, 1) \
	X(DisableGodRays, 0) \
	X(MSAASampleCount, 2) \
	X(AddGeometryPassThrough, 0)

#define GENERATE_ENUM(x,y) x,
#define GENERATE_STRING(x,y) #x,
#define GENERATE_STRUCT(x, y) uint32_t m##x = y;


typedef enum ESettings
{
	FOREACH_SETTING(GENERATE_ENUM)
	Count
} ESettings;

const char* gSettingNames[] =
{
	FOREACH_SETTING(GENERATE_STRING)
};

// Useful for using names directly instead of subscripting an array
struct ConfigSettings
{
	FOREACH_SETTING(GENERATE_STRUCT)
} gGpuSettings;

#define SCENE_SCALE 50.0f

// Rendering modes
typedef enum RenderMode
{
	RENDERMODE_VISBUFF = 0,
	RENDERMODE_DEFERRED = 1,
	RENDERMODE_COUNT = 2
} RenderMode;

enum
{
	DEFERRED_RT_ALBEDO = 0,
	DEFERRED_RT_NORMAL,
	DEFERRED_RT_SPECULAR,
	DEFERRED_RT_SIMULATION,

	DEFERRED_RT_COUNT
};

typedef enum OutputMode
{
	OUTPUT_MODE_SDR = 0,
	OUTPUT_MODE_HDR10,

	OUTPUT_MODE_COUNT
} OutputMode;

typedef enum LightingMode
{
	LIGHTING_PHONG = 0,
	LIGHTING_PBR = 1,

	LIGHTINGMODE_COUNT = 2
} LightingMode;

struct UniformShadingData
{
	float4 lightColor;
	uint32_t lightingMode;
	uint32_t outputMode;
};

struct SCurveInfo
{
	float C1;
	float C2;
	float C3;
	float UseSCurve;

	float ScurveSlope;
	float ScurveScale;
	float linearScale;
	float pad0;

	uint outputMode;
};

SCurveInfo gSCurveInfomation;

struct GodrayInfo
{
	float exposure;
	float decay;
	float density;
	float weight;
	float2 lightPosInSS;
	uint NUM_SAMPLES;
};

typedef enum CurveConversionMode
{
	CurveConversion_LinearScale = 0,
	CurveConversion_SCurve = 1
} CurveConversionMode;

enum DisplayColorRange
{
	ColorRange_RGB = 0,
	ColorRange_YCbCr422 = 1,
	ColorRange_YCbCr444 = 2
};

enum DisplaySignalRange
{
	Display_SIGNAL_RANGE_FULL = 0,
	Display_SIGNAL_RANGE_NARROW = 1
};

enum DisplayColorSpace
{
	ColorSpace_Rec709 = 0,
	ColorSpace_Rec2020 = 1,
	ColorSpace_P3D65 = 2
};

struct DisplayChromacities
{
	float RedX;
	float RedY;
	float GreenX;
	float GreenY;
	float BlueX;
	float BlueY;
	float WhiteX;
	float WhiteY;
};

//--------------------------------------------------------------------------------------------
// STATIC MESH DATA
//--------------------------------------------------------------------------------------------

struct StaticMeshInstance
{
	// Initialization data, cannot be changed after Init/Load
	const uint32_t mGeomSet;

	float mRotationSpeedYDeg;

	// Instance dynamic data
	vec3 mTranslation;
	vec3 mScale;
	Quat mRotation;
};

// #NOTE: Two sets of resources (one in flight and one being used on CPU)
const uint32_t gDataBufferCount = 2;

//--------------------------------------------------------------------------------------------
// ANIMATION DATA
//--------------------------------------------------------------------------------------------

// Filenames
const char* gAnimatedMeshFile = "stormtrooper/riggedMesh.bin"; // Also used for instances
const char* gSkeletonFile = "stormtrooper/skeleton.ozz";
const char* gClipFile = "stormtrooper/dance.ozz";

struct AnimatedMeshInstance
{
	const uint32_t mGeomSet;
	const float mPlaybackSpeed;

	// Instance dynamic data
	vec3 mTranslation;
	vec3 mScale;
	Quat mRotation;

	AnimatedObject mAnimObject;
	Animation mAnimation;
	ClipController mClipController;

	const GeometryData* pGeomData;
	mat4* pBoneMatrixes; // Size of this array is the size of Rig::mNumJoints

	uint32_t mJointMatrixOffset;
	uint32_t mPreSkinnedVertexOffset; // Relative to the first pre-skinned vertex in the buffer
};

Clip gClip;
Rig gRig;

GeometryData* pAnimatedMeshGeomData;

// For now instances are hardcoded
StaticMeshInstance gStaticMeshInstances[] =
{
	// 218 is the index for stormtrooper, the main scene has 218 meshes (index 217 contains the last mesh), stormtrooper mesh is placed afterwards
	{ GEOMSET_OPAQUE, 30.f, vec3(6.5f, 2.3f, 1.f), vec3(0.5f), Quat::identity() },
	{ GEOMSET_OPAQUE, -50.f, vec3(8.f, 2.4f, 0.f), vec3(0.5f), Quat::identity() },
	{ GEOMSET_OPAQUE, 60.f, vec3(4.f, 2.4f, 0.f), vec3(0.5f), Quat::identity() },
};

AnimatedMeshInstance gAnimatedMeshInstances[]
{
	{ GEOMSET_OPAQUE, 2.f, vec3(5.f, 2.3f, 1.f), vec3(0.5f), Quat::rotationY(degToRad(80.f)) },
	{ GEOMSET_OPAQUE, 1.f, vec3(9.f, 2.3f, 2.f), vec3(0.5f), Quat::rotationY(degToRad(270.f)) },
	{ GEOMSET_OPAQUE, 0.5f, vec3(9.f, 2.3f, 4.f), vec3(0.5f), Quat::rotationY(degToRad(240.f)) }
};

const uint32_t gStaticMeshInstanceCount = TF_ARRAY_COUNT(gStaticMeshInstances);
const uint32_t gAnimatedMeshInstanceCount = TF_ARRAY_COUNT(gAnimatedMeshInstances);
const uint32_t gMaxAnimatedInstances = gAnimatedMeshInstanceCount;
const uint32_t gMaxMeshInstances = TF_ARRAY_COUNT(gStaticMeshInstances) + gMaxAnimatedInstances;
const uint32_t gMaxJointMatrixes = gAnimatedMeshInstanceCount * 128; // Assume a max of 128 joints per animated instance (stormtrooper has just 70)

uint32_t gPreSkinnedVertexCountPerFrame = 0;
uint32_t gPreSkinnedVertexStartOffset = 0;

//Camera Walking
static float          gCameraWalkingTime = 0.0f;
float3                gCameraPathData[29084];

uint  gCameraPoints;
float gTotalElpasedTime;
/************************************************************************/
// GUI CONTROLS
/************************************************************************/
#if defined(_WINDOWS) || defined(__linux__)
#define MSAA_LEVELS_COUNT 3U
#else
#define MSAA_LEVELS_COUNT 2U
#endif

#if defined(ANDROID) || defined(NX64)
#define DEFAULT_ASYNC_COMPUTE false
#else
#define DEFAULT_ASYNC_COMPUTE true
#endif

typedef struct AppSettings
{
	OutputMode mOutputMode = OUTPUT_MODE_SDR;

	// Current active rendering mode
	RenderMode mRenderMode = RENDERMODE_VISBUFF;

	LightingMode mLightingMode = LIGHTING_PBR;

	bool mUpdateSimulation = true;

	// Set this variable to true to bypass triangle filtering calculations, holding and representing the last filtered data.
	// This is useful for inspecting filtered geometry for debugging purposes.
	bool mHoldFilteredResults = false;

	// This variable enables or disables triangle filtering. When filtering is disabled, all the scene is rendered unconditionally.
    bool mFilterTriangles = true;
	// Turns off cluster culling by default
	// Cluster culling increases CPU time and does not provide enough benefit in terms of culling results to keep it enabled by default
	bool mClusterCulling = false;
	bool mAsyncCompute = DEFAULT_ASYNC_COMPUTE;
	// toggle rendering of local point lights
	bool mRenderLocalLights = false;

	bool mDrawDebugTargets = false;

	float nearPlane = 10.0f;
	float farPlane = 30000.0f;

	// adjust directional sunlight angle
	float2 mSunControl = { -2.1f, 0.164f };

	float mSunSize = 300.0f;

	float4 mLightColor = { 1.0f, 0.8627f, 0.78f, 2.5f };

	DynamicUIWidgets  mDynamicUIWidgetsGR;
	GodrayInfo        gGodrayInfo = {};
    bool              mEnableGodray = true;
	uint              gGodrayInteration = 3;

	float mEsmControl = 80.0f;

	float mRetinaScaling = 1.5f;

	DynamicUIWidgets mSCurve;
	float             SCurveScaleFactor = 1.0f;
	float             SCurveSMin = 0.00f;
	float             SCurveSMid = 0.84f;
	float             SCurveSMax = 65.65f;
	float             SCurveTMin = 0.0f;
	float             SCurveTMid = 139.76f;
	float             SCurveTMax = 1100.0f;
	float             SCurveSlopeFactor = 2.2f;

	DynamicUIWidgets mLinearScale;
	float             LinearScale = 140.0f;

	// HDR10
	DynamicUIWidgets mDisplaySetting;

	DisplayColorSpace  mCurrentSwapChainColorSpace = ColorSpace_Rec2020;
	DisplayColorRange  mDisplayColorRange = ColorRange_RGB;
	DisplaySignalRange mDisplaySignalRange = Display_SIGNAL_RANGE_FULL;

	SampleCount mMsaaLevel = SAMPLE_COUNT_2;
	uint32_t mMsaaIndex = (uint32_t)log2((uint32_t)mMsaaLevel);
	uint32_t mMsaaIndexRequested = mMsaaIndex;

	CurveConversionMode mCurveConversionMode = CurveConversion_SCurve;

	float MaxOutputNits = 1000.0f;
	float MinOutputNits = 0.03f;
	float MaxCLL = 1000.0f;
	float MaxFALL = 20.0f;

	//Camera Walking
	bool  cameraWalking = false;
	float cameraWalkingSpeed = 1.0f;

} AppSettings;

/************************************************************************/
// Constants
/************************************************************************/
const char* gSceneName = "SanMiguel.bin";
const char* gSunName = "sun.bin";

// Constants
const uint32_t gShadowMapSize = 1024;
const uint32_t gNumViews = NUM_CULLING_VIEWPORTS;

struct UniformDataSkybox
{
	mat4 mProjectView;
	vec3 mCamPos;
};

struct UniformDataSkyboxTri
{
	mat4 mInverseViewProjection;
};

struct UniformDataSunMatrices
{
	mat4 mProjectView;
	mat4 mModelMat;
	vec4 mLightColor;
};

int                    gGodrayScale = 8;

/************************************************************************/
// Per frame staging data
/************************************************************************/
struct PerFrameData
{
	// Stores the camera/eye position in object space for cluster culling
	vec3              gEyeObjectSpace[NUM_CULLING_VIEWPORTS] = {};
	PerFrameConstants gPerFrameUniformData = {};
	PerFrameVBConstants gPerFrameVBUniformData = {};
	UniformDataSkybox gUniformDataSky;
	UniformDataSkyboxTri gUniformDataSkyTri;
	UniformDataSunMatrices gUniformDataSunMatrices;
	GodrayInfo        gGodrayInfo = {};

	InstanceData gInstanceData[gMaxMeshInstances] = {};
	mat4 gJointMatrixes[gMaxJointMatrixes] = {};

	// These are just used for statistical information
	uint32_t gTotalClusters = 0;
	uint32_t gCulledClusters = 0;
	uint32_t gDrawCount[NUM_GEOMETRY_SETS] = {};
	uint32_t gTotalDrawCount = {};
};

/************************************************************************/
// Settings
/************************************************************************/
AppSettings gAppSettings;
/************************************************************************/
// Profiling
/************************************************************************/
ProfileToken gGraphicsProfileToken;
ProfileToken gComputeProfileToken;
/************************************************************************/
// Rendering data
/************************************************************************/
Renderer* pRenderer = NULL;
VisibilityBuffer* pVisibilityBuffer = NULL;
/************************************************************************/
// Queues and Command buffers
/************************************************************************/
Queue*   pGraphicsQueue = NULL;
GpuCmdRing gGraphicsCmdRing = {};

Queue*   pComputeQueue = NULL;
GpuCmdRing gComputeCmdRing = {};
/************************************************************************/
// Swapchain
/************************************************************************/
SwapChain* pSwapChain = NULL;
Semaphore* pImageAcquiredSemaphore = NULL;
/************************************************************************/
// Clear buffers pipeline
/************************************************************************/
Shader*           pShaderClearBuffers = nullptr;
Pipeline*         pPipelineClearBuffers = nullptr;
DescriptorSet*    pDescriptorSetClearBuffers = NULL;
RootSignature*    pRootSignatureClearBuffers = NULL;
/************************************************************************/
// Pre Skin Vertexes
/************************************************************************/
// Two of each resource for Sync and Async triangle filtering
const uint32_t PRE_SKIN_SYNC = 0;
const uint32_t PRE_SKIN_ASYNC = 1;
Shader* pShaderPreSkinVertexes[2] = { NULL };
Pipeline* pPipelinePreSkinVertexes[2] = { NULL };
DescriptorSet* pDescriptorSetPreSkinVertexes[2][2] = { { NULL }  };
RootSignature* pRootSignaturePreSkinVertexes[2] = { NULL };
/************************************************************************/
// Triangle filtering pipeline
/************************************************************************/
Shader*           pShaderTriangleFiltering = nullptr;
Pipeline*         pPipelineTriangleFiltering = nullptr;
RootSignature*    pRootSignatureTriangleFiltering = nullptr;
DescriptorSet*    pDescriptorSetTriangleFiltering[2] = { NULL };
/************************************************************************/
// Batch compaction pipeline
/************************************************************************/
Shader*           pShaderBatchCompaction = nullptr;
Pipeline*         pPipelineBatchCompaction = nullptr;
DescriptorSet*    pDescriptorSetBatchCompaction = NULL;
RootSignature*    pRootSignatureBatchCompaction = NULL;
/************************************************************************/
// Clear OIT Head Index pipeline
/************************************************************************/
Shader*		   pShaderClearHeadIndexOIT = NULL;
Pipeline*	   pPipelineClearHeadIndexOIT = NULL;
RootSignature* pRootSignatureClearHeadIndexOIT = NULL;
DescriptorSet* pDescriptorSetClearHeadIndexOIT[2] = { NULL };
/************************************************************************/
// Clear light clusters pipeline
/************************************************************************/
Shader*           pShaderClearLightClusters = nullptr;
Pipeline*         pPipelineClearLightClusters = nullptr;
RootSignature*    pRootSignatureLightClusters = nullptr;
DescriptorSet*    pDescriptorSetLightClusters[2] = { NULL };
/************************************************************************/
// Compute light clusters pipeline
/************************************************************************/
Shader*           pShaderClusterLights = nullptr;
Pipeline*         pPipelineClusterLights = nullptr;
/************************************************************************/
// Shadow pass pipeline
/************************************************************************/
Shader*           pShaderShadowPass[NUM_GEOMETRY_SETS] = { NULL };
Pipeline*         pPipelineShadowPass[NUM_GEOMETRY_SETS] = { NULL };
/************************************************************************/
// VB pass pipeline
/************************************************************************/
Shader*           pShaderVisibilityBufferPass[NUM_GEOMETRY_SETS] = {};
Pipeline*         pPipelineVisibilityBufferPass[NUM_GEOMETRY_SETS] = {};
RootSignature*    pRootSignatureVBPass = nullptr;
CommandSignature* pCmdSignatureVBPass = nullptr;
DescriptorSet*    pDescriptorSetVBPass[2] = { NULL };
/************************************************************************/
// VB shade pipeline
/************************************************************************/
Shader*           pShaderVisibilityBufferShade[2 * MSAA_LEVELS_COUNT] = { nullptr };
Pipeline*         pPipelineVisibilityBufferShadeSrgb[2] = { nullptr };
RootSignature*    pRootSignatureVBShade = nullptr;
DescriptorSet*    pDescriptorSetVBShade[2] = { NULL };
/************************************************************************/
// Deferred pass pipeline
/************************************************************************/
Shader*           pShaderDeferredPass[NUM_GEOMETRY_SETS] = {};
Pipeline*         pPipelineDeferredPass[NUM_GEOMETRY_SETS] = {};
RootSignature*    pRootSignatureDeferredPass = nullptr;
CommandSignature* pCmdSignatureDeferredPass = nullptr;
DescriptorSet*    pDescriptorSetDeferredPass[2] = { NULL };
/************************************************************************/
// Deferred shade pipeline
/************************************************************************/
Shader*           pShaderDeferredShade[2 * MSAA_LEVELS_COUNT] = { nullptr };
Pipeline*         pPipelineDeferredShadeSrgb[2] = { nullptr };
RootSignature*    pRootSignatureDeferredShade = nullptr;
DescriptorSet*    pDescriptorSetDeferredShade[2] = { NULL };
/************************************************************************/
// Deferred point light shade pipeline
/************************************************************************/
Shader*           pShaderDeferredShadePointLight[MSAA_LEVELS_COUNT] = { nullptr };
Pipeline*         pPipelineDeferredShadePointLightSrgb = nullptr;
RootSignature*    pRootSignatureDeferredShadePointLight = nullptr;
DescriptorSet*    pDescriptorSetDeferredShadePointLight[2] = { NULL };
/************************************************************************/
// Resolve pipeline
/************************************************************************/
Shader*           pShaderResolve[MSAA_LEVELS_COUNT] = { nullptr };
Pipeline*         pPipelineResolve = nullptr;
Pipeline*         pPipelineResolvePost = nullptr;
RootSignature*    pRootSignatureResolve = nullptr;
DescriptorSet*    pDescriptorSetResolve = { NULL };

Shader*           pShaderGodrayResolve[MSAA_LEVELS_COUNT] = { nullptr };
Pipeline*         pPipelineGodrayResolve = nullptr;
Pipeline*         pPipelineGodrayResolvePost = nullptr;
/************************************************************************/
// Skybox pipeline
/************************************************************************/
Shader*           pShaderSkyboxTri = nullptr;
Pipeline*         pPipelineSkyboxTri = nullptr;
RootSignature*    pRootSignatureSkyboxTri = nullptr;
DescriptorSet*    pDescriptorSetSkyboxTri = { NULL };

Texture*          pSkyboxTri = NULL;
/************************************************************************/
// Godray pipeline
/************************************************************************/
Shader*           pSunPass = nullptr;
Pipeline*         pPipelineSunPass = nullptr;
RootSignature*    pRootSigSunPass = nullptr;
DescriptorSet*    pDescriptorSetSunPass = { NULL };
VertexLayout      gVertexLayoutSun = {};

Shader*           pGodRayPass = nullptr;
Pipeline*         pPipelineGodRayPass = nullptr;
RootSignature*    pRootSigGodRayPass = nullptr;
DescriptorSet*    pDescriptorSetGodRayPass = NULL;
uint32_t          gGodRayRootConstantIndex = 0;
Geometry*         pSun = NULL;
/************************************************************************/
// Curve Conversion pipeline
/************************************************************************/
Shader*           pShaderCurveConversion = nullptr;
Pipeline*         pPipelineCurveConversionPass = nullptr;
RootSignature*    pRootSigCurveConversionPass = nullptr;
DescriptorSet*    pDescriptorSetCurveConversionPass = NULL;

OutputMode         gWasOutputMode = gAppSettings.mOutputMode;
DisplayColorSpace  gWasColorSpace = gAppSettings.mCurrentSwapChainColorSpace;
DisplayColorRange  gWasDisplayColorRange = gAppSettings.mDisplayColorRange;
DisplaySignalRange gWasDisplaySignalRange = gAppSettings.mDisplaySignalRange;

/************************************************************************/
// Present pipeline
/************************************************************************/
Shader*           pShaderPresentPass = nullptr;
Pipeline*         pPipelinePresentPass = nullptr;
RootSignature*    pRootSigPresentPass = nullptr;
DescriptorSet*    pDescriptorSetPresentPass = { NULL };
uint32_t          gSCurveRootConstantIndex = 0;
/************************************************************************/
// Render targets
/************************************************************************/
RenderTarget* pDepthBuffer = NULL;
RenderTarget* pDepthBufferOIT = NULL;
RenderTarget* pRenderTargetVBPass = NULL;
RenderTarget* pRenderTargetMSAA = NULL;
RenderTarget* pRenderTargetDeferredPass[DEFERRED_RT_COUNT] = { NULL };
RenderTarget* pRenderTargetShadow = NULL;
RenderTarget* pIntermediateRenderTarget = NULL;
RenderTarget* pRenderTargetSun = NULL;
RenderTarget* pRenderTargetSunResolved = NULL;
RenderTarget* pRenderTargetGodRay[2] = { NULL };
RenderTarget* pCurveConversionRenderTarget = NULL;
/************************************************************************/
// Samplers
/************************************************************************/
Sampler* pSamplerTrilinearAniso = NULL;
Sampler* pSamplerBilinear = NULL;
Sampler* pSamplerPointClamp = NULL;
Sampler* pSamplerBilinearClamp = NULL;
/************************************************************************/
// Bindless texture array
/************************************************************************/
Texture** gDiffuseMapsStorage = NULL;
Texture** gNormalMapsStorage = NULL;
Texture** gSpecularMapsStorage = NULL;
/************************************************************************/
// Vertex buffers for the scene
/************************************************************************/
static GeometryBuffer*  pGeometryBuffer  = NULL;
static Geometry*        gGeometry[2]     = {};
static Geometry*&       pSanMiguelGeometry = gGeometry[0];
static Geometry*&       pTroopGeometry   = gGeometry[1];
static GeometryBufferLayoutDesc gGeometryLayout = {};
#define GET_GEOMETRY_VERTEX_BINDING(semantic) (gGeometryLayout.mSemanticBindings[semantic])
#define GET_GEOMETRY_VERTEX_BUFFER(semantic) (pGeometryBuffer->mVertex[GET_GEOMETRY_VERTEX_BINDING(semantic)].pBuffer)
/************************************************************************/
// Indirect buffers
/************************************************************************/
Buffer* pMaterialPropertyBuffer = NULL;
Buffer* pPerFrameUniformBuffers[gDataBufferCount] = { NULL };
enum
{
	VB_UB_COMPUTE = 0,
	VB_UB_GRAPHICS,
	VB_UB_COUNT
};
Buffer* pPerFrameVBUniformBuffers[VB_UB_COUNT][gDataBufferCount] = {};
// Buffers containing all indirect draw commands per geometry set (no culling)
Buffer* pIndirectDrawArgumentsBufferAll = NULL;
Buffer* pIndirectDataIndexBufferAll = NULL;
Buffer* pMeshConstantsBuffer = NULL;
Buffer* pInstanceDataBuffer[gDataBufferCount] = { NULL };
Buffer* pJointMatrixBuffer[gDataBufferCount] = { NULL };
Buffer* pPreSkinBufferOffsets = NULL; // Offsets when not using AsyncCompute

PreSkinACVertexBuffers* pAsyncComputeVertexBuffers = NULL;

/************************************************************************/
// Other buffers for lighting, point lights,...
/************************************************************************/
Buffer*       pLightsBuffer = NULL;
Buffer**      gPerBatchUniformBuffers = NULL;
Buffer*       pVertexBufferCube = NULL;
Buffer*       pIndexBufferCube = NULL;
Buffer*       pLightClustersCount[gDataBufferCount] = { NULL };
Buffer*       pLightClusters[gDataBufferCount] = { NULL };
Buffer*       pUniformBufferSun[gDataBufferCount] = { NULL };
Buffer*       pUniformBufferSky[gDataBufferCount] = { NULL };
Buffer*       pUniformBufferSkyTri[gDataBufferCount] = { NULL };
uint64_t      gFrameCount = 0;
FilterContainer** ppFilterContainers = NULL;
uint32_t      gFilterContainerMeshCount = 0; // gMainSceneMeshCount + instances (one per instance)
PreSkinContainer gPreSkinContainers[gMaxAnimatedInstances] = {};
BufferChunk gPreSkinGeometryChunks[3] = {}; // Position, Normal, Tangent
uint32_t      gMaxMeshCount = 0;             // gMainSceneMeshCount + gMaxMeshInstances
uint32_t      gMaterialCount = 0;
UIComponent* pGuiWindow = NULL;
UIComponent* pDebugTexturesWindow = NULL;
FontDrawDesc  gFrameTimeDraw;
uint32_t      gFontID = 0;


Semaphore* gPrevGraphicsSemaphore = NULL;
Semaphore* gComputeSemaphores[gDataBufferCount] = {};

/************************************************************************/
ICameraController* pCameraController = NULL;
/************************************************************************/
// CPU staging data
/************************************************************************/
// CPU buffers for light data
LightData gLightData[LIGHT_COUNT] = {};

PerFrameData  gPerFrame[gDataBufferCount] = {};
RenderTarget* pScreenRenderTarget = NULL;

/************************************************************************/
// Order Independent Transparency Info
/************************************************************************/

struct TransparentNodeOIT
{
	uint32_t triangleData;
	uint32_t next;
};

struct GeometryCountOIT
{
	uint32_t count;
};

float    gFlagAlpha = 0.6f;

Buffer*  pGeometryCountBufferOIT = NULL;

Buffer*  pHeadIndexBufferOIT = NULL;
Buffer*  pVisBufLinkedListBufferOIT = NULL;
Buffer*  pDeferredLinkedListBufferOIT = NULL;

/************************************************************************/
// Screen resolution UI data
/************************************************************************/

const char* pPipelineCacheName = "PipelineCache.cache";
PipelineCache* pPipelineCache = NULL;

static FORGE_CONSTEXPR inline uint32_t IndexTypeToSize(uint32_t type)
{
	ASSERT(type == INDEX_TYPE_UINT16 || type == INDEX_TYPE_UINT32);
	return type == INDEX_TYPE_UINT32 ? sizeof(uint32_t) : sizeof(uint16_t);
}

// Graphics.cpp
extern RendererApi gSelectedRendererApi;

/************************************************************************/
// App implementation
/************************************************************************/
void SetupDebugTexturesWindow()
{
	float scale = 0.15f;
	float2 screenSize = { (float)pRenderTargetVBPass->mWidth, (float)pRenderTargetVBPass->mHeight };
	float2 texSize = screenSize * scale;

	if (!pDebugTexturesWindow)
	{
		UIComponentDesc UIComponentDesc = {};
		UIComponentDesc.mStartSize = vec2(UIComponentDesc.mStartSize.getX(), UIComponentDesc.mStartSize.getY());
		UIComponentDesc.mStartPosition.setY(screenSize.getY() - texSize.getY() - 50.f);
		uiCreateComponent("DEBUG RTs", &UIComponentDesc, &pDebugTexturesWindow);

		DebugTexturesWidget widget;
		luaRegisterWidget(uiCreateComponentWidget(pDebugTexturesWindow, "Debug RTs", &widget, WIDGET_TYPE_DEBUG_TEXTURES));
	}

	static const Texture* VBRTs[6];
	int textureCount = 0;

	if (gAppSettings.mRenderMode == RENDERMODE_VISBUFF)
	{
		VBRTs[textureCount++] = pRenderTargetVBPass->pTexture;
	}
	else
	{
		VBRTs[textureCount++] = pRenderTargetDeferredPass[0]->pTexture;
		VBRTs[textureCount++] = pRenderTargetDeferredPass[1]->pTexture;
		VBRTs[textureCount++] = pRenderTargetDeferredPass[2]->pTexture;
		VBRTs[textureCount++] = pRenderTargetDeferredPass[3]->pTexture;
	}
	VBRTs[textureCount++] = pRenderTargetShadow->pTexture;
	ASSERT(textureCount <= (int)(sizeof(VBRTs)/sizeof(VBRTs[0])));

	if (pDebugTexturesWindow)
	{
		ASSERT(pDebugTexturesWindow->mWidgets[0]->mType == WIDGET_TYPE_DEBUG_TEXTURES);
		DebugTexturesWidget* pTexturesWidget = (DebugTexturesWidget*)pDebugTexturesWindow->mWidgets[0]->pWidget;
		pTexturesWidget->pTextures = VBRTs;
		pTexturesWidget->mTexturesCount = textureCount;
		pTexturesWidget->mTextureDisplaySize = texSize;
	}
}

static void AddVisBuffFilterContainer(
  Geometry*           geom,
  uint32_t            drawArgIndex,
  uint32_t            meshIndex,
  FilterContainerType containerType,
  uint32_t            geomSet,
  uint32_t            instanceIndex,
  bool                twoSided,
  FilterContainer**   pOut,
  const float3*       pPositions = nullptr,
  const uint32_t*     pIndices   = nullptr)
{
	FilterContainerDescriptor desc = {};
	desc.mType = containerType;
	desc.mBaseIndex = geom->mIndexBufferChunk.mOffset / IndexTypeToSize(geom->mIndexType) + (geom->pDrawArgs + drawArgIndex)->mStartIndex;
	desc.mInstanceIndex = instanceIndex;

	desc.mIndexCount = (geom->pDrawArgs + drawArgIndex)->mIndexCount;
	desc.mMeshIndex = meshIndex;

	desc.mGeometrySet = geomSet;

	desc.mIsTwoSided = twoSided;

	if (containerType == FILTER_CONTAINER_TYPE_CLUSTER)
	{
		ASSERT(pPositions && pIndices && "Can't create clusters without indices or positions");
		desc.pPositions = pPositions;
		desc.pIndices = pIndices;
	}

	addVBFilterContainer(&desc, pOut);
}

#if defined(_WINDOWS)
const char* gTestScripts[] = { "Test_RenderMode.lua", "Test_Cluster_Culling.lua", "Test_MSAA_0.lua", "Test_MSAA_2.lua", "Test_MSAA_4.lua" };
#else
const char* gTestScripts[] = { "Test_RenderMode.lua", "Test_Cluster_Culling.lua", "Test_MSAA_0.lua", "Test_MSAA_2.lua" };
#endif

uint32_t gCurrentScriptIndex = 0;
void RunScript(void* pUserData)
{
	LuaScriptDesc runDesc = {};
	runDesc.pScriptFileName = gTestScripts[gCurrentScriptIndex];
	luaQueueScriptToRun(&runDesc);
}

// LIMIT RESOLUTION FOR THIS EXAMPLE
//
#if defined(NX64)
#define RES_LIMIT_WIDTH  1280
#define RES_LIMIT_HEIGHT 720
#elif defined(ANDROID)
// #TODO: Solve this properly with correct upscaling, ...
#define RES_LIMIT_WIDTH  1024
#else
#define RES_LIMIT_WIDTH  16384
#endif
static uint32_t gSceneWidth = 0;
static uint32_t gSceneHeight = 0;

class VisibilityBufferOIT : public IApp
{
public:

	void SetHDRMetaData(float MaxOutputNits, float MinOutputNits, float MaxCLL, float MaxFALL)
	{
#if defined(DIRECT3D12)
#if !defined(XBOX)
		// Clean the hdr metadata if the display doesn't support HDR

		DXGI_COLOR_SPACE_TYPE colorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;

		if (gAppSettings.mCurrentSwapChainColorSpace == ColorSpace_Rec2020)
		{
			colorSpace = DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
		}
		else if (gAppSettings.mCurrentSwapChainColorSpace == ColorSpace_P3D65)
		{
		}

		UINT colorSpaceSupport = 0;
		if (SUCCEEDED(pSwapChain->mDx.pSwapChain->CheckColorSpaceSupport(colorSpace, &colorSpaceSupport)) &&
			((colorSpaceSupport & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) == DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT))
		{
			pSwapChain->mDx.pSwapChain->SetColorSpace1(colorSpace);
		}
#endif
#endif
	}

	bool Init()
	{
		// When we change RenderAPI we need to reset these because otherwise we won't populate the PreSkin data in the vertex buffers buffers
		gAppSettings.mUpdateSimulation = true;
		gAppSettings.mHoldFilteredResults = false;

		// FILE PATHS
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_ANIMATIONS, "Animations");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_SHADER_BINARIES, "CompiledShaders");
		fsSetPathForResourceDir(pSystemFileIO, RM_DEBUG, RD_PIPELINE_CACHE, "PipelineCaches");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_GPU_CONFIG, "GPUCfg");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_TEXTURES, "Textures");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_FONTS, "Fonts");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_MESHES, "Meshes");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_SCRIPTS, "Scripts");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_OTHER_FILES, "");

		// Camera Walking
		FileStream fh = {};
		if (fsOpenStreamFromPath(RD_OTHER_FILES, "cameraPath.bin", FM_READ, &fh))
		{
			fsReadFromStream(&fh, gCameraPathData, sizeof(float3) * 29084);
			fsCloseStream(&fh);
		}

		gCameraPoints = (uint)29084 / 2;
		gTotalElpasedTime = (float)gCameraPoints * 0.00833f;

		/************************************************************************/
		// Initialize the Forge renderer with the appropriate parameters.
		/************************************************************************/
		ExtendedSettings extendedSettings = {};
		extendedSettings.numSettings = ESettings::Count;
		extendedSettings.pSettings = (uint32_t*)&gGpuSettings;
		extendedSettings.ppSettingNames = gSettingNames;

		RendererDesc settings;
		memset(&settings, 0, sizeof(settings));
		settings.pExtendedSettings = &extendedSettings;
		initRenderer(GetName(), &settings, &pRenderer);
		//check for init success
		if (!pRenderer)
			return false;

		//turn off by default depending on gpu config rules
		gAppSettings.mEnableGodray &= !gGpuSettings.mDisableGodRays;
		gAppSettings.mMsaaLevel = (SampleCount)min(1u, gGpuSettings.mMSAASampleCount);
		gAppSettings.mMsaaIndex = (uint32_t)log2((uint32_t)gAppSettings.mMsaaLevel);
		gAppSettings.mMsaaIndexRequested = gAppSettings.mMsaaIndex;

		QueueDesc queueDesc = {};
		queueDesc.mType = QUEUE_TYPE_GRAPHICS;
		queueDesc.mFlag = QUEUE_FLAG_INIT_MICROPROFILE;
		addQueue(pRenderer, &queueDesc, &pGraphicsQueue);

		QueueDesc computeQueueDesc = {};
		computeQueueDesc.mType = QUEUE_TYPE_COMPUTE;
		computeQueueDesc.mFlag = QUEUE_FLAG_INIT_MICROPROFILE;
		addQueue(pRenderer, &computeQueueDesc, &pComputeQueue);

		addSemaphore(pRenderer, &pImageAcquiredSemaphore);

		GpuCmdRingDesc cmdRingDesc = {};
		cmdRingDesc.pQueue = pGraphicsQueue;
		cmdRingDesc.mPoolCount = gDataBufferCount;
		cmdRingDesc.mCmdPerPoolCount = 1;
		cmdRingDesc.mAddSyncPrimitives = true;
		addGpuCmdRing(pRenderer, &cmdRingDesc, &gGraphicsCmdRing);

		cmdRingDesc = {};
		cmdRingDesc.pQueue = pComputeQueue;
		cmdRingDesc.mPoolCount = gDataBufferCount;
		cmdRingDesc.mCmdPerPoolCount = 1;
		cmdRingDesc.mAddSyncPrimitives = true;
		addGpuCmdRing(pRenderer, &cmdRingDesc, &gComputeCmdRing);
		/************************************************************************/
		// Initialize helper interfaces (resource loader, profiler)
		/************************************************************************/
		initResourceLoaderInterface(pRenderer);

		PipelineCacheLoadDesc cacheDesc = {};
		cacheDesc.pFileName = pPipelineCacheName;
		loadPipelineCache(pRenderer, &cacheDesc, &pPipelineCache);

		// Load fonts
		FontDesc font = {};
		font.pFontPath = "TitilliumText/TitilliumText-Bold.otf";
		fntDefineFonts(&font, 1, &gFontID);

		FontSystemDesc fontRenderDesc = {};
		fontRenderDesc.pRenderer = pRenderer;
		if (!initFontSystem(&fontRenderDesc))
			return false; // report?

		InputSystemDesc inputDesc = {};
		inputDesc.pRenderer = pRenderer;
		inputDesc.pWindow = pWindow;
		if (!initInputSystem(&inputDesc))
			return false;

		/************************************************************************/
		// Setup the UI components for text rendering, UI controls...
		/************************************************************************/

		// Initialize Forge User Interface Rendering
		UserInterfaceDesc uiRenderDesc = {};
		uiRenderDesc.pRenderer = pRenderer;
		initUserInterface(&uiRenderDesc);

		UIComponentDesc UIComponentDesc = {};
		UIComponentDesc.mStartPosition = vec2(225.0f, 100.0f);
		uiCreateComponent(GetName(), &UIComponentDesc, &pGuiWindow);
		uiSetComponentFlags(pGuiWindow, GUI_COMPONENT_FLAGS_NO_RESIZE);

		if (!gGpuSettings.mBindlessSupported)
		{
			LOGF(LogLevel::eERROR, "Visibility Buffer does not run on this device. Doesn't support enough bindless texture entries");
			requestShutdown();
		}

		// Initialize micro profiler and its UI.
		ProfilerDesc profiler = {};
		profiler.pRenderer = pRenderer;
		profiler.mWidthUI = gSceneWidth;
		profiler.mHeightUI = gSceneHeight;
		initProfiler(&profiler);

		gGraphicsProfileToken = addGpuProfiler(pRenderer, pGraphicsQueue, "Graphics");
		gComputeProfileToken = addGpuProfiler(pRenderer, pComputeQueue, "Compute");

		/************************************************************************/
		// Start timing the scene load
		/************************************************************************/
		HiresTimer totalTimer;
		initHiresTimer(&totalTimer);
		/************************************************************************/
		// Setup sampler states
		/************************************************************************/
		// Create sampler for VB render target
		SamplerDesc trilinearDesc = {
			FILTER_LINEAR, FILTER_LINEAR, MIPMAP_MODE_LINEAR, ADDRESS_MODE_REPEAT, ADDRESS_MODE_REPEAT, ADDRESS_MODE_REPEAT, 0.0f, false, 0.0f, 0.0f, 8.0f
		};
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

		addSampler(pRenderer, &trilinearDesc, &pSamplerTrilinearAniso);
		addSampler(pRenderer, &bilinearDesc, &pSamplerBilinear);
		addSampler(pRenderer, &pointDesc, &pSamplerPointClamp);
		addSampler(pRenderer, &bilinearClampDesc, &pSamplerBilinearClamp);

		/************************************************************************/
		// Load resources for skybox
		/************************************************************************/
		TextureLoadDesc skyboxTriDesc = {};
		skyboxTriDesc.pFileName = "daytime_cube.tex";
		skyboxTriDesc.ppTexture = &pSkyboxTri;
		addResource(&skyboxTriDesc, NULL);
		/************************************************************************/
		// Load the scene using the SceneLoader class
		/************************************************************************/
		HiresTimer      sceneLoadTimer;
		initHiresTimer(&sceneLoadTimer);

		SyncToken token = {};

		/************************************************************************/
		// Allocate Visibility Buffer vertex buffers
		/************************************************************************/

		// TODO: Remove the magic values.
		//       These magic values are the total values of adding SanMiguel geometry to Stormtrooper geometry.
		//       This shouldn't be part of the App, the geometry should be packed by the AssetPipeline and generate a
		//       manifest with this information so that then we can load it and allocate the memory based on that.
		//       This would make the App data driven instead of hardcoding these values.
		const uint32_t mainSceneIndexCount = 7881594;
		const uint32_t mainSceneVertexCount = 2924717;

		const uint32_t stormtrooperIndexCount = 19554;
		const uint32_t stormtrooperVertexCount = 5860;

		const uint32_t visbuffMaxIndexCount = mainSceneIndexCount + stormtrooperIndexCount;

		const uint32_t visbuffMaxStaticVertexCount = mainSceneVertexCount + stormtrooperVertexCount;
		const uint32_t visBuffAnimatedVertexCount = stormtrooperVertexCount;
		gPreSkinnedVertexCountPerFrame = stormtrooperVertexCount * gMaxAnimatedInstances;

		// We need to create a geometry object that will contain all the data for all the geometry in the scene.
		// This includes Static geometry whose vertexes are already in world space and object instances whose
		// vertexes are in model space and we'll multiply by the model matrix in the shader.

		// Allocate PreSkin vertex buffers, this includes a ResourceHeap for skinned geometry and aliased PreSkin ouput buffers
		// to be able to run AsyncCompute. If an App doesn't use AsyncCompute triangle filtering this step can be skipped.
		{
			PreSkinACVertexBuffersDesc preSkinDesc = {};
			preSkinDesc.mNumBuffers = gDataBufferCount;
			preSkinDesc.mMaxStaticVertexCount = visbuffMaxStaticVertexCount;
			preSkinDesc.mMaxPreSkinnedVertexCountPerFrame = gPreSkinnedVertexCountPerFrame;

			initVBAsyncComputePreSkinVertexBuffers(pRenderer, &preSkinDesc, &pAsyncComputeVertexBuffers);
		}

		// Allocate the GeometryBuffer object that will contain all the geometry in the scene and additional space to store
		// pre-skinned vertex attributes
		{
			gGeometryLayout.mSemanticBindings[SEMANTIC_POSITION] = 0;
			gGeometryLayout.mSemanticBindings[SEMANTIC_TEXCOORD0] = 1;
			gGeometryLayout.mSemanticBindings[SEMANTIC_NORMAL] = 2;
			gGeometryLayout.mSemanticBindings[SEMANTIC_TANGENT] = 3;
			gGeometryLayout.mSemanticBindings[SEMANTIC_WEIGHTS] = 4;
			gGeometryLayout.mSemanticBindings[SEMANTIC_JOINTS] = 5;

			gGeometryLayout.mVerticesStrides[0] = sizeof(float3);
			gGeometryLayout.mVerticesStrides[1] = sizeof(uint32_t);
			gGeometryLayout.mVerticesStrides[2] = sizeof(uint32_t);
			gGeometryLayout.mVerticesStrides[3] = sizeof(uint32_t);
			gGeometryLayout.mVerticesStrides[4] = sizeof(float4);
			gGeometryLayout.mVerticesStrides[5] = sizeof(uint16_t[4]);

			GeometryBufferLoadDesc geometryBufferLoadDesc = {};
			geometryBufferLoadDesc.mStartState = RESOURCE_STATE_COMMON;
			geometryBufferLoadDesc.pOutGeometryBuffer = &pGeometryBuffer;

			geometryBufferLoadDesc.mIndicesSize = sizeof(uint32_t) * visbuffMaxIndexCount;
			geometryBufferLoadDesc.mVerticesSizes[0] = (uint32_t)pAsyncComputeVertexBuffers->mPositions.mVBSize;  // Position
			geometryBufferLoadDesc.mVerticesSizes[1] = sizeof(uint32_t) * visbuffMaxStaticVertexCount;            // UV
			geometryBufferLoadDesc.mVerticesSizes[2] = (uint32_t)pAsyncComputeVertexBuffers->mNormals.mVBSize;    // Normal
			geometryBufferLoadDesc.mVerticesSizes[3] = (uint32_t)pAsyncComputeVertexBuffers->mTangents.mVBSize;   // Tangent
			geometryBufferLoadDesc.mVerticesSizes[4] = sizeof(float4) * visBuffAnimatedVertexCount;               // Weights
			geometryBufferLoadDesc.mVerticesSizes[5] = sizeof(uint16_t[4]) * visBuffAnimatedVertexCount;          // Joints

			geometryBufferLoadDesc.pNameIndexBuffer = "Geometry Indices";
			geometryBufferLoadDesc.pNamesVertexBuffers[0] = "Geometry Positions";
			geometryBufferLoadDesc.pNamesVertexBuffers[1] = "Geometry UVs";
			geometryBufferLoadDesc.pNamesVertexBuffers[2] = "Geometry Normals";
			geometryBufferLoadDesc.pNamesVertexBuffers[3] = "Geometry Tangents";
			geometryBufferLoadDesc.pNamesVertexBuffers[4] = "Geometry Weights";
			geometryBufferLoadDesc.pNamesVertexBuffers[5] = "Geometry Joints";

			// Skinned Atrributes need to be allocated in the PreSkinACVertexBuffers
			geometryBufferLoadDesc.pVerticesPlacements[0] = &pAsyncComputeVertexBuffers->mPositions.mVBPlacement;
			geometryBufferLoadDesc.pVerticesPlacements[2] = &pAsyncComputeVertexBuffers->mNormals.mVBPlacement;
			geometryBufferLoadDesc.pVerticesPlacements[3] = &pAsyncComputeVertexBuffers->mTangents.mVBPlacement;

			addGeometryBuffer(&geometryBufferLoadDesc);
		}

		// Allocate buffer parts for preskinned data, this lets the BufferChunkAllocator know we are using this memory
		// TODO: We need to make sure this matches with the Aliased Buffers we allocate in addVBAsyncComputePreSkinVertexBuffers
		// TODO: Move this to internal VisibilityBuffer interface?
		{
			const uint32_t preSkinRequiredVertexes = gPreSkinnedVertexCountPerFrame * gDataBufferCount;

			BufferChunk requestedChunk = { (uint32_t)pAsyncComputeVertexBuffers->mPositions.mOutputMemoryStartOffset, (uint32_t)pAsyncComputeVertexBuffers->mPositions.mOutputMemorySize };
			uint32_t binding = gGeometryLayout.mSemanticBindings[SEMANTIC_POSITION];
			uint32_t vertexStride = gGeometryLayout.mVerticesStrides[binding];
			addGeometryBufferPart(&pGeometryBuffer->mVertex[binding], preSkinRequiredVertexes * vertexStride, vertexStride, &gPreSkinGeometryChunks[0], &requestedChunk);

			requestedChunk = { (uint32_t)pAsyncComputeVertexBuffers->mNormals.mOutputMemoryStartOffset, (uint32_t)pAsyncComputeVertexBuffers->mNormals.mOutputMemorySize };
			binding = gGeometryLayout.mSemanticBindings[SEMANTIC_NORMAL];
			vertexStride = gGeometryLayout.mVerticesStrides[binding];
			addGeometryBufferPart(&pGeometryBuffer->mVertex[binding], preSkinRequiredVertexes * vertexStride, vertexStride, &gPreSkinGeometryChunks[1], &requestedChunk);

			requestedChunk = { (uint32_t)pAsyncComputeVertexBuffers->mTangents.mOutputMemoryStartOffset, (uint32_t)pAsyncComputeVertexBuffers->mTangents.mOutputMemorySize };
			binding = gGeometryLayout.mSemanticBindings[SEMANTIC_TANGENT];
			vertexStride = gGeometryLayout.mVerticesStrides[binding];
			addGeometryBufferPart(&pGeometryBuffer->mVertex[binding], preSkinRequiredVertexes * vertexStride, vertexStride, &gPreSkinGeometryChunks[2], &requestedChunk);

			// Write memory for Pre-Skinned vertexes starts after main scene memory
			gPreSkinnedVertexStartOffset = gPreSkinGeometryChunks[0].mOffset / gGeometryLayout.mVerticesStrides[0];
			ASSERT(gPreSkinnedVertexStartOffset == (gPreSkinGeometryChunks[1].mOffset / gGeometryLayout.mVerticesStrides[1])
				&& gPreSkinnedVertexStartOffset == (gPreSkinGeometryChunks[2].mOffset / gGeometryLayout.mVerticesStrides[2])
				&& "PreSkin output vertex offset needs to be the same for all attributes: Position, Normal, Tangent");

			PreSkinBufferOffsets offsets = {};
			offsets.vertexOffset = (uint32_t)gPreSkinnedVertexStartOffset;

			BufferLoadDesc desc = {};
			desc.pData = &offsets;
			desc.ppBuffer = &pPreSkinBufferOffsets;
			desc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_UNIFORM_BUFFER;
			desc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
			desc.mDesc.mElementCount = 1;
			desc.mDesc.mStructStride = sizeof(PreSkinBufferOffsets);
			desc.mDesc.mSize = desc.mDesc.mElementCount * desc.mDesc.mStructStride;
			desc.mDesc.pName = "PreSkinShaderBufferOffsets";
			addResource(&desc, NULL);
		}

		VertexLayout vertexLayout = {};
		vertexLayout.mAttribCount = 4;
		vertexLayout.mAttribs[0].mSemantic = SEMANTIC_POSITION;
		vertexLayout.mAttribs[0].mFormat = TinyImageFormat_R32G32B32_SFLOAT;
		vertexLayout.mAttribs[0].mBinding = 0;
		vertexLayout.mAttribs[0].mLocation = 0;
		vertexLayout.mAttribs[1].mSemantic = SEMANTIC_TEXCOORD0;
		vertexLayout.mAttribs[1].mFormat = TinyImageFormat_R16G16_SFLOAT;
		vertexLayout.mAttribs[1].mBinding = 1;
		vertexLayout.mAttribs[1].mLocation = 1;
		vertexLayout.mAttribs[2].mSemantic = SEMANTIC_NORMAL;
		vertexLayout.mAttribs[2].mFormat = TinyImageFormat_R16G16_UNORM;
		vertexLayout.mAttribs[2].mBinding = 2;
		vertexLayout.mAttribs[2].mLocation = 2;
		vertexLayout.mAttribs[3].mSemantic = SEMANTIC_TANGENT;
		vertexLayout.mAttribs[3].mFormat = TinyImageFormat_R16G16_UNORM;
		vertexLayout.mAttribs[3].mBinding = 3;
		vertexLayout.mAttribs[3].mLocation = 3;

		// Main Scene
		GeometryLoadDesc sceneLoadDesc = {};
		sceneLoadDesc.pFileName = gSceneName;
		sceneLoadDesc.pVertexLayout = &vertexLayout;
		sceneLoadDesc.pGeometryBuffer = pGeometryBuffer;
		sceneLoadDesc.pGeometryBufferLayoutDesc = &gGeometryLayout;
		Scene* pScene = loadScene(50.0f, -20.0f, 0.0f, 0.0f, &sceneLoadDesc);
		if (!pScene)
			return false;

		pSanMiguelGeometry = pScene->geom;

		LOGF(LogLevel::eINFO, "Load scene : %f ms", getHiresTimerUSec(&sceneLoadTimer, true) / 1000.0f);

		gMaxMeshCount = pSanMiguelGeometry->mDrawArgCount + gMaxMeshInstances + gMaxAnimatedInstances;

		const uint32_t mainSceneMaterialCount = pScene->materialCount;
		gMaterialCount = mainSceneMaterialCount + 1; // +1 to store the stormtrooper material too
		ASSERT(MAX_TEXTURE_UNITS >= gMaterialCount && "Not enough textures slots in the shader to bind all materials");

		// Load Instance/Animated Mesh
		vertexLayout.mAttribCount = 6;
		vertexLayout.mAttribs[0].mSemantic = SEMANTIC_POSITION;
		vertexLayout.mAttribs[0].mFormat = TinyImageFormat_R32G32B32_SFLOAT;
		vertexLayout.mAttribs[0].mBinding = 0;
		vertexLayout.mAttribs[0].mLocation = 0;
		vertexLayout.mAttribs[1].mSemantic = SEMANTIC_TEXCOORD0;
		vertexLayout.mAttribs[1].mFormat = TinyImageFormat_R16G16_SFLOAT;
		vertexLayout.mAttribs[1].mBinding = 1;
		vertexLayout.mAttribs[1].mLocation = 1;
		vertexLayout.mAttribs[2].mSemantic = SEMANTIC_NORMAL;
		vertexLayout.mAttribs[2].mFormat = TinyImageFormat_R16G16_UNORM;
		vertexLayout.mAttribs[2].mBinding = 2;
		vertexLayout.mAttribs[2].mLocation = 2;
		vertexLayout.mAttribs[3].mSemantic = SEMANTIC_TANGENT;
		vertexLayout.mAttribs[3].mFormat = TinyImageFormat_R16G16_UNORM;
		vertexLayout.mAttribs[3].mBinding = 3;
		vertexLayout.mAttribs[3].mLocation = 3;
		vertexLayout.mAttribs[4].mSemantic = SEMANTIC_WEIGHTS;
		vertexLayout.mAttribs[4].mFormat = TinyImageFormat_R32G32B32A32_SFLOAT;
		vertexLayout.mAttribs[4].mBinding = 4;
		vertexLayout.mAttribs[4].mLocation = 4;
		vertexLayout.mAttribs[5].mSemantic = SEMANTIC_JOINTS;
		vertexLayout.mAttribs[5].mFormat = TinyImageFormat_R16G16B16A16_UINT;
		vertexLayout.mAttribs[5].mBinding = 5;
		vertexLayout.mAttribs[5].mLocation = 5;

		GeometryLoadDesc instancedMeshDesc = {};
		instancedMeshDesc.pFileName = gAnimatedMeshFile;
		instancedMeshDesc.ppGeometryData = &pAnimatedMeshGeomData;
		instancedMeshDesc.pVertexLayout = &vertexLayout;
		instancedMeshDesc.ppGeometry = &pTroopGeometry;
		instancedMeshDesc.pGeometryBuffer = pGeometryBuffer;
		instancedMeshDesc.pGeometryBufferLayoutDesc = &gGeometryLayout;
		addResource(&instancedMeshDesc, &token);

		waitForToken(&token);

		/************************************************************************/
		// Texture loading
		/************************************************************************/
		gDiffuseMapsStorage = (Texture**)tf_malloc(sizeof(Texture*) * gMaterialCount);
		gNormalMapsStorage = (Texture**)tf_malloc(sizeof(Texture*) * gMaterialCount);
		gSpecularMapsStorage = (Texture**)tf_malloc(sizeof(Texture*) * gMaterialCount);

		for (uint32_t i = 0; i < mainSceneMaterialCount; ++i)
		{
			TextureLoadDesc desc = {};
			desc.pFileName = pScene->textures[i];
			desc.ppTexture = &gDiffuseMapsStorage[i];
			// Textures representing color should be stored in SRGB or HDR format
			desc.mCreationFlag = TEXTURE_CREATION_FLAG_SRGB;
			addResource(&desc, NULL);
			desc = {};

			desc.pFileName = pScene->normalMaps[i];
			desc.ppTexture = &gNormalMapsStorage[i];
			addResource(&desc, NULL);
			desc = {};

			desc.pFileName = pScene->specularMaps[i];
			desc.ppTexture = &gSpecularMapsStorage[i];
			addResource(&desc, NULL);
		}

		// Load stormtrooper materials and place them at the end of the material texture arrays
		{
			const uint32_t materialID = mainSceneMaterialCount; // Place after the main scene materials

			const char* pDiffuseFilename = "Stormtrooper_D.tex";
			// We don't have normal or specular for the stormtrooper
			// We use material at index 0 because it's the ones used for the ForgeFlags and contains default normal and specular textures
			const char* pNormalFilename = pScene->normalMaps[0];
			const char* pSpecularFilename = pScene->specularMaps[0];

			TextureLoadDesc desc = {};
			desc.pFileName = pDiffuseFilename;
			desc.ppTexture = &gDiffuseMapsStorage[materialID];
			// Textures representing color should be stored in SRGB or HDR format
			desc.mCreationFlag = TEXTURE_CREATION_FLAG_SRGB;
			addResource(&desc, NULL);
			desc = {};

			desc.pFileName = pNormalFilename; // We don't have a
			desc.ppTexture = &gNormalMapsStorage[materialID];
			addResource(&desc, NULL);
			desc = {};

			desc.pFileName = pSpecularFilename;
			desc.ppTexture = &gSpecularMapsStorage[materialID];
			addResource(&desc, NULL);
		}

		/************************************************************************/
		// Cluster creation
		/************************************************************************/

		// We need to allocate enough indices for the entire static scene + mesh instances + animated instances
		uint32_t visibilityBufferFilteredIndexCount = 0;
		for (size_t i = 0; i < pSanMiguelGeometry->mDrawArgCount; ++i)
			visibilityBufferFilteredIndexCount += pSanMiguelGeometry->pDrawArgs[i].mIndexCount;

		visibilityBufferFilteredIndexCount +=
		  (gAnimatedMeshInstanceCount + gStaticMeshInstanceCount) * pTroopGeometry->pDrawArgs[0].mIndexCount;

		// Init visibility buffer
		VisibilityBufferDesc vbDesc = {};
		vbDesc.mFilterBatchCount = FILTER_BATCH_COUNT;
		vbDesc.mNumFrames = gDataBufferCount;
		vbDesc.mNumBuffers = gDataBufferCount;
		vbDesc.mNumGeometrySets = NUM_GEOMETRY_SETS;
		vbDesc.mNumViews = NUM_CULLING_VIEWPORTS;
		vbDesc.mMaxDrawsIndirect = MAX_DRAWS_INDIRECT;
		vbDesc.mIndirectElementCount = INDIRECT_DRAW_ARGUMENTS_STRUCT_NUM_ELEMENTS;
		vbDesc.mDrawArgCount = gMaxMeshCount;
		vbDesc.mIndexCount = visibilityBufferFilteredIndexCount;
		vbDesc.mFilterBatchSize = FILTER_BATCH_SIZE;
		vbDesc.mMaxPrimitivesPerDrawIndirect = MAX_PRIMITIVES_PER_DRAW_INDIRECT;
		// PreSkin Pass
		vbDesc.mEnablePreSkinPass = true;
		vbDesc.mPreSkinBatchSize = SKIN_BATCH_SIZE;
		vbDesc.mPreSkinBatchCount = SKIN_BATCH_COUNT;
		initVisibilityBuffer(pRenderer, &vbDesc, &pVisibilityBuffer);

		ppFilterContainers = (FilterContainer**)tf_calloc(gMaxMeshCount, sizeof(FilterContainer*));

		HiresTimer clusterTimer;
		initHiresTimer(&clusterTimer);

		// Calculate clusters
		uint32_t meshIndex = 0;
		for (uint32_t i = 0; i < pSanMiguelGeometry->mDrawArgCount; ++i)
		{
			const Material* material = pScene->materials + i;

			uint32_t geomSet = GEOMSET_OPAQUE;
			if (material->alphaTested) geomSet = GEOMSET_ALPHA_CUTOUT;
			if (material->transparent) geomSet = GEOMSET_ALPHA_BLEND;

			const bool twoSided = pScene->materials[i].twoSided;
			const float3* pPositions = (float3*)pScene->geomData->pShadow->pAttributes[SEMANTIC_POSITION];
			const uint32_t* pIndices = (uint32_t*)pScene->geomData->pShadow->pIndices;
			AddVisBuffFilterContainer(pSanMiguelGeometry, i, meshIndex++, FILTER_CONTAINER_TYPE_CLUSTER, geomSet, INSTANCE_INDEX_NONE, twoSided, &ppFilterContainers[i], pPositions, pIndices);
		}
		gFilterContainerMeshCount = pSanMiguelGeometry->mDrawArgCount;

		// Add  dynamic instances
		for (uint32_t i = 0; i < gStaticMeshInstanceCount; ++i)
		{
			const uint32_t instanceIndex = i;
			const uint32_t geomSet = gStaticMeshInstances[i].mGeomSet;
			const bool twoSided = false;

			// We use FILTER_CONTAINER_TYPE_LIST instead of clusters because we cannot create clusters since triangles of these
			// static meshes are stored in model space, not world.
			AddVisBuffFilterContainer(pTroopGeometry, 0, meshIndex, FILTER_CONTAINER_TYPE_LIST, geomSet, instanceIndex, twoSided, &ppFilterContainers[gFilterContainerMeshCount++]);
		}
		ASSERT(gFilterContainerMeshCount <= gMaxMeshCount);

		removeGeometryShadowData(pScene->geomData);
		LOGF(LogLevel::eINFO, "Load clusters : %f ms", getHiresTimerUSec(&clusterTimer, true) / 1000.0f);

		/************************************************************************/
		// Load animation data
		/************************************************************************/
		gRig.Initialize(RD_ANIMATIONS, gSkeletonFile);

		gClip.Initialize(RD_ANIMATIONS, gClipFile, &gRig);

		uint32_t currJointMatrixOffset = 0;
		uint32_t currPreSkinnedOutputVertex = 0;
		for (uint32_t i = 0; i < gAnimatedMeshInstanceCount; ++i)
		{
			AnimatedMeshInstance* am = &gAnimatedMeshInstances[i];

			const GeometryData* pMeshGeomData = pAnimatedMeshGeomData;

			// Instance initialization
			{
				am->mClipController.Initialize(gClip.GetDuration());
				am->mClipController.mPlaybackSpeed = am->mPlaybackSpeed;

				AnimationDesc animationDesc{};
				animationDesc.mRig = &gRig;
				animationDesc.mNumLayers = 1;
				animationDesc.mLayerProperties[0].mClip = &gClip;
				animationDesc.mLayerProperties[0].mClipController = &am->mClipController;
				am->mAnimation.Initialize(animationDesc);
				am->mAnimObject.Initialize(&gRig, &am->mAnimation);

				am->pGeomData = pMeshGeomData;
				am->pBoneMatrixes = (mat4*)tf_calloc(pMeshGeomData->mJointCount, sizeof(mat4));

				am->mJointMatrixOffset = currJointMatrixOffset;

				am->mPreSkinnedVertexOffset = currPreSkinnedOutputVertex;
			}

			// Pre skin container (input to vertex pre skinning stage)
			{
				// We fill PreSkinContainers on Init because our scene is constant (we don't add/remove objects from the scene)
				// In a dynamic scenario these containers could be filled/updated per frame
				gPreSkinContainers[i].mVertexCount = pTroopGeometry->mVertexCount;

				const uint32_t posBinding = GET_GEOMETRY_VERTEX_BINDING(SEMANTIC_POSITION);
				const uint32_t jointBinding = GET_GEOMETRY_VERTEX_BINDING(SEMANTIC_JOINTS);
				gPreSkinContainers[i].mVertexPositionOffset = pTroopGeometry->mVertexBufferChunks[posBinding].mOffset / pTroopGeometry->mVertexStrides[posBinding];
				gPreSkinContainers[i].mJointOffset = pTroopGeometry->mVertexBufferChunks[jointBinding].mOffset / pTroopGeometry->mVertexStrides[jointBinding];
				gPreSkinContainers[i].mJointMatrixOffset = currJointMatrixOffset;

				gPreSkinContainers[i].mOutputVertexOffset = currPreSkinnedOutputVertex;
			}

			// Create filter container (input to triangle filtering stage)
			{
				// TODO: If we want to support AlphaCutout and AlphaBlend we need to modify the shaders to get the correct UVs.
				//            We have the problem of needing texture UVs that are not animated, currently Shadow shaders take Position and UVs as input,
				//            this is fine as long as the mesh is animated because index of position is the same as UVs, but with animated objects
				//            the animated positions are stored at a different index than the UVs.
				ASSERT(gAnimatedMeshInstances[i].mGeomSet == GEOMSET_OPAQUE);
				const uint32_t geomSet = gAnimatedMeshInstances[i].mGeomSet;
				const bool twoSided = false;

				const uint32_t instanceIndex = gStaticMeshInstanceCount + i;

				// We use FILTER_CONTAINER_TYPE_LIST instead of clusters because we cannot create clusters since triangles of these
				// static meshes are stored in model space, not world.
				AddVisBuffFilterContainer(pTroopGeometry, 0, meshIndex, FILTER_CONTAINER_TYPE_LIST, geomSet, instanceIndex, twoSided, &ppFilterContainers[gFilterContainerMeshCount++]);
			}

			currPreSkinnedOutputVertex += pTroopGeometry->mVertexCount;
			currJointMatrixOffset += pMeshGeomData->mJointCount;
		}
		ASSERT(gFilterContainerMeshCount <= gMaxMeshCount);

		// Create geometry for light rendering
		createCubeBuffers(pRenderer, &pVertexBufferCube, &pIndexBufferCube);

		gVertexLayoutSun.mBindingCount = 1;
		gVertexLayoutSun.mAttribCount = 3;
		gVertexLayoutSun.mAttribs[0].mSemantic = SEMANTIC_POSITION;
		gVertexLayoutSun.mAttribs[0].mFormat = TinyImageFormat_R32G32B32_SFLOAT;
		gVertexLayoutSun.mAttribs[0].mBinding = 0;
		gVertexLayoutSun.mAttribs[0].mLocation = 0;
		gVertexLayoutSun.mAttribs[0].mOffset = 0;
		gVertexLayoutSun.mAttribs[1].mSemantic = SEMANTIC_NORMAL;
		gVertexLayoutSun.mAttribs[1].mFormat = TinyImageFormat_R32G32B32_SFLOAT;
		gVertexLayoutSun.mAttribs[1].mBinding = 0;
		gVertexLayoutSun.mAttribs[1].mLocation = 1;
		gVertexLayoutSun.mAttribs[1].mOffset = sizeof(float3);
		gVertexLayoutSun.mAttribs[2].mSemantic = SEMANTIC_TEXCOORD0;
		gVertexLayoutSun.mAttribs[2].mFormat = TinyImageFormat_R32G32_SFLOAT;
		gVertexLayoutSun.mAttribs[2].mBinding = 0;
		gVertexLayoutSun.mAttribs[2].mLocation = 2;
		gVertexLayoutSun.mAttribs[2].mOffset = sizeof(float3) * 2;

		GeometryLoadDesc loadDesc = {};
		loadDesc.pFileName = gSunName;
		loadDesc.ppGeometry = &pSun;
		loadDesc.pVertexLayout = &gVertexLayoutSun;
		addResource(&loadDesc, NULL);

		const uint32_t numScripts = sizeof(gTestScripts) / sizeof(gTestScripts[0]);
		LuaScriptDesc scriptDescs[numScripts] = {};
		for (uint32_t i = 0; i < numScripts; ++i)
			scriptDescs[i].pScriptFileName = gTestScripts[i];
		luaDefineScripts(scriptDescs, numScripts);

		DropdownWidget ddTestScripts;
		ddTestScripts.pData = &gCurrentScriptIndex;
		ddTestScripts.pNames = gTestScripts;
		ddTestScripts.mCount = sizeof(gTestScripts) / sizeof(gTestScripts[0]);
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Test Scripts", &ddTestScripts, WIDGET_TYPE_DROPDOWN));

		ButtonWidget bRunScript;
		UIWidget* pRunScript = uiCreateComponentWidget(pGuiWindow, "Run", &bRunScript, WIDGET_TYPE_BUTTON);
		uiSetWidgetOnEditedCallback(pRunScript, nullptr, RunScript);
		luaRegisterWidget(pRunScript);

		/************************************************************************/
		// Most important options
		/************************************************************************/

		static const char*      renderModeNames[] = { "Visibility Buffer", "Deferred Shading"};

		DropdownWidget renderMode = {};
		renderMode.pData = (uint32_t*)&gAppSettings.mRenderMode;
		renderMode.pNames = renderModeNames;
		renderMode.mCount = sizeof(renderModeNames) / sizeof(renderModeNames[0]);
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Render Mode", &renderMode, WIDGET_TYPE_DROPDOWN));

		SliderFloatWidget transparencyAlpha;
		transparencyAlpha.pData = &gFlagAlpha;
		transparencyAlpha.mMin = 0.0f;
		transparencyAlpha.mMax = 1.0f;
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Transparent Flag Alpha", &transparencyAlpha, WIDGET_TYPE_SLIDER_FLOAT));

		// Default NX settings for better performance.
#if NX64
	// Async compute is not optimal on the NX platform. Turning this off to make use of default graphics queue for triangle visibility.
		gAppSettings.mAsyncCompute = false;
		// High fill rate features are also disabled by default for performance.
		gAppSettings.mEnableGodray = false;
#endif

		/************************************************************************/
		// MSAA Settings
		/************************************************************************/
#if defined(_WINDOWS) || defined(__linux__)
		static const char* msaaSampleNames[] = { "Off", "2 Samples", "4 Samples" };
#else
		static const char* msaaSampleNames[] = { "Off", "2 Samples" };
#endif

		DropdownWidget ddMSAA = {};
		ddMSAA.pData = &gAppSettings.mMsaaIndexRequested;
		ddMSAA.pNames = msaaSampleNames;
		ddMSAA.mCount = MSAA_LEVELS_COUNT;
		UIWidget* msaaWidget = uiCreateComponentWidget(pGuiWindow, "MSAA", &ddMSAA, WIDGET_TYPE_DROPDOWN);
		uiSetWidgetOnEditedCallback(msaaWidget, nullptr, [](void* pUserData) {ReloadDesc reloadDescriptor; reloadDescriptor.mType = RELOAD_TYPE_RENDERTARGET; requestReload(&reloadDescriptor); });
		luaRegisterWidget(msaaWidget);

		CheckboxWidget checkbox;
		checkbox.pData = &gAppSettings.mUpdateSimulation;
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Update Simulation", &checkbox, WIDGET_TYPE_CHECKBOX));

		checkbox.pData = &gAppSettings.mHoldFilteredResults;
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Hold filtered results", &checkbox, WIDGET_TYPE_CHECKBOX));

		checkbox.pData = &gAppSettings.mFilterTriangles;
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Triangle Filtering", &checkbox, WIDGET_TYPE_CHECKBOX));

		checkbox.pData = &gAppSettings.mClusterCulling;
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Cluster Culling", &checkbox, WIDGET_TYPE_CHECKBOX));

		checkbox.pData = &gAppSettings.mAsyncCompute;
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Async Compute", &checkbox, WIDGET_TYPE_CHECKBOX));

		checkbox.pData = &gAppSettings.mDrawDebugTargets;
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Draw Debug Targets", &checkbox, WIDGET_TYPE_CHECKBOX));

		/************************************************************************/
		/************************************************************************/
		// DirectX 12 Only
#if defined(DIRECT3D12)
		if ( pRenderer->pSettings->mHDRSupported )
		{
			static const char*      outputModeNames[] = { "SDR", "HDR10" };

			DropdownWidget outputMode;
			outputMode.pData = ( uint32_t* )&gAppSettings.mOutputMode;
			outputMode.pNames = outputModeNames;
			outputMode.mCount = sizeof(outputModeNames) / sizeof(outputModeNames[0]);
			luaRegisterWidget( uiCreateComponentWidget( pGuiWindow, "Output Mode", &outputMode, WIDGET_TYPE_DROPDOWN ) );
		}
#endif

		static const char* lightingModeNames[] = { "Phong", "Physically Based Rendering" };

		DropdownWidget lightingMode;
		lightingMode.pData = (uint32_t*)&gAppSettings.mLightingMode;
		lightingMode.pNames = lightingModeNames;
		lightingMode.mCount = sizeof(lightingModeNames) / sizeof(lightingModeNames[0]);
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Lighting Mode", &lightingMode, WIDGET_TYPE_DROPDOWN));

		checkbox.pData = &gAppSettings.cameraWalking;
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Cinematic Camera walking", &checkbox, WIDGET_TYPE_CHECKBOX));

		SliderFloatWidget cameraSpeedProp;
		cameraSpeedProp.pData = &gAppSettings.cameraWalkingSpeed;
		cameraSpeedProp.mMin = 0.0f;
		cameraSpeedProp.mMax = 3.0f;
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Cinematic Camera walking: Speed", &cameraSpeedProp, WIDGET_TYPE_SLIDER_FLOAT));

		// Light Settings
		//---------------------------------------------------------------------------------
		// offset max angle for sun control so the light won't bleed with
		// small glancing angles, i.e., when lightDir is almost parallel to the plane

		SliderFloat2Widget sunX;
		sunX.pData = &gAppSettings.mSunControl;
		sunX.mMin = float2(-PI);
		sunX.mMax = float2(PI);
		sunX.mStep = float2(0.001f);
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Sun Control", &sunX, WIDGET_TYPE_SLIDER_FLOAT2));

		gAppSettings.gGodrayInfo.exposure = 0.06f;
		gAppSettings.gGodrayInfo.decay = 0.9f;
		gAppSettings.gGodrayInfo.density = 2.0f;
		gAppSettings.gGodrayInfo.weight = 1.4f;
		gAppSettings.gGodrayInfo.NUM_SAMPLES = 80;

		SliderFloat4Widget lightColorUI;
		lightColorUI.pData = &gAppSettings.mLightColor;
		lightColorUI.mMin = float4(0.0f);
		lightColorUI.mMax = float4(30.0f);
		lightColorUI.mStep = float4(0.01f);
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Light Color & Intensity", &lightColorUI, WIDGET_TYPE_SLIDER_FLOAT4));

		checkbox.pData = &gAppSettings.mEnableGodray;
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Enable Godray", &checkbox, WIDGET_TYPE_CHECKBOX));

		SliderFloatWidget sliderFloat;
		sliderFloat.pData = &gAppSettings.mSunSize;
		sliderFloat.mMin = 1.0f;
		sliderFloat.mMax = 1000.0f;
		uiCreateDynamicWidgets(&gAppSettings.mDynamicUIWidgetsGR, "God Ray : Sun Size", &sliderFloat, WIDGET_TYPE_SLIDER_FLOAT);

		sliderFloat.pData = &gAppSettings.gGodrayInfo.exposure;
		sliderFloat.mMin = 0.0f;
		sliderFloat.mMax = 0.1f;
		sliderFloat.mStep = 0.001f;
		uiCreateDynamicWidgets(&gAppSettings.mDynamicUIWidgetsGR, "God Ray: Exposure", &sliderFloat, WIDGET_TYPE_SLIDER_FLOAT);

		SliderUintWidget sliderUint;
		sliderUint.pData = &gAppSettings.gGodrayInteration;
		sliderUint.mMin = 1;
		sliderUint.mMax = 4;
		uiCreateDynamicWidgets(&gAppSettings.mDynamicUIWidgetsGR, "God Ray: Quality", &sliderUint, WIDGET_TYPE_SLIDER_UINT);

		if (gAppSettings.mEnableGodray)
			uiShowDynamicWidgets(&gAppSettings.mDynamicUIWidgetsGR, pGuiWindow);

		//SliderFloatWidget esm("Shadow Control", &gAppSettings.mEsmControl, 0, 200.0f);
		//pGuiWindow->AddWidget(esm);

		checkbox.pData = &gAppSettings.mRenderLocalLights;
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Enable Random Point Lights", &checkbox, WIDGET_TYPE_CHECKBOX));

		/************************************************************************/
		// Rendering Settings
		/************************************************************************/

		/************************************************************************/
		// Display Settings
		/************************************************************************/
		static const char* displayColorRangeNames[] = { "RGB" };

		static const char* displaySignalRangeNames[] = { "Range Full", "Range Limited" };

		static const char* displayColorSpaceNames[] = { "ColorSpace Rec709", "ColorSpace Rec2020", "ColorSpace P3D65" };

		DropdownWidget ddColor;
		ddColor.pData = (uint32_t*)&gAppSettings.mDisplayColorRange;
		ddColor.pNames = displayColorRangeNames;
		ddColor.mCount = sizeof(displayColorRangeNames) / sizeof(displayColorRangeNames[0]);
		uiCreateDynamicWidgets(&gAppSettings.mDisplaySetting, "Display Color Range", &ddColor, WIDGET_TYPE_DROPDOWN);

		DropdownWidget ddRange;
		ddRange.pData = (uint32_t*)&gAppSettings.mDisplaySignalRange;
		ddRange.pNames = displaySignalRangeNames;
		ddRange.mCount = sizeof(displaySignalRangeNames) / sizeof(displaySignalRangeNames[0]);
		uiCreateDynamicWidgets(&gAppSettings.mDisplaySetting, "Display Signal Range", &ddRange, WIDGET_TYPE_DROPDOWN);

		DropdownWidget ddSpace;
		ddSpace.pData = (uint32_t*)&gAppSettings.mCurrentSwapChainColorSpace;
		ddSpace.pNames = displayColorSpaceNames;
		ddSpace.mCount = sizeof(displayColorSpaceNames) / sizeof(displayColorSpaceNames[0]);
		uiCreateDynamicWidgets(&gAppSettings.mDisplaySetting, "Display Color Space", &ddSpace, WIDGET_TYPE_DROPDOWN);

		static const char* curveConversionModeNames[] = { "Linear Scale", "Scurve" };

		DropdownWidget curveConversionMode;
		curveConversionMode.pData = (uint32_t*)&gAppSettings.mCurveConversionMode;
		curveConversionMode.pNames = curveConversionModeNames;
		curveConversionMode.mCount = sizeof(curveConversionModeNames) / sizeof(curveConversionModeNames[0]);
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Curve Conversion", &curveConversionMode, WIDGET_TYPE_DROPDOWN));

		sliderFloat.pData = &gAppSettings.LinearScale;
		sliderFloat.mMin = 0.0f;
		sliderFloat.mMax = 300.0f;
		uiCreateDynamicWidgets(&gAppSettings.mLinearScale, "Linear Scale", &sliderFloat, WIDGET_TYPE_SLIDER_FLOAT);

		if (gAppSettings.mCurveConversionMode == CurveConversion_LinearScale)
		{
			uiShowDynamicWidgets(&gAppSettings.mLinearScale, pGuiWindow);
		}

		sliderFloat.pData = &gAppSettings.SCurveScaleFactor;
		sliderFloat.mMin = 0.0f;
		sliderFloat.mMax = 10.0f;
		uiCreateDynamicWidgets(&gAppSettings.mSCurve, "SCurve: Scale Factor", &sliderFloat, WIDGET_TYPE_SLIDER_FLOAT);

		sliderFloat.pData = &gAppSettings.SCurveSMin;
		sliderFloat.mMin = 0.0f;
		sliderFloat.mMax = 2.0f;
		uiCreateDynamicWidgets(&gAppSettings.mSCurve, "SCurve: SMin", &sliderFloat, WIDGET_TYPE_SLIDER_FLOAT);

		sliderFloat.pData = &gAppSettings.SCurveSMid;
		sliderFloat.mMin = 0.0f;
		sliderFloat.mMax = 20.0f;
		uiCreateDynamicWidgets(&gAppSettings.mSCurve, "SCurve: SMid", &sliderFloat, WIDGET_TYPE_SLIDER_FLOAT);

		sliderFloat.pData = &gAppSettings.SCurveSMax;
		sliderFloat.mMin = 0.0f;
		sliderFloat.mMax = 100.0f;
		uiCreateDynamicWidgets(&gAppSettings.mSCurve, "SCurve: SMax", &sliderFloat, WIDGET_TYPE_SLIDER_FLOAT);

		sliderFloat.pData = &gAppSettings.SCurveTMin;
		sliderFloat.mMin = 0.0f;
		sliderFloat.mMax = 10.0f;
		uiCreateDynamicWidgets(&gAppSettings.mSCurve, "SCurve: TMin", &sliderFloat, WIDGET_TYPE_SLIDER_FLOAT);

		sliderFloat.pData = &gAppSettings.SCurveTMid;
		sliderFloat.mMin = 0.0f;
		sliderFloat.mMax = 300.0f;
		uiCreateDynamicWidgets(&gAppSettings.mSCurve, "SCurve: TMid", &sliderFloat, WIDGET_TYPE_SLIDER_FLOAT);

		sliderFloat.pData = &gAppSettings.SCurveTMax;
		sliderFloat.mMin = 0.0f;
		sliderFloat.mMax = 4000.0f;
		uiCreateDynamicWidgets(&gAppSettings.mSCurve, "SCurve: TMax", &sliderFloat, WIDGET_TYPE_SLIDER_FLOAT);

		sliderFloat.pData = &gAppSettings.SCurveSlopeFactor;
		sliderFloat.mMin = 0.0f;
		sliderFloat.mMax = 3.0f;
		uiCreateDynamicWidgets(&gAppSettings.mSCurve, "SCurve: Slope Factor", &sliderFloat, WIDGET_TYPE_SLIDER_FLOAT);

		if (gAppSettings.mOutputMode != OutputMode::OUTPUT_MODE_SDR && gAppSettings.mCurveConversionMode == CurveConversion_SCurve)
		{
			uiShowDynamicWidgets(&gAppSettings.mSCurve, pGuiWindow);
			gSCurveInfomation.UseSCurve = 1.0f;
		}

		/************************************************************************/
		/************************************************************************/
		// Finish the resource loading process since the next code depends on the loaded resources
		waitForAllResourceLoads();

		HiresTimer setupBuffersTimer;
		initHiresTimer(&setupBuffersTimer);
		addTriangleFilteringBuffers(pScene);

		LOGF(LogLevel::eINFO, "Setup buffers : %f ms", getHiresTimerUSec(&setupBuffersTimer, true) / 1000.0f);

		LOGF(LogLevel::eINFO, "Total Load Time : %f ms", getHiresTimerUSec(&totalTimer, true) / 1000.0f);

		removeResource(pScene->geomData);
		removeScene(pScene);

		/************************************************************************/
		// Setup the fps camera for navigating through the scene
		/************************************************************************/
		vec3                   startPosition(664, 194, 114);
		vec3                   startLookAt = startPosition + vec3(-1.0f, 0.2f, 0.0f);
		CameraMotionParameters camParams;
		camParams.acceleration = 1300 * 2.5f;
		camParams.braking = 1300 * 2.5f;
		camParams.maxSpeed = 200 * 2.5f;
		pCameraController = initFpsCameraController(startPosition, startLookAt);
		pCameraController->setMotionParameters(camParams);

		// App Actions
		InputActionDesc actionDesc = {DefaultInputActions::DUMP_PROFILE_DATA, [](InputActionContext* ctx) {  dumpProfileData(((Renderer*)ctx->pUserData)->pName); return true; }, pRenderer};
		addInputAction(&actionDesc);
		actionDesc = {DefaultInputActions::TOGGLE_FULLSCREEN, [](InputActionContext* ctx) {
			WindowDesc* winDesc = ((IApp*)ctx->pUserData)->pWindow;
			if(winDesc->fullScreen)
				winDesc->borderlessWindow ? setBorderless(winDesc, getRectWidth(&winDesc->clientRect), getRectHeight(&winDesc->clientRect)) : setWindowed(winDesc, getRectWidth(&winDesc->clientRect), getRectHeight(&winDesc->clientRect));
			else
				setFullscreen(winDesc);
			return true;
		}, this};
		addInputAction(&actionDesc);
		actionDesc = {DefaultInputActions::EXIT, [](InputActionContext* ctx) { requestShutdown(); return true; }};
		addInputAction(&actionDesc);
		InputActionCallback onUIInput = [](InputActionContext* ctx)
		{
			if (ctx->mActionId > UISystemInputActions::UI_ACTION_START_ID_)
			{
				uiOnInput(ctx->mActionId, ctx->mBool, ctx->pPosition, &ctx->mFloat2);
			}
			return true;
		};

		typedef bool(*CameraInputHandler)(InputActionContext* ctx, uint32_t index);
		static CameraInputHandler onCameraInput = [](InputActionContext* ctx, uint32_t index)
		{
			if (*(ctx->pCaptured))
			{
				float2 delta = uiIsFocused() ? float2(0.f, 0.f) : ctx->mFloat2;
				index ? pCameraController->onRotate(delta) : pCameraController->onMove(delta);
			}
			return true;
		};
		actionDesc = {DefaultInputActions::CAPTURE_INPUT, [](InputActionContext* ctx) {setEnableCaptureInput(!uiIsFocused() && INPUT_ACTION_PHASE_CANCELED != ctx->mPhase);	return true; }, NULL};
		addInputAction(&actionDesc);
		actionDesc = {DefaultInputActions::ROTATE_CAMERA, [](InputActionContext* ctx) { return onCameraInput(ctx, 1); }, NULL};
		addInputAction(&actionDesc);
		actionDesc = {DefaultInputActions::TRANSLATE_CAMERA, [](InputActionContext* ctx) { return onCameraInput(ctx, 0); }, NULL};
		addInputAction(&actionDesc);
		actionDesc = {DefaultInputActions::RESET_CAMERA, [](InputActionContext* ctx) { if (!uiWantTextInput()) pCameraController->resetView(); return true; }};
		addInputAction(&actionDesc);
		GlobalInputActionDesc globalInputActionDesc = {GlobalInputActionDesc::ANY_BUTTON_ACTION, onUIInput, this};
		setGlobalInputAction(&globalInputActionDesc);

		return true;
	}

    void Exit()
    {
		exitInputSystem();

		exitCameraController(pCameraController);

		removeResource(pSkyboxTri);
		removeTriangleFilteringBuffers();
		uiDestroyDynamicWidgets(&gAppSettings.mDynamicUIWidgetsGR);
		uiDestroyDynamicWidgets(&gAppSettings.mLinearScale);
		uiDestroyDynamicWidgets(&gAppSettings.mSCurve);
		uiDestroyDynamicWidgets(&gAppSettings.mDisplaySetting);

		exitProfiler();

		exitUserInterface();

		exitFontSystem();

		// Destroy geometry for light rendering
		removeResource(pVertexBufferCube);
		removeResource(pIndexBufferCube);

		/************************************************************************/
		// Remove loaded scene
		/************************************************************************/
		// Destroy scene buffers
		removeResource(pSanMiguelGeometry);
		pSanMiguelGeometry = nullptr;

		removeResource(pTroopGeometry);
		pTroopGeometry = nullptr;

		exitVBAsyncComputePreSkinVertexBuffers(pRenderer, pAsyncComputeVertexBuffers);

		removeResource(pAnimatedMeshGeomData);
		pAnimatedMeshGeomData = nullptr;

		removeResource(pPreSkinBufferOffsets);

		removeGeometryBufferPart(&pGeometryBuffer->mVertex[GET_GEOMETRY_VERTEX_BINDING(SEMANTIC_POSITION)], &gPreSkinGeometryChunks[0]);
		removeGeometryBufferPart(&pGeometryBuffer->mVertex[GET_GEOMETRY_VERTEX_BINDING(SEMANTIC_NORMAL)], &gPreSkinGeometryChunks[1]);
		removeGeometryBufferPart(&pGeometryBuffer->mVertex[GET_GEOMETRY_VERTEX_BINDING(SEMANTIC_TANGENT)], &gPreSkinGeometryChunks[2]);

		removeGeometryBuffer(pGeometryBuffer);
		pGeometryBuffer = nullptr;

		removeResource(pSun);
		pSun = nullptr;


		for (uint32_t i = 0; i < gAnimatedMeshInstanceCount; ++i)
		{
			AnimatedMeshInstance* am = &gAnimatedMeshInstances[i];

			am->mAnimObject.Exit();
			am->mAnimation.Exit();
			tf_free(am->pBoneMatrixes);
			am->pBoneMatrixes = nullptr;
		}

		gClip.Exit();
		gRig.Exit();

		// Destroy clusters
		for (uint32_t i = 0; i < gFilterContainerMeshCount; ++i)
		{
			removeVBFilterContainer(ppFilterContainers[i]);
		}
		// Remove Textures
		for (uint32_t i = 0; i < gMaterialCount; ++i)
		{
			removeResource(gDiffuseMapsStorage[i]);
			removeResource(gNormalMapsStorage[i]);
			removeResource(gSpecularMapsStorage[i]);
		}

		tf_free(gDiffuseMapsStorage);
		tf_free(gNormalMapsStorage);
		tf_free(gSpecularMapsStorage);
		tf_free(ppFilterContainers);

		/************************************************************************/
		/************************************************************************/
		removeSemaphore(pRenderer, pImageAcquiredSemaphore);

		removeGpuCmdRing(pRenderer, &gGraphicsCmdRing);
		removeGpuCmdRing(pRenderer, &gComputeCmdRing);

		removeQueue(pRenderer, pGraphicsQueue);
		removeQueue(pRenderer, pComputeQueue);

		removeSampler(pRenderer, pSamplerTrilinearAniso);
		removeSampler(pRenderer, pSamplerBilinear);
		removeSampler(pRenderer, pSamplerPointClamp);
		removeSampler(pRenderer, pSamplerBilinearClamp);

		PipelineCacheSaveDesc saveDesc = {};
		saveDesc.pFileName = pPipelineCacheName;
		savePipelineCache(pRenderer, pPipelineCache, &saveDesc);
		removePipelineCache(pRenderer, pPipelineCache);

		exitVisibilityBuffer(pVisibilityBuffer);


		exitResourceLoaderInterface(pRenderer);

		/*
		 #ifdef _DEBUG
		 ID3D12DebugDevice *pDebugDevice = NULL;
		 pRenderer->pDevice->QueryInterface(&pDebugDevice);

		 pDebugDevice->ReportLiveDeviceObjects(D3D12_RLDO_DETAIL | D3D12_RLDO_IGNORE_INTERNAL);
		 pDebugDevice->Release();
		 #endif
		 */

		exitRenderer(pRenderer);
		pRenderer = NULL;
	}

	// Setup the render targets used in this demo.
	// The only render target that is being currently used stores the results of the Visibility Buffer pass.
	// As described earlier, this render target uses 32 bit per pixel to store draw / triangle IDs that will be
	// loaded later by the shade step to reconstruct interpolated triangle data per pixel.
	bool Load(ReloadDesc* pReloadDesc)
	{
		if (mSettings.mWidth > RES_LIMIT_WIDTH)
		{
			float aspect = (float)mSettings.mHeight / mSettings.mWidth;
			gSceneWidth = RES_LIMIT_WIDTH;
			gSceneHeight = (uint32_t)(gSceneWidth * aspect);
		}
		else
		{
			gSceneWidth = mSettings.mWidth;
			gSceneHeight = mSettings.mHeight;
		}

		gFrameCount = 0;

		if (pReloadDesc->mType & RELOAD_TYPE_SHADER)
		{
			addShaders();
			addRootSignatures();
			addDescriptorSets();
		}

		if (pReloadDesc->mType & (RELOAD_TYPE_RESIZE | RELOAD_TYPE_RENDERTARGET))
		{
			if (gAppSettings.mMsaaIndex != gAppSettings.mMsaaIndexRequested)
			{
				gAppSettings.mMsaaIndex = gAppSettings.mMsaaIndexRequested;
				gAppSettings.mMsaaLevel = (SampleCount)(1 << gAppSettings.mMsaaIndex);
			}

			if (!addSwapChain())
				return false;

			addRenderTargets();

			if (pReloadDesc->mType & RELOAD_TYPE_RENDERTARGET)
			{
				if (gAppSettings.mOutputMode == OUTPUT_MODE_HDR10)
				{
					SetHDRMetaData(gAppSettings.MaxOutputNits, gAppSettings.MinOutputNits, gAppSettings.MaxCLL, gAppSettings.MaxFALL);
				}

			}

			SetupDebugTexturesWindow();

			if (pReloadDesc->mType & RELOAD_TYPE_RESIZE)
			{
				addOrderIndependentTransparencyResources();
			}
		}

		if (pReloadDesc->mType & (RELOAD_TYPE_SHADER | RELOAD_TYPE_RENDERTARGET))
		{
			addPipelines();
		}

		prepareDescriptorSets();

		const uint32_t width = gSceneWidth;
		const uint32_t height = gSceneHeight;

		UserInterfaceLoadDesc uiLoad = {};
		uiLoad.mColorFormat = gAppSettings.mEnableGodray ? pSwapChain->ppRenderTargets[0]->mFormat : pIntermediateRenderTarget->mFormat;
		uiLoad.mDisplayHeight = mSettings.mHeight;
		uiLoad.mDisplayWidth = mSettings.mWidth;
		uiLoad.mHeight = height;
		uiLoad.mWidth = width;
		uiLoad.mLoadType = pReloadDesc->mType;
		loadUserInterface(&uiLoad);

		FontSystemLoadDesc fontLoad = {};
		fontLoad.mColorFormat = gAppSettings.mEnableGodray ? pSwapChain->ppRenderTargets[0]->mFormat : pIntermediateRenderTarget->mFormat;
		fontLoad.mHeight = mSettings.mHeight;
		fontLoad.mWidth = mSettings.mWidth;
		fontLoad.mLoadType = pReloadDesc->mType;
		loadFontSystem(&fontLoad);

		return true;
	}

	void Unload(ReloadDesc* pReloadDesc)
	{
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
			removeSwapChain(pRenderer, pSwapChain);
			removeRenderTargets();

			if (pDebugTexturesWindow)
			{
				uiDestroyComponent(pDebugTexturesWindow);
				pDebugTexturesWindow = NULL;
			}

			if (pReloadDesc->mType & RELOAD_TYPE_RESIZE)
			{
				removeOrderIndependentTransparencyResources();

#if defined(XBOX)
				esramResetAllocations(pRenderer->mDx.pESRAMManager);
#endif
			}
		}

		if (pReloadDesc->mType & RELOAD_TYPE_SHADER)
		{
			removeDescriptorSets();
			removeRootSignatures();
			removeShaders();
		}
	}

	void Update(float deltaTime)
	{
		updateInputSystem(deltaTime, mSettings.mWidth, mSettings.mHeight);

		if (gWasColorSpace != gAppSettings.mCurrentSwapChainColorSpace || gWasDisplayColorRange != gAppSettings.mDisplayColorRange ||
			gWasDisplaySignalRange != gAppSettings.mDisplaySignalRange)
		{
			if (gWasColorSpace != gAppSettings.mCurrentSwapChainColorSpace && gAppSettings.mOutputMode == OUTPUT_MODE_HDR10)
			{
				ReloadDesc reloadDescriptor;
				reloadDescriptor.mType = RELOAD_TYPE_RENDERTARGET;
				requestReload(&reloadDescriptor);
			}

			gWasColorSpace = gAppSettings.mCurrentSwapChainColorSpace;
			gWasDisplayColorRange = gAppSettings.mDisplayColorRange;
			gWasDisplaySignalRange = gAppSettings.mDisplaySignalRange;
			gWasOutputMode = gAppSettings.mOutputMode;
		}

		//Change format
		if (gWasOutputMode != gAppSettings.mOutputMode)
		{
			ReloadDesc reloadDescriptor;
			reloadDescriptor.mType = RELOAD_TYPE_RENDERTARGET;
			requestReload(&reloadDescriptor);

			gWasOutputMode = gAppSettings.mOutputMode;
		}

#if !defined(TARGET_IOS)
		pCameraController->update(deltaTime);
#endif

		//Camera Walking Update

		if (gAppSettings.cameraWalking)
		{
			if (gTotalElpasedTime - (0.033333f * gAppSettings.cameraWalkingSpeed) <= gCameraWalkingTime)
			{
				gCameraWalkingTime = 0.0f;
			}

			gCameraWalkingTime += deltaTime * gAppSettings.cameraWalkingSpeed;

			uint  currentCameraFrame = (uint)(gCameraWalkingTime / 0.00833f);
			float remind = gCameraWalkingTime - (float)currentCameraFrame * 0.00833f;

			float3 newPos =
				v3ToF3(lerp(f3Tov3(gCameraPathData[2 * currentCameraFrame]), f3Tov3(gCameraPathData[2 * (currentCameraFrame + 1)]), remind));
			pCameraController->moveTo(f3Tov3(newPos));

			float3 newLookat = v3ToF3(
				lerp(f3Tov3(gCameraPathData[2 * currentCameraFrame + 1]), f3Tov3(gCameraPathData[2 * (currentCameraFrame + 1) + 1]), remind));
			pCameraController->lookAt(f3Tov3(newLookat));
		}

		updateDynamicUIElements();

		// We don't update the matrix if we are holding the filtered results because the meshes would keep moving leaving culled triangles visible to
		// the screen, because the triangles where filtered with an older modelMtx
		if (gAppSettings.mUpdateSimulation)
		{
			// Instances update
			for (uint32_t i = 0; i < gStaticMeshInstanceCount; ++i)
			{
				StaticMeshInstance* instance = &gStaticMeshInstances[i];
				instance->mRotation *= Quat::rotationY(degToRad(instance->mRotationSpeedYDeg) * deltaTime);
			}

			// Animation update
			for (uint32_t i = 0; i < gAnimatedMeshInstanceCount; ++i)
			{
				AnimatedMeshInstance* am = &gAnimatedMeshInstances[i];
				AnimatedObject* pAnimObject = &am->mAnimObject;

				pAnimObject->Update(deltaTime);
				pAnimObject->ComputePose(pAnimObject->mRootTransform);
			}
		}

		// We have to update bone matrixes always because if we do it in the if(gAppSettings.mUpdateSimulation) above each frameIdx will have 
		// different values for these matrixes when gAppSettings.mUpdateSimulation == false
		for (uint32_t i = 0; i < gAnimatedMeshInstanceCount; ++i)
		{
			AnimatedMeshInstance* am = &gAnimatedMeshInstances[i];
			const GeometryData* pGeomData = am->pGeomData;
			AnimatedObject* pAnimObject = &am->mAnimObject;
			mat4* pBoneMatrixes = am->pBoneMatrixes;

			for (uint32_t j = 0; j < pGeomData->mJointCount; ++j)
			{
				pBoneMatrixes[j] = pAnimObject->mJointWorldMats[pGeomData->pJointRemaps[j]] * pGeomData->pInverseBindPoses[j];
			}
		}

		updateUniformData(gFrameCount % gDataBufferCount);
	}

	void Draw()
	{
		if (pSwapChain->mEnableVsync != mSettings.mVSyncEnabled)
		{
			waitQueueIdle(pGraphicsQueue);
			::toggleVSync(pRenderer, &pSwapChain);
		}

		uint32_t presentIndex = 0;
		uint32_t frameIdx = gFrameCount % gDataBufferCount;
		/************************************************************************/
		// Async compute pass
		/************************************************************************/
		if (gAppSettings.mAsyncCompute && (gAppSettings.mFilterTriangles || gAppSettings.mUpdateSimulation))
		{
			GpuCmdRingElement computeElem = getNextGpuCmdRingElement(&gComputeCmdRing, true, 1);

			// check to see if we can use the cmd buffer
			FenceStatus fenceStatus;
			getFenceStatus(pRenderer, computeElem.pFence, &fenceStatus);
			if (fenceStatus == FENCE_STATUS_INCOMPLETE)
				waitForFences(pRenderer, 1, &computeElem.pFence);
			/************************************************************************/
			// Update uniform buffer to gpu
			/************************************************************************/
			if (!gAppSettings.mHoldFilteredResults)
			{
				BufferUpdateDesc update = { pPerFrameVBUniformBuffers[VB_UB_COMPUTE][frameIdx] };
				beginUpdateResource(&update);
				memcpy(update.pMappedData, &gPerFrame[frameIdx].gPerFrameVBUniformData, sizeof(gPerFrame[frameIdx].gPerFrameVBUniformData));
				endUpdateResource(&update, NULL);
			}

			/************************************************************************/
			// Triangle filtering async compute pass
			/************************************************************************/
			Cmd* computeCmd = computeElem.pCmds[0];

			resetCmdPool(pRenderer, computeElem.pCmdPool);
			beginCmd(computeCmd);
			cmdBeginGpuFrameProfile(computeCmd, gComputeProfileToken);

			PreSkinVertexesPassDesc preSkinDesc = {};
			preSkinDesc.pPreSkinContainers = gPreSkinContainers;
			preSkinDesc.mPreSkinContainerCount = gAnimatedMeshInstanceCount;
			preSkinDesc.pPipelinePreSkinVertexes = pPipelinePreSkinVertexes[PRE_SKIN_ASYNC];
			preSkinDesc.pDescriptorSetPreSkinVertexes = pDescriptorSetPreSkinVertexes[PRE_SKIN_ASYNC][0];
			preSkinDesc.pDescriptorSetPreSkinVertexesPerFrame = pDescriptorSetPreSkinVertexes[PRE_SKIN_ASYNC][1];

			Buffer* pPreSkinnedVertexBuffers[] =
			{ 
				pAsyncComputeVertexBuffers->mPositions.pPreSkinBuffers[frameIdx],
				pAsyncComputeVertexBuffers->mNormals.pPreSkinBuffers[frameIdx],
				pAsyncComputeVertexBuffers->mTangents.pPreSkinBuffers[frameIdx],
			};
			preSkinDesc.ppPreSkinOutputVertexBuffers = pPreSkinnedVertexBuffers;
			preSkinDesc.mPreSkinOutputVertexBufferCount = TF_ARRAY_COUNT(pPreSkinnedVertexBuffers);

			preSkinDesc.mFrameIndex = frameIdx;
			preSkinDesc.mGpuProfileToken = gComputeProfileToken;
			cmdVisibilityBufferPreSkinVertexesPass(pVisibilityBuffer, computeCmd, &preSkinDesc);

			TriangleFilteringPassDesc triangleFilteringDesc = {};
			triangleFilteringDesc.ppFilterContainers = ppFilterContainers;
			triangleFilteringDesc.mNumContainers = gFilterContainerMeshCount;
			triangleFilteringDesc.mCullClusters = gAppSettings.mClusterCulling;

			triangleFilteringDesc.mNumCullingViewports = NUM_CULLING_VIEWPORTS;
			triangleFilteringDesc.pViewportObjectSpace = gPerFrame[frameIdx].gEyeObjectSpace;

			triangleFilteringDesc.pPipelineClearBuffers = pPipelineClearBuffers;
			triangleFilteringDesc.pPipelineTriangleFiltering = pPipelineTriangleFiltering;
			triangleFilteringDesc.pPipelineBatchCompaction = pPipelineBatchCompaction;

			triangleFilteringDesc.pDescriptorSetClearBuffers = pDescriptorSetClearBuffers;
			triangleFilteringDesc.pDescriptorSetTriangleFiltering = pDescriptorSetTriangleFiltering[0];
			triangleFilteringDesc.pDescriptorSetTriangleFilteringPerFrame = pDescriptorSetTriangleFiltering[1];
			triangleFilteringDesc.pDescriptorSetBatchCompaction = pDescriptorSetBatchCompaction;

			triangleFilteringDesc.mFrameIndex = frameIdx;
			triangleFilteringDesc.mBuffersIndex = frameIdx;
			triangleFilteringDesc.mGpuProfileToken = gComputeProfileToken;
			triangleFilteringDesc.mClearThreadCount = CLEAR_THREAD_COUNT;

			FilteringStats stats = cmdVisibilityBufferTriangleFilteringPass(pVisibilityBuffer, computeCmd, &triangleFilteringDesc);

			gPerFrame[frameIdx].gDrawCount[GEOMSET_OPAQUE] = stats.mGeomsetDrawCounts[GEOMSET_OPAQUE];
			gPerFrame[frameIdx].gDrawCount[GEOMSET_ALPHA_CUTOUT] = stats.mGeomsetDrawCounts[GEOMSET_ALPHA_CUTOUT];
			gPerFrame[frameIdx].gDrawCount[GEOMSET_ALPHA_BLEND] = stats.mGeomsetDrawCounts[GEOMSET_ALPHA_BLEND];
			gPerFrame[frameIdx].gTotalDrawCount = stats.mTotalDrawCount;

			cmdBeginGpuTimestampQuery(computeCmd, gComputeProfileToken, "Clear Light Clusters");
			clearLightClusters(computeCmd, frameIdx);
			cmdEndGpuTimestampQuery(computeCmd, gComputeProfileToken);

			if (gAppSettings.mRenderLocalLights)
			{
				/************************************************************************/
				// Synchronization
				/************************************************************************/
				// Update Light clusters on the GPU
				cmdBeginGpuTimestampQuery(computeCmd, gComputeProfileToken, "Compute Light Clusters");
				BufferBarrier barriers[] = { { pLightClustersCount[frameIdx], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS } };
				cmdResourceBarrier(computeCmd, 1, barriers, 0, NULL, 0, NULL);
				computeLightClusters(computeCmd, frameIdx);
				cmdEndGpuTimestampQuery(computeCmd, gComputeProfileToken);
			}

			cmdEndGpuFrameProfile(computeCmd, gComputeProfileToken);
			endCmd(computeCmd);

			Semaphore* waitSemaphores[] = { gFrameCount > 1 ? gPrevGraphicsSemaphore : NULL };

			QueueSubmitDesc submitDesc = {};
			submitDesc.mCmdCount = 1;
			submitDesc.mSignalSemaphoreCount = 1;
			submitDesc.mWaitSemaphoreCount = waitSemaphores[0] ? TF_ARRAY_COUNT(waitSemaphores) : 0;
			submitDesc.ppCmds = &computeCmd;
			submitDesc.ppSignalSemaphores = &computeElem.pSemaphore;
			submitDesc.ppWaitSemaphores = waitSemaphores;
			submitDesc.pSignalFence = computeElem.pFence;
			submitDesc.mSubmitDone = (gFrameCount < 1);
			queueSubmit(pComputeQueue, &submitDesc);

			gComputeSemaphores[frameIdx] = computeElem.pSemaphore;
			/************************************************************************/
			/************************************************************************/
		}
		/************************************************************************/
		// Draw Pass - Skip first frame since draw will always be one frame behind compute
		/************************************************************************/
		if (!gAppSettings.mAsyncCompute || gFrameCount > 0)
		{
			frameIdx = gAppSettings.mAsyncCompute ? ((gFrameCount - 1) % gDataBufferCount) : frameIdx;

			GpuCmdRingElement graphicsElem = getNextGpuCmdRingElement(&gGraphicsCmdRing, true, 1);

			// check to see if we can use the cmd buffer
			FenceStatus fenceStatus;
			getFenceStatus(pRenderer, graphicsElem.pFence, &fenceStatus);
			if (fenceStatus == FENCE_STATUS_INCOMPLETE)
				waitForFences(pRenderer, 1, &graphicsElem.pFence);

			pScreenRenderTarget = pIntermediateRenderTarget;
			/************************************************************************/
			// Update uniform buffer to gpu
			/************************************************************************/
			if (!gAppSettings.mAsyncCompute && !gAppSettings.mHoldFilteredResults)
			{
				BufferUpdateDesc update = { pPerFrameVBUniformBuffers[VB_UB_COMPUTE][frameIdx] };
				beginUpdateResource(&update);
				memcpy(update.pMappedData, &gPerFrame[frameIdx].gPerFrameVBUniformData, sizeof(gPerFrame[frameIdx].gPerFrameVBUniformData));
				endUpdateResource(&update, NULL);
			}

			BufferUpdateDesc update = { pPerFrameVBUniformBuffers[VB_UB_GRAPHICS][frameIdx] };
			beginUpdateResource(&update);
			memcpy(update.pMappedData, &gPerFrame[frameIdx].gPerFrameVBUniformData, sizeof(gPerFrame[frameIdx].gPerFrameVBUniformData));
			endUpdateResource(&update, NULL);

			update = { pPerFrameUniformBuffers[frameIdx] };
			beginUpdateResource(&update);
			memcpy(update.pMappedData, &gPerFrame[frameIdx].gPerFrameUniformData, sizeof(gPerFrame[frameIdx].gPerFrameUniformData));
			endUpdateResource(&update, NULL);

			// Update uniform buffers
			update = { pUniformBufferSky[frameIdx] };
			beginUpdateResource(&update);
			memcpy(update.pMappedData, &gPerFrame[frameIdx].gUniformDataSky, sizeof(gPerFrame[frameIdx].gUniformDataSky));
			endUpdateResource(&update, NULL);

			update = { pUniformBufferSkyTri[frameIdx] };
			beginUpdateResource(&update);
			memcpy(update.pMappedData, &gPerFrame[frameIdx].gUniformDataSkyTri, sizeof(gPerFrame[frameIdx].gUniformDataSkyTri));
			endUpdateResource(&update, NULL);

			// Update uniform buffers
			update = { pUniformBufferSun[frameIdx] };
			update.mSize = sizeof(gPerFrame[frameIdx].gUniformDataSunMatrices);
			beginUpdateResource(&update);
			memcpy(update.pMappedData, &gPerFrame[frameIdx].gUniformDataSunMatrices, sizeof(gPerFrame[frameIdx].gUniformDataSunMatrices));
			endUpdateResource(&update, NULL);

			// Update InstanceData
			update = { pInstanceDataBuffer[frameIdx] };
			update.mSize = sizeof(InstanceData) * gMaxMeshInstances;
			COMPILE_ASSERT(sizeof(InstanceData) * gMaxMeshInstances == sizeof(gPerFrame[frameIdx].gInstanceData));
			beginUpdateResource(&update);
			memcpy(update.pMappedData, gPerFrame[frameIdx].gInstanceData, sizeof(gPerFrame[frameIdx].gInstanceData));
			endUpdateResource(&update, NULL);

			// Update Joint matrixes
			update = { pJointMatrixBuffer[frameIdx] };
			update.mSize = sizeof(gPerFrame[frameIdx].gJointMatrixes);
			COMPILE_ASSERT(sizeof(mat4)* gMaxJointMatrixes == sizeof(gPerFrame[frameIdx].gJointMatrixes));
			beginUpdateResource(&update);
			memcpy(update.pMappedData, gPerFrame[frameIdx].gJointMatrixes, sizeof(gPerFrame[frameIdx].gJointMatrixes));
			endUpdateResource(&update, NULL);

			/************************************************************************/
			/************************************************************************/
			// Get command list to store rendering commands for this frame
			Cmd* graphicsCmd = graphicsElem.pCmds[0];
			// Submit all render commands for this frame
			resetCmdPool(pRenderer, graphicsElem.pCmdPool);
			beginCmd(graphicsCmd);

			cmdBeginGpuFrameProfile(graphicsCmd, gGraphicsProfileToken);

			if (!gAppSettings.mAsyncCompute && (gAppSettings.mFilterTriangles || gAppSettings.mUpdateSimulation))
			{
				// We need to keep running PreSkinVertexesPass when FilterTriangles is disabled to update animations
				PreSkinVertexesPassDesc preSkinDesc = {};
				preSkinDesc.pPreSkinContainers = gPreSkinContainers;
				preSkinDesc.mPreSkinContainerCount = gAnimatedMeshInstanceCount;
				preSkinDesc.pPipelinePreSkinVertexes = pPipelinePreSkinVertexes[PRE_SKIN_SYNC];
				preSkinDesc.pDescriptorSetPreSkinVertexes = pDescriptorSetPreSkinVertexes[PRE_SKIN_SYNC][0];
				preSkinDesc.pDescriptorSetPreSkinVertexesPerFrame = pDescriptorSetPreSkinVertexes[PRE_SKIN_SYNC][1];
				// When we do Sync Triangle Filtering we can use the same buffers as we use for rendering on the PreSkin vertexes stage
				// because there is no conflict on the ResourceState
				Buffer* pPreSkinOutputVtxBuffers[] =
				{
					GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_POSITION),
					GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_NORMAL),
					GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_TANGENT)
				};
				preSkinDesc.ppPreSkinOutputVertexBuffers = pPreSkinOutputVtxBuffers;
				preSkinDesc.mPreSkinOutputVertexBufferCount = TF_ARRAY_COUNT(pPreSkinOutputVtxBuffers);

				preSkinDesc.mFrameIndex = frameIdx;
				preSkinDesc.mGpuProfileToken = gGraphicsProfileToken;
				cmdVisibilityBufferPreSkinVertexesPass(pVisibilityBuffer, graphicsCmd, &preSkinDesc);

				TriangleFilteringPassDesc triangleFilteringDesc = {};
				triangleFilteringDesc.ppFilterContainers = ppFilterContainers;
				triangleFilteringDesc.mNumContainers = gFilterContainerMeshCount;
				triangleFilteringDesc.mCullClusters = gAppSettings.mClusterCulling;

				triangleFilteringDesc.mNumCullingViewports = NUM_CULLING_VIEWPORTS;
				triangleFilteringDesc.pViewportObjectSpace = gPerFrame[frameIdx].gEyeObjectSpace;

				triangleFilteringDesc.pPipelineClearBuffers = pPipelineClearBuffers;
				triangleFilteringDesc.pPipelineTriangleFiltering = pPipelineTriangleFiltering;
				triangleFilteringDesc.pPipelineBatchCompaction = pPipelineBatchCompaction;

				triangleFilteringDesc.pDescriptorSetClearBuffers = pDescriptorSetClearBuffers;
				triangleFilteringDesc.pDescriptorSetTriangleFiltering = pDescriptorSetTriangleFiltering[0];
				triangleFilteringDesc.pDescriptorSetTriangleFilteringPerFrame = pDescriptorSetTriangleFiltering[1];
				triangleFilteringDesc.pDescriptorSetBatchCompaction = pDescriptorSetBatchCompaction;

				triangleFilteringDesc.mFrameIndex = frameIdx;
				triangleFilteringDesc.mBuffersIndex = frameIdx;
				triangleFilteringDesc.mGpuProfileToken = gGraphicsProfileToken;
				triangleFilteringDesc.mClearThreadCount = CLEAR_THREAD_COUNT;

				FilteringStats stats = cmdVisibilityBufferTriangleFilteringPass(pVisibilityBuffer, graphicsCmd, &triangleFilteringDesc);

				gPerFrame[frameIdx].gDrawCount[GEOMSET_OPAQUE] = stats.mGeomsetDrawCounts[GEOMSET_OPAQUE];
				gPerFrame[frameIdx].gDrawCount[GEOMSET_ALPHA_CUTOUT] = stats.mGeomsetDrawCounts[GEOMSET_ALPHA_CUTOUT];
				gPerFrame[frameIdx].gDrawCount[GEOMSET_ALPHA_BLEND] = stats.mGeomsetDrawCounts[GEOMSET_ALPHA_BLEND];
				gPerFrame[frameIdx].gTotalDrawCount = stats.mTotalDrawCount;
			}

			if (!gAppSettings.mAsyncCompute || !gAppSettings.mFilterTriangles)
			{
				cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "Clear Light Clusters");
				clearLightClusters(graphicsCmd, frameIdx);
				cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);
			}

			if ((!gAppSettings.mAsyncCompute || !gAppSettings.mFilterTriangles) && gAppSettings.mRenderLocalLights)
			{
				// Update Light clusters on the GPU
				cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "Compute Light Clusters");
				BufferBarrier barriers[] = { { pLightClustersCount[frameIdx], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS } };
				cmdResourceBarrier(graphicsCmd, 1, barriers, 0, NULL, 0, NULL);
				computeLightClusters(graphicsCmd, frameIdx);
				barriers[0] = { pLightClusters[frameIdx], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
				cmdResourceBarrier(graphicsCmd, 1, barriers, 0, NULL, 0, NULL);
				cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);
			}

			// Transition swapchain buffer to be used as a render target
			uint32_t rtBarriersCount = gAppSettings.mMsaaLevel > 1 ? 4 : 3;
			RenderTargetBarrier rtBarriers[] = {
				{ pScreenRenderTarget, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
				{ pDepthBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE },
				{ pDepthBufferOIT, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE },
				{ pRenderTargetMSAA, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
			};

			const uint32_t maxNumBarriers = NUM_CULLING_VIEWPORTS + 3;
			uint32_t barrierCount = 0;
			BufferBarrier barriers2[maxNumBarriers] = {};
			barriers2[barrierCount++] = { pLightClusters[frameIdx],      RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
			barriers2[barrierCount++] = { pLightClustersCount[frameIdx], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };

			if (gAppSettings.mFilterTriangles)
			{
				barriers2[barrierCount++] = { pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[frameIdx],
					RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
				for (uint32_t i = 0; i < NUM_CULLING_VIEWPORTS; ++i)
				{
					barriers2[barrierCount++] = { pVisibilityBuffer->ppFilteredIndexBuffer[frameIdx * NUM_CULLING_VIEWPORTS + i],
						RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDEX_BUFFER | RESOURCE_STATE_SHADER_RESOURCE };
				}
			}

			cmdResourceBarrier(graphicsCmd, barrierCount, barriers2, 0, NULL, rtBarriersCount, rtBarriers);

			drawScene(graphicsCmd, frameIdx);
			drawSkybox(graphicsCmd, frameIdx);

			if (gAppSettings.mMsaaLevel > 1)
			{
				// Pixel Puzzle needs the unresolved MSAA texture
				cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "MSAA Resolve Pass");
				resolveMSAA(graphicsCmd, pRenderTargetMSAA, pScreenRenderTarget);
				cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);
			}

			barrierCount = 0;
			barriers2[barrierCount++] = { pLightClusters[frameIdx],      RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
			barriers2[barrierCount++] = { pLightClustersCount[frameIdx], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };

			if (gAppSettings.mFilterTriangles)
			{
				barriers2[barrierCount++] = { pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[frameIdx],
						RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
				for (uint32_t i = 0; i < gNumViews; ++i)
				{
					barriers2[barrierCount++] = { pVisibilityBuffer->ppFilteredIndexBuffer[frameIdx * NUM_CULLING_VIEWPORTS + i],
						RESOURCE_STATE_INDEX_BUFFER | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
				}
			}

			cmdResourceBarrier(graphicsCmd, barrierCount, barriers2, 0, NULL, 0, NULL);

			if (gAppSettings.mEnableGodray)
			{
				drawGodray(graphicsCmd, frameIdx);
				drawColorconversion(graphicsCmd);
			}

			cmdBeginGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken, "UI Pass");
			drawGUI(graphicsCmd, frameIdx);
			cmdEndGpuTimestampQuery(graphicsCmd, gGraphicsProfileToken);

			// Get the current render target for this frame
			acquireNextImage(pRenderer, pSwapChain, pImageAcquiredSemaphore, NULL, &presentIndex);
			presentImage(graphicsCmd, pScreenRenderTarget, pSwapChain->ppRenderTargets[presentIndex]);

			cmdEndGpuFrameProfile(graphicsCmd, gGraphicsProfileToken);
			endCmd(graphicsCmd);

			// Submit all the work to the GPU and present
			Semaphore* waitSemaphores[] = { pImageAcquiredSemaphore, gComputeSemaphores[frameIdx] };
			QueueSubmitDesc submitDesc = {};
			submitDesc.mCmdCount = 1;
			submitDesc.mSignalSemaphoreCount = 1;
			submitDesc.ppCmds = &graphicsCmd;
			submitDesc.ppSignalSemaphores = &graphicsElem.pSemaphore;
			submitDesc.pSignalFence = graphicsElem.pFence;
			submitDesc.ppWaitSemaphores = waitSemaphores;
			submitDesc.mWaitSemaphoreCount = (gAppSettings.mAsyncCompute && gComputeSemaphores[frameIdx]) ? TF_ARRAY_COUNT(waitSemaphores) : 1;
			queueSubmit(pGraphicsQueue, &submitDesc);

			gPrevGraphicsSemaphore = graphicsElem.pSemaphore;

			QueuePresentDesc presentDesc = {};
			presentDesc.mIndex = presentIndex;
			presentDesc.mWaitSemaphoreCount = 1;
			presentDesc.ppWaitSemaphores = &graphicsElem.pSemaphore;
			presentDesc.pSwapChain = pSwapChain;
			presentDesc.mSubmitDone = true;
			queuePresent(pGraphicsQueue, &presentDesc);
			flipProfiler();
		}

		++gFrameCount;
	}

	const char* GetName() { return "15a_VisibilityBufferOIT"; }

	bool addDescriptorSets()
	{
		// Clear buffers
		DescriptorSetDesc setDesc = { pRootSignatureClearBuffers, DESCRIPTOR_UPDATE_FREQ_NONE, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetClearBuffers);
		// Pre Skin Vertexes
		setDesc = { pRootSignaturePreSkinVertexes[PRE_SKIN_SYNC], DESCRIPTOR_UPDATE_FREQ_NONE, 1 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetPreSkinVertexes[PRE_SKIN_SYNC][0]);
		setDesc = { pRootSignaturePreSkinVertexes[PRE_SKIN_SYNC], DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetPreSkinVertexes[PRE_SKIN_SYNC][1]);

		setDesc = { pRootSignaturePreSkinVertexes[PRE_SKIN_ASYNC], DESCRIPTOR_UPDATE_FREQ_NONE, 1 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetPreSkinVertexes[PRE_SKIN_ASYNC][0]);
		setDesc = { pRootSignaturePreSkinVertexes[PRE_SKIN_ASYNC], DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetPreSkinVertexes[PRE_SKIN_ASYNC][1]);

		// Triangle Filtering
		setDesc = { pRootSignatureTriangleFiltering, DESCRIPTOR_UPDATE_FREQ_NONE, 1 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetTriangleFiltering[0]);
		setDesc = { pRootSignatureTriangleFiltering, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetTriangleFiltering[1]);
		// Batch Compaction
		setDesc = { pRootSignatureBatchCompaction, DESCRIPTOR_UPDATE_FREQ_NONE, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetBatchCompaction);
		// OIT Clear buffers
		setDesc = { pRootSignatureClearHeadIndexOIT, DESCRIPTOR_UPDATE_FREQ_NONE, 1 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetClearHeadIndexOIT[0]);
		setDesc = { pRootSignatureClearHeadIndexOIT, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetClearHeadIndexOIT[1]);
		// Light Clustering
		setDesc = { pRootSignatureLightClusters, DESCRIPTOR_UPDATE_FREQ_NONE, 1 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetLightClusters[0]);
		setDesc = { pRootSignatureLightClusters, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetLightClusters[1]);
        // VB, Shadow
		setDesc = { pRootSignatureVBPass, DESCRIPTOR_UPDATE_FREQ_NONE, 1 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetVBPass[0]);
		setDesc = { pRootSignatureVBPass, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount * 2 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetVBPass[1]);
        // VB Shade
		setDesc = { pRootSignatureVBShade, DESCRIPTOR_UPDATE_FREQ_NONE, 1 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetVBShade[0]);
		setDesc = { pRootSignatureVBShade, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount * 2 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetVBShade[1]);
		// Deferred Pass
		setDesc = { pRootSignatureDeferredPass, DESCRIPTOR_UPDATE_FREQ_NONE, 1 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetDeferredPass[0]);
		setDesc = { pRootSignatureDeferredPass, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount * 2 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetDeferredPass[1]);
		// Deferred Shade
		setDesc = { pRootSignatureDeferredShade, DESCRIPTOR_UPDATE_FREQ_NONE, 1 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetDeferredShade[0]);
		setDesc = { pRootSignatureDeferredShade, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetDeferredShade[1]);
		// Deferred Shade Lighting
		setDesc = { pRootSignatureDeferredShadePointLight, DESCRIPTOR_UPDATE_FREQ_NONE, 1 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetDeferredShadePointLight[0]);
		setDesc = { pRootSignatureDeferredShadePointLight, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetDeferredShadePointLight[1]);
		// Resolve
		setDesc = { pRootSignatureResolve, DESCRIPTOR_UPDATE_FREQ_NONE, 2 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetResolve);
		// Sun
		setDesc = { pRootSigSunPass, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetSunPass);
		// God Ray
		setDesc = { pRootSigGodRayPass, DESCRIPTOR_UPDATE_FREQ_PER_DRAW, 3 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetGodRayPass);
		// Curve Conversion
		setDesc = { pRootSigCurveConversionPass, DESCRIPTOR_UPDATE_FREQ_NONE, 2 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetCurveConversionPass);
		// Sky
		setDesc = { pRootSignatureSkyboxTri, DESCRIPTOR_UPDATE_FREQ_NONE, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetSkyboxTri);
		// Present
		setDesc = { pRootSigPresentPass, DESCRIPTOR_UPDATE_FREQ_NONE, 2 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetPresentPass);

		return true;
	}

	void removeDescriptorSets()
	{
		removeDescriptorSet(pRenderer, pDescriptorSetPresentPass);
		removeDescriptorSet(pRenderer, pDescriptorSetClearHeadIndexOIT[0]);
		removeDescriptorSet(pRenderer, pDescriptorSetClearHeadIndexOIT[1]);
		removeDescriptorSet(pRenderer, pDescriptorSetSkyboxTri);
		removeDescriptorSet(pRenderer, pDescriptorSetResolve);
		removeDescriptorSet(pRenderer, pDescriptorSetCurveConversionPass);
		removeDescriptorSet(pRenderer, pDescriptorSetGodRayPass);
		removeDescriptorSet(pRenderer, pDescriptorSetSunPass);
		removeDescriptorSet(pRenderer, pDescriptorSetDeferredShadePointLight[0]);
		removeDescriptorSet(pRenderer, pDescriptorSetDeferredShadePointLight[1]);
		removeDescriptorSet(pRenderer, pDescriptorSetDeferredShade[0]);
		removeDescriptorSet(pRenderer, pDescriptorSetDeferredShade[1]);
		removeDescriptorSet(pRenderer, pDescriptorSetDeferredPass[0]);
		removeDescriptorSet(pRenderer, pDescriptorSetDeferredPass[1]);
        removeDescriptorSet(pRenderer, pDescriptorSetVBShade[0]);
		removeDescriptorSet(pRenderer, pDescriptorSetVBShade[1]);
		removeDescriptorSet(pRenderer, pDescriptorSetVBPass[0]);
		removeDescriptorSet(pRenderer, pDescriptorSetVBPass[1]);
		removeDescriptorSet(pRenderer, pDescriptorSetLightClusters[0]);
		removeDescriptorSet(pRenderer, pDescriptorSetLightClusters[1]);
		removeDescriptorSet(pRenderer, pDescriptorSetClearBuffers);
		removeDescriptorSet(pRenderer, pDescriptorSetPreSkinVertexes[PRE_SKIN_SYNC][0]);
		removeDescriptorSet(pRenderer, pDescriptorSetPreSkinVertexes[PRE_SKIN_SYNC][1]);
		removeDescriptorSet(pRenderer, pDescriptorSetPreSkinVertexes[PRE_SKIN_ASYNC][0]);
		removeDescriptorSet(pRenderer, pDescriptorSetPreSkinVertexes[PRE_SKIN_ASYNC][1]);
		removeDescriptorSet(pRenderer, pDescriptorSetTriangleFiltering[0]);
		removeDescriptorSet(pRenderer, pDescriptorSetTriangleFiltering[1]);
		removeDescriptorSet(pRenderer, pDescriptorSetBatchCompaction);
	}

	void prepareDescriptorSets()
	{
		// Clear Buffers
		{
			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				uint32_t clearParamsCount = 0;
				DescriptorData clearParams[2] = {};
				clearParams[clearParamsCount].pName = "indirectDrawArgsBuffer";
				clearParams[clearParamsCount++].ppBuffers = &pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[i];
				clearParams[clearParamsCount].pName = "uncompactedDrawArgsRW";
				clearParams[clearParamsCount++].ppBuffers = &pVisibilityBuffer->ppUncompactedDrawArgumentsBuffer[i];
				updateDescriptorSet(pRenderer, i, pDescriptorSetClearBuffers, clearParamsCount, clearParams);
			}
		}
		// Pre Skin Triangles
		{
			DescriptorData filterParams[5] = {};
			filterParams[0].pName = "vertexWeightsBuffer";
			filterParams[0].ppBuffers = &GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_WEIGHTS);
			filterParams[1].pName = "vertexJointsBuffer";
			filterParams[1].ppBuffers = &GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_JOINTS);
			updateDescriptorSet(pRenderer, 0, pDescriptorSetPreSkinVertexes[PRE_SKIN_ASYNC][0], 2, filterParams);

			filterParams[2].pName = "vertexPositionBuffer";
			filterParams[2].ppBuffers = &GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_POSITION);
			filterParams[3].pName = "vertexNormalBuffer";
			filterParams[3].ppBuffers =  &GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_NORMAL);
			filterParams[4].pName = "vertexTangentBuffer";
			filterParams[4].ppBuffers =  &GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_TANGENT);
			updateDescriptorSet(pRenderer, 0, pDescriptorSetPreSkinVertexes[PRE_SKIN_SYNC][0], 5, filterParams);
			memset(filterParams, 0, sizeof(filterParams));

			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				filterParams[0].pName = "jointMatrixes";
				filterParams[0].ppBuffers = &pJointMatrixBuffer[i];
				filterParams[1].pName = "outputBufferOffsets";
				filterParams[1].ppBuffers = &pPreSkinBufferOffsets;
				updateDescriptorSet(pRenderer, i, pDescriptorSetPreSkinVertexes[PRE_SKIN_SYNC][1], 2, filterParams);

				filterParams[1].pName = "outputBufferOffsets";
				filterParams[1].ppBuffers = &pAsyncComputeVertexBuffers->pShaderOffsets[i];
				filterParams[2].pName = "vertexPositionBuffer";
				filterParams[2].ppBuffers = &pAsyncComputeVertexBuffers->mPositions.pPreSkinBuffers[i];
				filterParams[3].pName = "vertexNormalBuffer";
				filterParams[3].ppBuffers = &pAsyncComputeVertexBuffers->mNormals.pPreSkinBuffers[i];
				filterParams[4].pName = "vertexTangentBuffer";
				filterParams[4].ppBuffers = &pAsyncComputeVertexBuffers->mTangents.pPreSkinBuffers[i];
				updateDescriptorSet(pRenderer, i, pDescriptorSetPreSkinVertexes[PRE_SKIN_ASYNC][1], 5, filterParams);
			}
		}
		// Triangle Filtering
		{
			DescriptorData filterParams[4] = {};
			filterParams[0].pName = "vertexPositionBuffer";
			filterParams[0].ppBuffers = &GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_POSITION);
			filterParams[1].pName = "indexDataBuffer";
			filterParams[1].ppBuffers = &pGeometryBuffer->mIndex.pBuffer;
			filterParams[2].pName = "meshConstantsBuffer";
			filterParams[2].ppBuffers = &pMeshConstantsBuffer;
			updateDescriptorSet(pRenderer, 0, pDescriptorSetTriangleFiltering[0], 3, filterParams);

			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				DescriptorData filterParamsPerFrame[4] = {};
				filterParamsPerFrame[0].pName = "PerFrameVBConstants";
				filterParamsPerFrame[0].ppBuffers = &pPerFrameVBUniformBuffers[VB_UB_COMPUTE][i];
				filterParamsPerFrame[1].pName = "filteredIndicesBuffer";
				filterParamsPerFrame[1].mCount = gNumViews;
				filterParamsPerFrame[1].ppBuffers = &pVisibilityBuffer->ppFilteredIndexBuffer[i * NUM_CULLING_VIEWPORTS];
				filterParamsPerFrame[2].pName = "uncompactedDrawArgsRW";
				filterParamsPerFrame[2].ppBuffers = &pVisibilityBuffer->ppUncompactedDrawArgumentsBuffer[i];
				filterParamsPerFrame[3].pName = "instanceData";
				filterParamsPerFrame[3].ppBuffers = &pInstanceDataBuffer[i];
				updateDescriptorSet(pRenderer, i, pDescriptorSetTriangleFiltering[1], 4, filterParamsPerFrame);
			}
		}
		// Batch Compaction
		{
			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				uint32_t batchCompactionParams = 0;
				DescriptorData compactParams[4] = {};
				compactParams[batchCompactionParams].pName = "indirectDrawArgsBuffer";
				compactParams[batchCompactionParams].mBindICB = true;
				compactParams[batchCompactionParams].pICBName = "icb";
				compactParams[batchCompactionParams++].ppBuffers = &pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[i];
				compactParams[batchCompactionParams].pName = "uncompactedDrawArgs";
				compactParams[batchCompactionParams++].ppBuffers = &pVisibilityBuffer->ppUncompactedDrawArgumentsBuffer[i];
				compactParams[batchCompactionParams].pName = "indirectInstanceIndexBuffer";
				compactParams[batchCompactionParams++].ppBuffers = &pVisibilityBuffer->ppIndirectDataIndexBuffer[i];
				if (pRenderer->pSettings->mIndirectCommandBuffer)
				{
					// Required to generate ICB (to bind index buffer)
					compactParams[batchCompactionParams].pName = "filteredIndicesBuffer";
					compactParams[batchCompactionParams].mCount = NUM_CULLING_VIEWPORTS;
					compactParams[batchCompactionParams++].ppBuffers = &pVisibilityBuffer->ppFilteredIndexBuffer[i * NUM_CULLING_VIEWPORTS];
				}

				updateDescriptorSet(pRenderer, i, pDescriptorSetBatchCompaction, batchCompactionParams, compactParams);
			}
		}
		// OIT Head Index Clear
		{
			DescriptorData params[2] = {};
			params[0].pName = "headIndexBufferUAV";
			params[0].ppBuffers = &pHeadIndexBufferOIT;
			params[1].pName = "geometryCountBuffer";
			params[1].ppBuffers = &pGeometryCountBufferOIT;
			updateDescriptorSet(pRenderer, 0, pDescriptorSetClearHeadIndexOIT[0], 2, params);
			params[0] = {};
			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				params[0].pName = "PerFrameVBConstants";
				params[0].ppBuffers = &pPerFrameVBUniformBuffers[VB_UB_GRAPHICS][i];
				updateDescriptorSet(pRenderer, i, pDescriptorSetClearHeadIndexOIT[1], 1, params);
			}
		}
		// Light Clustering
		{
			DescriptorData params[3] = {};
			params[0].pName = "lights";
			params[0].ppBuffers = &pLightsBuffer;
			updateDescriptorSet(pRenderer, 0, pDescriptorSetLightClusters[0], 1, params);
			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				params[0].pName = "lightClustersCount";
				params[0].ppBuffers = &pLightClustersCount[i];
				params[1].pName = "lightClusters";
				params[1].ppBuffers = &pLightClusters[i];
				params[2].pName = "PerFrameVBConstants";
				params[2].ppBuffers = &pPerFrameVBUniformBuffers[VB_UB_COMPUTE][i];
				updateDescriptorSet(pRenderer, i, pDescriptorSetLightClusters[1], 3, params);
			}
		}
        // VB, Shadow
        {
            DescriptorData params[5] = {};
            params[0].pName = "diffuseMaps";
            params[0].mCount = gMaterialCount;
            params[0].ppTextures = gDiffuseMapsStorage;
			params[1].pName = "headIndexBufferUAV";
			params[1].ppBuffers = &pHeadIndexBufferOIT;
			params[2].pName = "vbDepthLinkedListUAV";
			params[2].ppBuffers = &pVisBufLinkedListBufferOIT;
			params[3].pName = "geometryCountBuffer";
			params[3].ppBuffers = &pGeometryCountBufferOIT;
			params[4].pName = "meshConstantsBuffer";
			params[4].ppBuffers = &pMeshConstantsBuffer;
            updateDescriptorSet(pRenderer, 0, pDescriptorSetVBPass[0], 5, params);
			memset(params, 0, sizeof(params));
            for (uint32_t i = 0; i < gDataBufferCount; ++i)
            {
                for (uint32_t j = 0; j < 2; ++j)
                {
                    params[0].pName = "indirectInstanceIndexBuffer";
                    params[0].ppBuffers = j == 0 ? &pVisibilityBuffer->ppIndirectDataIndexBuffer[i] : &pIndirectDataIndexBufferAll;
					params[1].pName = "instanceData";
					params[1].ppBuffers = &pInstanceDataBuffer[i];
					params[2].pName = "PerFrameVBConstants";
					params[2].ppBuffers = &pPerFrameVBUniformBuffers[VB_UB_GRAPHICS][i];
                    updateDescriptorSet(pRenderer, i * 2 + j, pDescriptorSetVBPass[1], 3, params);
                }
            }
        }
		// VB Shade
		{
			DescriptorData vbShadeParams[13] = {};
			DescriptorData vbShadeParamsPerFrame[8] = {};
			vbShadeParams[0].pName = "vbTex";
			vbShadeParams[0].ppTextures = &pRenderTargetVBPass->pTexture;
			vbShadeParams[1].pName = "diffuseMaps";
			vbShadeParams[1].mCount = gMaterialCount;
			vbShadeParams[1].ppTextures = gDiffuseMapsStorage;
			vbShadeParams[2].pName = "normalMaps";
			vbShadeParams[2].mCount = gMaterialCount;
			vbShadeParams[2].ppTextures = gNormalMapsStorage;
			vbShadeParams[3].pName = "specularMaps";
			vbShadeParams[3].mCount = gMaterialCount;
			vbShadeParams[3].ppTextures = gSpecularMapsStorage;
			vbShadeParams[4].pName = "vertexPos";
			vbShadeParams[4].ppBuffers = &GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_POSITION);
			vbShadeParams[5].pName = "vertexTexCoord";
			vbShadeParams[5].ppBuffers = &GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_TEXCOORD0);
			vbShadeParams[6].pName = "vertexNormal";
			vbShadeParams[6].ppBuffers = &GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_NORMAL);
			vbShadeParams[7].pName = "vertexTangent";
			vbShadeParams[7].ppBuffers = &GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_TANGENT);
			vbShadeParams[8].pName = "lights";
			vbShadeParams[8].ppBuffers = &pLightsBuffer;
			vbShadeParams[9].pName = "shadowMap";
			vbShadeParams[9].ppTextures = &pRenderTargetShadow->pTexture;
			vbShadeParams[10].pName = "meshConstantsBuffer";
			vbShadeParams[10].ppBuffers = &pMeshConstantsBuffer;
			vbShadeParams[11].pName = "headIndexBufferSRV";
			vbShadeParams[11].ppBuffers = &pHeadIndexBufferOIT;
			vbShadeParams[12].pName = "vbDepthLinkedListSRV";
			vbShadeParams[12].ppBuffers = &pVisBufLinkedListBufferOIT;
			updateDescriptorSet(pRenderer, 0, pDescriptorSetVBShade[0], 13, vbShadeParams);

			DescriptorDataRange dataRange = { GET_INDIRECT_DRAW_ELEM_INDEX(VIEW_CAMERA, 0, 0) * sizeof(uint32_t),
					MAX_DRAWS_INDIRECT_ELEMENTS * NUM_GEOMETRY_SETS * sizeof(uint32_t), sizeof(uint32_t) };

			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				vbShadeParamsPerFrame[0].pName = "lightClustersCount";
				vbShadeParamsPerFrame[0].ppBuffers = &pLightClustersCount[i];
				vbShadeParamsPerFrame[1].pName = "lightClusters";
				vbShadeParamsPerFrame[1].ppBuffers = &pLightClusters[i];
				vbShadeParamsPerFrame[2].pName = "PerFrameConstants";
				vbShadeParamsPerFrame[2].ppBuffers = &pPerFrameUniformBuffers[i];
				vbShadeParamsPerFrame[3].pName = "PerFrameVBConstants";
				vbShadeParamsPerFrame[3].ppBuffers = &pPerFrameVBUniformBuffers[VB_UB_GRAPHICS][i];
				vbShadeParamsPerFrame[4].pName = "instanceData";
				vbShadeParamsPerFrame[4].ppBuffers = &pInstanceDataBuffer[i];

				for (uint32_t j = 0; j < 2; ++j)
				{
					vbShadeParamsPerFrame[5].pName = "indirectInstanceIndexBuffer";
					vbShadeParamsPerFrame[5].ppBuffers =
						j == 0 ? &pVisibilityBuffer->ppIndirectDataIndexBuffer[i] : &pIndirectDataIndexBufferAll;
					vbShadeParamsPerFrame[6].pName = "filteredIndexBuffer";
					vbShadeParamsPerFrame[6].ppBuffers = j == 0 ? &pVisibilityBuffer->ppFilteredIndexBuffer[i * NUM_CULLING_VIEWPORTS + VIEW_CAMERA] : &pGeometryBuffer->mIndex.pBuffer;
					vbShadeParamsPerFrame[7].pName = "indirectDrawArgs";
					vbShadeParamsPerFrame[7].pRanges = j == 0 ? &dataRange : NULL;
					vbShadeParamsPerFrame[7].ppBuffers = j == 0 ? &pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[i] : &pIndirectDrawArgumentsBufferAll;
					updateDescriptorSet(pRenderer, i * 2 + j, pDescriptorSetVBShade[1], 8, vbShadeParamsPerFrame);
				}
			}
		}
		// Deferred Pass
		{
			DescriptorData params[8] = {};
			params[0].pName = "diffuseMaps";
			params[0].mCount = gMaterialCount;
			params[0].ppTextures = gDiffuseMapsStorage;
			params[1].pName = "normalMaps";
			params[1].mCount = gMaterialCount;
			params[1].ppTextures = gNormalMapsStorage;
			params[2].pName = "specularMaps";
			params[2].mCount = gMaterialCount;
			params[2].ppTextures = gSpecularMapsStorage;
			params[3].pName = "meshConstantsBuffer";
			params[3].ppBuffers = &pMeshConstantsBuffer;
			params[4].pName = "geometryCountBuffer";
			params[4].ppBuffers = &pGeometryCountBufferOIT;
			params[5].pName = "headIndexBufferUAV";
			params[5].ppBuffers = &pHeadIndexBufferOIT;
			params[6].pName = "defDepthLinkedListUAV";
			params[6].ppBuffers = &pDeferredLinkedListBufferOIT;
			params[7].pName = "vertexTexCoord";
			params[7].ppBuffers = &pGeometryBuffer->mVertex[1].pBuffer;
			updateDescriptorSet(pRenderer, 0, pDescriptorSetDeferredPass[0], 8, params);
			memset(params, 0, sizeof(params));

			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				for (uint32_t j = 0; j < 2; ++j)
				{
					params[0].pName = "indirectInstanceIndexBuffer";
					params[0].ppBuffers = j == 0 ? &pVisibilityBuffer->ppIndirectDataIndexBuffer[i] : &pIndirectDataIndexBufferAll;
					params[1].pName = "instanceData";
					params[1].ppBuffers = &pInstanceDataBuffer[i];
					params[2].pName = "PerFrameVBConstants";
					params[2].ppBuffers = &pPerFrameVBUniformBuffers[VB_UB_GRAPHICS][i];
					updateDescriptorSet(pRenderer, i * 2 + j, pDescriptorSetDeferredPass[1], 3, params);
				}
			}
		}

		// Deferred Shade
		{
			DescriptorData params[9] = {};
			params[0].pName = "gBufferColor";
			params[0].ppTextures = &pRenderTargetDeferredPass[DEFERRED_RT_ALBEDO]->pTexture;
			params[1].pName = "gBufferNormal";
			params[1].ppTextures = &pRenderTargetDeferredPass[DEFERRED_RT_NORMAL]->pTexture;
			params[2].pName = "gBufferSpecular";
			params[2].ppTextures = &pRenderTargetDeferredPass[DEFERRED_RT_SPECULAR]->pTexture;
			params[3].pName = "gBufferSimulation";
			params[3].ppTextures = &pRenderTargetDeferredPass[DEFERRED_RT_SIMULATION]->pTexture;
			params[4].pName = "gBufferDepth";
			params[4].ppTextures = &pDepthBuffer->pTexture;
			params[5].pName = "shadowMap";
			params[5].ppTextures = &pRenderTargetShadow->pTexture;
			params[6].pName = "headIndexBufferSRV";
			params[6].ppBuffers = &pHeadIndexBufferOIT;
			params[7].pName = "defDepthLinkedListSRV";
			params[7].ppBuffers = &pDeferredLinkedListBufferOIT;
			uint32_t paramCount = 8;
			updateDescriptorSet(pRenderer, 0, pDescriptorSetDeferredShade[0], paramCount, params);
			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				params[0].pName = "PerFrameConstants";
				params[0].mCount = 1;
				params[0].ppBuffers = &pPerFrameUniformBuffers[i];
				params[1].pName = "PerFrameVBConstants";
				params[1].mCount = 1;
				params[1].ppBuffers = &pPerFrameVBUniformBuffers[VB_UB_GRAPHICS][i];
				updateDescriptorSet(pRenderer, i, pDescriptorSetDeferredShade[1], 2, params);
			}
		}
		// Deferred Shade Lighting
		{
			DescriptorData params[7] = {};
			params[0].pName = "lights";
			params[0].ppBuffers = &pLightsBuffer;
			params[1].pName = "gBufferColor";
			params[1].ppTextures = &pRenderTargetDeferredPass[DEFERRED_RT_ALBEDO]->pTexture;
			params[2].pName = "gBufferNormal";
			params[2].ppTextures = &pRenderTargetDeferredPass[DEFERRED_RT_NORMAL]->pTexture;
			params[3].pName = "gBufferSpecular";
			params[3].ppTextures = &pRenderTargetDeferredPass[DEFERRED_RT_SPECULAR]->pTexture;
			params[4].pName = "gBufferSimulation";
			params[4].ppTextures = &pRenderTargetDeferredPass[DEFERRED_RT_SIMULATION]->pTexture;
			params[5].pName = "gBufferDepth";
			params[5].ppTextures = &pDepthBuffer->pTexture;
			updateDescriptorSet(pRenderer, 0, pDescriptorSetDeferredShadePointLight[0], 6, params);
			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				params[0].pName = "PerFrameConstants";
				params[0].ppBuffers = &pPerFrameUniformBuffers[i];
				params[1].pName = "PerFrameVBConstants";
				params[1].ppBuffers = &pPerFrameVBUniformBuffers[VB_UB_GRAPHICS][i];
				updateDescriptorSet(pRenderer, i, pDescriptorSetDeferredShadePointLight[1], 1, params);
			}
		}

		// Resolve
		{
			DescriptorData params[2] = {};
			params[0].pName = "msaaSource";
			params[0].ppTextures = &pRenderTargetMSAA->pTexture;
			updateDescriptorSet(pRenderer, 0, pDescriptorSetResolve, 1, params);
			params[0].ppTextures = &pRenderTargetSun->pTexture;
			updateDescriptorSet(pRenderer, 1, pDescriptorSetResolve, 1, params);
		}
		// Sun
		{
			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				DescriptorData sunParams[1] = {};
				sunParams[0].pName = "UniformBufferSunMatrices";
				sunParams[0].ppBuffers = &pUniformBufferSun[i];
				updateDescriptorSet(pRenderer, i, pDescriptorSetSunPass, 1, sunParams);
			}
		}
		// God Ray
		{
			DescriptorData GodrayParams[1] = {};
			GodrayParams[0].pName = "uTex0";

			GodrayParams[0].ppTextures = gAppSettings.mMsaaLevel > 1 ? &pRenderTargetSunResolved->pTexture : &pRenderTargetSun->pTexture;

			updateDescriptorSet(pRenderer, 0, pDescriptorSetGodRayPass, 1, GodrayParams);

			GodrayParams[0].ppTextures = &pRenderTargetGodRay[0]->pTexture;
			updateDescriptorSet(pRenderer, 1, pDescriptorSetGodRayPass, 1, GodrayParams);
			GodrayParams[0].ppTextures = &pRenderTargetGodRay[1]->pTexture;
			updateDescriptorSet(pRenderer, 2, pDescriptorSetGodRayPass, 1, GodrayParams);
		}
		// Curve conversion
		{
			DescriptorData CurveConversionParams[3] = {};
			CurveConversionParams[0].pName = "SceneTex";
			CurveConversionParams[0].ppTextures = &pIntermediateRenderTarget->pTexture;
			CurveConversionParams[1].pName = "GodRayTex";
			CurveConversionParams[1].ppTextures = &pRenderTargetGodRay[0]->pTexture;
			updateDescriptorSet(pRenderer, 0, pDescriptorSetCurveConversionPass, 2, CurveConversionParams);
			CurveConversionParams[1].ppTextures = &pRenderTargetGodRay[1]->pTexture;
			updateDescriptorSet(pRenderer, 1, pDescriptorSetCurveConversionPass, 2, CurveConversionParams);
		}
		// Sky
		{
			DescriptorData skyParams[2] = {};
			skyParams[0].pName = "skyboxTexture";
			skyParams[0].ppTextures = &pSkyboxTri;
			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				skyParams[1].pName = "SkyboxUniformBuffer";
				skyParams[1].ppBuffers = &pUniformBufferSkyTri[i];
				updateDescriptorSet(pRenderer, i, pDescriptorSetSkyboxTri, 2, skyParams);
			}
		}
		// Present
		{
			DescriptorData params[3] = {};
			params[0].pName = "uTex0";
			params[0].ppTextures = &pIntermediateRenderTarget->pTexture;
			updateDescriptorSet(pRenderer, 0, pDescriptorSetPresentPass, 1, params);
			params[0].ppTextures = &pCurveConversionRenderTarget->pTexture;
			updateDescriptorSet(pRenderer, 1, pDescriptorSetPresentPass, 1, params);
		}
	}

	/************************************************************************/
	// Order Independent Transparency
	/************************************************************************/

	void addOrderIndependentTransparencyResources()
	{
		const uint32_t width = gSceneWidth;
		const uint32_t height = gSceneHeight;

		const uint32_t maxNodeCountOIT = OIT_MAX_FRAG_COUNT * width * height;

		BufferLoadDesc oitHeadIndexBufferDesc = {};
		oitHeadIndexBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_RW_BUFFER | DESCRIPTOR_TYPE_BUFFER;
		oitHeadIndexBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
		oitHeadIndexBufferDesc.mDesc.mElementCount = width * height;
		oitHeadIndexBufferDesc.mDesc.mStructStride = sizeof(uint32_t);
		oitHeadIndexBufferDesc.mDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
		oitHeadIndexBufferDesc.mDesc.mSize = oitHeadIndexBufferDesc.mDesc.mElementCount * oitHeadIndexBufferDesc.mDesc.mStructStride;
		oitHeadIndexBufferDesc.ppBuffer = &pHeadIndexBufferOIT;
		oitHeadIndexBufferDesc.mDesc.pName = "OIT Head Index";
		addResource(&oitHeadIndexBufferDesc, NULL);

		BufferLoadDesc geometryCountBufferDesc = {};
		geometryCountBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_RW_BUFFER | DESCRIPTOR_TYPE_BUFFER;
		geometryCountBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
		geometryCountBufferDesc.mDesc.mElementCount = 1;
		geometryCountBufferDesc.mDesc.mStructStride = sizeof(GeometryCountOIT);
		geometryCountBufferDesc.mDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
		geometryCountBufferDesc.mDesc.mSize = geometryCountBufferDesc.mDesc.mElementCount * geometryCountBufferDesc.mDesc.mStructStride;
		geometryCountBufferDesc.mDesc.pName = "OIT Geometry Count";
		geometryCountBufferDesc.ppBuffer = &pGeometryCountBufferOIT;
		addResource(&geometryCountBufferDesc, NULL);

		BufferLoadDesc linkedListBufferDesc = {};
		linkedListBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_RW_BUFFER | DESCRIPTOR_TYPE_BUFFER;
		linkedListBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
		linkedListBufferDesc.mDesc.mElementCount = maxNodeCountOIT;
		linkedListBufferDesc.mDesc.mStructStride = sizeof(TransparentNodeOIT);
		linkedListBufferDesc.mDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
		linkedListBufferDesc.mDesc.mSize = linkedListBufferDesc.mDesc.mElementCount * linkedListBufferDesc.mDesc.mStructStride;
		linkedListBufferDesc.ppBuffer = &pVisBufLinkedListBufferOIT;
		linkedListBufferDesc.mDesc.pName = "OIT VisBuf Linked List";
		addResource(&linkedListBufferDesc, NULL);

		linkedListBufferDesc.mDesc.mStructStride = sizeof(DeferredNodeOIT);
		linkedListBufferDesc.mDesc.mSize = linkedListBufferDesc.mDesc.mElementCount * linkedListBufferDesc.mDesc.mStructStride;
		linkedListBufferDesc.mDesc.pName = "OIT Deferred Linked List";
		linkedListBufferDesc.ppBuffer = &pDeferredLinkedListBufferOIT;
		addResource(&linkedListBufferDesc, NULL);
	}

	void removeOrderIndependentTransparencyResources()
	{
		removeResource(pGeometryCountBufferOIT);

		removeResource(pHeadIndexBufferOIT);
		removeResource(pVisBufLinkedListBufferOIT);
		removeResource(pDeferredLinkedListBufferOIT);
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
		swapChainDesc.mWidth = gSceneWidth;
		swapChainDesc.mHeight = gSceneHeight;
		swapChainDesc.mImageCount = getRecommendedSwapchainImageCount(pRenderer, &pWindow->handle);
		if (gAppSettings.mOutputMode == OUTPUT_MODE_HDR10)
			swapChainDesc.mColorFormat = TinyImageFormat_R10G10B10A2_UNORM;
		else
			swapChainDesc.mColorFormat = getRecommendedSwapchainFormat(false, true);

		swapChainDesc.mColorClearValue = { {1, 1, 1, 1} };
		swapChainDesc.mEnableVsync = false;
		::addSwapChain(pRenderer, &swapChainDesc, &pSwapChain);

		return pSwapChain != NULL;
	}

	void addRenderTargets()
	{
		const uint32_t width = gSceneWidth;
		const uint32_t height = gSceneHeight;

		/************************************************************************/
		/************************************************************************/
		ClearValue optimizedDepthClear = {{0.0f, 0}};
		ClearValue optimizedColorClearBlack = {{0.0f, 0.0f, 0.0f, 0.0f}};
		ClearValue optimizedColorClearWhite = {{1.0f, 1.0f, 1.0f, 1.0f}};

		/************************************************************************/
		// Main depth buffer
		/************************************************************************/
		// Add depth buffer
		RenderTargetDesc depthRT = {};
		depthRT.mArraySize = 1;
		depthRT.mClearValue = optimizedDepthClear;
		depthRT.mDepth = 1;
		depthRT.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
		depthRT.mFormat = TinyImageFormat_D32_SFLOAT;
		depthRT.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
		depthRT.mHeight = height;
		depthRT.mSampleCount = gAppSettings.mMsaaLevel;
		depthRT.mSampleQuality = 0;
		depthRT.mWidth = width;
		depthRT.pName = "Depth Buffer RT";
		addRenderTarget(pRenderer, &depthRT, &pDepthBuffer);

		// Add OIT dummy depth buffer
		RenderTargetDesc oitDepthRT = {};
		oitDepthRT.mArraySize = 1;
		oitDepthRT.mClearValue = optimizedDepthClear;
		oitDepthRT.mDepth = 1;
		oitDepthRT.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
		oitDepthRT.mFormat = TinyImageFormat_D32_SFLOAT;
		oitDepthRT.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
		oitDepthRT.mHeight = height;
		oitDepthRT.mSampleCount = SAMPLE_COUNT_1;
		oitDepthRT.mSampleQuality = 0;
		oitDepthRT.mFlags = TEXTURE_CREATION_FLAG_NONE;
		oitDepthRT.mWidth = width;
		oitDepthRT.pName = "Depth Buffer OIT RT";
		addRenderTarget(pRenderer, &oitDepthRT, &pDepthBufferOIT);

		/************************************************************************/
		// Shadow pass render target
		/************************************************************************/
		RenderTargetDesc shadowRTDesc = {};
		shadowRTDesc.mArraySize = 1;
		shadowRTDesc.mClearValue = optimizedDepthClear;
		shadowRTDesc.mDepth = 1;
		shadowRTDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
		shadowRTDesc.mFormat = TinyImageFormat_D32_SFLOAT;
		shadowRTDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		shadowRTDesc.mWidth = gShadowMapSize;
		shadowRTDesc.mSampleCount = SAMPLE_COUNT_1;
		shadowRTDesc.mSampleQuality = 0;
		//shadowRTDesc.mFlags = TEXTURE_CREATION_FLAG_ESRAM;
		shadowRTDesc.mHeight = gShadowMapSize;
		shadowRTDesc.pName = "Shadow Map RT";
		addRenderTarget(pRenderer, &shadowRTDesc, &pRenderTargetShadow);

#if defined(XBOX)
		const uint32_t depthAllocationOffset = ALLOCATIONOFFSET();
#endif

		/************************************************************************/
		// Visibility buffer pass render target
		/************************************************************************/
		BEGINALLOCATION("VB RT", depthAllocationOffset);
		RenderTargetDesc vbRTDesc = {};
		vbRTDesc.mArraySize = 1;
		vbRTDesc.mClearValue = optimizedColorClearWhite;
		vbRTDesc.mDepth = 1;
		vbRTDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
		vbRTDesc.mFormat = TinyImageFormat_R8G8B8A8_UNORM;
		vbRTDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		vbRTDesc.mHeight = height;
		vbRTDesc.mSampleCount = gAppSettings.mMsaaLevel;
		vbRTDesc.mSampleQuality = 0;
		vbRTDesc.mFlags = TEXTURE_CREATION_FLAG_ESRAM;
		vbRTDesc.mWidth = width;
		vbRTDesc.pName = "VB RT";
		addRenderTarget(pRenderer, &vbRTDesc, &pRenderTargetVBPass);
		ENDALLOCATION("VB RT");
		/************************************************************************/
		// Deferred pass render targets
		/************************************************************************/
		RenderTargetDesc deferredRTDesc = {};
		deferredRTDesc.mArraySize = 1;
		deferredRTDesc.mClearValue = optimizedColorClearBlack;
		deferredRTDesc.mDepth = 1;
		deferredRTDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
		deferredRTDesc.mFormat = TinyImageFormat_R8G8B8A8_UNORM;
		deferredRTDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
		deferredRTDesc.mHeight = height;
		deferredRTDesc.mSampleCount = gAppSettings.mMsaaLevel;
		deferredRTDesc.mSampleQuality = 0;
		deferredRTDesc.mWidth = width;
		deferredRTDesc.pName = "G-Buffer RTs";

		const size_t maxNameBufferLength = 64;
		static char namebuffers[DEFERRED_RT_COUNT][maxNameBufferLength];
		for (uint32_t i = 0; i < DEFERRED_RT_COUNT; ++i)
		{
			char * namebuf = namebuffers[i];
			snprintf(namebuf, maxNameBufferLength, "G-Buffer RT %u of %u", i + 1, DEFERRED_RT_COUNT);
			deferredRTDesc.pName = namebuf;
			addRenderTarget(pRenderer, &deferredRTDesc, &pRenderTargetDeferredPass[i]);
		}
		/************************************************************************/
		// MSAA render target
		/************************************************************************/
		RenderTargetDesc msaaRTDesc = {};
		msaaRTDesc.mArraySize = 1;
		msaaRTDesc.mClearValue = optimizedColorClearBlack;
		msaaRTDesc.mDepth = 1;
		msaaRTDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
		msaaRTDesc.mFormat = gAppSettings.mOutputMode == OutputMode::OUTPUT_MODE_SDR ? getRecommendedSwapchainFormat(false, true) : TinyImageFormat_R10G10B10A2_UNORM;
		msaaRTDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		msaaRTDesc.mHeight = height;
		msaaRTDesc.mSampleCount = gAppSettings.mMsaaLevel;
		msaaRTDesc.mSampleQuality = 0;
		msaaRTDesc.mWidth = width;
		msaaRTDesc.pName = "MSAA RT";
		addRenderTarget(pRenderer, &msaaRTDesc, &pRenderTargetMSAA);

		/************************************************************************/
		// Intermediate render target
		/************************************************************************/
		BEGINALLOCATION("Intermediate", depthAllocationOffset);
		RenderTargetDesc postProcRTDesc = {};
		postProcRTDesc.mArraySize = 1;
		postProcRTDesc.mClearValue = {{0.0f, 0.0f, 0.0f, 0.0f}};
		postProcRTDesc.mDepth = 1;
		postProcRTDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
		postProcRTDesc.mFormat = gAppSettings.mOutputMode == OutputMode::OUTPUT_MODE_SDR ? getRecommendedSwapchainFormat(false, true) : TinyImageFormat_R10G10B10A2_UNORM;
		postProcRTDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		postProcRTDesc.mHeight = height;
		postProcRTDesc.mWidth = width;
		postProcRTDesc.mSampleCount = pSwapChain->ppRenderTargets[0]->mSampleCount;
		postProcRTDesc.mSampleQuality = pSwapChain->ppRenderTargets[0]->mSampleQuality;
		postProcRTDesc.mFlags = TEXTURE_CREATION_FLAG_ESRAM;
		postProcRTDesc.pName = "pIntermediateRenderTarget";
		addRenderTarget(pRenderer, &postProcRTDesc, &pIntermediateRenderTarget);

		/************************************************************************/
		// GodRay render target
		/************************************************************************/
		RenderTargetDesc GRRTDesc = {};
		GRRTDesc.mArraySize = 1;
		GRRTDesc.mClearValue = {{0.0f, 0.0f, 0.0f, 1.0f}};
		GRRTDesc.mDepth = 1;
		GRRTDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
		GRRTDesc.mFormat = gAppSettings.mOutputMode == OutputMode::OUTPUT_MODE_SDR ? getRecommendedSwapchainFormat(false, true) : TinyImageFormat_R10G10B10A2_UNORM;
		GRRTDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		GRRTDesc.mHeight = height;
		GRRTDesc.mWidth = width;
		GRRTDesc.mSampleCount = gAppSettings.mMsaaLevel;
		GRRTDesc.mSampleQuality = pSwapChain->ppRenderTargets[0]->mSampleQuality;
		GRRTDesc.pName = "Sun RT";
		addRenderTarget(pRenderer, &GRRTDesc, &pRenderTargetSun);

		GRRTDesc.mSampleCount = pSwapChain->ppRenderTargets[0]->mSampleCount;
		GRRTDesc.pName = "Sun Resolve RT";
		addRenderTarget(pRenderer, &GRRTDesc, &pRenderTargetSunResolved);

		GRRTDesc.mHeight = height / gGodrayScale;
		GRRTDesc.mWidth = width / gGodrayScale;
		GRRTDesc.mSampleCount = pSwapChain->ppRenderTargets[0]->mSampleCount;
		GRRTDesc.mFormat = pSwapChain->ppRenderTargets[0]->mFormat;
		GRRTDesc.mFlags = TEXTURE_CREATION_FLAG_ESRAM;

		GRRTDesc.pName = "GodRay RT A";
		addRenderTarget(pRenderer, &GRRTDesc, &pRenderTargetGodRay[0]);
		GRRTDesc.pName = "GodRay RT B";
		addRenderTarget(pRenderer, &GRRTDesc, &pRenderTargetGodRay[1]);
		ENDALLOCATION("Intermediate");
		/************************************************************************/
		// Color Conversion render target
		/************************************************************************/
		BEGINALLOCATION("CurveConversion", 0u);
		RenderTargetDesc postCurveConversionRTDesc = {};
		postCurveConversionRTDesc.mArraySize = 1;
		postCurveConversionRTDesc.mClearValue = { { 0.0f, 0.0f, 0.0f, 0.0f } };
		postCurveConversionRTDesc.mDepth = 1;
		postCurveConversionRTDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
		postCurveConversionRTDesc.mFormat = pSwapChain->ppRenderTargets[0]->mFormat;
		postCurveConversionRTDesc.mStartState = RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		postCurveConversionRTDesc.mHeight = height;
		postCurveConversionRTDesc.mWidth = width;
		postCurveConversionRTDesc.mSampleCount = pSwapChain->ppRenderTargets[0]->mSampleCount;
		postCurveConversionRTDesc.mSampleQuality = pSwapChain->ppRenderTargets[0]->mSampleQuality;
		postCurveConversionRTDesc.mFlags = TEXTURE_CREATION_FLAG_ESRAM;
		postCurveConversionRTDesc.pName = "pCurveConversionRenderTarget";
		addRenderTarget(pRenderer, &postCurveConversionRTDesc, &pCurveConversionRenderTarget);
		ENDALLOCATION("CurveConversion");
		/************************************************************************/
		/************************************************************************/
	}

	void removeRenderTargets()
	{
		removeRenderTarget(pRenderer, pCurveConversionRenderTarget);

		removeRenderTarget(pRenderer, pRenderTargetSun);
		removeRenderTarget(pRenderer, pRenderTargetSunResolved);
		removeRenderTarget(pRenderer, pRenderTargetGodRay[0]);
		removeRenderTarget(pRenderer, pRenderTargetGodRay[1]);

		removeRenderTarget(pRenderer, pIntermediateRenderTarget);
		removeRenderTarget(pRenderer, pRenderTargetMSAA);
		removeRenderTarget(pRenderer, pDepthBuffer);
		removeRenderTarget(pRenderer, pDepthBufferOIT);
		removeRenderTarget(pRenderer, pRenderTargetVBPass);
		removeRenderTarget(pRenderer, pRenderTargetShadow);

		for (uint32_t i = 0; i < DEFERRED_RT_COUNT; ++i)
			removeRenderTarget(pRenderer, pRenderTargetDeferredPass[i]);
	}
	/************************************************************************/
	// Load all the shaders needed for the demo
	/************************************************************************/
	void addRootSignatures()
	{
		// Graphics root signatures
		const char* pTextureSamplerName = "textureFilter";
		const char* pShadingSamplerNames[] = { "depthSampler", "textureSampler" };
		Sampler*    pShadingSamplers[] = { pSamplerBilinearClamp, pSamplerBilinear };

		Shader* pShaders[NUM_GEOMETRY_SETS * 2] = {};
		for (uint32_t i = 0; i < NUM_GEOMETRY_SETS; ++i)
		{
			pShaders[i * 2 + 0] = pShaderVisibilityBufferPass[i];
			pShaders[i * 2 + 1] = pShaderShadowPass[i];
		}
		RootSignatureDesc vbRootDesc = { pShaders, NUM_GEOMETRY_SETS * 2 };
		vbRootDesc.mMaxBindlessTextures = gMaterialCount;
		vbRootDesc.ppStaticSamplerNames = &pTextureSamplerName;
		vbRootDesc.ppStaticSamplers = &pSamplerPointClamp;
		vbRootDesc.mStaticSamplerCount = 1;
		addRootSignature(pRenderer, &vbRootDesc, &pRootSignatureVBPass);

		const char*       pSkyboxTriSamplerName = "skyboxTextureSampler";
		RootSignatureDesc skyboxTriRootDesc = { &pShaderSkyboxTri, 1 };
		skyboxTriRootDesc.mStaticSamplerCount = 1;
		skyboxTriRootDesc.ppStaticSamplerNames = &pSkyboxTriSamplerName;
		skyboxTriRootDesc.ppStaticSamplers = &pSamplerBilinear;
		addRootSignature(pRenderer, &skyboxTriRootDesc, &pRootSignatureSkyboxTri);

		RootSignatureDesc deferredPassRootDesc = { pShaderDeferredPass, NUM_GEOMETRY_SETS };
		deferredPassRootDesc.mMaxBindlessTextures = gMaterialCount;
		deferredPassRootDesc.ppStaticSamplerNames = &pTextureSamplerName;
		deferredPassRootDesc.ppStaticSamplers = &pSamplerTrilinearAniso;
		deferredPassRootDesc.mStaticSamplerCount = 1;
		addRootSignature(pRenderer, &deferredPassRootDesc, &pRootSignatureDeferredPass);

		RootSignatureDesc shadeRootDesc = { pShaderVisibilityBufferShade, 2 * MSAA_LEVELS_COUNT };
		// Set max number of bindless textures in the root signature
		shadeRootDesc.mMaxBindlessTextures = gMaterialCount;
		shadeRootDesc.ppStaticSamplerNames = pShadingSamplerNames;
		shadeRootDesc.ppStaticSamplers = pShadingSamplers;
		shadeRootDesc.mStaticSamplerCount = 2;
		addRootSignature(pRenderer, &shadeRootDesc, &pRootSignatureVBShade);

		shadeRootDesc.ppShaders = pShaderDeferredShade;
		addRootSignature(pRenderer, &shadeRootDesc, &pRootSignatureDeferredShade);

		shadeRootDesc.ppShaders = pShaderDeferredShadePointLight;
		shadeRootDesc.mShaderCount = MSAA_LEVELS_COUNT;
		addRootSignature(pRenderer, &shadeRootDesc, &pRootSignatureDeferredShadePointLight);

		RootSignatureDesc resolveRootDesc = { pShaderResolve, MSAA_LEVELS_COUNT };
		addRootSignature(pRenderer, &resolveRootDesc, &pRootSignatureResolve);

		RootSignatureDesc preSkinVertexesRootDesc = { &pShaderPreSkinVertexes[PRE_SKIN_SYNC], 1 };
		addRootSignature(pRenderer, &preSkinVertexesRootDesc, &pRootSignaturePreSkinVertexes[PRE_SKIN_SYNC]);

		preSkinVertexesRootDesc = { &pShaderPreSkinVertexes[PRE_SKIN_ASYNC], 1 };
		addRootSignature(pRenderer, &preSkinVertexesRootDesc, &pRootSignaturePreSkinVertexes[PRE_SKIN_ASYNC]);

		// Triangle filtering root signatures
		RootSignatureDesc triangleFilteringRootDesc = { &pShaderTriangleFiltering,1 };
		addRootSignature(pRenderer, &triangleFilteringRootDesc, &pRootSignatureTriangleFiltering);

		RootSignatureDesc batchCompactionRootDesc = { &pShaderBatchCompaction, 1 };
		addRootSignature(pRenderer, &batchCompactionRootDesc, &pRootSignatureBatchCompaction);

		RootSignatureDesc clearBuffersRootDesc = { &pShaderClearBuffers, 1 };
		addRootSignature(pRenderer, &clearBuffersRootDesc, &pRootSignatureClearBuffers);

		Shader* pClusterShaders[] = { pShaderClearLightClusters, pShaderClusterLights };
		RootSignatureDesc clearLightRootDesc = { pClusterShaders, 2 };
		addRootSignature(pRenderer, &clearLightRootDesc, &pRootSignatureLightClusters);



		const char* pColorConvertStaticSamplerNames[] = { "uSampler0" };
		RootSignatureDesc CurveConversionRootSigDesc = { &pShaderCurveConversion, 1 };
		CurveConversionRootSigDesc.mStaticSamplerCount = 1;
		CurveConversionRootSigDesc.ppStaticSamplerNames = pColorConvertStaticSamplerNames;
		CurveConversionRootSigDesc.ppStaticSamplers = &pSamplerBilinearClamp;
		addRootSignature(pRenderer, &CurveConversionRootSigDesc, &pRootSigCurveConversionPass);

		RootSignatureDesc sunPassShaderRootSigDesc = { &pSunPass, 1 };
		addRootSignature(pRenderer, &sunPassShaderRootSigDesc, &pRootSigSunPass);

		const char* pGodRayStaticSamplerNames[] = { "uSampler0" };
		RootSignatureDesc godrayPassShaderRootSigDesc = { &pGodRayPass, 1 };
		godrayPassShaderRootSigDesc.mStaticSamplerCount = 1;
		godrayPassShaderRootSigDesc.ppStaticSamplerNames = pGodRayStaticSamplerNames;
		godrayPassShaderRootSigDesc.ppStaticSamplers = &pSamplerBilinearClamp;
		addRootSignature(pRenderer, &godrayPassShaderRootSigDesc, &pRootSigGodRayPass);
		gGodRayRootConstantIndex = getDescriptorIndexFromName(pRootSigGodRayPass, "RootConstantGodrayInfo");

		RootSignatureDesc oitHeadIndexClearRootSigDesc = { &pShaderClearHeadIndexOIT, 1 };
		addRootSignature(pRenderer, &oitHeadIndexClearRootSigDesc, &pRootSignatureClearHeadIndexOIT);

		const char* pPresentStaticSamplerNames[] = { "uSampler0" };
		RootSignatureDesc finalShaderRootSigDesc = { &pShaderPresentPass, 1 };
		finalShaderRootSigDesc.mStaticSamplerCount = 1;
		finalShaderRootSigDesc.ppStaticSamplerNames = pPresentStaticSamplerNames;
		finalShaderRootSigDesc.ppStaticSamplers = &pSamplerBilinear;
		addRootSignature(pRenderer, &finalShaderRootSigDesc, &pRootSigPresentPass);
		gSCurveRootConstantIndex = getDescriptorIndexFromName(pRootSigPresentPass, "RootConstantSCurveInfo");

		/************************************************************************/
		// Setup indirect command signatures
		/************************************************************************/
		uint32_t indirectArgCount = 0;
		IndirectArgumentDescriptor indirectArgs[2] = {};
		if (pRenderer->pSettings->mIndirectRootConstant)
		{
			indirectArgs[0].mType = INDIRECT_CONSTANT;
			indirectArgs[0].mIndex = getDescriptorIndexFromName(pRootSignatureVBPass, "indirectRootConstant");
			indirectArgs[0].mByteSize = sizeof(uint32_t);
			++indirectArgCount;
		}
		indirectArgs[indirectArgCount++].mType = INDIRECT_DRAW_INDEX;

		CommandSignatureDesc vbPassDesc = { pRootSignatureVBPass, indirectArgs, indirectArgCount };
		addIndirectCommandSignature(pRenderer, &vbPassDesc, &pCmdSignatureVBPass);

		CommandSignatureDesc deferredPassDesc = { pRootSignatureDeferredPass, indirectArgs, indirectArgCount };
		addIndirectCommandSignature(pRenderer, &deferredPassDesc, &pCmdSignatureDeferredPass);
	}

	void removeRootSignatures()
	{
		removeRootSignature(pRenderer, pRootSignatureResolve);
		removeRootSignature(pRenderer, pRootSignatureSkyboxTri);
		removeRootSignature(pRenderer, pRootSignatureClearHeadIndexOIT);

		removeRootSignature(pRenderer, pRootSigSunPass);
		removeRootSignature(pRenderer, pRootSigGodRayPass);
		removeRootSignature(pRenderer, pRootSigCurveConversionPass);

		removeRootSignature(pRenderer, pRootSigPresentPass);

		removeRootSignature(pRenderer, pRootSignatureLightClusters);
		removeRootSignature(pRenderer, pRootSignaturePreSkinVertexes[PRE_SKIN_SYNC]);
		removeRootSignature(pRenderer, pRootSignaturePreSkinVertexes[PRE_SKIN_ASYNC]);
		removeRootSignature(pRenderer, pRootSignatureTriangleFiltering);
		removeRootSignature(pRenderer, pRootSignatureClearBuffers);
		removeRootSignature(pRenderer, pRootSignatureBatchCompaction);
		removeRootSignature(pRenderer, pRootSignatureDeferredShadePointLight);
		removeRootSignature(pRenderer, pRootSignatureDeferredShade);
		removeRootSignature(pRenderer, pRootSignatureDeferredPass);
		removeRootSignature(pRenderer, pRootSignatureVBShade);
		removeRootSignature(pRenderer, pRootSignatureVBPass);

		// Remove indirect command signatures
		removeIndirectCommandSignature(pRenderer, pCmdSignatureDeferredPass);
		removeIndirectCommandSignature(pRenderer, pCmdSignatureVBPass);
	}

	void addShaders()
	{
		ShaderLoadDesc shadowPass = {};
		ShaderLoadDesc shadowPassAlpha = {};
		ShaderLoadDesc shadowPassTrans = {};
		ShaderLoadDesc vbPass = {};
		ShaderLoadDesc vbPassAlpha = {};
		ShaderLoadDesc vbPassTrans = {};
		ShaderLoadDesc deferredPass = {};
		ShaderLoadDesc deferredPassAlpha = {};
		ShaderLoadDesc deferredPassTrans = {};
		ShaderLoadDesc vbShade[2 * MSAA_LEVELS_COUNT] = {};
		ShaderLoadDesc deferredShade[2 * MSAA_LEVELS_COUNT] = {};
		ShaderLoadDesc deferredPointlights[MSAA_LEVELS_COUNT] = {};
		ShaderLoadDesc resolvePass[MSAA_LEVELS_COUNT] = {};
		ShaderLoadDesc resolveGodrayPass[MSAA_LEVELS_COUNT] = {};
		ShaderLoadDesc clearBuffer = {};
		ShaderLoadDesc preSkinVertexes = {};
		ShaderLoadDesc preSkinVertexesAsync = {};
		ShaderLoadDesc triangleCulling = {};
		ShaderLoadDesc batchCompaction = {};
		ShaderLoadDesc clearLights = {};
		ShaderLoadDesc clusterLights = {};

		shadowPass.mStages[0].pFileName = "shadow_pass.vert";

		shadowPassAlpha.mStages[0] = { "shadow_pass_alpha.vert", };
		shadowPassAlpha.mStages[1] = { "shadow_pass_alpha.frag", };

		shadowPassTrans.mStages[0] = { "shadow_pass_transparent.vert" };
		shadowPassTrans.mStages[1] = { "shadow_pass_transparent.frag" };

		vbPass.mStages[0] = { "visibilityBuffer_pass.vert", NULL, SHADER_STAGE_LOAD_FLAG_ENABLE_PS_PRIMITIVEID };
		vbPass.mStages[1] = { "visibilityBuffer_pass.frag", NULL, SHADER_STAGE_LOAD_FLAG_ENABLE_PS_PRIMITIVEID };

		vbPassAlpha.mStages[0] = { "visibilityBuffer_pass_alpha.vert", NULL, SHADER_STAGE_LOAD_FLAG_ENABLE_PS_PRIMITIVEID };
		vbPassAlpha.mStages[1] = { "visibilityBuffer_pass_alpha.frag", NULL, SHADER_STAGE_LOAD_FLAG_ENABLE_PS_PRIMITIVEID };

#if defined(VULKAN)
		// Some vulkan driver doesn't generate glPrimitiveID without a geometry pass (steam deck as 03/30/2023)
		bool addGeometryPassThrough = gGpuSettings.mAddGeometryPassThrough && gSelectedRendererApi == RENDERER_API_VULKAN;
#else
		bool addGeometryPassThrough = false;
#endif
		// No SV_PrimitiveID in pixel shader on ORBIS. Only available in gs stage so we need
#if defined(ORBIS) || defined(PROSPERO)
		addGeometryPassThrough = true;
#endif

		if (addGeometryPassThrough)
		{
			// a passthrough gs
			vbPass.mStages[2] = { "visibilityBuffer_pass.geom" };
			vbPassAlpha.mStages[2] = { "visibilityBuffer_pass_alpha.geom" };

			vbPassTrans.mStages[0] = { "visibilityBuffer_pass_transparent_ret.vert", NULL, SHADER_STAGE_LOAD_FLAG_ENABLE_PS_PRIMITIVEID };
			vbPassTrans.mStages[1] = { "visibilityBuffer_pass_transparent_ret.frag", NULL, SHADER_STAGE_LOAD_FLAG_ENABLE_PS_PRIMITIVEID };
			vbPassTrans.mStages[2] = { "visibilityBuffer_pass_transparent_ret.geom" };
		}
		else {
			vbPassTrans.mStages[0] = { "visibilityBuffer_pass_transparent_ret.vert", NULL, SHADER_STAGE_LOAD_FLAG_ENABLE_PS_PRIMITIVEID };
			vbPassTrans.mStages[1] = { "visibilityBuffer_pass_transparent_void.frag", NULL, SHADER_STAGE_LOAD_FLAG_ENABLE_PS_PRIMITIVEID };
		}

		deferredPass.mStages[0] = { "deferred_pass.vert" };
		deferredPass.mStages[1] = { "deferred_pass.frag" };

		deferredPassAlpha.mStages[0] = { "deferred_pass_alpha.vert" };
		deferredPassAlpha.mStages[1] = { "deferred_pass_alpha.frag" };

		deferredPassTrans.mStages[0] = { "deferred_pass_transparent.vert" };
		deferredPassTrans.mStages[1] = { "deferred_pass_transparent.frag" };

		const char* visibilityBuffer_shade[] = {
			"visibilityBuffer_shade_SAMPLE_COUNT_1.frag",
			"visibilityBuffer_shade_SAMPLE_COUNT_1_AO.frag",
			"visibilityBuffer_shade_SAMPLE_COUNT_2.frag",
			"visibilityBuffer_shade_SAMPLE_COUNT_2_AO.frag",
			"visibilityBuffer_shade_SAMPLE_COUNT_4.frag",
			"visibilityBuffer_shade_SAMPLE_COUNT_4_AO.frag"
		};

		const char* deferred_shade[] = {
			"deferred_shade_SAMPLE_COUNT_1.frag",
			"deferred_shade_SAMPLE_COUNT_1_AO.frag",
			"deferred_shade_SAMPLE_COUNT_2.frag",
			"deferred_shade_SAMPLE_COUNT_2_AO.frag",
			"deferred_shade_SAMPLE_COUNT_4.frag",
			"deferred_shade_SAMPLE_COUNT_4_AO.frag"
		};

		for (uint32_t i = 0; i < MSAA_LEVELS_COUNT; ++i)
		{
			for (uint32_t j = 0; j < 2; ++j)
			{
				uint32_t index = i * 2 + j;

				vbShade[index].mStages[0].pFileName = "visibilityBuffer_shade.vert";
				vbShade[index].mStages[1].pFileName = visibilityBuffer_shade[index];

				deferredShade[index].mStages[0].pFileName = "deferred_shade.vert";
				deferredShade[index].mStages[1].pFileName = deferred_shade[index];
			}
		}

		const char* deferred_shade_pointlight[] = {
			"deferred_shade_pointlight_SAMPLE_COUNT_1.frag",
			"deferred_shade_pointlight_SAMPLE_COUNT_2.frag",
			"deferred_shade_pointlight_SAMPLE_COUNT_4.frag"
		};
		const char* resolve[] = {
			"resolve_SAMPLE_COUNT_1.frag",
			"resolve_SAMPLE_COUNT_2.frag",
			"resolve_SAMPLE_COUNT_4.frag"
		};
		const char* resolveGodray[] = {
			"resolveGodray_SAMPLE_COUNT_1.frag",
			"resolveGodray_SAMPLE_COUNT_2.frag",
			"resolveGodray_SAMPLE_COUNT_4.frag"
		};

		for (uint32_t i = 0; i < MSAA_LEVELS_COUNT; ++i)
		{
			deferredPointlights[i].mStages[0].pFileName = "deferred_shade_pointlight.vert";
			deferredPointlights[i].mStages[1].pFileName = deferred_shade_pointlight[i];

			// Resolve shader
			resolvePass[i].mStages[0].pFileName = "resolve.vert";
			resolvePass[i].mStages[1].pFileName = resolve[i];

			resolveGodrayPass[i].mStages[0].pFileName = "resolve.vert";
			resolveGodrayPass[i].mStages[1].pFileName = resolveGodray[i];
		}

		preSkinVertexes.mStages[0].pFileName = "pre_skin_vertexes.comp";
		preSkinVertexesAsync.mStages[0].pFileName = "pre_skin_vertexes_async.comp";

		// Triangle culling compute shader
		triangleCulling.mStages[0].pFileName = pRenderer->pSettings->mIndirectCommandBuffer ? "triangle_filtering_icb.comp" : "triangle_filtering.comp";
		// Batch compaction compute shader
		batchCompaction.mStages[0].pFileName = pRenderer->pSettings->mIndirectCommandBuffer ? "batch_compaction_icb.comp" : "batch_compaction.comp";
		// Clear buffers compute shader
		clearBuffer.mStages[0].pFileName = pRenderer->pSettings->mIndirectCommandBuffer ? "clear_buffers_icb.comp" : "clear_buffers.comp";
		// Clear light clusters compute shader
		clearLights.mStages[0].pFileName = "clear_light_clusters.comp";
		// Cluster lights compute shader
		clusterLights.mStages[0].pFileName = "cluster_lights.comp";

		ShaderLoadDesc oitHeadIndexClearDesc       = {};
		oitHeadIndexClearDesc.mStages[0].pFileName = "display.vert";
		oitHeadIndexClearDesc.mStages[1].pFileName = "oitClear.frag";
		addShader(pRenderer, &oitHeadIndexClearDesc, &pShaderClearHeadIndexOIT);

		ShaderLoadDesc sunShaderDesc       = {};
		sunShaderDesc.mStages[0].pFileName = "sun.vert";
		sunShaderDesc.mStages[1].pFileName = "sun.frag";
		addShader(pRenderer, &sunShaderDesc, &pSunPass);

		ShaderLoadDesc godrayShaderDesc       = {};
		godrayShaderDesc.mStages[0].pFileName = "display.vert";
		godrayShaderDesc.mStages[1].pFileName = "godray.frag";
		addShader(pRenderer, &godrayShaderDesc, &pGodRayPass);

		ShaderLoadDesc CurveConversionShaderDesc       = {};
		CurveConversionShaderDesc.mStages[0].pFileName = "display.vert";
		CurveConversionShaderDesc.mStages[1].pFileName = "CurveConversion.frag";
		addShader(pRenderer, &CurveConversionShaderDesc, &pShaderCurveConversion);

		ShaderLoadDesc presentShaderDesc       = {};
		presentShaderDesc.mStages[0].pFileName = "display.vert";
		presentShaderDesc.mStages[1].pFileName = "display.frag";

		ShaderLoadDesc skyboxTriShaderDesc       = {};
		skyboxTriShaderDesc.mStages[0].pFileName = "skybox_tri.vert";
		skyboxTriShaderDesc.mStages[1].pFileName = "skybox_tri.frag";

		addShader(pRenderer, &presentShaderDesc, &pShaderPresentPass);

		addShader(pRenderer, &shadowPass, &pShaderShadowPass[GEOMSET_OPAQUE]);
		addShader(pRenderer, &shadowPassAlpha, &pShaderShadowPass[GEOMSET_ALPHA_CUTOUT]);
		addShader(pRenderer, &shadowPassTrans, &pShaderShadowPass[GEOMSET_ALPHA_BLEND]);
		addShader(pRenderer, &vbPass, &pShaderVisibilityBufferPass[GEOMSET_OPAQUE]);
		addShader(pRenderer, &vbPassAlpha, &pShaderVisibilityBufferPass[GEOMSET_ALPHA_CUTOUT]);
		addShader(pRenderer, &vbPassTrans, &pShaderVisibilityBufferPass[GEOMSET_ALPHA_BLEND]);
		addShader(pRenderer, &deferredPass, &pShaderDeferredPass[GEOMSET_OPAQUE]);
		addShader(pRenderer, &deferredPassAlpha, &pShaderDeferredPass[GEOMSET_ALPHA_CUTOUT]);
		addShader(pRenderer, &deferredPassTrans, &pShaderDeferredPass[GEOMSET_ALPHA_BLEND]);
		for (uint32_t i = 0; i < 2 * MSAA_LEVELS_COUNT; ++i)
			addShader(pRenderer, &deferredShade[i], &pShaderDeferredShade[i]);
		for (uint32_t i = 0; i < MSAA_LEVELS_COUNT; ++i)
			addShader(pRenderer, &deferredPointlights[i], &pShaderDeferredShadePointLight[i]);

		for (uint32_t i = 0; i < 2 * MSAA_LEVELS_COUNT; ++i)
			addShader(pRenderer, &vbShade[i], &pShaderVisibilityBufferShade[i]);
		addShader(pRenderer, &clearBuffer, &pShaderClearBuffers);
		addShader(pRenderer, &preSkinVertexes, &pShaderPreSkinVertexes[PRE_SKIN_SYNC]);
		addShader(pRenderer, &preSkinVertexesAsync, &pShaderPreSkinVertexes[PRE_SKIN_ASYNC]);
		addShader(pRenderer, &triangleCulling, &pShaderTriangleFiltering);
		addShader(pRenderer, &clearLights, &pShaderClearLightClusters);
		addShader(pRenderer, &clusterLights, &pShaderClusterLights);
		for (uint32_t i = 0; i < MSAA_LEVELS_COUNT; ++i)
		{
			addShader(pRenderer, &resolvePass[i], &pShaderResolve[i]);
			addShader(pRenderer, &resolveGodrayPass[i], &pShaderGodrayResolve[i]);
		}
		addShader(pRenderer, &batchCompaction, &pShaderBatchCompaction);
		addShader(pRenderer, &skyboxTriShaderDesc, &pShaderSkyboxTri);
	}

	void removeShaders()
	{
		removeShader(pRenderer, pShaderShadowPass[GEOMSET_OPAQUE]);
		removeShader(pRenderer, pShaderShadowPass[GEOMSET_ALPHA_CUTOUT]);
		removeShader(pRenderer, pShaderShadowPass[GEOMSET_ALPHA_BLEND]);

		removeShader(pRenderer, pShaderVisibilityBufferPass[GEOMSET_OPAQUE]);
		removeShader(pRenderer, pShaderVisibilityBufferPass[GEOMSET_ALPHA_CUTOUT]);
		removeShader(pRenderer, pShaderVisibilityBufferPass[GEOMSET_ALPHA_BLEND]);

		for (uint32_t i = 0; i < 2 * MSAA_LEVELS_COUNT; ++i)
			removeShader(pRenderer, pShaderVisibilityBufferShade[i]);
		removeShader(pRenderer, pShaderDeferredPass[GEOMSET_OPAQUE]);
		removeShader(pRenderer, pShaderDeferredPass[GEOMSET_ALPHA_CUTOUT]);
		removeShader(pRenderer, pShaderDeferredPass[GEOMSET_ALPHA_BLEND]);
		for (uint32_t i = 0; i < 2 * MSAA_LEVELS_COUNT; ++i)
			removeShader(pRenderer, pShaderDeferredShade[i]);
		for (uint32_t i = 0; i < MSAA_LEVELS_COUNT; ++i)
			removeShader(pRenderer, pShaderDeferredShadePointLight[i]);

		removeShader(pRenderer, pShaderPreSkinVertexes[PRE_SKIN_SYNC]);
		removeShader(pRenderer, pShaderPreSkinVertexes[PRE_SKIN_ASYNC]);
		removeShader(pRenderer, pShaderTriangleFiltering);
		removeShader(pRenderer, pShaderBatchCompaction);
		removeShader(pRenderer, pShaderClearBuffers);
		removeShader(pRenderer, pShaderClusterLights);
		removeShader(pRenderer, pShaderClearLightClusters);
		for (uint32_t i = 0; i < MSAA_LEVELS_COUNT; ++i)
		{
			removeShader(pRenderer, pShaderResolve[i]);
			removeShader(pRenderer, pShaderGodrayResolve[i]);
		}

		removeShader(pRenderer, pShaderClearHeadIndexOIT);

		removeShader(pRenderer, pSunPass);
		removeShader(pRenderer, pGodRayPass);

		removeShader(pRenderer, pShaderSkyboxTri);
		removeShader(pRenderer, pShaderCurveConversion);
		removeShader(pRenderer, pShaderPresentPass);
	}

	void addPipelines()
	{
		/************************************************************************/
		// Vertex layout used by all geometry passes (shadow, visibility)
		/************************************************************************/
		DepthStateDesc depthStateDesc = {};
		depthStateDesc.mDepthTest = true;
		depthStateDesc.mDepthWrite = true;
		depthStateDesc.mDepthFunc = CMP_GEQUAL;
		DepthStateDesc depthStateNoWriteDesc = depthStateDesc;
		depthStateNoWriteDesc.mDepthWrite = false;
		DepthStateDesc depthStateDisableDesc = {};

		RasterizerStateDesc rasterizerStateCullNoneDesc = { CULL_MODE_NONE };
		RasterizerStateDesc rasterizerStateCullBackDesc = { CULL_MODE_BACK };
		RasterizerStateDesc rasterizerStateCullFrontDesc = { CULL_MODE_FRONT };

		RasterizerStateDesc rasterizerStateCullNoneMsDesc = { CULL_MODE_NONE, 0, 0, FILL_MODE_SOLID };
		rasterizerStateCullNoneMsDesc.mMultiSample = true;
		RasterizerStateDesc rasterizerStateCullFrontMsDesc = { CULL_MODE_FRONT, 0, 0, FILL_MODE_SOLID };
		rasterizerStateCullFrontMsDesc.mMultiSample = true;

		BlendStateDesc blendStateSkyBoxDesc = {};
		blendStateSkyBoxDesc.mBlendModes[0] = BM_ADD;
		blendStateSkyBoxDesc.mBlendAlphaModes[0] = BM_ADD;

		blendStateSkyBoxDesc.mSrcFactors[0] = BC_ONE_MINUS_DST_ALPHA;
		blendStateSkyBoxDesc.mDstFactors[0] = BC_DST_ALPHA;

		blendStateSkyBoxDesc.mSrcAlphaFactors[0] = BC_ZERO;
		blendStateSkyBoxDesc.mDstAlphaFactors[0] = BC_ONE;

		blendStateSkyBoxDesc.mColorWriteMasks[0] = COLOR_MASK_ALL;
		blendStateSkyBoxDesc.mRenderTargetMask = BLEND_STATE_TARGET_0;
		blendStateSkyBoxDesc.mIndependentBlend = false;

		VertexLayout vertexLayoutPosTexNormTan = {};
		vertexLayoutPosTexNormTan.mBindingCount = 4;
		vertexLayoutPosTexNormTan.mAttribCount = 4;
		vertexLayoutPosTexNormTan.mAttribs[0].mSemantic = SEMANTIC_POSITION;
		vertexLayoutPosTexNormTan.mAttribs[0].mFormat = TinyImageFormat_R32G32B32_SFLOAT;
		vertexLayoutPosTexNormTan.mAttribs[0].mBinding = 0;
		vertexLayoutPosTexNormTan.mAttribs[0].mLocation = 0;
		vertexLayoutPosTexNormTan.mAttribs[1].mSemantic = SEMANTIC_TEXCOORD0;
		vertexLayoutPosTexNormTan.mAttribs[1].mFormat = TinyImageFormat_R32_UINT;
		vertexLayoutPosTexNormTan.mAttribs[1].mBinding = 1;
		vertexLayoutPosTexNormTan.mAttribs[1].mLocation = 1;
		vertexLayoutPosTexNormTan.mAttribs[2].mSemantic = SEMANTIC_NORMAL;
		vertexLayoutPosTexNormTan.mAttribs[2].mFormat = TinyImageFormat_R32_UINT;
		vertexLayoutPosTexNormTan.mAttribs[2].mBinding = 2;
		vertexLayoutPosTexNormTan.mAttribs[2].mLocation = 2;
		vertexLayoutPosTexNormTan.mAttribs[3].mSemantic = SEMANTIC_TANGENT;
		vertexLayoutPosTexNormTan.mAttribs[3].mFormat = TinyImageFormat_R32_UINT;
		vertexLayoutPosTexNormTan.mAttribs[3].mBinding = 3;
		vertexLayoutPosTexNormTan.mAttribs[3].mLocation = 3;

		VertexLayout vertexLayoutPosAndTex = {};
		vertexLayoutPosAndTex.mBindingCount = 2;
		vertexLayoutPosAndTex.mAttribCount = 2;
		vertexLayoutPosAndTex.mAttribs[0].mSemantic = SEMANTIC_POSITION;
		vertexLayoutPosAndTex.mAttribs[0].mFormat = TinyImageFormat_R32G32B32_SFLOAT;
		vertexLayoutPosAndTex.mAttribs[0].mBinding = 0;
		vertexLayoutPosAndTex.mAttribs[0].mLocation = 0;
		vertexLayoutPosAndTex.mAttribs[1].mSemantic = SEMANTIC_TEXCOORD0;
		vertexLayoutPosAndTex.mAttribs[1].mFormat = TinyImageFormat_R32_UINT;
		vertexLayoutPosAndTex.mAttribs[1].mBinding = 1;
		vertexLayoutPosAndTex.mAttribs[1].mLocation = 1;

		// Position only vertex stream that is used in shadow opaque pass
		VertexLayout vertexLayoutPositionOnly = {};
		vertexLayoutPositionOnly.mBindingCount = 1;
		vertexLayoutPositionOnly.mAttribCount = 1;
		vertexLayoutPositionOnly.mAttribs[0].mSemantic = SEMANTIC_POSITION;
		vertexLayoutPositionOnly.mAttribs[0].mFormat = TinyImageFormat_R32G32B32_SFLOAT;
		vertexLayoutPositionOnly.mAttribs[0].mBinding = 0;
		vertexLayoutPositionOnly.mAttribs[0].mLocation = 0;
		vertexLayoutPositionOnly.mAttribs[0].mOffset = 0;

		// Setup pipeline settings
		PipelineDesc pipelineDesc = {};
		pipelineDesc.pCache = pPipelineCache;

		/************************************************************************/
		// Setup compute pipelines for triangle filtering
		/************************************************************************/
		pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;
		ComputePipelineDesc& computePipelineSettings = pipelineDesc.mComputeDesc;
		computePipelineSettings.pShaderProgram = pShaderClearBuffers;
		computePipelineSettings.pRootSignature = pRootSignatureClearBuffers;
		addPipeline(pRenderer, &pipelineDesc, &pPipelineClearBuffers);

		// Pre Skin Vertexes
		computePipelineSettings.pShaderProgram = pShaderPreSkinVertexes[PRE_SKIN_SYNC];
		computePipelineSettings.pRootSignature = pRootSignaturePreSkinVertexes[PRE_SKIN_SYNC];
		addPipeline(pRenderer, &pipelineDesc, &pPipelinePreSkinVertexes[PRE_SKIN_SYNC]);

		computePipelineSettings.pShaderProgram = pShaderPreSkinVertexes[PRE_SKIN_ASYNC];
		computePipelineSettings.pRootSignature = pRootSignaturePreSkinVertexes[PRE_SKIN_ASYNC];
		addPipeline(pRenderer, &pipelineDesc, &pPipelinePreSkinVertexes[PRE_SKIN_ASYNC]);

		// Create the compute pipeline for GPU triangle filtering
		computePipelineSettings.pShaderProgram = pShaderTriangleFiltering;
		computePipelineSettings.pRootSignature = pRootSignatureTriangleFiltering;
		addPipeline(pRenderer, &pipelineDesc, &pPipelineTriangleFiltering);

		computePipelineSettings.pShaderProgram = pShaderBatchCompaction;
		computePipelineSettings.pRootSignature = pRootSignatureBatchCompaction;
		addPipeline(pRenderer, &pipelineDesc, &pPipelineBatchCompaction);

		// Setup the clearing light clusters pipeline
		computePipelineSettings.pShaderProgram = pShaderClearLightClusters;
		computePipelineSettings.pRootSignature = pRootSignatureLightClusters;
		addPipeline(pRenderer, &pipelineDesc, &pPipelineClearLightClusters);

		// Setup the compute the light clusters pipeline
		computePipelineSettings.pShaderProgram = pShaderClusterLights;
		computePipelineSettings.pRootSignature = pRootSignatureLightClusters;
		addPipeline(pRenderer, &pipelineDesc, &pPipelineClusterLights);
		/************************************************************************/
		// Setup MSAA resolve pipeline
		/************************************************************************/
		pipelineDesc.mType = PIPELINE_TYPE_GRAPHICS;

		GraphicsPipelineDesc& resolvePipelineSettings = pipelineDesc.mGraphicsDesc;
		resolvePipelineSettings = { 0 };
		resolvePipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
		resolvePipelineSettings.mRenderTargetCount = 1;
		resolvePipelineSettings.pDepthState = &depthStateDisableDesc;
		resolvePipelineSettings.pColorFormats = &pIntermediateRenderTarget->mFormat;
		resolvePipelineSettings.mSampleCount = SAMPLE_COUNT_1;
		resolvePipelineSettings.mSampleQuality = 0;
		resolvePipelineSettings.pRasterizerState = &rasterizerStateCullNoneDesc;
		resolvePipelineSettings.pRootSignature = pRootSignatureResolve;
		resolvePipelineSettings.pShaderProgram = pShaderResolve[gAppSettings.mMsaaIndex];
		addPipeline(pRenderer, &pipelineDesc, &pPipelineResolve);
		addPipeline(pRenderer, &pipelineDesc, &pPipelineResolvePost);

		/************************************************************************/
		// Setup Head Index Clear Pipeline
		/************************************************************************/
		GraphicsPipelineDesc& headIndexPipelineSettings = pipelineDesc.mGraphicsDesc;
		headIndexPipelineSettings = { 0 };
		headIndexPipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
		headIndexPipelineSettings.mRenderTargetCount = 0;
		headIndexPipelineSettings.pColorFormats = NULL;
		headIndexPipelineSettings.mSampleCount = pDepthBuffer->mSampleCount;
		headIndexPipelineSettings.mSampleQuality = 0;
		headIndexPipelineSettings.mDepthStencilFormat = pDepthBuffer->mFormat;
		headIndexPipelineSettings.pVertexLayout = NULL;
		headIndexPipelineSettings.pRasterizerState = &rasterizerStateCullNoneDesc;
		headIndexPipelineSettings.pDepthState = &depthStateDisableDesc;
		headIndexPipelineSettings.pBlendState = NULL;
		headIndexPipelineSettings.pRootSignature = pRootSignatureClearHeadIndexOIT;
		headIndexPipelineSettings.pShaderProgram = pShaderClearHeadIndexOIT;
		addPipeline(pRenderer, &pipelineDesc, &pPipelineClearHeadIndexOIT);

		GraphicsPipelineDesc& resolveGodrayPipelineSettings = pipelineDesc.mGraphicsDesc;
		resolveGodrayPipelineSettings = { 0 };
		resolveGodrayPipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
		resolveGodrayPipelineSettings.mRenderTargetCount = 1;
		resolveGodrayPipelineSettings.pDepthState = &depthStateDisableDesc;
		resolveGodrayPipelineSettings.pColorFormats = &pRenderTargetSun->mFormat;
		resolveGodrayPipelineSettings.mSampleCount = SAMPLE_COUNT_1;
		resolveGodrayPipelineSettings.mSampleQuality = 0;
		resolveGodrayPipelineSettings.pRasterizerState = &rasterizerStateCullNoneDesc;
		resolveGodrayPipelineSettings.pRootSignature = pRootSignatureResolve;
		resolveGodrayPipelineSettings.pShaderProgram = pShaderGodrayResolve[gAppSettings.mMsaaIndex];
		addPipeline(pRenderer, &pipelineDesc, &pPipelineGodrayResolve);
		addPipeline(pRenderer, &pipelineDesc, &pPipelineGodrayResolvePost);

		/************************************************************************/
		// Setup the Shadow Pass Pipeline
		/************************************************************************/
		GraphicsPipelineDesc& shadowPipelineSettings = pipelineDesc.mGraphicsDesc;
		shadowPipelineSettings = { 0 };
		shadowPipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
		shadowPipelineSettings.pDepthState = &depthStateDesc;
		shadowPipelineSettings.mDepthStencilFormat = pRenderTargetShadow->mFormat;
		shadowPipelineSettings.mSampleCount = pRenderTargetShadow->mSampleCount;
		shadowPipelineSettings.mSampleQuality = pRenderTargetShadow->mSampleQuality;
		shadowPipelineSettings.pRootSignature = pRootSignatureVBPass;
		shadowPipelineSettings.mSupportIndirectCommandBuffer = true;

		shadowPipelineSettings.pRasterizerState = gAppSettings.mMsaaLevel > 1 ? &rasterizerStateCullFrontMsDesc : &rasterizerStateCullFrontDesc;
		shadowPipelineSettings.pVertexLayout = &vertexLayoutPositionOnly;
		shadowPipelineSettings.pShaderProgram = pShaderShadowPass[GEOMSET_OPAQUE];
		addPipeline(pRenderer, &pipelineDesc, &pPipelineShadowPass[GEOMSET_OPAQUE]);

		shadowPipelineSettings.pVertexLayout = &vertexLayoutPosAndTex;
		shadowPipelineSettings.pShaderProgram = pShaderShadowPass[GEOMSET_ALPHA_CUTOUT];
		addPipeline(pRenderer, &pipelineDesc, &pPipelineShadowPass[GEOMSET_ALPHA_CUTOUT]);

		shadowPipelineSettings.pVertexLayout = &vertexLayoutPosAndTex;
		shadowPipelineSettings.pShaderProgram = pShaderShadowPass[GEOMSET_ALPHA_BLEND];
		addPipeline(pRenderer, &pipelineDesc, &pPipelineShadowPass[GEOMSET_ALPHA_BLEND]);

		/************************************************************************/
		// Setup the Visibility Buffer Pass Pipeline
		/************************************************************************/
		// Setup pipeline settings
		GraphicsPipelineDesc& vbPassPipelineSettings = pipelineDesc.mGraphicsDesc;
		vbPassPipelineSettings = { 0 };
		vbPassPipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
		vbPassPipelineSettings.mDepthStencilFormat = pDepthBuffer->mFormat;
		vbPassPipelineSettings.pRootSignature = pRootSignatureVBPass;
		vbPassPipelineSettings.pVertexLayout = &vertexLayoutPosAndTex;
		vbPassPipelineSettings.pColorFormats = &pRenderTargetVBPass->mFormat;
		vbPassPipelineSettings.mSampleQuality = pRenderTargetVBPass->mSampleQuality;
		vbPassPipelineSettings.mSupportIndirectCommandBuffer = true;
		for (uint32_t i = 0; i < NUM_GEOMETRY_SETS; ++i)
		{
			vbPassPipelineSettings.pVertexLayout = (i == GEOMSET_OPAQUE) ? &vertexLayoutPositionOnly : &vertexLayoutPosAndTex;
			vbPassPipelineSettings.pDepthState = (i == GEOMSET_ALPHA_BLEND) ? &depthStateDisableDesc : &depthStateDesc;
			vbPassPipelineSettings.mSampleCount = (i == GEOMSET_ALPHA_BLEND) ? SAMPLE_COUNT_1 : pRenderTargetVBPass->mSampleCount;
			vbPassPipelineSettings.mRenderTargetCount = (i == GEOMSET_ALPHA_BLEND) ? 0 : 1;

			if (gAppSettings.mMsaaLevel > 1)
			{
				switch (i)
				{
				case GEOMSET_OPAQUE: vbPassPipelineSettings.pRasterizerState = &rasterizerStateCullFrontMsDesc; break;
				case GEOMSET_ALPHA_CUTOUT: vbPassPipelineSettings.pRasterizerState = &rasterizerStateCullNoneMsDesc; break;
				case GEOMSET_ALPHA_BLEND: vbPassPipelineSettings.pRasterizerState = &rasterizerStateCullNoneDesc; break;   // Transparent not multisampled
				default: break;
				}
			}
			else
			{
				switch (i)
				{
				case GEOMSET_OPAQUE: vbPassPipelineSettings.pRasterizerState = &rasterizerStateCullFrontDesc; break;
				case GEOMSET_ALPHA_CUTOUT:
				case GEOMSET_ALPHA_BLEND: vbPassPipelineSettings.pRasterizerState = &rasterizerStateCullNoneDesc; break;
				default: break;
				}
			}

			vbPassPipelineSettings.pShaderProgram = pShaderVisibilityBufferPass[i];

#if defined(XBOX)
			ExtendedGraphicsPipelineDesc edescs[2] = {};
			edescs[0].type = EXTENDED_GRAPHICS_PIPELINE_TYPE_SHADER_LIMITS;
			initExtendedGraphicsShaderLimits(&edescs[0].shaderLimitsDesc);
			edescs[0].shaderLimitsDesc.maxWavesWithLateAllocParameterCache = 16;

			edescs[1].type = EXTENDED_GRAPHICS_PIPELINE_TYPE_DEPTH_STENCIL_OPTIONS;
			edescs[1].pixelShaderOptions.outOfOrderRasterization = PIXEL_SHADER_OPTION_OUT_OF_ORDER_RASTERIZATION_ENABLE_WATER_MARK_7;
			edescs[1].pixelShaderOptions.depthBeforeShader = !i ? PIXEL_SHADER_OPTION_DEPTH_BEFORE_SHADER_ENABLE : PIXEL_SHADER_OPTION_DEPTH_BEFORE_SHADER_DEFAULT;

			pipelineDesc.pPipelineExtensions = edescs;
			pipelineDesc.mExtensionCount = TF_ARRAY_COUNT(edescs);
#endif
			addPipeline(pRenderer, &pipelineDesc, &pPipelineVisibilityBufferPass[i]);

			pipelineDesc.mExtensionCount = 0;
		}
		/************************************************************************/
		// Setup the resources needed for the Visibility Buffer Shade Pipeline
		/************************************************************************/
		// Create pipeline
		// Note: the vertex layout is set to null because the positions of the fullscreen triangle are being calculated automatically
		// in the vertex shader using each vertex_id.
		GraphicsPipelineDesc& vbShadePipelineSettings = pipelineDesc.mGraphicsDesc;
		vbShadePipelineSettings = { 0 };
		vbShadePipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
		vbShadePipelineSettings.mRenderTargetCount = 1;
		vbShadePipelineSettings.pDepthState = &depthStateDisableDesc;
		vbShadePipelineSettings.pRasterizerState = gAppSettings.mMsaaLevel > 1 ? &rasterizerStateCullFrontMsDesc : &rasterizerStateCullFrontDesc;
		vbShadePipelineSettings.pRootSignature = pRootSignatureVBShade;

		for (uint32_t i = 0; i < 2; ++i)
		{
			vbShadePipelineSettings.pShaderProgram = pShaderVisibilityBufferShade[gAppSettings.mMsaaIndex * 2 + i];
			vbShadePipelineSettings.mSampleCount = gAppSettings.mMsaaLevel;
			if (gAppSettings.mMsaaLevel > 1)
			{
				vbShadePipelineSettings.pColorFormats = &pRenderTargetMSAA->mFormat;
				vbShadePipelineSettings.mSampleQuality = pRenderTargetMSAA->mSampleQuality;
			}
			else
			{
				//vbShadePipelineSettings.pColorFormats = &pSwapChain->ppRenderTargets[0]->mFormat;
				vbShadePipelineSettings.pColorFormats = &pIntermediateRenderTarget->mFormat;
				vbShadePipelineSettings.mSampleQuality = pSwapChain->ppRenderTargets[0]->mSampleQuality;
			}

#if defined(XBOX)
			ExtendedGraphicsPipelineDesc edescs[2] = {};
			edescs[0].type = EXTENDED_GRAPHICS_PIPELINE_TYPE_SHADER_LIMITS;
			initExtendedGraphicsShaderLimits(&edescs[0].shaderLimitsDesc);
			//edescs[0].ShaderLimitsDesc.MaxWavesWithLateAllocParameterCache = 22;

			edescs[1].type = EXTENDED_GRAPHICS_PIPELINE_TYPE_DEPTH_STENCIL_OPTIONS;
			edescs[1].pixelShaderOptions.outOfOrderRasterization = PIXEL_SHADER_OPTION_OUT_OF_ORDER_RASTERIZATION_ENABLE_WATER_MARK_7;
			edescs[1].pixelShaderOptions.depthBeforeShader = !i ? PIXEL_SHADER_OPTION_DEPTH_BEFORE_SHADER_ENABLE : PIXEL_SHADER_OPTION_DEPTH_BEFORE_SHADER_DEFAULT;

			pipelineDesc.pPipelineExtensions = edescs;
			pipelineDesc.mExtensionCount = TF_ARRAY_COUNT(edescs);
#endif
			addPipeline(pRenderer, &pipelineDesc, &pPipelineVisibilityBufferShadeSrgb[i]);

			pipelineDesc.mExtensionCount = 0;
		}

		if (gAppSettings.mMsaaLevel > 1)
		{
			vbShadePipelineSettings.pColorFormats = &pRenderTargetMSAA->mFormat;
			vbShadePipelineSettings.mSampleQuality = pRenderTargetMSAA->mSampleQuality;
		}
		else
		{
			vbShadePipelineSettings.pColorFormats = &pIntermediateRenderTarget->mFormat;
			vbShadePipelineSettings.mSampleQuality = pSwapChain->ppRenderTargets[0]->mSampleQuality;
		}

		/************************************************************************/
		// Setup the resources needed for the Deferred Pass Pipeline
		/************************************************************************/
		TinyImageFormat deferredFormats[DEFERRED_RT_COUNT] = {};
		for (uint32_t i = 0; i < DEFERRED_RT_COUNT; ++i)
		{
			deferredFormats[i] = pRenderTargetDeferredPass[i]->mFormat;
		}

		GraphicsPipelineDesc& deferredPassPipelineSettings = pipelineDesc.mGraphicsDesc;
		deferredPassPipelineSettings = { 0 };
		deferredPassPipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
		deferredPassPipelineSettings.pColorFormats = deferredFormats;
		deferredPassPipelineSettings.mSampleCount = pDepthBuffer->mSampleCount;
		deferredPassPipelineSettings.mSampleQuality = pDepthBuffer->mSampleQuality;
		deferredPassPipelineSettings.mDepthStencilFormat = pDepthBuffer->mFormat;
		deferredPassPipelineSettings.pRootSignature = pRootSignatureDeferredPass;
		deferredPassPipelineSettings.pVertexLayout = &vertexLayoutPosTexNormTan;
		deferredPassPipelineSettings.mSupportIndirectCommandBuffer = true;

		// Create pipelines for geometry sets
		for (uint32_t i = 0; i < NUM_GEOMETRY_SETS; ++i)
		{
			deferredPassPipelineSettings.pDepthState = (i == GEOMSET_ALPHA_BLEND) ? &depthStateDisableDesc : &depthStateDesc;
			deferredPassPipelineSettings.mSampleCount = (i == GEOMSET_ALPHA_BLEND) ? SAMPLE_COUNT_1 : pDepthBuffer->mSampleCount;
			deferredPassPipelineSettings.mRenderTargetCount = (i == GEOMSET_ALPHA_BLEND) ? 0 : DEFERRED_RT_COUNT;

			if (gAppSettings.mMsaaLevel > 1)
			{
				switch (i)
				{
				case GEOMSET_OPAQUE: deferredPassPipelineSettings.pRasterizerState = &rasterizerStateCullFrontMsDesc; break;
				case GEOMSET_ALPHA_CUTOUT: deferredPassPipelineSettings.pRasterizerState = &rasterizerStateCullNoneMsDesc; break;
				case GEOMSET_ALPHA_BLEND: deferredPassPipelineSettings.pRasterizerState = &rasterizerStateCullNoneDesc; break;   // Transparent not multisampled
				default: break;
				}
			}
			else
			{
				switch (i)
				{
				case GEOMSET_OPAQUE: deferredPassPipelineSettings.pRasterizerState = &rasterizerStateCullFrontDesc; break;
				case GEOMSET_ALPHA_CUTOUT:
				case GEOMSET_ALPHA_BLEND: deferredPassPipelineSettings.pRasterizerState = &rasterizerStateCullNoneDesc; break;
				default: break;
				}
			}
			deferredPassPipelineSettings.pShaderProgram = pShaderDeferredPass[i];
			addPipeline(pRenderer, &pipelineDesc, &pPipelineDeferredPass[i]);
		}

		/************************************************************************/
		// Setup the resources needed for the Deferred Shade Pipeline
		/************************************************************************/
		// Setup pipeline settings

		// Create pipeline
		// Note: the vertex layout is set to null because the positions of the fullscreen triangle are being calculated automatically
		// in the vertex shader using each vertex_id.
		GraphicsPipelineDesc& deferredShadePipelineSettings = pipelineDesc.mGraphicsDesc;
		deferredShadePipelineSettings = { 0 };
		deferredShadePipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
		deferredShadePipelineSettings.mRenderTargetCount = 1;
		deferredShadePipelineSettings.pDepthState = &depthStateDisableDesc;
		deferredShadePipelineSettings.pRasterizerState = gAppSettings.mMsaaLevel > 1 ? &rasterizerStateCullNoneMsDesc : &rasterizerStateCullNoneDesc;
		deferredShadePipelineSettings.pRootSignature = pRootSignatureDeferredShade;

		for (uint32_t i = 0; i < 2; ++i)
		{
			deferredShadePipelineSettings.pShaderProgram = pShaderDeferredShade[gAppSettings.mMsaaIndex * 2 + i];
			deferredShadePipelineSettings.mSampleCount = gAppSettings.mMsaaLevel;
			if (gAppSettings.mMsaaLevel > 1)
			{
				deferredShadePipelineSettings.pColorFormats = &pRenderTargetMSAA->mFormat;
				deferredShadePipelineSettings.mSampleQuality = pRenderTargetMSAA->mSampleQuality;
			}
			else
			{
				//deferredShadePipelineSettings.pColorFormats = &pSwapChain->ppRenderTargets[0]->mFormat;
				deferredShadePipelineSettings.pColorFormats = &pIntermediateRenderTarget->mFormat;
				deferredShadePipelineSettings.mSampleQuality = pSwapChain->ppRenderTargets[0]->mSampleQuality;
			}
			addPipeline(pRenderer, &pipelineDesc, &pPipelineDeferredShadeSrgb[i]);
		}
		/************************************************************************/
		// Setup the resources needed for the Deferred Point Light Shade Pipeline
		/************************************************************************/
		// Create vertex layout
		VertexLayout vertexLayoutPointLightShade = {};
		vertexLayoutPointLightShade.mBindingCount = 1;
		vertexLayoutPointLightShade.mAttribCount = 1;
		vertexLayoutPointLightShade.mAttribs[0].mSemantic = SEMANTIC_POSITION;
		vertexLayoutPointLightShade.mAttribs[0].mFormat = TinyImageFormat_R32G32B32A32_SFLOAT;
		vertexLayoutPointLightShade.mAttribs[0].mBinding = 0;
		vertexLayoutPointLightShade.mAttribs[0].mLocation = 0;
		vertexLayoutPointLightShade.mAttribs[0].mOffset = 0;

		// Setup pipeline settings
		GraphicsPipelineDesc& deferredPointLightPipelineSettings = pipelineDesc.mGraphicsDesc;
		//deferredPointLightPipelineSettings = {0};
		deferredPointLightPipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
		deferredPointLightPipelineSettings.mRenderTargetCount = 1;
		deferredPointLightPipelineSettings.pDepthState = &depthStateDisableDesc;
		deferredPointLightPipelineSettings.pColorFormats = deferredShadePipelineSettings.pColorFormats;
		deferredPointLightPipelineSettings.mSampleCount = deferredShadePipelineSettings.mSampleCount;
		deferredPointLightPipelineSettings.pRasterizerState = &rasterizerStateCullBackDesc;
		deferredPointLightPipelineSettings.pRootSignature = pRootSignatureDeferredShadePointLight;
		deferredPointLightPipelineSettings.pShaderProgram = pShaderDeferredShadePointLight[gAppSettings.mMsaaIndex];
		deferredPointLightPipelineSettings.pVertexLayout = &vertexLayoutPointLightShade;

		addPipeline(pRenderer, &pipelineDesc, &pPipelineDeferredShadePointLightSrgb);

		/************************************************************************/
		// Setup Skybox pipeline
		/************************************************************************/

		GraphicsPipelineDesc& pipelineSettings = pipelineDesc.mGraphicsDesc;
		pipelineSettings = { 0 };
		pipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
		pipelineSettings.mRenderTargetCount = 1;

		pipelineSettings.pVertexLayout = NULL;
		pipelineSettings.pBlendState = &blendStateSkyBoxDesc;
		pipelineSettings.mDepthStencilFormat = pDepthBuffer->mFormat;
		pipelineSettings.pColorFormats = &pIntermediateRenderTarget->mFormat;
		pipelineSettings.mSampleCount = pDepthBuffer->mSampleCount;
		pipelineSettings.mSampleQuality = pDepthBuffer->mSampleQuality;
		pipelineSettings.pRasterizerState = &rasterizerStateCullBackDesc;
		pipelineSettings.pDepthState = &depthStateNoWriteDesc;
		pipelineSettings.pRootSignature = pRootSignatureSkyboxTri;
		pipelineSettings.pShaderProgram = pShaderSkyboxTri;
		addPipeline(pRenderer, &pipelineDesc, &pPipelineSkyboxTri);

		/************************************************************************/
		// Setup Sun pipeline
		/************************************************************************/
		//layout and pipeline for skybox draw
		//Draw Sun
		GraphicsPipelineDesc& pipelineSettingsSun = pipelineDesc.mGraphicsDesc;
		pipelineSettingsSun = { 0 };
		pipelineSettingsSun.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
		pipelineSettingsSun.pRasterizerState = &rasterizerStateCullBackDesc;
		pipelineSettingsSun.pDepthState = &depthStateDesc;
		pipelineSettingsSun.mDepthStencilFormat = pDepthBuffer->mFormat;

		pipelineSettingsSun.mRenderTargetCount = 1;
		pipelineSettingsSun.pColorFormats = &pRenderTargetSun->mFormat;
		pipelineSettingsSun.mSampleCount = gAppSettings.mMsaaLevel;
		pipelineSettingsSun.mSampleQuality = pSwapChain->ppRenderTargets[0]->mSampleQuality;

		pipelineSettingsSun.pVertexLayout = &gVertexLayoutSun;
		pipelineSettingsSun.pRootSignature = pRootSigSunPass;
		pipelineSettingsSun.pShaderProgram = pSunPass;
		addPipeline(pRenderer, &pipelineDesc, &pPipelineSunPass);

		/************************************************************************/
		// Setup Godray pipeline
		/************************************************************************/
		GraphicsPipelineDesc& pipelineSettingsGodRay = pipelineDesc.mGraphicsDesc;
		pipelineSettingsGodRay = { 0 };
		pipelineSettingsGodRay.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
		pipelineSettingsGodRay.pRasterizerState = &rasterizerStateCullNoneDesc;
		pipelineSettingsGodRay.mRenderTargetCount = 1;
		pipelineSettingsGodRay.pColorFormats = &pRenderTargetGodRay[0]->mFormat;
		pipelineSettingsGodRay.mSampleCount = pSwapChain->ppRenderTargets[0]->mSampleCount;
		pipelineSettingsGodRay.mSampleQuality = pSwapChain->ppRenderTargets[0]->mSampleQuality;
		pipelineSettingsGodRay.pRootSignature = pRootSigGodRayPass;
		pipelineSettingsGodRay.pShaderProgram = pGodRayPass;
		addPipeline(pRenderer, &pipelineDesc, &pPipelineGodRayPass);

		/************************************************************************/
		// Setup Curve Conversion pipeline
		/************************************************************************/

		GraphicsPipelineDesc& pipelineSettingsCurveConversion = pipelineDesc.mGraphicsDesc;
		pipelineSettingsCurveConversion = { 0 };
		pipelineSettingsCurveConversion.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;

		pipelineSettingsCurveConversion.pRasterizerState = &rasterizerStateCullNoneDesc;

		pipelineSettingsCurveConversion.mRenderTargetCount = 1;
		pipelineSettingsCurveConversion.pColorFormats = &pCurveConversionRenderTarget->mFormat;
		pipelineSettingsCurveConversion.mSampleCount = pSwapChain->ppRenderTargets[0]->mSampleCount;
		pipelineSettingsCurveConversion.mSampleQuality = pSwapChain->ppRenderTargets[0]->mSampleQuality;
		pipelineSettingsCurveConversion.pRootSignature = pRootSigCurveConversionPass;
		pipelineSettingsCurveConversion.pShaderProgram = pShaderCurveConversion;
		addPipeline(pRenderer, &pipelineDesc, &pPipelineCurveConversionPass);

		/************************************************************************/
		// Setup Present pipeline
		/************************************************************************/

		GraphicsPipelineDesc& pipelineSettingsFinalPass = pipelineDesc.mGraphicsDesc;
		pipelineSettingsFinalPass = { 0 };
		pipelineSettingsFinalPass.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
		pipelineSettingsFinalPass.pRasterizerState = &rasterizerStateCullNoneDesc;
		pipelineSettingsFinalPass.mRenderTargetCount = 1;
		pipelineSettingsFinalPass.pColorFormats = &pSwapChain->ppRenderTargets[0]->mFormat;
		pipelineSettingsFinalPass.mSampleCount = pSwapChain->ppRenderTargets[0]->mSampleCount;
		pipelineSettingsFinalPass.mSampleQuality = pSwapChain->ppRenderTargets[0]->mSampleQuality;
		pipelineSettingsFinalPass.pRootSignature = pRootSigPresentPass;
		pipelineSettingsFinalPass.pShaderProgram = pShaderPresentPass;

		addPipeline(pRenderer, &pipelineDesc, &pPipelinePresentPass);
	}

	void removePipelines()
	{
		removePipeline(pRenderer, pPipelineResolve);
		removePipeline(pRenderer, pPipelineResolvePost);

		removePipeline(pRenderer, pPipelineSkyboxTri);

		removePipeline(pRenderer, pPipelineSunPass);
		removePipeline(pRenderer, pPipelineGodRayPass);

		removePipeline(pRenderer, pPipelineClearHeadIndexOIT);

		removePipeline(pRenderer, pPipelineGodrayResolve);
		removePipeline(pRenderer, pPipelineGodrayResolvePost);

		removePipeline(pRenderer, pPipelineCurveConversionPass);
		removePipeline(pRenderer, pPipelinePresentPass);

		// Destroy graphics pipelines
		removePipeline(pRenderer, pPipelineDeferredShadePointLightSrgb);
		for (uint32_t i = 0; i < 2; ++i)
		{
			removePipeline(pRenderer, pPipelineDeferredShadeSrgb[i]);
		}

		for (uint32_t i = 0; i < NUM_GEOMETRY_SETS; ++i)
			removePipeline(pRenderer, pPipelineDeferredPass[i]);

		for (uint32_t i = 0; i < 2; ++i)
		{
			removePipeline(pRenderer, pPipelineVisibilityBufferShadeSrgb[i]);
		}

		for (uint32_t i = 0; i < NUM_GEOMETRY_SETS; ++i)
			removePipeline(pRenderer, pPipelineVisibilityBufferPass[i]);

		for (uint32_t i = 0; i < NUM_GEOMETRY_SETS; ++i)
			removePipeline(pRenderer, pPipelineShadowPass[i]);

		removePipeline(pRenderer, pPipelineClusterLights);
		removePipeline(pRenderer, pPipelineClearLightClusters);
		removePipeline(pRenderer, pPipelinePreSkinVertexes[PRE_SKIN_SYNC]);
		removePipeline(pRenderer, pPipelinePreSkinVertexes[PRE_SKIN_ASYNC]);
		removePipeline(pRenderer, pPipelineTriangleFiltering);
		removePipeline(pRenderer, pPipelineBatchCompaction);
		removePipeline(pRenderer, pPipelineClearBuffers);
	}

	IndirectDrawIndexArguments* addIndirectArgumentsForDraw(
	  Geometry* geom,
	  uint32_t* indirectInstanceDataPerDrawCall,
	  uint32_t* indirectArgsDwords,
	  uint32_t* geomsetDrawIndex,
	  uint32_t  geomSet,
	  uint32_t  drawArgIndex,
	  uint32_t  meshIndex,
	  uint32_t  instanceDataIndex)
	{
		const uint32_t draw = geomsetDrawIndex[geomSet];
		geomsetDrawIndex[geomSet]++;

		const uint32_t argOffset = pRenderer->pSettings->mIndirectRootConstant ? 1 : 0;
		uint32_t indirectArgsDwordsIndex = geomSet * MAX_DRAWS_INDIRECT_ELEMENTS + (draw * INDIRECT_DRAW_ARGUMENTS_STRUCT_NUM_ELEMENTS + argOffset);

		IndirectDrawIndexArguments* arg = (IndirectDrawIndexArguments*)&indirectArgsDwords[indirectArgsDwordsIndex];
		*arg = geom->pDrawArgs[drawArgIndex];

		arg->mStartIndex += geom->mIndexBufferChunk.mOffset / IndexTypeToSize(geom->mIndexType);
		arg->mVertexOffset += geom->mVertexBufferChunks[0].mOffset / geom->mVertexStrides[0];

		if (pRenderer->pSettings->mIndirectRootConstant)
		{
			indirectArgsDwords[indirectArgsDwordsIndex - argOffset] = draw;
		}
		else
		{
			// No drawId or gl_DrawId but instance id works as expected so use that as the draw id
			arg->mStartInstance = draw;
		}

		for (uint32_t view = 0; view < NUM_CULLING_VIEWPORTS; ++view)
		{
			indirectInstanceDataPerDrawCall[BaseInstanceBuffer(geomSet, view) + draw] =
				((instanceDataIndex << INSTANCE_INDEX_LOW_BIT) & INSTANCE_INDEX_MASK) |
				((meshIndex << INSTANCE_MESH_LOW_BIT) & INSTANCE_MESH_MASK);
		}

		return arg;
	}

	// This method sets the contents of the buffers to indicate the rendering pass that
	// the whole scene triangles must be rendered (no cluster / triangle filtering).
	// This is useful for testing purposes to compare visual / performance results.
	void addTriangleFilteringBuffers(Scene* pScene)
	{
		/************************************************************************/
		// Indirect draw arguments to draw all triangles
		/************************************************************************/
		uint32_t indirectInstanceDataPerDrawCall[INSTANCE_BUFFER_SIZE] = {};
		uint32_t* indirectArgsDwords = (uint32_t*)tf_malloc(MAX_DRAWS_INDIRECT_ELEMENTS * NUM_GEOMETRY_SETS * sizeof(uint32_t));
		memset(indirectArgsDwords, 0, MAX_DRAWS_INDIRECT_ELEMENTS * NUM_GEOMETRY_SETS * sizeof(uint32_t));

		uint32_t meshIndex = 0;

		uint32_t geomsetDrawIndex[NUM_GEOMETRY_SETS] = {};
		for (uint32_t i = 0; i < pSanMiguelGeometry->mDrawArgCount; ++i)
		{
			// Static objects don't have instance data, their positions are already in world space
			const uint32_t instanceDataIndex = INSTANCE_INDEX_NONE;

			Material* mat = &pScene->materials[i];
			uint32_t geomSet = GEOMSET_OPAQUE;
			if (mat->alphaTested)
				geomSet = GEOMSET_ALPHA_CUTOUT;
			else if (mat->transparent)
				geomSet = GEOMSET_ALPHA_BLEND;
			else
				geomSet = GEOMSET_OPAQUE;

			addIndirectArgumentsForDraw(pSanMiguelGeometry,
				indirectInstanceDataPerDrawCall, indirectArgsDwords, geomsetDrawIndex,
				geomSet, i, meshIndex++, instanceDataIndex);
		}

		// Setup the draw call for our custom instances, one per instance
		for(uint32_t i = 0; i < gStaticMeshInstanceCount; ++i)
		{
			const uint32_t instanceIndex = i;
			const uint32_t geomSet = gStaticMeshInstances[i].mGeomSet;

			addIndirectArgumentsForDraw(pTroopGeometry,
				indirectInstanceDataPerDrawCall, indirectArgsDwords, geomsetDrawIndex,
				geomSet, 0, meshIndex, instanceIndex);
		}

		// Setup the draw call for our animated instances, one per instance
		for (uint32_t i = 0; i < gAnimatedMeshInstanceCount; ++i)
		{
			const uint32_t instanceIndex = gStaticMeshInstanceCount + i;
			const uint32_t geomSet = gAnimatedMeshInstances[i].mGeomSet;

			IndirectDrawIndexArguments* arg = addIndirectArgumentsForDraw(pTroopGeometry,
				indirectInstanceDataPerDrawCall, indirectArgsDwords, geomsetDrawIndex,
				geomSet, 0, meshIndex, instanceIndex);

			// Each animated instance has it's own pre-skinned vertexes
			arg->mVertexOffset = gPreSkinnedVertexStartOffset + gAnimatedMeshInstances[i].mPreSkinnedVertexOffset;
		}

		indirectArgsDwords[GET_INDIRECT_DRAW_ELEM_INDEX(0, GEOMSET_OPAQUE, DRAW_COUNTER_SLOT_POS)] = geomsetDrawIndex[GEOMSET_OPAQUE];
		indirectArgsDwords[GET_INDIRECT_DRAW_ELEM_INDEX(0, GEOMSET_ALPHA_CUTOUT, DRAW_COUNTER_SLOT_POS)] = geomsetDrawIndex[GEOMSET_ALPHA_CUTOUT];
		indirectArgsDwords[GET_INDIRECT_DRAW_ELEM_INDEX(0, GEOMSET_ALPHA_BLEND, DRAW_COUNTER_SLOT_POS)] = geomsetDrawIndex[GEOMSET_ALPHA_BLEND];

		for (uint32_t frameIdx = 0; frameIdx < gDataBufferCount; ++frameIdx)
		{
			gPerFrame[frameIdx].gDrawCount[GEOMSET_OPAQUE] = geomsetDrawIndex[GEOMSET_OPAQUE];
			gPerFrame[frameIdx].gDrawCount[GEOMSET_ALPHA_CUTOUT] = geomsetDrawIndex[GEOMSET_ALPHA_CUTOUT];
			gPerFrame[frameIdx].gDrawCount[GEOMSET_ALPHA_BLEND] = geomsetDrawIndex[GEOMSET_ALPHA_BLEND];
		}

		// Setup uniform data for draw batch data
		BufferLoadDesc indirectBufferDesc = {};
		indirectBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_INDIRECT_BUFFER | DESCRIPTOR_TYPE_BUFFER;
		indirectBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
		indirectBufferDesc.mDesc.mElementCount = MAX_DRAWS_INDIRECT_ELEMENTS * NUM_GEOMETRY_SETS;
		indirectBufferDesc.mDesc.mStructStride = sizeof(uint32_t);
		indirectBufferDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE | RESOURCE_STATE_INDIRECT_ARGUMENT;
		indirectBufferDesc.mDesc.mSize = indirectBufferDesc.mDesc.mElementCount * indirectBufferDesc.mDesc.mStructStride;
		indirectBufferDesc.mDesc.pName = "Indirect Buffer Desc";
		indirectBufferDesc.pData = indirectArgsDwords;
		indirectBufferDesc.ppBuffer = &pIndirectDrawArgumentsBufferAll;
		addResource(&indirectBufferDesc, NULL);
		tf_free(indirectArgsDwords);

		BufferLoadDesc indirectDesc = {};
		indirectDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER;
		indirectDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
		indirectDesc.mDesc.mElementCount = INSTANCE_BUFFER_SIZE;
		indirectDesc.mDesc.mStructStride = sizeof(uint32_t);
		indirectDesc.mDesc.mSize = indirectDesc.mDesc.mElementCount * indirectDesc.mDesc.mStructStride;
		indirectDesc.pData = indirectInstanceDataPerDrawCall;
		indirectDesc.ppBuffer = &pIndirectDataIndexBufferAll;
		indirectDesc.mDesc.pName = "Indirect Desc";
		addResource(&indirectDesc, NULL);

		/************************************************************************/
		// Mesh constants
		/************************************************************************/
		// create mesh constants buffer
		uint32_t meshCount = 0;
		for (size_t pi = 0; pi < TF_ARRAY_COUNT(gGeometry); ++pi)
		{
			meshCount += gGeometry[pi]->mDrawArgCount;
		}

		MeshConstants* meshConstants = (MeshConstants*)tf_malloc(meshCount * sizeof(MeshConstants));

		meshCount = 0;
		for (size_t pi = 0; pi < TF_ARRAY_COUNT(gGeometry); ++pi)
		{
		    Geometry* part = gGeometry[pi];

			for (uint32_t di = 0; di < part->mDrawArgCount; ++di)
			{
				meshConstants[meshCount].indexOffset = part->mIndexBufferChunk.mOffset / IndexTypeToSize(part->mIndexType) + part->pDrawArgs[di].mStartIndex;
				meshConstants[meshCount].vertexOffset = part->mVertexBufferChunks[0].mOffset / part->mVertexStrides[0] + part->pDrawArgs[di].mVertexOffset;
				meshConstants[meshCount].materialID = meshCount;
				meshConstants[meshCount].flags = 0;

				// In pDrawArgs first we store the arguments to draw pScene, therefore we take the material from there
				if(pi == 0)
					meshConstants[meshCount].flags |= pScene->materials[meshCount].twoSided ? MESH_CONSTANT_FLAG_TWO_SIDED : 0;
				else // This is an static mesh, we currently don't have any mesh that uses two sided meshes
					meshConstants[meshCount].flags = 0;

				++meshCount;
			}
		}

		BufferLoadDesc meshConstantDesc = {};
		meshConstantDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER;
		meshConstantDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
		meshConstantDesc.mDesc.mElementCount = meshCount;
		meshConstantDesc.mDesc.mStructStride = sizeof(MeshConstants);
		meshConstantDesc.mDesc.mSize = meshConstantDesc.mDesc.mElementCount * meshConstantDesc.mDesc.mStructStride;
		meshConstantDesc.pData = meshConstants;
		meshConstantDesc.ppBuffer = &pMeshConstantsBuffer;
		meshConstantDesc.mDesc.pName = "Mesh Constant Desc";

		addResource(&meshConstantDesc, NULL);

		tf_free(meshConstants);

		/************************************************************************/
		// InstanceData
		/************************************************************************/
		BufferLoadDesc instanceDataDesc = {};
		instanceDataDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER;
		instanceDataDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
		instanceDataDesc.mDesc.mElementCount = gMaxMeshInstances;
		instanceDataDesc.mDesc.mStructStride = sizeof(InstanceData);
		instanceDataDesc.mDesc.mSize = instanceDataDesc.mDesc.mElementCount * instanceDataDesc.mDesc.mStructStride;
		instanceDataDesc.mDesc.pName = "Instance Data Buffer";
		for (uint32_t i = 0; i < gDataBufferCount; ++i)
		{
			instanceDataDesc.ppBuffer = &pInstanceDataBuffer[i];
			addResource(&instanceDataDesc, NULL);
		}

		/************************************************************************/
		// InstanceData
		/************************************************************************/
		BufferLoadDesc jointMatrixDesc = {};
		jointMatrixDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER;
		jointMatrixDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
		jointMatrixDesc.mDesc.mElementCount = gMaxJointMatrixes;
		jointMatrixDesc.mDesc.mStructStride = sizeof(mat4);
		jointMatrixDesc.mDesc.mSize = jointMatrixDesc.mDesc.mElementCount * jointMatrixDesc.mDesc.mStructStride;
		jointMatrixDesc.mDesc.pName = "Joint Matrix Buffer";
		for (uint32_t i = 0; i < gDataBufferCount; ++i)
		{
			jointMatrixDesc.ppBuffer = &pJointMatrixBuffer[i];
			addResource(&jointMatrixDesc, NULL);
		}

		/************************************************************************/
		// Per Frame Constant Buffers
		/************************************************************************/
		uint64_t       size = sizeof(PerFrameConstants);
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

		ubDesc.mDesc.mSize = sizeof(PerFrameVBConstants);
		ubDesc.mDesc.pName = "Uniform Buffer PerFrameVBConstants";
		for (uint32_t i = 0; i < gDataBufferCount; ++i)
		{
			ubDesc.ppBuffer = &pPerFrameVBUniformBuffers[VB_UB_COMPUTE][i];
			addResource(&ubDesc, NULL);
			ubDesc.ppBuffer = &pPerFrameVBUniformBuffers[VB_UB_GRAPHICS][i];
			addResource(&ubDesc, NULL);
		}
		/************************************************************************/
		// Lighting buffers
		/************************************************************************/
		// Setup lights uniform buffer
		for (uint32_t i = 0; i < LIGHT_COUNT; i++)
		{
			gLightData[i].position.setX(randomFloat(-1000.f, 1000.0f));
			gLightData[i].position.setY(100);
			gLightData[i].position.setZ(randomFloat(-1000.f, 1000.0f));
			gLightData[i].color.setX(randomFloat01());
			gLightData[i].color.setY(randomFloat01());
			gLightData[i].color.setZ(randomFloat01());
		}
		BufferLoadDesc batchUb = {};
		batchUb.mDesc.mSize = sizeof(gLightData);
		batchUb.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		batchUb.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
		batchUb.mDesc.mFirstElement = 0;
		batchUb.mDesc.mElementCount = LIGHT_COUNT;
		batchUb.mDesc.mStructStride = sizeof(LightData);
		batchUb.pData = gLightData;
		batchUb.ppBuffer = &pLightsBuffer;
		batchUb.mDesc.pName = "Lights Desc";
		addResource(&batchUb, NULL);

		// Setup lights cluster data
		uint32_t       lightClustersInitData[LIGHT_CLUSTER_WIDTH * LIGHT_CLUSTER_HEIGHT] = {};
		BufferLoadDesc lightClustersCountBufferDesc = {};
		lightClustersCountBufferDesc.mDesc.mSize = LIGHT_CLUSTER_WIDTH * LIGHT_CLUSTER_HEIGHT * sizeof(uint32_t);
		lightClustersCountBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER_RAW | DESCRIPTOR_TYPE_RW_BUFFER;
		lightClustersCountBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
		lightClustersCountBufferDesc.mDesc.mFirstElement = 0;
		lightClustersCountBufferDesc.mDesc.mElementCount = LIGHT_CLUSTER_WIDTH * LIGHT_CLUSTER_HEIGHT;
		lightClustersCountBufferDesc.mDesc.mStructStride = sizeof(uint32_t);
		lightClustersCountBufferDesc.mDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
		lightClustersCountBufferDesc.pData = lightClustersInitData;
		lightClustersCountBufferDesc.mDesc.pName = "Light Cluster Count Buffer Desc";
		for (uint32_t frameIdx = 0; frameIdx < gDataBufferCount; ++frameIdx)
		{
			lightClustersCountBufferDesc.ppBuffer = &pLightClustersCount[frameIdx];
			addResource(&lightClustersCountBufferDesc, NULL);
		}

		BufferLoadDesc lightClustersDataBufferDesc = {};
		lightClustersDataBufferDesc.mDesc.mSize = LIGHT_COUNT * LIGHT_CLUSTER_WIDTH * LIGHT_CLUSTER_HEIGHT * sizeof(uint32_t);
		lightClustersDataBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER_RAW | DESCRIPTOR_TYPE_RW_BUFFER;
		lightClustersDataBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
		lightClustersDataBufferDesc.mDesc.mFirstElement = 0;
		lightClustersDataBufferDesc.mDesc.mElementCount = LIGHT_COUNT * LIGHT_CLUSTER_WIDTH * LIGHT_CLUSTER_HEIGHT;
		lightClustersDataBufferDesc.mDesc.mStructStride = sizeof(uint32_t);
		lightClustersDataBufferDesc.mDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
		lightClustersDataBufferDesc.pData = NULL;
		lightClustersDataBufferDesc.mDesc.pName = "Light Cluster Data Buffer Desc";
		for (uint32_t frameIdx = 0; frameIdx < gDataBufferCount; ++frameIdx)
		{
			lightClustersDataBufferDesc.ppBuffer = &pLightClusters[frameIdx];
			addResource(&lightClustersDataBufferDesc, NULL);
		}

		BufferLoadDesc sunDataBufferDesc = {};
		sunDataBufferDesc.mDesc.mSize = sizeof(UniformDataSunMatrices);
		sunDataBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		sunDataBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
		sunDataBufferDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
		sunDataBufferDesc.pData = NULL;
		sunDataBufferDesc.mDesc.pName = "Sun matrices Data Buffer Desc";
		for (uint32_t frameIdx = 0; frameIdx < gDataBufferCount; ++frameIdx)
		{
			sunDataBufferDesc.ppBuffer = &pUniformBufferSun[frameIdx];
			addResource(&sunDataBufferDesc, NULL);
		}

		BufferLoadDesc skyTriDataBufferDesc = {};
		skyTriDataBufferDesc.mDesc.mSize = sizeof(UniformDataSkyboxTri);
		skyTriDataBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		skyTriDataBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
		skyTriDataBufferDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
		skyTriDataBufferDesc.pData = NULL;
		skyTriDataBufferDesc.mDesc.pName = "Sky Tri Uniforms";
		for (uint32_t frameIdx = 0; frameIdx < gDataBufferCount; ++frameIdx)
		{
			skyTriDataBufferDesc.ppBuffer = &pUniformBufferSkyTri[frameIdx];
			addResource(&skyTriDataBufferDesc, NULL);
		}

		BufferLoadDesc skyDataBufferDesc = {};
		skyDataBufferDesc.mDesc.mSize = sizeof(UniformDataSkybox);
		skyDataBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		skyDataBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
		skyDataBufferDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
		skyDataBufferDesc.pData = NULL;
		skyDataBufferDesc.mDesc.pName = "Sky Uniforms";
		for (uint32_t frameIdx = 0; frameIdx < gDataBufferCount; ++frameIdx)
		{
			skyDataBufferDesc.ppBuffer = &pUniformBufferSky[frameIdx];
			addResource(&skyDataBufferDesc, NULL);
		}
		/************************************************************************/
		/************************************************************************/
	}

	void removeTriangleFilteringBuffers()
	{
		/************************************************************************/
		// Indirect draw arguments to draw all triangles
		/************************************************************************/
		removeResource(pIndirectDrawArgumentsBufferAll);

		removeResource(pIndirectDataIndexBufferAll);

		/************************************************************************/
		// Mesh constants
		/************************************************************************/
		removeResource(pMeshConstantsBuffer);

		/************************************************************************/
		// InstanceData and JointMatrix
		/************************************************************************/
		for (uint32_t i = 0; i < gDataBufferCount; ++i)
		{
			removeResource(pInstanceDataBuffer[i]);
			removeResource(pJointMatrixBuffer[i]);
		}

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
		/************************************************************************/
		// Lighting buffers
		/************************************************************************/
		removeResource(pLightsBuffer);
		for (uint32_t frameIdx = 0; frameIdx < gDataBufferCount; ++frameIdx)
		{
			removeResource(pLightClustersCount[frameIdx]);
			removeResource(pLightClusters[frameIdx]);
			removeResource(pUniformBufferSun[frameIdx]);
			removeResource(pUniformBufferSky[frameIdx]);
			removeResource(pUniformBufferSkyTri[frameIdx]);
		}
		/************************************************************************/
		/************************************************************************/
	}
	/************************************************************************/
	// Scene update
	/************************************************************************/
	// Updates uniform data for the given frame index.
	// This includes transform matrices, render target resolution and global information about the scene.
	void updateUniformData(uint currentFrameIdx)
	{
		const uint32_t width = gSceneWidth;
		const uint32_t height = gSceneHeight;
		const float    aspectRatioInv = (float)height / width;
		const uint32_t frameIdx = currentFrameIdx;
		PerFrameData*  currentFrame = &gPerFrame[frameIdx];

		mat4 cameraModel = mat4::translation(vec3(-20, 0, 0)) * mat4::scale(vec3(SCENE_SCALE));
		//mat4 cameraModel = mat4::scale(vec3(SCENE_SCALE));
		mat4 cameraView = pCameraController->getViewMatrix();
		mat4 cameraProj = mat4::perspectiveLH_ReverseZ(PI / 2.0f, aspectRatioInv, gAppSettings.nearPlane, gAppSettings.farPlane);

		// Compute light matrices
		Point3 lightSourcePos(50.0f, 000.0f, 450.0f);

		// directional light rotation & translation
		mat4 rotation = mat4::rotationXY(gAppSettings.mSunControl.x, gAppSettings.mSunControl.y);
		mat4 translation = mat4::translation(-vec3(lightSourcePos));
		vec4 lightDir = (inverse(rotation) * vec4(0, 0, 1, 0));

		mat4 lightModel = mat4::translation(vec3(-20, 0, 0)) * mat4::scale(vec3(SCENE_SCALE));
		mat4 lightView = rotation * translation;
		mat4 lightProj = mat4::orthographicLH_ReverseZ(-600, 600, -950, 350, -1100, 500);

		float2 twoOverRes;
		twoOverRes.setX(gAppSettings.mRetinaScaling / float(width));
		twoOverRes.setY(gAppSettings.mRetinaScaling / float(height));
		/************************************************************************/
		// Order independent transparency data
		/************************************************************************/
		currentFrame->gPerFrameUniformData.transAlpha = gFlagAlpha;
		currentFrame->gPerFrameUniformData.screenWidth = width;
		currentFrame->gPerFrameUniformData.screenHeight = height;
		/************************************************************************/
		// Lighting data
		/************************************************************************/
		currentFrame->gPerFrameUniformData.camPos = v4ToF4(vec4(pCameraController->getViewPosition()));
		currentFrame->gPerFrameUniformData.lightDir = v4ToF4(vec4(lightDir));
		currentFrame->gPerFrameUniformData.twoOverRes = twoOverRes;
		currentFrame->gPerFrameUniformData.esmControl = gAppSettings.mEsmControl;
		/************************************************************************/
		// Matrix data
		/************************************************************************/
		currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].vp = lightProj * lightView;
		currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].invVP =
			inverse(currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].vp);
		currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].projection = lightProj;
		currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].mvp =
			currentFrame->gPerFrameVBUniformData.transform[VIEW_SHADOW].vp * lightModel;

		currentFrame->gPerFrameVBUniformData.transform[VIEW_CAMERA].vp = cameraProj * cameraView;
		currentFrame->gPerFrameVBUniformData.transform[VIEW_CAMERA].invVP =
			inverse(currentFrame->gPerFrameVBUniformData.transform[VIEW_CAMERA].vp);
		currentFrame->gPerFrameVBUniformData.transform[VIEW_CAMERA].projection = cameraProj;
		currentFrame->gPerFrameVBUniformData.transform[VIEW_CAMERA].mvp =
			currentFrame->gPerFrameVBUniformData.transform[VIEW_CAMERA].vp * cameraModel;
		/************************************************************************/
		// Culling data
		/************************************************************************/
		currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_SHADOW].sampleCount = 1;
		currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_SHADOW].windowSize = { (float)gShadowMapSize, (float)gShadowMapSize };

		currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_CAMERA].sampleCount = gAppSettings.mMsaaLevel;
		currentFrame->gPerFrameVBUniformData.cullingViewports[VIEW_CAMERA].windowSize = { (float)width, (float)height };

		// Cache eye position in object space for cluster culling on the CPU
		currentFrame->gEyeObjectSpace[VIEW_SHADOW] = (inverse(lightView * lightModel) * vec4(0, 0, 0, 1)).getXYZ();
		currentFrame->gEyeObjectSpace[VIEW_CAMERA] = (inverse(cameraView * cameraModel) * vec4(0, 0, 0, 1)).getXYZ();    // vec4(0,0,0,1) is the camera position in eye space
		/************************************************************************/
		// Shading data
		/************************************************************************/
		currentFrame->gPerFrameUniformData.lightColor = gAppSettings.mLightColor;
		currentFrame->gPerFrameUniformData.lightingMode = (uint32_t)gAppSettings.mLightingMode;
		currentFrame->gPerFrameUniformData.outputMode = (uint32_t)gAppSettings.mOutputMode;
		/************************************************************************/
		// Sun, God ray
		/************************************************************************/
		mat4 sunScale = mat4::scale(vec3(gAppSettings.mSunSize, gAppSettings.mSunSize, gAppSettings.mSunSize));
		mat4 sunTrans = mat4::translation(vec3(-lightDir.getX() * 2000.0f, -lightDir.getY() * 1400.0f, -lightDir.getZ() * 2000.0f));
		mat4  SunMVP = cameraProj * cameraView * sunTrans * sunScale;

		currentFrame->gUniformDataSunMatrices.mProjectView = cameraProj * cameraView;
		currentFrame->gUniformDataSunMatrices.mModelMat = sunTrans * sunScale;
		currentFrame->gUniformDataSunMatrices.mLightColor = f4Tov4(gAppSettings.mLightColor);

		vec4 lightPos = SunMVP[3];
		lightPos /= lightPos.getW();

		float2 lightPosSS;

		lightPosSS.x = (lightPos.getX() + 1.0f) * 0.5f;
		lightPosSS.y = (1.0f - lightPos.getY()) * 0.5f;

		gAppSettings.gGodrayInfo.lightPosInSS = lightPosSS;
		currentFrame->gGodrayInfo = gAppSettings.gGodrayInfo;
		/************************************************************************/
		// Skybox
		/************************************************************************/
		cameraView.setTranslation(vec3(0));
		currentFrame->gUniformDataSky.mCamPos = pCameraController->getViewPosition();
		currentFrame->gUniformDataSky.mProjectView = cameraProj * cameraView;
		currentFrame->gUniformDataSkyTri.mInverseViewProjection = inverse(cameraProj * cameraView);
		/************************************************************************/
		// S-Curve
		/************************************************************************/
		gSCurveInfomation.ScurveScale = gAppSettings.SCurveScaleFactor;
		gSCurveInfomation.ScurveSlope = gAppSettings.SCurveSlopeFactor;

		float x1 = pow(gAppSettings.SCurveSMin, gSCurveInfomation.ScurveSlope);
		float x2 = pow(gAppSettings.SCurveSMid, gSCurveInfomation.ScurveSlope);
		float x3 = pow(gAppSettings.SCurveSMax, gSCurveInfomation.ScurveSlope);
		float y1 = gAppSettings.SCurveTMin;
		float y2 = gAppSettings.SCurveTMid;
		float y3 = gAppSettings.SCurveTMax;

		float tmp = (x3 * y3 * (x1 - x2)) + (x2 * y2 * (x3 - x1)) + (x1 * y1 * (x2 - x3));
		gSCurveInfomation.C1 = ((x2 * x3 * (y2 - y3) * y1) - (x1 * x3 * (y1 - y3) * y2) + (x1 * x2 * (y1 - y2) * y3)) / tmp;
		gSCurveInfomation.C2 = (-(x2 * y2 - x3 * y3) * y1 + (x1 * y1 - x3 * y3) * y2 - (x1 * y1 - x2 * y2) * y3) / tmp;
		gSCurveInfomation.C3 = ((x3 - x2) * y1 - (x3 - x1) * y2 + (x2 - x1) * y3) / tmp;

		gSCurveInfomation.linearScale = gAppSettings.LinearScale;
		gSCurveInfomation.outputMode = (uint)gAppSettings.mOutputMode;

		/************************************************************************/
		// InstanceData
		/************************************************************************/
		for (uint32_t i = 0; i < gStaticMeshInstanceCount; ++i)
		{
			StaticMeshInstance* sm = &gStaticMeshInstances[i];

			ASSERT(i < TF_ARRAY_COUNT(currentFrame->gInstanceData));
			InstanceData* instanceData = &currentFrame->gInstanceData[i];
			instanceData->modelMtx = mat4::translation(sm->mTranslation) * mat4::rotation(sm->mRotation) * mat4::scale(sm->mScale);
			instanceData->preSkinnedVertexOffset = PRE_SKINNED_VERTEX_OFFSET_NONE;
		}

		/************************************************************************/
		// Animation Data
		/************************************************************************/
		
		// When we use Async Compute we need one PreSkinned buffer per frame, this is the offset to the first pre-skinned
		// vertex for the current frame we are rendering.
		// If we don't use Async Compute we don't need different offsets, just use one buffer and write to it every frame
		const uint32_t preSkinnedVertexStartOffsetInUnifiedBuffer = 
			(gAppSettings.mAsyncCompute && gAppSettings.mFilterTriangles)
			? gPreSkinnedVertexStartOffset + gPreSkinnedVertexCountPerFrame * frameIdx 
			: gPreSkinnedVertexStartOffset;

		for (uint32_t i = 0; i < gMaxAnimatedInstances; ++i)
		{
			const AnimatedMeshInstance* am = &gAnimatedMeshInstances[i];

			{
				const mat4* src = am->pBoneMatrixes;
				mat4* dst = currentFrame->gJointMatrixes + am->mJointMatrixOffset;
				// Cast to void* to suppress warning due to doing memcpy on a class that has an assignment operator
				memcpy((void*)dst, (void*)src, sizeof(mat4) * am->pGeomData->mJointCount);
			}

			// Instance Data
			{
				const uint32_t instanceDataIdx = gStaticMeshInstanceCount + i;
				ASSERT(i < TF_ARRAY_COUNT(currentFrame->gInstanceData));

				InstanceData* instanceData = &currentFrame->gInstanceData[instanceDataIdx];
				instanceData->modelMtx = mat4::translation(am->mTranslation) * mat4::rotation(am->mRotation) * mat4::scale(am->mScale);
				instanceData->preSkinnedVertexOffset = preSkinnedVertexStartOffsetInUnifiedBuffer + am->mPreSkinnedVertexOffset;
			}
		}
	}
	/************************************************************************/
	// UI
	/************************************************************************/
	void updateDynamicUIElements()
	{
		static OutputMode          wasHDR10 = gAppSettings.mOutputMode;
		static CurveConversionMode wasLinear = gAppSettings.mCurveConversionMode;

		if (gAppSettings.mCurveConversionMode != wasLinear)
		{
			if (gAppSettings.mCurveConversionMode == CurveConversion_LinearScale)
			{
				gSCurveInfomation.UseSCurve = 0.0f;

				uiShowDynamicWidgets(&gAppSettings.mLinearScale, pGuiWindow);
				uiHideDynamicWidgets(&gAppSettings.mSCurve, pGuiWindow);
			}
			else
			{
				uiHideDynamicWidgets(&gAppSettings.mLinearScale, pGuiWindow);

				if (gAppSettings.mOutputMode != OUTPUT_MODE_SDR)
				{
					uiShowDynamicWidgets(&gAppSettings.mSCurve, pGuiWindow);
					gSCurveInfomation.UseSCurve = 1.0f;
				}
			}

			wasLinear = gAppSettings.mCurveConversionMode;
		}

		if (gAppSettings.mOutputMode != wasHDR10)
		{
			if (gAppSettings.mOutputMode == OUTPUT_MODE_SDR)
			{
				uiHideDynamicWidgets(&gAppSettings.mSCurve, pGuiWindow);
				gSCurveInfomation.UseSCurve = 0.0f;
			}
			else
			{
				if (wasHDR10 == OUTPUT_MODE_SDR && gAppSettings.mCurveConversionMode != CurveConversion_LinearScale)
				{
					uiShowDynamicWidgets(&gAppSettings.mSCurve, pGuiWindow);
					gSCurveInfomation.UseSCurve = 1.0f;
				}
			}

			wasHDR10 = gAppSettings.mOutputMode;
		}

		static OutputMode prevOutputMode;

		if (prevOutputMode != gAppSettings.mOutputMode)
		{
			if (gAppSettings.mOutputMode == OUTPUT_MODE_HDR10)
				uiShowDynamicWidgets(&gAppSettings.mDisplaySetting, pGuiWindow);
			else
			{
				if (prevOutputMode == OUTPUT_MODE_HDR10)
					uiHideDynamicWidgets(&gAppSettings.mDisplaySetting, pGuiWindow);
			}
		}

		prevOutputMode = gAppSettings.mOutputMode;

		static bool wasGREnabled = gAppSettings.mEnableGodray;

		if (gAppSettings.mEnableGodray != wasGREnabled)
		{
			wasGREnabled = gAppSettings.mEnableGodray;
			if (wasGREnabled)
			{
				uiShowDynamicWidgets(&gAppSettings.mDynamicUIWidgetsGR, pGuiWindow);
			}
			else
			{
				uiHideDynamicWidgets(&gAppSettings.mDynamicUIWidgetsGR, pGuiWindow);
			}
		}

		// God Ray
		{
			static bool gPrevEnableGodRay = gAppSettings.mEnableGodray;
			if (gPrevEnableGodRay != gAppSettings.mEnableGodray)
			{
				gPrevEnableGodRay = gAppSettings.mEnableGodray;
				ReloadDesc reload = { RELOAD_TYPE_RENDERTARGET };
				Unload(&reload);
				Load(&reload);
			}
		}

		uiSetComponentActive(pDebugTexturesWindow, gAppSettings.mDrawDebugTargets);

		// Async compute
		{
			static bool gPrevAsyncCompute = gAppSettings.mAsyncCompute;
			if (gPrevAsyncCompute != gAppSettings.mAsyncCompute)
			{
				gPrevAsyncCompute = gAppSettings.mAsyncCompute;
				waitQueueIdle(pGraphicsQueue);
				waitQueueIdle(pComputeQueue);
				gFrameCount = 0;
				gPrevGraphicsSemaphore = NULL;
				memset(gComputeSemaphores, 0, sizeof(gComputeSemaphores));
			}
		}

		// Render mode
		{
			static RenderMode gPrevRenderMode = gAppSettings.mRenderMode;
			if (gPrevRenderMode != gAppSettings.mRenderMode)
			{
				SetupDebugTexturesWindow();
				gPrevRenderMode = gAppSettings.mRenderMode;
			}
		}
	}
	/************************************************************************/
	// Rendering
	/************************************************************************/
	// Render the shadow mapping pass. This pass updates the shadow map texture
	void drawShadowMapPass(Cmd* cmd, ProfileToken pGpuProfiler, uint32_t frameIdx)
	{
		// Render target is cleared to (1,1,1,1) because (0,0,0,0) represents the first triangle of the first draw batch
		LoadActionsDesc loadActions = {};
		loadActions.mLoadActionDepth = LOAD_ACTION_CLEAR;
		loadActions.mClearDepth = pRenderTargetShadow->mClearValue;

		// Start render pass and apply load actions
		cmdBindRenderTargets(cmd, 0, NULL, pRenderTargetShadow, &loadActions, NULL, NULL, -1, -1);
		cmdSetViewport(cmd, 0.0f, 0.0f, (float)pRenderTargetShadow->mWidth, (float)pRenderTargetShadow->mHeight, 0.0f, 1.0f);
		cmdSetScissor(cmd, 0, 0, pRenderTargetShadow->mWidth, pRenderTargetShadow->mHeight);

		Buffer* pIndexBuffer = gAppSettings.mFilterTriangles ? pVisibilityBuffer->ppFilteredIndexBuffer[frameIdx * NUM_CULLING_VIEWPORTS + VIEW_SHADOW] : pGeometryBuffer->mIndex.pBuffer;
		cmdBindIndexBuffer(cmd, pIndexBuffer, INDEX_TYPE_UINT32, 0);

        const char* profileNames[NUM_GEOMETRY_SETS] = { "SM Opaque", "SM Alpha", "SM Transparent" };

		for (uint32_t i = 0; i < NUM_GEOMETRY_SETS; ++i)
		{
			cmdBeginGpuTimestampQuery(cmd, pGpuProfiler, profileNames[i]);

			cmdBindPipeline(cmd, pPipelineShadowPass[i]);

			if (i == GEOMSET_OPAQUE)
			{
				Buffer* pVertexBuffersPositionOnly[] = { GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_POSITION) };
				cmdBindVertexBuffer(cmd, TF_ARRAY_COUNT(pVertexBuffersPositionOnly), pVertexBuffersPositionOnly, pSanMiguelGeometry->mVertexStrides, NULL);
			}
			else
			{
				Buffer* pVertexBuffersPositionAndTextureCoord[] = { GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_POSITION), GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_TEXCOORD0) };
				cmdBindVertexBuffer(cmd, TF_ARRAY_COUNT(pVertexBuffersPositionAndTextureCoord), pVertexBuffersPositionAndTextureCoord, pSanMiguelGeometry->mVertexStrides, NULL);
			}

			cmdBindDescriptorSet(cmd, 0, pDescriptorSetVBPass[0]);
			cmdBindDescriptorSet(cmd, frameIdx * 2 + (uint32_t)(!gAppSettings.mFilterTriangles), pDescriptorSetVBPass[1]);

			uint64_t indirectBufferByteOffset = (gAppSettings.mFilterTriangles ? GET_INDIRECT_DRAW_ELEM_INDEX(VIEW_SHADOW, i, 0) : GET_INDIRECT_DRAW_ELEM_INDEX(0, i, 0)) * sizeof(uint32_t);
			uint64_t indirectBufferCounterByteOffset = indirectBufferByteOffset + DRAW_COUNTER_SLOT_OFFSET_IN_BYTES;
			Buffer* pIndirectBufferPositionOnly = gAppSettings.mFilterTriangles ? pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[frameIdx]
				: pIndirectDrawArgumentsBufferAll;
			cmdExecuteIndirect(
				cmd, pCmdSignatureVBPass, gPerFrame[frameIdx].gDrawCount[i], pIndirectBufferPositionOnly, indirectBufferByteOffset, pIndirectBufferPositionOnly,
				indirectBufferCounterByteOffset);
			cmdEndGpuTimestampQuery(cmd, pGpuProfiler);
		}

		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);
	}

	// Render the scene to perform the Visibility Buffer pass. In this pass the (filtered) scene geometry is rendered
	// into a 32-bit per pixel render target. This contains triangle information (batch Id and triangle Id) that allows
	// to reconstruct all triangle attributes per pixel. This is faster than a typical Deferred Shading pass, because
	// less memory bandwidth is used.
	void drawVisibilityBufferPass(Cmd* cmd, ProfileToken pGpuProfiler, uint32_t frameIdx)
	{
		// Render target is cleared to (1,1,1,1) because (0,0,0,0) represents the first triangle of the first draw batch
		LoadActionsDesc loadActions = {};
		loadActions.mLoadActionsColor[0] = LOAD_ACTION_CLEAR;
		loadActions.mClearColorValues[0] = pRenderTargetVBPass->mClearValue;
		loadActions.mLoadActionDepth = LOAD_ACTION_CLEAR;
		loadActions.mClearDepth = pDepthBuffer->mClearValue;

		/************************************************************************/
		// Clear OIT Head Index Texture
		/************************************************************************/

		cmdBindRenderTargets(cmd, 0, NULL, pDepthBuffer, &loadActions, NULL, NULL, -1, -1);
		cmdSetViewport(cmd, 0.0f, 0.0f, (float)pRenderTargetVBPass->mWidth, (float)pRenderTargetVBPass->mHeight, 0.0f, 1.0f);
		cmdSetScissor(cmd, 0, 0, pRenderTargetVBPass->mWidth, pRenderTargetVBPass->mHeight);

		cmdBeginGpuTimestampQuery(cmd, pGpuProfiler, "Clear OIT Head Index");

		// A single triangle is rendered without specifying a vertex buffer (triangle positions are calculated internally using vertex_id)
		cmdBindPipeline(cmd, pPipelineClearHeadIndexOIT);
		cmdBindDescriptorSet(cmd, 0, pDescriptorSetClearHeadIndexOIT[0]);
		cmdBindDescriptorSet(cmd, frameIdx, pDescriptorSetClearHeadIndexOIT[1]);
		cmdDraw(cmd, 3, 0);

		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);

		cmdEndGpuTimestampQuery(cmd, pGpuProfiler);

		BufferBarrier bufferBarrier = { pHeadIndexBufferOIT, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(cmd, 1, &bufferBarrier, 0, NULL, 0, NULL);


		/************************************************************************/
		// Visibility Buffer Pass
		/************************************************************************/

		// Start render pass and apply load actions
		cmdBindRenderTargets(cmd, 1, &pRenderTargetVBPass, pDepthBuffer, &loadActions, NULL, NULL, -1, -1);
		cmdSetViewport(cmd, 0.0f, 0.0f, (float)pRenderTargetVBPass->mWidth, (float)pRenderTargetVBPass->mHeight, 0.0f, 1.0f);
		cmdSetScissor(cmd, 0, 0, pRenderTargetVBPass->mWidth, pRenderTargetVBPass->mHeight);

		Buffer* pIndexBuffer = gAppSettings.mFilterTriangles ? pVisibilityBuffer->ppFilteredIndexBuffer[frameIdx * NUM_CULLING_VIEWPORTS + VIEW_CAMERA] : pGeometryBuffer->mIndex.pBuffer;
		cmdBindIndexBuffer(cmd, pIndexBuffer, INDEX_TYPE_UINT32, 0);

		const char* profileNames[NUM_GEOMETRY_SETS] = { "VB Opaque", "VB Alpha", "VB Transparent" };

		for (uint32_t i = 0; i < NUM_GEOMETRY_SETS; ++i)
		{
			if (i == GEOMSET_ALPHA_BLEND)
			{
				cmdBindRenderTargets(cmd, 0, NULL, pDepthBufferOIT, &loadActions, NULL, NULL, -1, -1);
				cmdSetViewport(cmd, 0.0f, 0.0f, (float)pRenderTargetVBPass->mWidth, (float)pRenderTargetVBPass->mHeight, 0.0f, 1.0f);
				cmdSetScissor(cmd, 0, 0, pRenderTargetVBPass->mWidth, pRenderTargetVBPass->mHeight);
			}

			cmdBeginGpuTimestampQuery(cmd, pGpuProfiler, profileNames[i]);

			cmdBindPipeline(cmd, pPipelineVisibilityBufferPass[i]);

			Buffer* pVertexBuffers[] = { GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_POSITION), GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_TEXCOORD0) };
			cmdBindVertexBuffer(cmd, 2, pVertexBuffers, pSanMiguelGeometry->mVertexStrides, NULL);
			cmdBindDescriptorSet(cmd, 0, pDescriptorSetVBPass[0]);

			cmdBindDescriptorSet(cmd, frameIdx * 2 + (uint32_t)(!gAppSettings.mFilterTriangles), pDescriptorSetVBPass[1]);

			uint64_t indirectBufferByteOffset = (gAppSettings.mFilterTriangles ? GET_INDIRECT_DRAW_ELEM_INDEX(VIEW_CAMERA, i, 0) : GET_INDIRECT_DRAW_ELEM_INDEX(0, i, 0)) * sizeof(uint32_t);
			uint64_t indirectBufferCounterByteOffset = indirectBufferByteOffset + DRAW_COUNTER_SLOT_OFFSET_IN_BYTES;
			Buffer* pIndirectBuffer = gAppSettings.mFilterTriangles ? pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[frameIdx]
				: pIndirectDrawArgumentsBufferAll;
			cmdExecuteIndirect(
				cmd, pCmdSignatureVBPass, gPerFrame[frameIdx].gDrawCount[i], pIndirectBuffer, indirectBufferByteOffset, pIndirectBuffer,
				indirectBufferCounterByteOffset);
			cmdEndGpuTimestampQuery(cmd, pGpuProfiler);
		}

		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);

		BufferBarrier bufferBarriers[2] = {};
		bufferBarriers[0] = { pVisBufLinkedListBufferOIT, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
		bufferBarriers[1] = { pHeadIndexBufferOIT, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(cmd, 2, bufferBarriers, 0, NULL, 0, NULL);
	}

	// Render a fullscreen triangle to evaluate shading for every pixel. This render step uses the render target generated by DrawVisibilityBufferPass
	// to get the draw / triangle IDs to reconstruct and interpolate vertex attributes per pixel. This method doesn't set any vertex/index buffer because
	// the triangle positions are calculated internally using vertex_id.
	void drawVisibilityBufferShade(Cmd* cmd, uint32_t frameIdx)
	{
		RenderTarget* pDestinationRenderTarget = gAppSettings.mMsaaLevel > 1 ? pRenderTargetMSAA : pScreenRenderTarget;

		// Set load actions to clear the screen to black
		LoadActionsDesc loadActions = {};
		loadActions.mLoadActionsColor[0] = LOAD_ACTION_CLEAR;
		loadActions.mClearColorValues[0] = pDestinationRenderTarget->mClearValue;

		cmdBindRenderTargets(cmd, 1, &pDestinationRenderTarget, NULL, &loadActions, NULL, NULL, -1, -1);
		cmdSetViewport(
			cmd, 0.0f, 0.0f, (float)pDestinationRenderTarget->mWidth, (float)pDestinationRenderTarget->mHeight, 0.0f, 1.0f);
		cmdSetScissor(cmd, 0, 0, pDestinationRenderTarget->mWidth, pDestinationRenderTarget->mHeight);

		cmdBindPipeline(cmd, pPipelineVisibilityBufferShadeSrgb[0]);
		cmdBindDescriptorSet(cmd, 0, pDescriptorSetVBShade[0]);
		cmdBindDescriptorSet(cmd, frameIdx * 2 + (uint32_t)(!gAppSettings.mFilterTriangles), pDescriptorSetVBShade[1]);
		// A single triangle is rendered without specifying a vertex buffer (triangle positions are calculated internally using vertex_id)
		cmdDraw(cmd, 3, 0);

		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);

		BufferBarrier bufferBarriers[2] = {
			{ pVisBufLinkedListBufferOIT, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
			{ pHeadIndexBufferOIT, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS }
		};
		cmdResourceBarrier(cmd, 2, bufferBarriers, 0, NULL, 0, NULL);
	}

	// Render the scene to perform the Deferred geometry pass. In this pass the (filtered) scene geometry is rendered
	// into a gBuffer, containing per-pixel geometric information such as normals, textures or depth. This information
	// will be used later to calculate per pixel color in the shading pass.
	void drawDeferredPass(Cmd* cmd, ProfileToken pGpuProfiler, uint32_t frameIdx)
	{
		// Render target is cleared to (1,1,1,1) because (0,0,0,0) represents the first triangle of the first draw batch
		LoadActionsDesc loadActions = {};
		for (uint32_t i = 0; i < DEFERRED_RT_COUNT; ++i)
		{
			loadActions.mLoadActionsColor[i] = LOAD_ACTION_CLEAR;
			loadActions.mClearColorValues[i] = pRenderTargetDeferredPass[i]->mClearValue;
		}
		loadActions.mLoadActionDepth = LOAD_ACTION_CLEAR;
		loadActions.mClearDepth = pDepthBuffer->mClearValue;

		/************************************************************************/
		// Clear OIT Head Index Texture
		/************************************************************************/

		cmdBindRenderTargets(cmd, 0, NULL, pDepthBuffer, &loadActions, NULL, NULL, -1, -1);
		cmdSetViewport(cmd, 0.0f, 0.0f, (float)pRenderTargetVBPass->mWidth, (float)pRenderTargetVBPass->mHeight, 0.0f, 1.0f);
		cmdSetScissor(cmd, 0, 0, pRenderTargetVBPass->mWidth, pRenderTargetVBPass->mHeight);

		cmdBeginGpuTimestampQuery(cmd, pGpuProfiler, "Clear OIT Head Index");

		// A single triangle is rendered without specifying a vertex buffer (triangle positions are calculated internally using vertex_id)
		cmdBindPipeline(cmd, pPipelineClearHeadIndexOIT);
		cmdBindDescriptorSet(cmd, 0, pDescriptorSetClearHeadIndexOIT[0]);
		cmdBindDescriptorSet(cmd, frameIdx, pDescriptorSetClearHeadIndexOIT[1]);
		cmdDraw(cmd, 3, 0);

		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);

		cmdEndGpuTimestampQuery(cmd, pGpuProfiler);

		BufferBarrier bufferBarrier = { pHeadIndexBufferOIT, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(cmd, 1, &bufferBarrier, 0, NULL, 0, NULL);

		/************************************************************************/
		// Deferred Shading Pass
		/************************************************************************/

		// Start render pass and apply load actions
		cmdBindRenderTargets(cmd, DEFERRED_RT_COUNT, pRenderTargetDeferredPass, pDepthBuffer, &loadActions, NULL, NULL, -1, -1);
		cmdSetViewport(
			cmd, 0.0f, 0.0f, (float)pRenderTargetDeferredPass[0]->mWidth, (float)pRenderTargetDeferredPass[0]->mHeight, 0.0f,
			1.0f);
		cmdSetScissor(cmd, 0, 0, pRenderTargetDeferredPass[0]->mWidth, pRenderTargetDeferredPass[0]->mHeight);

		Buffer* pIndexBuffer = gAppSettings.mFilterTriangles ? pVisibilityBuffer->ppFilteredIndexBuffer[frameIdx * NUM_CULLING_VIEWPORTS + VIEW_CAMERA] : pGeometryBuffer->mIndex.pBuffer;
		cmdBindIndexBuffer(cmd, pIndexBuffer, INDEX_TYPE_UINT32, 0);

		const char* profileNames[NUM_GEOMETRY_SETS] = { "DP Opaque", "DP Alpha", "DP Transparent" };

		for (uint32_t i = 0; i < NUM_GEOMETRY_SETS; ++i)
		{
			if (i == GEOMSET_ALPHA_BLEND)
			{
				cmdBindRenderTargets(cmd, 0, NULL, pDepthBufferOIT, &loadActions, NULL, NULL, -1, -1);
				cmdSetViewport(cmd, 0.0f, 0.0f, (float)pRenderTargetDeferredPass[0]->mWidth, (float)pRenderTargetDeferredPass[0]->mHeight, 0.0f, 1.0f);
				cmdSetScissor(cmd, 0, 0, pRenderTargetDeferredPass[0]->mWidth, pRenderTargetDeferredPass[0]->mHeight);
			}

			cmdBeginGpuTimestampQuery(cmd, pGpuProfiler, profileNames[i]);

			cmdBindPipeline(cmd, pPipelineDeferredPass[i]);

			Buffer* pVertexBuffers[] = {
				GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_POSITION),
				GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_TEXCOORD0),
				GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_NORMAL),
				GET_GEOMETRY_VERTEX_BUFFER(SEMANTIC_TANGENT),
			};
			cmdBindVertexBuffer(cmd, 4, pVertexBuffers, pSanMiguelGeometry->mVertexStrides, NULL);
			cmdBindDescriptorSet(cmd, 0, pDescriptorSetDeferredPass[0]);

			cmdBindDescriptorSet(cmd, frameIdx * 2 + (uint32_t)(!gAppSettings.mFilterTriangles), pDescriptorSetDeferredPass[1]);
			uint64_t indirectBufferByteOffset = (gAppSettings.mFilterTriangles ? GET_INDIRECT_DRAW_ELEM_INDEX(VIEW_CAMERA, i, 0) : GET_INDIRECT_DRAW_ELEM_INDEX(0, i, 0)) * sizeof(uint32_t);
			uint64_t indirectBufferCounterByteOffset = indirectBufferByteOffset + DRAW_COUNTER_SLOT_OFFSET_IN_BYTES;
			Buffer* pIndirectBuffer = gAppSettings.mFilterTriangles ? pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[frameIdx]
				: pIndirectDrawArgumentsBufferAll;
			cmdExecuteIndirect(
				cmd, pCmdSignatureDeferredPass, gPerFrame[frameIdx].gDrawCount[i], pIndirectBuffer, indirectBufferByteOffset, pIndirectBuffer,
				indirectBufferCounterByteOffset);
			cmdEndGpuTimestampQuery(cmd, pGpuProfiler);
		}

		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);

		BufferBarrier bufferBarriers[2] = {};
		bufferBarriers[0] = { pDeferredLinkedListBufferOIT, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
		bufferBarriers[1] = { pHeadIndexBufferOIT, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(cmd, 2, bufferBarriers, 0, NULL, 0, NULL);
	}

	// Render a fullscreen triangle to evaluate shading for every pixel. This render step uses the render target generated by DrawDeferredPass
	// to get per pixel geometry data to calculate the final color.
	void drawDeferredShade(Cmd* cmd, uint32_t frameIdx)
	{
		RenderTarget* pDestinationRenderTarget = gAppSettings.mMsaaLevel > 1 ? pRenderTargetMSAA : pScreenRenderTarget;

		// Set load actions to clear the screen to black
		LoadActionsDesc loadActions = {};
		loadActions.mLoadActionsColor[0] = LOAD_ACTION_CLEAR;
		loadActions.mClearColorValues[0] = pDestinationRenderTarget->mClearValue;

		cmdBindRenderTargets(cmd, 1, &pDestinationRenderTarget, NULL, &loadActions, NULL, NULL, -1, -1);
		cmdSetViewport(
			cmd, 0.0f, 0.0f, (float)pDestinationRenderTarget->mWidth, (float)pDestinationRenderTarget->mHeight, 0.0f, 1.0f);
		cmdSetScissor(cmd, 0, 0, pDestinationRenderTarget->mWidth, pDestinationRenderTarget->mHeight);

		cmdBindPipeline(cmd, pPipelineDeferredShadeSrgb[0]);
		cmdBindDescriptorSet(cmd, 0, pDescriptorSetDeferredShade[0]);
		cmdBindDescriptorSet(cmd, frameIdx, pDescriptorSetDeferredShade[1]);
		// A single triangle is rendered without specifying a vertex buffer (triangle positions are calculated internally using vertex_id)
		cmdDraw(cmd, 3, 0);

		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);

		BufferBarrier bufferBarriers[2] = {
			{ pDeferredLinkedListBufferOIT, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
			{ pHeadIndexBufferOIT, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS }
		};
		cmdResourceBarrier(cmd, 2, bufferBarriers, 0, NULL, 0, NULL);
	}

	// Render light geometry on the screen to evaluate lighting at those points.
	void drawDeferredShadePointLights(Cmd* cmd, uint32_t frameIdx)
	{
		RenderTarget* pDestinationRenderTarget = gAppSettings.mMsaaLevel > 1 ? pRenderTargetMSAA : pScreenRenderTarget;

		cmdBindRenderTargets(cmd, 1, &pDestinationRenderTarget, NULL, NULL, NULL, NULL, -1, -1);
		cmdSetViewport(
			cmd, 0.0f, 0.0f, (float)pDestinationRenderTarget->mWidth, (float)pDestinationRenderTarget->mHeight, 0.0f, 1.0f);
		cmdSetScissor(cmd, 0, 0, pDestinationRenderTarget->mWidth, pDestinationRenderTarget->mHeight);

		const uint32_t stride = sizeof(float) * 4;
		cmdBindPipeline(cmd, pPipelineDeferredShadePointLightSrgb);
		cmdBindDescriptorSet(cmd, 0, pDescriptorSetDeferredShadePointLight[0]);
		cmdBindDescriptorSet(cmd, frameIdx, pDescriptorSetDeferredShadePointLight[1]);
		cmdBindVertexBuffer(cmd, 1, &pVertexBufferCube, &stride, NULL);
		cmdBindIndexBuffer(cmd, pIndexBufferCube, INDEX_TYPE_UINT16, 0);
		cmdDrawIndexedInstanced(cmd, 36, 0, LIGHT_COUNT, 0, 0);

		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);
	}

	void resolveMSAA(Cmd* cmd, RenderTarget* msaaRT, RenderTarget* destRT)
	{
		// transition world render target to be used as input texture in post process pass
		RenderTargetBarrier barrier = { msaaRT, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
		cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 1, &barrier);

		// Set load actions to clear the screen to black
		LoadActionsDesc loadActions = {};
		loadActions.mLoadActionsColor[0] = LOAD_ACTION_CLEAR;
		loadActions.mClearColorValues[0] = destRT->mClearValue;

		cmdBindRenderTargets(cmd, 1, &destRT, NULL, &loadActions, NULL, NULL, -1, -1);
		cmdBindPipeline(cmd, pPipelineResolve);
		cmdBindDescriptorSet(cmd, 0, pDescriptorSetResolve);
		cmdDraw(cmd, 3, 0);

		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);
	}

	void resolveGodrayMSAA(Cmd* cmd, RenderTarget* msaaRT, RenderTarget* destRT)
	{
		// Set load actions to clear the screen to black
		LoadActionsDesc loadActions = {};
		loadActions.mLoadActionsColor[0] = LOAD_ACTION_CLEAR;
		loadActions.mClearColorValues[0] = destRT->mClearValue;

		cmdBindRenderTargets(cmd, 1, &destRT, NULL, &loadActions, NULL, NULL, -1, -1);
		cmdSetViewport(cmd, 0.0f, 0.0f, (float)msaaRT->mWidth, (float)msaaRT->mHeight, 0.0f, 1.0f);
		cmdSetScissor(cmd, 0, 0, msaaRT->mWidth, msaaRT->mHeight);
		cmdBindPipeline(cmd, pPipelineGodrayResolve);
		cmdBindDescriptorSet(cmd, 1, pDescriptorSetResolve);
		cmdDraw(cmd, 3, 0);

		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);
	}

	// Executes a compute shader to clear (reset) the the light clusters on the GPU
	void clearLightClusters(Cmd* cmd, uint32_t frameIdx)
	{
		cmdBindPipeline(cmd, pPipelineClearLightClusters);
		cmdBindDescriptorSet(cmd, 0, pDescriptorSetLightClusters[0]);
		cmdBindDescriptorSet(cmd, frameIdx, pDescriptorSetLightClusters[1]);
		cmdDispatch(cmd, 1, 1, 1);
	}

	// Executes a compute shader that computes the light clusters on the GPU
	void computeLightClusters(Cmd* cmd, uint32_t frameIdx)
	{
		cmdBindPipeline(cmd, pPipelineClusterLights);
		cmdBindDescriptorSet(cmd, 0, pDescriptorSetLightClusters[0]);
		cmdBindDescriptorSet(cmd, frameIdx, pDescriptorSetLightClusters[1]);
		cmdDispatch(cmd, LIGHT_COUNT, 1, 1);
	}

	// This is the main scene rendering function. It shows the different steps / rendering passes.
	void drawScene(Cmd* cmd, uint32_t frameIdx)
	{
		cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Shadow Pass");

		if (gAppSettings.mRenderMode == RENDERMODE_VISBUFF)
		{
			RenderTargetBarrier rtBarriers[] = {
					{ pRenderTargetVBPass, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
					{ pRenderTargetShadow, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE },
			};
			cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 2, rtBarriers);
		}
		else if (gAppSettings.mRenderMode == RENDERMODE_DEFERRED)
		{
			RenderTargetBarrier rtBarriers[] = {
				{ pRenderTargetDeferredPass[DEFERRED_RT_ALBEDO], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
				{ pRenderTargetDeferredPass[DEFERRED_RT_NORMAL], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
				{ pRenderTargetDeferredPass[DEFERRED_RT_SPECULAR], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
				{ pRenderTargetDeferredPass[DEFERRED_RT_SIMULATION], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
				{ pRenderTargetShadow, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE },
			};
			cmdResourceBarrier(cmd, 0, NULL, 0, NULL, DEFERRED_RT_COUNT + 1, rtBarriers);
		}

		drawShadowMapPass(cmd, gGraphicsProfileToken, frameIdx);
		cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);

		BufferBarrier oitGeomCountBarrier = { pGeometryCountBufferOIT, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(cmd, 1, &oitGeomCountBarrier, 0, NULL, 0, NULL);

		if (gAppSettings.mRenderMode == RENDERMODE_VISBUFF)
		{
			cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "VB Filling Pass");
			drawVisibilityBufferPass(cmd, gGraphicsProfileToken, frameIdx);
			RenderTargetBarrier barriers[] = {
				{ pRenderTargetVBPass, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE },
				{ pRenderTargetShadow, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_PIXEL_SHADER_RESOURCE },
				{ pDepthBuffer, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE },
				{ pDepthBufferOIT, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE },
			};
			cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 4, barriers);
			cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);

			cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "VB Shading Pass");

			drawVisibilityBufferShade(cmd, frameIdx);

			cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
		}
		else if (gAppSettings.mRenderMode == RENDERMODE_DEFERRED)
		{
			cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "GBuffer Pass");
			drawDeferredPass(cmd, gGraphicsProfileToken, frameIdx);
			cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);

			RenderTargetBarrier barriers[] = {
				{ pRenderTargetDeferredPass[DEFERRED_RT_ALBEDO], RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_SHADER_RESOURCE },
				{ pRenderTargetDeferredPass[DEFERRED_RT_NORMAL], RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_SHADER_RESOURCE },
				{ pRenderTargetDeferredPass[DEFERRED_RT_SPECULAR], RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_SHADER_RESOURCE },
				{ pRenderTargetDeferredPass[DEFERRED_RT_SIMULATION], RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_SHADER_RESOURCE },
				{ pRenderTargetShadow, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_PIXEL_SHADER_RESOURCE },
				{ pDepthBuffer, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE },
				{ pDepthBufferOIT, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE },
			};
			cmdResourceBarrier(cmd, 0, NULL, 0, NULL, DEFERRED_RT_COUNT + 3, barriers);

			cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Shading Pass");

			drawDeferredShade(cmd, frameIdx);

			if (gAppSettings.mRenderLocalLights)
			{
				drawDeferredShadePointLights(cmd, frameIdx);
			}

			cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
		}
	}

	void drawSkybox(Cmd* cmd, int frameIdx)
	{
		cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Draw Skybox");

		RenderTargetBarrier barrier[] = {
			{ pDepthBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE },
		};
		cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 1, barrier);

		RenderTarget* pDestinationRenderTarget = gAppSettings.mMsaaLevel > 1 ? pRenderTargetMSAA : pScreenRenderTarget;
		LoadActionsDesc loadActions = {};
		loadActions.mLoadActionsColor[0] = LOAD_ACTION_LOAD;
		loadActions.mLoadActionDepth = LOAD_ACTION_LOAD;
		cmdBindRenderTargets(cmd, 1, &pDestinationRenderTarget, pDepthBuffer, &loadActions, NULL, NULL, -1, -1);
		cmdSetViewport(cmd, 0.0f, 0.0f, (float)pDestinationRenderTarget->mWidth, (float)pDestinationRenderTarget->mHeight, 0.0f, 1.0f);
		cmdSetScissor(cmd, 0, 0, pDestinationRenderTarget->mWidth, pDestinationRenderTarget->mHeight);

		// Draw the skybox
		cmdBindPipeline(cmd, pPipelineSkyboxTri);
		cmdBindDescriptorSet(cmd, frameIdx, pDescriptorSetSkyboxTri);
		cmdDraw(cmd, 3, 0);

		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);

		barrier[0] = { pDepthBuffer, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 1, barrier);

		cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);

	}

	void drawGodray(Cmd* cmd, uint frameIdx)
	{
		RenderTargetBarrier barrier[] = {
			{ pScreenRenderTarget, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE },
			{ pDepthBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE },
			{ pDepthBufferOIT, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE },
			{ pRenderTargetSun, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
		};
		cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 4, barrier);

		cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "God ray");

		LoadActionsDesc loadActions = {};
		loadActions.mLoadActionsColor[0] = LOAD_ACTION_CLEAR;
		loadActions.mClearColorValues[0] = pRenderTargetSun->mClearValue;
		loadActions.mLoadActionDepth = LOAD_ACTION_LOAD;

		cmdBindRenderTargets(cmd, 1, &pRenderTargetSun, pDepthBuffer, &loadActions, NULL, NULL, -1, -1);
		cmdSetViewport(cmd, 0.0f, 0.0f, (float)pRenderTargetSun->mWidth, (float)pRenderTargetSun->mHeight, 0.0f, 1.0f);
		cmdSetScissor(cmd, 0, 0, pRenderTargetSun->mWidth, pRenderTargetSun->mHeight);

		cmdBindPipeline(cmd, pPipelineSunPass);
		cmdBindDescriptorSet(cmd, frameIdx, pDescriptorSetSunPass);
		cmdBindVertexBuffer(cmd, 1, &pSun->pVertexBuffers[0], pSun->mVertexStrides, NULL);
		cmdBindIndexBuffer(cmd, pSun->pIndexBuffer, pSun->mIndexType, 0);

		cmdDrawIndexed(cmd, pSun->mIndexCount, 0, 0);

		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);

		if (gAppSettings.mMsaaLevel > 1)
		{
			RenderTargetBarrier barrier2[] = {
				{ pRenderTargetSun, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE },
				{ pDepthBuffer, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE },
				{ pDepthBufferOIT, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE },
				{ pRenderTargetGodRay[0], RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
				{ pRenderTargetSunResolved, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
			};
			cmdResourceBarrier(cmd, 0, NULL, 0, NULL, sizeof(barrier2) / sizeof(barrier2[0]), barrier2);
		}
		else
		{
			RenderTargetBarrier barrier2[] = {
				{ pRenderTargetSun, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE },
				{ pDepthBuffer, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE },
				{ pDepthBufferOIT, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE },
				{ pRenderTargetGodRay[0], RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
			};
			cmdResourceBarrier(cmd, 0, NULL, 0, NULL, sizeof(barrier2) / sizeof(barrier2[0]), barrier2);
		}

		if (gAppSettings.mMsaaLevel > 1)
		{
			// Pixel Puzzle needs the unresolved MSAA texture
			cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "GR Resolve Pass");
			resolveGodrayMSAA(cmd, pRenderTargetSun, pRenderTargetSunResolved);
			RenderTargetBarrier barrier33[] = { { pRenderTargetSunResolved, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE } };
			cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 1, barrier33);
			cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
		}

		loadActions.mLoadActionsColor[0] = LOAD_ACTION_CLEAR;
		loadActions.mClearColorValues[0] = pRenderTargetGodRay[0]->mClearValue;

		cmdBindRenderTargets(cmd, 1, &pRenderTargetGodRay[0], NULL, &loadActions, NULL, NULL, -1, -1);
		cmdSetViewport(cmd, 0.0f, 0.0f, (float)pRenderTargetGodRay[0]->mWidth, (float)pRenderTargetGodRay[0]->mHeight, 0.0f, 1.0f);
		cmdSetScissor(cmd, 0, 0, pRenderTargetGodRay[0]->mWidth, pRenderTargetGodRay[0]->mHeight);

		cmdBindPipeline(cmd, pPipelineGodRayPass);
		cmdBindPushConstants(cmd, pRootSigGodRayPass, gGodRayRootConstantIndex, &gPerFrame[frameIdx].gGodrayInfo);
		cmdBindDescriptorSet(cmd, 0, pDescriptorSetGodRayPass);
		cmdDraw(cmd, 3, 0);

		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);

		RenderTargetBarrier barrier3[] = { { pRenderTargetGodRay[0], RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE } };
		cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 1, barrier3);

		for (uint loop = 0; loop < gAppSettings.gGodrayInteration - 1; loop++)
		{
			RenderTargetBarrier barrier2[] = { { pRenderTargetGodRay[!(loop & 0x1)], RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET } };
			cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 1, barrier2);

			//LoadActionsDesc loadActions = {};
			loadActions.mLoadActionsColor[0] = LOAD_ACTION_CLEAR;
			loadActions.mClearColorValues[0] = pRenderTargetGodRay[!(loop & 0x1)]->mClearValue;

			cmdBindRenderTargets(cmd, 1, &pRenderTargetGodRay[!(loop & 0x1)], NULL, &loadActions, NULL, NULL, -1, -1);
			cmdSetViewport(
				cmd, 0.0f, 0.0f, (float)pRenderTargetGodRay[!(loop & 0x1)]->mWidth, (float)pRenderTargetGodRay[!(loop & 0x1)]->mHeight, 0.0f, 1.0f);
			cmdSetScissor(cmd, 0, 0, pRenderTargetGodRay[!(loop & 0x1)]->mWidth, pRenderTargetGodRay[!(loop & 0x1)]->mHeight);

#if defined(METAL) || defined(ORBIS) || defined(PROSPERO)
			cmdBindPipeline(cmd, pPipelineGodRayPass);
#if defined(METAL)
			cmdBindPushConstants(cmd, pRootSigGodRayPass, gGodRayRootConstantIndex, &gPerFrame[frameIdx].gGodrayInfo);
#endif
#endif
			cmdBindDescriptorSet(cmd, 1 + (loop & 0x1), pDescriptorSetGodRayPass);
			cmdDraw(cmd, 3, 0);

			cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);

			RenderTargetBarrier barrier3[] = { { pRenderTargetGodRay[!(loop & 0x1)], RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE } };
			cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 1, barrier3);
		}

		cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
	}

	void drawColorconversion(Cmd* cmd)
	{
		cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Curve Conversion");

		// Transfer our render target to a render target state
		RenderTargetBarrier barrierCurveConversion[] = {
			{ pCurveConversionRenderTarget, RESOURCE_STATE_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET }
		};
		cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 1, barrierCurveConversion);

		LoadActionsDesc loadAction = {};
		loadAction.mLoadActionsColor[0] = LOAD_ACTION_LOAD;
		cmdBindRenderTargets(cmd, 1, &pCurveConversionRenderTarget, NULL, &loadAction, NULL, NULL, -1, -1);

		//CurveConversion
		cmdSetViewport(
			cmd, 0.0f, 0.0f, (float)pCurveConversionRenderTarget->mWidth, (float)pCurveConversionRenderTarget->mHeight, 0.0f,
			1.0f);
		cmdSetScissor(cmd, 0, 0, pCurveConversionRenderTarget->mWidth, pCurveConversionRenderTarget->mHeight);

		cmdBindPipeline(cmd, pPipelineCurveConversionPass);
		cmdBindDescriptorSet(cmd, !(gAppSettings.gGodrayInteration & 0x1), pDescriptorSetCurveConversionPass);
		cmdDraw(cmd, 3, 0);
		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);

		pScreenRenderTarget = pCurveConversionRenderTarget;

		cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
	}

	void presentImage(Cmd* const cmd, RenderTarget* pSrc, RenderTarget* pDstCol)
	{
		cmdBeginGpuTimestampQuery(cmd, gGraphicsProfileToken, "Present Image");

		RenderTargetBarrier barrier[] = {
			{ pSrc, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PIXEL_SHADER_RESOURCE },
			{ pDstCol, RESOURCE_STATE_PRESENT, RESOURCE_STATE_RENDER_TARGET }
		};

		cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 2, barrier);

		cmdBindRenderTargets(cmd, 1, &pDstCol, NULL, NULL, NULL, NULL, -1, -1);
		cmdSetViewport(cmd, 0.0f, 0.0f, (float)pDstCol->mWidth, (float)pDstCol->mHeight, 0.0f, 1.0f);
		cmdSetScissor(cmd, 0, 0, pDstCol->mWidth, pDstCol->mHeight);

		cmdBindPipeline(cmd, pPipelinePresentPass);
		cmdBindPushConstants(cmd, pRootSigPresentPass, gSCurveRootConstantIndex, &gSCurveInfomation);
		cmdBindDescriptorSet(cmd, gAppSettings.mEnableGodray ? 1 : 0, pDescriptorSetPresentPass);
		cmdDraw(cmd, 3, 0);
		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);

		RenderTargetBarrier barrierPresent = { pDstCol, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PRESENT };
		cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 1, &barrierPresent);

		cmdEndGpuTimestampQuery(cmd, gGraphicsProfileToken);
	}

	// Draw GUI / 2D elements
    void drawGUI(Cmd* cmd, uint32_t frameIdx)
    {
        UNREF_PARAM(frameIdx);

		LoadActionsDesc loadAction = {};
		loadAction.mLoadActionsColor[0] = LOAD_ACTION_LOAD;
        cmdBindRenderTargets(cmd, 1, &pScreenRenderTarget, NULL, &loadAction, NULL, NULL, -1, -1);

		gFrameTimeDraw.mFontColor = 0xff00ffff;
		gFrameTimeDraw.mFontSize = 18.0f;
		gFrameTimeDraw.mFontID = gFontID;
        cmdDrawCpuProfile(cmd, float2(8.0f, 15.0f), &gFrameTimeDraw);
        if (gAppSettings.mAsyncCompute)
        {
            if ((gAppSettings.mFilterTriangles && !gAppSettings.mHoldFilteredResults) || gAppSettings.mUpdateSimulation)
            {
                cmdDrawGpuProfile(cmd, float2(8.0f, 100.0f), gComputeProfileToken, &gFrameTimeDraw);
                cmdDrawGpuProfile(cmd, float2(8.0f, 425.0f), gGraphicsProfileToken, &gFrameTimeDraw);
            }
            else
            {
                cmdDrawGpuProfile(cmd, float2(8.0f, 100.0f), gGraphicsProfileToken, &gFrameTimeDraw);
            }
        }
        else
        {
            cmdDrawGpuProfile(cmd, float2(8.0f, 100.0f), gGraphicsProfileToken, &gFrameTimeDraw);
        }

        cmdDrawUserInterface(cmd);

        cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);
    }
};

DEFINE_APPLICATION_MAIN(VisibilityBufferOIT)
