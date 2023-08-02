/*
 * Copyright (c) 2018 Kostas Anagnostou (https://twitter.com/KostasAAA).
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

#define _USE_MATH_DEFINES

// Unit Test for testing Hybrid Raytracing
// based on https://interplayoflight.wordpress.com/2018/07/04/hybrid-raytraced-shadows-and-reflections/

//Interfaces
#include "../../../../Common_3/Application/Interfaces/ICameraController.h"
#include "../../../../Common_3/Utilities/Interfaces/ILog.h"
#include "../../../../Common_3/Utilities/Interfaces/IFileSystem.h"
#include "../../../../Common_3/Utilities/Interfaces/ITime.h"
#include "../../../../Common_3/Application/Interfaces/IProfiler.h"
#include "../../../../Common_3/Game/Interfaces/IScripting.h"
#include "../../../../Common_3/Application/Interfaces/IInput.h"
#include "../../../../Common_3/Application/Interfaces/IFont.h"
#include "../../../../Common_3/Application/Interfaces/IApp.h"
#include "../../../../Common_3/Application/Interfaces/IScreenshot.h"


#include "../../../../Common_3/Graphics/Interfaces/IGraphics.h"
#include "../../../../Common_3/Resources/ResourceLoader/Interfaces/IResourceLoader.h"
#include "../../../../Common_3/Utilities/RingBuffer.h"

//Math
#include "../../../../Common_3/Utilities/Math/MathTypes.h"

//ui
#include "../../../../Common_3/Application/Interfaces/IUI.h"

#include "../../../../Common_3/Renderer/Interfaces/IVisibilityBuffer.h"

#include "../../../../Common_3/Utilities/Interfaces/IMemory.h"

#define NO_FSL_DEFINITIONS
#include "Shaders/FSL/Shader_Defs.h.fsl"

#define MESH_COUNT 1

Timer      gAccumTimer;

#define FOREACH_SETTING(X) \
	X(BindlessSupported , 1) \
	X(MSAASampleCount, 2) \
	X(AddGeometryPassThrough, 0)

#define GENERATE_ENUM(x,y) x,
#define GENERATE_STRING(x,y) #x,
#define GENERATE_STRUCT(x, y) uint32_t m##x;
#define GENERATE_VALUE(x, y) y,
#define INIT_STRUCT(s) s = { FOREACH_SETTING(GENERATE_VALUE) }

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

struct AABBox
{
	vec3  MinBounds;
	vec3  MaxBounds;
	vec3  Centre;
	vec3  Vertex0;
	vec3  Vertex1;
	vec3  Vertex2;
	int   InstanceID;
	float SurfaceAreaLeft;
	float SurfaceAreaRight;

	AABBox()
	{
		MinBounds = vec3(FLT_MAX);
		MaxBounds = vec3(-FLT_MAX);
		InstanceID = 0;
		SurfaceAreaLeft = 0.0f;
		SurfaceAreaRight = 0.0f;
	}

	void Expand(vec3& point)
	{
		MinBounds = min(MinBounds, point);
		MaxBounds = max(MaxBounds, point);

		Centre = 0.5f * (MaxBounds + MinBounds);
	}

	void Expand(AABBox& aabox)
	{
		Expand(aabox.MinBounds);
		Expand(aabox.MaxBounds);
	}
};

struct BVHNodeBBox
{
	float4 MinBounds;    // OffsetToNextNode in w component
	float4 MaxBounds;
};

struct BVHLeafBBox
{
	float4 Vertex0;    // OffsetToNextNode in w component
	float4 Vertex1MinusVertex0;
	float4 Vertex2MinusVertex0;
};

struct BVHNode
{
	float    SplitCost;
	AABBox   BoundingBox;
	BVHNode* Left;
	BVHNode* Right;
};

// #NOTE: Two sets of resources (one in flight and one being used on CPU)
const uint32_t gDataBufferCount = 2;

/************************************************************************/
// Clear buffers pipeline
/************************************************************************/
Shader* pShaderClearBuffers = NULL;
Pipeline* pPipelineClearBuffers = NULL;
RootSignature* pRootSignatureClearBuffers = NULL;
DescriptorSet* pDescriptorSetClearBuffers = NULL;
/************************************************************************/
// Triangle filtering pipeline
/************************************************************************/
Shader* pShaderTriangleFiltering = NULL;
Pipeline* pPipelineTriangleFiltering = NULL;
RootSignature* pRootSignatureTriangleFiltering = NULL;
DescriptorSet* pDescriptorSetTriangleFiltering[2] = { NULL };
/************************************************************************/
// Batch compaction pipeline
/************************************************************************/
Shader* pShaderBatchCompaction = NULL;
Pipeline* pPipelineBatchCompaction = NULL;
RootSignature* pRootSignatureBatchCompaction = NULL;
DescriptorSet* pDescriptorSetBatchCompaction = NULL;
/************************************************************************/
// VB pass pipeline
/************************************************************************/
Shader* pShaderVBPass = NULL;
Pipeline* pPipelineVBPass = NULL;
RootSignature* pRootSignatureVBPass = NULL;
DescriptorSet* pDescriptorSetVBPass = NULL;

enum Enum
{
	Lighting,
	Composite,
	RaytracedShadows,
	//RaytractedReflections,
	CopyToBackbuffer,
	RenderPassCount
};

Shader* pShader[RenderPassCount];

RootSignature* pRootSignature;
RootSignature* pRootSignatureComp;

CommandSignature* pCmdSignatureVBPass = NULL;

uint32_t gMapIDRootConstantIndex = 0;

DescriptorSet* pDescriptorSetNonFreq;
DescriptorSet* pDescriptorSetCompNonFreq;
DescriptorSet* pDescriptorSetCompFreq;

Pipeline* pPipeline[RenderPassCount];

Buffer* pShadowpassUniformBuffer[gDataBufferCount];
Buffer* pLightpassUniformBuffer[gDataBufferCount];

Buffer* pBufferMeshTransforms[MESH_COUNT][gDataBufferCount] = { {NULL} };
Buffer* pBufferVBConstants[gDataBufferCount] = { NULL };
Buffer* pBufferCameraUniform[gDataBufferCount] = { NULL };

Buffer* pBufferMeshConstants = NULL;

/************************************************************************/
// Bindless texture array
/************************************************************************/
Texture** gDiffuseMapsStorage = NULL;

RenderTarget* pRenderTargetVBPass = { NULL };
RenderTarget* pRenderTargetDepth = NULL;

enum Textures
{
	Texture_Lighting,
	Texture_RaytracedShadows,
	Texture_Composite,
	TextureCount
};

Texture*	pTextures[TextureCount] = { NULL };

PerFrameVBConstants gVBConstants[gDataBufferCount] = {};

struct MeshInfoUniformBlock
{
	CameraMatrix mWorldViewProjMat;
	mat4 mWorldMat;

	CullingViewPort cullingViewports[2];

	MeshInfoUniformBlock() :
		cullingViewports()
	{
		mWorldViewProjMat = CameraMatrix::identity();
		mWorldMat = mat4::identity();
	}
};

typedef struct CameraUniform
{
	mat4  mView;
	CameraMatrix  mProject;
	CameraMatrix  mViewProject;
	mat4  mInvView;
	CameraMatrix  mInvProj;
	CameraMatrix  mInvViewProject;
	vec4  mCameraPos;
	float mNear;
	float mFarNearDiff;
	float mFarNear;
	float paddingForAlignment0;
	vec2 mTwoOverRes;
	float _pad1;
	float _pad2;
	vec2 mWindowSize;
	float _pad3;
	float _pad4;
	vec4 mDeviceZToWorldZ;
} CameraUniform;

// Per pass data
struct DefaultpassUniformBuffer
{
	vec4 mRTSize;
};

struct PerFrameData
{
	// Stores the camera/eye position in object space for cluster culling
	vec3     gEyeObjectSpace[NUM_CULLING_VIEWPORTS] = {};
	uint32_t gDrawCount = 0;
};

struct ShadowpassUniformBuffer
{
	vec4 mRTSize;
	vec4 mLightDir;
};

struct LightpassUniformBuffer
{
	vec4 mRTSize;
	vec4 mLightDir;
};

// Have a uniform for object data
struct UniformObjData
{
	mat4  mWorldMat;
	float mRoughness = 0.04f;
	float mMetallic = 0.0f;
	int   pbrMaterials = -1;
	int32_t : 32; // padding
};

struct PropData
{
	mat4                        WorldMatrix;
	Geometry* Geom;
	GeometryData* GeomData;
	Buffer* pConstantBuffer;
};

FilterContainer* pFilterContainers = NULL;
uint32_t      gMeshCount = 0;
uint32_t      gMaterialCount = 0;

Renderer* pRenderer = NULL;
Queue* pGraphicsQueue = NULL;
GpuCmdRing gGraphicsCmdRing = {};

VisibilityBuffer* pVisibilityBuffer = NULL;

Sampler* pSamplerPointClamp = NULL;
Sampler* pSamplerLinearWrap = NULL;
Sampler* pSamplerTrilinearAniso = NULL;
Sampler* pSamplerMiplessLinear = NULL;

Semaphore* pImageAcquiredSemaphore = NULL;
SwapChain* pSwapChain = NULL;

Buffer* BVHBoundingBoxesBuffer;

//The render passes used in the demo
//RenderPassMap            RenderPasses;
PerFrameData             gPerFrameData[gDataBufferCount] = {};
ShadowpassUniformBuffer  gShadowPassUniformData;
LightpassUniformBuffer   gLightPassUniformData;
DefaultpassUniformBuffer gDefaultPassUniformData;
CameraUniform            gCameraUniformData;

uint32_t gFrameIndex = 0;

MeshInfoUniformBlock   gMeshInfoUniformData[MESH_COUNT][gDataBufferCount];

UIComponent* pGuiWindow = NULL;

ICameraController* pCameraController = NULL;

float gLightRotationX = 0.0f;
float gLightRotationZ = 0.0f;

uint32_t gMaterialIds[] =
{
	0, 3, 1, 4, 5, 6, 7, 8, 6, 9, 7, 6, 10, 5, 7, 5, 6,
	7, 6, 7, 6, 7, 6, 7, 6, 7, 6, 7, 6, 7, 6, 7, 6, 7,
	6, 5, 6, 5, 11, 5, 11, 5, 11, 5, 10, 5, 9, 8, 6, 12,
	2, 5, 13, 0, 14, 15, 16, 14, 15, 14, 16, 15, 13, 17, 18,
	19, 18, 19, 18, 17, 19, 18, 17, 20, 21, 20, 21, 20, 21, 20,
	21, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 3, 1, 22, 23, 4, 23, 4, 5, 24, 5,
};

//Sponza
const char* gModel_Sponza_File = "Sponza.bin";

const char* pMaterialImageFileNames[] = {
	"SponzaPBR_Textures/ao.tex",
	"SponzaPBR_Textures/ao.tex",
	"SponzaPBR_Textures/ao.tex",
	"SponzaPBR_Textures/ao.tex",
	"SponzaPBR_Textures/ao.tex",

	//common
	"SponzaPBR_Textures/ao.tex",
	"SponzaPBR_Textures/Dielectric_metallic.tex",
	"SponzaPBR_Textures/Metallic_metallic.tex",
	"SponzaPBR_Textures/gi_flag.tex",

	//Background
	"SponzaPBR_Textures/Background/Background_Albedo.tex",
	"SponzaPBR_Textures/Background/Background_Normal.tex",
	"SponzaPBR_Textures/Background/Background_Roughness.tex",

	//ChainTexture
	"SponzaPBR_Textures/ChainTexture/ChainTexture_Albedo.tex",
	"SponzaPBR_Textures/ChainTexture/ChainTexture_Metallic.tex",
	"SponzaPBR_Textures/ChainTexture/ChainTexture_Normal.tex",
	"SponzaPBR_Textures/ChainTexture/ChainTexture_Roughness.tex",

	//Lion
	"SponzaPBR_Textures/Lion/Lion_Albedo.tex",
	"SponzaPBR_Textures/Lion/Lion_Normal.tex",
	"SponzaPBR_Textures/Lion/Lion_Roughness.tex",

	//Sponza_Arch
	"SponzaPBR_Textures/Sponza_Arch/Sponza_Arch_diffuse.tex",
	"SponzaPBR_Textures/Sponza_Arch/Sponza_Arch_normal.tex",
	"SponzaPBR_Textures/Sponza_Arch/Sponza_Arch_roughness.tex",

	//Sponza_Bricks
	"SponzaPBR_Textures/Sponza_Bricks/Sponza_Bricks_a_Albedo.tex",
	"SponzaPBR_Textures/Sponza_Bricks/Sponza_Bricks_a_Normal.tex",
	"SponzaPBR_Textures/Sponza_Bricks/Sponza_Bricks_a_Roughness.tex",

	//Sponza_Ceiling
	"SponzaPBR_Textures/Sponza_Ceiling/Sponza_Ceiling_diffuse.tex",
	"SponzaPBR_Textures/Sponza_Ceiling/Sponza_Ceiling_normal.tex",
	"SponzaPBR_Textures/Sponza_Ceiling/Sponza_Ceiling_roughness.tex",

	//Sponza_Column
	"SponzaPBR_Textures/Sponza_Column/Sponza_Column_a_diffuse.tex",
	"SponzaPBR_Textures/Sponza_Column/Sponza_Column_a_normal.tex",
	"SponzaPBR_Textures/Sponza_Column/Sponza_Column_a_roughness.tex",

	"SponzaPBR_Textures/Sponza_Column/Sponza_Column_b_diffuse.tex",
	"SponzaPBR_Textures/Sponza_Column/Sponza_Column_b_normal.tex",
	"SponzaPBR_Textures/Sponza_Column/Sponza_Column_b_roughness.tex",

	"SponzaPBR_Textures/Sponza_Column/Sponza_Column_c_diffuse.tex",
	"SponzaPBR_Textures/Sponza_Column/Sponza_Column_c_normal.tex",
	"SponzaPBR_Textures/Sponza_Column/Sponza_Column_c_roughness.tex",

	//Sponza_Curtain
	"SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_Blue_diffuse.tex",
	"SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_Blue_normal.tex",

	"SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_Green_diffuse.tex",
	"SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_Green_normal.tex",

	"SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_Red_diffuse.tex",
	"SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_Red_normal.tex",

	"SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_metallic.tex",
	"SponzaPBR_Textures/Sponza_Curtain/Sponza_Curtain_roughness.tex",

	//Sponza_Details
	"SponzaPBR_Textures/Sponza_Details/Sponza_Details_diffuse.tex",
	"SponzaPBR_Textures/Sponza_Details/Sponza_Details_metallic.tex",
	"SponzaPBR_Textures/Sponza_Details/Sponza_Details_normal.tex",
	"SponzaPBR_Textures/Sponza_Details/Sponza_Details_roughness.tex",

	//Sponza_Fabric
	"SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_Blue_diffuse.tex",
	"SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_Blue_normal.tex",

	"SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_Green_diffuse.tex",
	"SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_Green_normal.tex",

	"SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_metallic.tex",
	"SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_roughness.tex",

	"SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_Red_diffuse.tex",
	"SponzaPBR_Textures/Sponza_Fabric/Sponza_Fabric_Red_normal.tex",

	//Sponza_FlagPole
	"SponzaPBR_Textures/Sponza_FlagPole/Sponza_FlagPole_diffuse.tex",
	"SponzaPBR_Textures/Sponza_FlagPole/Sponza_FlagPole_normal.tex",
	"SponzaPBR_Textures/Sponza_FlagPole/Sponza_FlagPole_roughness.tex",

	//Sponza_Floor
	"SponzaPBR_Textures/Sponza_Floor/Sponza_Floor_diffuse.tex",
	"SponzaPBR_Textures/Sponza_Floor/Sponza_Floor_normal.tex",
	"SponzaPBR_Textures/Sponza_Floor/Sponza_Floor_roughness.tex",

	//Sponza_Roof
	"SponzaPBR_Textures/Sponza_Roof/Sponza_Roof_diffuse.tex",
	"SponzaPBR_Textures/Sponza_Roof/Sponza_Roof_normal.tex",
	"SponzaPBR_Textures/Sponza_Roof/Sponza_Roof_roughness.tex",

	//Sponza_Thorn
	"SponzaPBR_Textures/Sponza_Thorn/Sponza_Thorn_diffuse.tex",
	"SponzaPBR_Textures/Sponza_Thorn/Sponza_Thorn_normal.tex",
	"SponzaPBR_Textures/Sponza_Thorn/Sponza_Thorn_roughness.tex",

	//Vase
	"SponzaPBR_Textures/Vase/Vase_diffuse.tex",
	"SponzaPBR_Textures/Vase/Vase_normal.tex",
	"SponzaPBR_Textures/Vase/Vase_roughness.tex",

	//VaseHanging
	"SponzaPBR_Textures/VaseHanging/VaseHanging_diffuse.tex",
	"SponzaPBR_Textures/VaseHanging/VaseHanging_normal.tex",
	"SponzaPBR_Textures/VaseHanging/VaseHanging_roughness.tex",

	//VasePlant
	"SponzaPBR_Textures/VasePlant/VasePlant_diffuse.tex",
	"SponzaPBR_Textures/VasePlant/VasePlant_normal.tex",
	"SponzaPBR_Textures/VasePlant/VasePlant_roughness.tex",

	//VaseRound
	"SponzaPBR_Textures/VaseRound/VaseRound_diffuse.tex",
	"SponzaPBR_Textures/VaseRound/VaseRound_normal.tex",
	"SponzaPBR_Textures/VaseRound/VaseRound_roughness.tex",

	"lion/lion_albedo.tex",
	"lion/lion_specular.tex",
	"lion/lion_normal.tex",

};

//Workaround for too many bindless textures on iOS
//we bind textures individually for each draw call.
#ifdef TARGET_IOS
const char* pTextureName[] = { "albedoMap", "normalMap", "metallicMap", "roughnessMap", "aoMap" };

#endif

PropData SponzaProp;

#include "Shaders/Shared.h"

int gSponzaTextureIndexForMaterial[26][5] = {};

AABBox gWholeSceneBBox;

FontDrawDesc gFrameTimeDraw;
uint32_t     gFontID = 0;
ProfileToken gGpuProfileToken;

uint gFrameNumber = 0;

BVHNode* gCurrentBvhNode = NULL;

void AABBListCreate(const PropData& prop, uint32_t *outAabbCount, AABBox** outAabb)
{
	//number of indices
	uint noofIndices = prop.Geom->mIndexCount;
	uint32_t* indices = (uint32_t*)prop.GeomData->pShadow->pIndices;
	float3* positions = (float3*)prop.GeomData->pShadow->pAttributes[SEMANTIC_POSITION];

	*outAabbCount = noofIndices / 3;
	AABBox* bboxData = (AABBox*)tf_malloc(sizeof(AABBox) * (*outAabbCount));

	for (uint j = 0; j < noofIndices; j += 3)
	{
		AABBox bbox;

		int index0 = indices[j + 0];
		int index1 = indices[j + 1];
		int index2 = indices[j + 2];

		bbox.Vertex0 = (prop.WorldMatrix * vec4(f3Tov3(positions[index0]), 1)).getXYZ();
		bbox.Vertex1 = (prop.WorldMatrix * vec4(f3Tov3(positions[index1]), 1)).getXYZ();
		bbox.Vertex2 = (prop.WorldMatrix * vec4(f3Tov3(positions[index2]), 1)).getXYZ();

		bbox.Expand(bbox.Vertex0);
		bbox.Expand(bbox.Vertex1);
		bbox.Expand(bbox.Vertex2);

		bbox.InstanceID = 0;

		bboxData[j / 3] = bbox;
	}

	*outAabb = bboxData;
}

void AABBListClear(AABBox* aabb)
{
	tf_free(aabb);
}

void calculateBounds(const AABBox *begin, const AABBox* end, vec3& minBounds, vec3& maxBounds)
{
	minBounds = vec3(FLT_MAX);
	maxBounds = vec3(-FLT_MAX);

	for (const AABBox* cur = begin; cur < end; ++cur)
	{
		minBounds = min(cur->MinBounds, minBounds);
		maxBounds = max(cur->MaxBounds, maxBounds);
	}
}

void sortAlongAxis(AABBox* begin, AABBox* end, int axis)
{
	if (axis == 0)
	{
		std::qsort(
		  begin,
		  end - begin,
		  sizeof(AABBox),
		  [](const void* a, const void* b)
		  {
			  const AABBox* arg1 = static_cast<const AABBox*>(a);
			  const AABBox* arg2 = static_cast<const AABBox*>(b);

			  float midPointA = arg1->Centre[0];
			  float midPointB = arg2->Centre[0];

			  if (midPointA < midPointB)
				  return -1;
			  else if (midPointA > midPointB)
				  return 1;

			  return 0;
		  });
	}
	else if (axis == 1)
	{
		std::qsort(
		  begin,
		  end - begin,
		  sizeof(AABBox),
		  [](const void* a, const void* b)
		  {
			  const AABBox* arg1 = static_cast<const AABBox*>(a);
			  const AABBox* arg2 = static_cast<const AABBox*>(b);

			  float midPointA = arg1->Centre[1];
			  float midPointB = arg2->Centre[1];

			  if (midPointA < midPointB)
				  return -1;
			  else if (midPointA > midPointB)
				  return 1;

			  return 0;
		  });
	}
	else
	{
		std::qsort(
		  begin,
		  end - begin,
		  sizeof(AABBox),
		  [](const void* a, const void* b)
		  {
			  const AABBox* arg1 = static_cast<const AABBox*>(a);
			  const AABBox* arg2 = static_cast<const AABBox*>(b);

			  float midPointA = arg1->Centre[2];
			  float midPointB = arg2->Centre[2];

			  if (midPointA < midPointB)
				  return -1;
			  else if (midPointA > midPointB)
				  return 1;

			  return 0;
		  });
	}
}

//BVHNode* createBVHNodeMedianSplit(eastl::vector<AABBox>& bboxData, int begin, int end)
//{
//  int count = end - begin + 1;
//
//  vec3 minBounds;
//  vec3 maxBounds;
//
//  calculateBounds(bboxData, begin, end, minBounds, maxBounds);
//
//  vec3 bboxSize = maxBounds - minBounds;
//
//  float maxDim = maxElem(bboxSize);
//
//  if (maxDim == bboxSize.getX())
//	  sortAlongAxis(bboxData, begin, end, 0);
//  else if (maxDim == bboxSize.getY())
//	  sortAlongAxis(bboxData, begin, end, 1);
//  else
//	  sortAlongAxis(bboxData, begin, end, 2);
//
//  BVHNode* node = (BVHNode*)tf_placement_new<BVHNode>(tf_calloc(1, sizeof(BVHNode)));
//
//  node->BoundingBox.Expand(minBounds);
//  node->BoundingBox.Expand(maxBounds);
//
//  int split = count / 2;
//
//  if (count == 1)
//  {
//	  //this is a leaf node
//	  node->Left = NULL;
//	  node->Right = NULL;
//
//	  node->BoundingBox.InstanceID = bboxData[begin].InstanceID;
//
//	  node->BoundingBox.Vertex0 = bboxData[begin].Vertex0;
//	  node->BoundingBox.Vertex1 = bboxData[begin].Vertex1;
//	  node->BoundingBox.Vertex2 = bboxData[begin].Vertex2;
//  }
//  else
//  {
//	  //create the two branches
//	  node->Left = createBVHNodeMedianSplit(bboxData, begin, begin + split - 1);
//	  node->Right = createBVHNodeMedianSplit(bboxData, begin + split, end);
//
//	  node->BoundingBox.Vertex0 = vec3(0.0f);
//	  node->BoundingBox.Vertex1 = vec3(0.0f);
//	  node->BoundingBox.Vertex2 = vec3(0.0f);
//
//	  //this is an intermediate Node
//	  node->BoundingBox.InstanceID = -1;
//  }
//
//  return node;
//}

inline float calculateSurfaceArea(const AABBox& bbox)
{
	vec3 extents = bbox.MaxBounds - bbox.MinBounds;
	return (extents[0] * extents[1] + extents[1] * extents[2] + extents[2] * extents[0]) * 2.0f;
}

//based on https://github.com/kayru/RayTracedShadows/blob/master/Source/BVHBuilder.cpp
void findBestSplit(AABBox* begin, AABBox* end, AABBox** outSplit, int& axis, float& splitCost)
{
	int64_t count = end - begin;
	AABBox* bestSplit = begin;
	//int globalBestSplit = begin;
	splitCost = FLT_MAX;

	AABBox* split = begin;
	axis = 0;

	for (int i = 0; i < 3; i++)
	{
		sortAlongAxis(begin, end, i);

		AABBox boundsLeft;
		AABBox boundsRight;

		for (int indexLeft = 0; indexLeft < count; ++indexLeft)
		{
			int64_t indexRight = count - indexLeft - 1;

			boundsLeft.Expand(begin[indexLeft].MinBounds);
			boundsLeft.Expand(begin[indexLeft].MaxBounds);

			boundsRight.Expand(begin[indexRight].MinBounds);
			boundsRight.Expand(begin[indexRight].MaxBounds);

			float surfaceAreaLeft = calculateSurfaceArea(boundsLeft);
			float surfaceAreaRight = calculateSurfaceArea(boundsRight);

			begin[indexLeft].SurfaceAreaLeft = surfaceAreaLeft;
			begin[indexRight].SurfaceAreaRight = surfaceAreaRight;
		}

		float bestCost = FLT_MAX;
		for (AABBox* mid = begin + 1; mid < end; ++mid)
		{
			float surfaceAreaLeft = mid[-1].SurfaceAreaLeft;
			float surfaceAreaRight = mid->SurfaceAreaRight;

			int64_t countLeft = mid - begin;
			int64_t countRight = end - mid;

			float costLeft = surfaceAreaLeft * (float)countLeft;
			float costRight = surfaceAreaRight * (float)countRight;

			float cost = costLeft + costRight;
			if (cost < bestCost)
			{
				bestSplit = mid;
				bestCost = cost;
			}
		}

		if (bestCost < splitCost)
		{
			split = bestSplit;
			splitCost = bestCost;
			axis = i;
		}
	}

	*outSplit = split;
}

BVHNode* createBVHNodeSHA(AABBox* begin, AABBox* end)
{
	vec3 minBounds;
	vec3 maxBounds;

	calculateBounds(begin, end, minBounds, maxBounds);

	BVHNode* node = (BVHNode*)tf_placement_new<BVHNode>(gCurrentBvhNode++);

	node->BoundingBox.Expand(minBounds);
	node->BoundingBox.Expand(maxBounds);

	if (end - begin == 1)
	{
		//this is a leaf node
		node->Left = NULL;
		node->Right = NULL;

		node->BoundingBox.InstanceID = begin->InstanceID;

		node->BoundingBox.Vertex0 = begin->Vertex0;
		node->BoundingBox.Vertex1 = begin->Vertex1;
		node->BoundingBox.Vertex2 = begin->Vertex2;
	}
	else
	{
		AABBox* split;
		int     axis;
		float   splitCost;

		//find the best axis to sort along and where the split should be according to SAH
		findBestSplit(begin, end, &split, axis, splitCost);

		//sort along that axis
		sortAlongAxis(begin, end, axis);

		//create the two branches
		node->Left = createBVHNodeSHA(begin, split);
		node->Right = createBVHNodeSHA(split, end);

		//Access the child with the largest probability of collision first.
		float surfaceAreaLeft = calculateSurfaceArea(node->Left->BoundingBox);
		float surfaceAreaRight = calculateSurfaceArea(node->Right->BoundingBox);

		if (surfaceAreaRight > surfaceAreaLeft)
		{
			BVHNode* temp = node->Right;
			node->Right = node->Left;
			node->Left = temp;
		}

		node->BoundingBox.Vertex0 = vec3(0.0f);
		node->BoundingBox.Vertex1 = vec3(0.0f);
		node->BoundingBox.Vertex2 = vec3(0.0f);

		//this is an intermediate Node
		node->BoundingBox.InstanceID = -1;
	}

	return node;
}

void writeBVHTree(BVHNode* root, BVHNode* node, uint8_t* bboxData, int& dataOffset, int& index)
{
	if (node)
	{
		if (node->BoundingBox.InstanceID < 0.0f)
		{
			int          tempdataOffset = 0;
			BVHNodeBBox* bbox = NULL;

			//do not write the root node, for secondary rays the origin will always be in the scene bounding box
			if (node != root)
			{
				//this is an intermediate node, write bounding box
				bbox = (BVHNodeBBox*)(bboxData + dataOffset);

				bbox->MinBounds = float4(v3ToF3(node->BoundingBox.MinBounds), 0.0f);
				bbox->MaxBounds = float4(v3ToF3(node->BoundingBox.MaxBounds), 0.0f);

				dataOffset += sizeof(BVHNodeBBox);
				index++;

				tempdataOffset = dataOffset;
			}

			writeBVHTree(root, node->Left, bboxData, dataOffset, index);
			writeBVHTree(root, node->Right, bboxData, dataOffset, index);

			if (node != root)
			{
				//when on the left branch, how many float4 elements we need to skip to reach the right branch?
				bbox->MinBounds.w = -(float)(dataOffset - tempdataOffset) / sizeof(float4); //-V522
			}
		}
		else
		{
			//leaf node, write triangle vertices
			BVHLeafBBox* bbox = (BVHLeafBBox*)(bboxData + dataOffset);

			bbox->Vertex0 = float4(v3ToF3(node->BoundingBox.Vertex0), 0.0f);
			bbox->Vertex1MinusVertex0 = float4(v3ToF3(node->BoundingBox.Vertex1 - node->BoundingBox.Vertex0), 0.0f);
			bbox->Vertex2MinusVertex0 = float4(v3ToF3(node->BoundingBox.Vertex2 - node->BoundingBox.Vertex0), 0.0f);

			//when on the left branch, how many float4 elements we need to skip to reach the right branch?
			bbox->Vertex0.w = sizeof(BVHLeafBBox) / sizeof(float4);

			dataOffset += sizeof(BVHLeafBBox);
			index++;
		}
	}
}

void AssignSponzaTextures()
{
	int AO = 5;
	int NoMetallic = 6;
	uint materialId = 0;

	//00 : leaf
	gSponzaTextureIndexForMaterial[materialId][0] = 66;
	gSponzaTextureIndexForMaterial[materialId][1] = 67;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 68;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	//01 : vase_round
	gSponzaTextureIndexForMaterial[materialId][0] = 78;
	gSponzaTextureIndexForMaterial[materialId][1] = 79;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 80;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 02 : 16___Default (gi_flag)
	gSponzaTextureIndexForMaterial[materialId][0] = 8;
	gSponzaTextureIndexForMaterial[materialId][1] = 8;    // !!!!!!
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 8;    // !!!!!
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	//03 : Material__57 (Plant)
	gSponzaTextureIndexForMaterial[materialId][0] = 75;
	gSponzaTextureIndexForMaterial[materialId][1] = 76;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 77;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 04 : Material__298
	gSponzaTextureIndexForMaterial[materialId][0] = 9;
	gSponzaTextureIndexForMaterial[materialId][1] = 10;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 11;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 05 : bricks
	gSponzaTextureIndexForMaterial[materialId][0] = 22;
	gSponzaTextureIndexForMaterial[materialId][1] = 23;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 24;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 06 :  arch
	gSponzaTextureIndexForMaterial[materialId][0] = 19;
	gSponzaTextureIndexForMaterial[materialId][1] = 20;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 21;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 07 : ceiling
	gSponzaTextureIndexForMaterial[materialId][0] = 25;
	gSponzaTextureIndexForMaterial[materialId][1] = 26;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 27;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 08 : column_a
	gSponzaTextureIndexForMaterial[materialId][0] = 28;
	gSponzaTextureIndexForMaterial[materialId][1] = 29;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 30;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 09 : Floor
	gSponzaTextureIndexForMaterial[materialId][0] = 60;
	gSponzaTextureIndexForMaterial[materialId][1] = 61;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 6;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 10 : column_c
	gSponzaTextureIndexForMaterial[materialId][0] = 34;
	gSponzaTextureIndexForMaterial[materialId][1] = 35;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 36;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 11 : details
	gSponzaTextureIndexForMaterial[materialId][0] = 45;
	gSponzaTextureIndexForMaterial[materialId][1] = 47;
	gSponzaTextureIndexForMaterial[materialId][2] = 46;
	gSponzaTextureIndexForMaterial[materialId][3] = 48;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 12 : column_b
	gSponzaTextureIndexForMaterial[materialId][0] = 31;
	gSponzaTextureIndexForMaterial[materialId][1] = 32;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 33;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 13 : flagpole
	gSponzaTextureIndexForMaterial[materialId][0] = 57;
	gSponzaTextureIndexForMaterial[materialId][1] = 58;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 59;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 14 : fabric_e (green)
	gSponzaTextureIndexForMaterial[materialId][0] = 51;
	gSponzaTextureIndexForMaterial[materialId][1] = 52;
	gSponzaTextureIndexForMaterial[materialId][2] = 53;
	gSponzaTextureIndexForMaterial[materialId][3] = 54;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 15 : fabric_d (blue)
	gSponzaTextureIndexForMaterial[materialId][0] = 49;
	gSponzaTextureIndexForMaterial[materialId][1] = 50;
	gSponzaTextureIndexForMaterial[materialId][2] = 53;
	gSponzaTextureIndexForMaterial[materialId][3] = 54;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 16 : fabric_a (red)
	gSponzaTextureIndexForMaterial[materialId][0] = 55;
	gSponzaTextureIndexForMaterial[materialId][1] = 56;
	gSponzaTextureIndexForMaterial[materialId][2] = 53;
	gSponzaTextureIndexForMaterial[materialId][3] = 54;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 17 : fabric_g (curtain_blue)
	gSponzaTextureIndexForMaterial[materialId][0] = 37;
	gSponzaTextureIndexForMaterial[materialId][1] = 38;
	gSponzaTextureIndexForMaterial[materialId][2] = 43;
	gSponzaTextureIndexForMaterial[materialId][3] = 44;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 18 : fabric_c (curtain_red)
	gSponzaTextureIndexForMaterial[materialId][0] = 41;
	gSponzaTextureIndexForMaterial[materialId][1] = 42;
	gSponzaTextureIndexForMaterial[materialId][2] = 43;
	gSponzaTextureIndexForMaterial[materialId][3] = 44;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 19 : fabric_f (curtain_green)
	gSponzaTextureIndexForMaterial[materialId][0] = 39;
	gSponzaTextureIndexForMaterial[materialId][1] = 40;
	gSponzaTextureIndexForMaterial[materialId][2] = 43;
	gSponzaTextureIndexForMaterial[materialId][3] = 44;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 20 : chain
	gSponzaTextureIndexForMaterial[materialId][0] = 12;
	gSponzaTextureIndexForMaterial[materialId][1] = 14;
	gSponzaTextureIndexForMaterial[materialId][2] = 13;
	gSponzaTextureIndexForMaterial[materialId][3] = 15;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 21 : vase_hanging
	gSponzaTextureIndexForMaterial[materialId][0] = 72;
	gSponzaTextureIndexForMaterial[materialId][1] = 73;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 74;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 22 : vase
	gSponzaTextureIndexForMaterial[materialId][0] = 69;
	gSponzaTextureIndexForMaterial[materialId][1] = 70;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 71;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 23 : Material__25 (lion)
	gSponzaTextureIndexForMaterial[materialId][0] = 16;
	gSponzaTextureIndexForMaterial[materialId][1] = 17;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 18;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 24 : roof
	gSponzaTextureIndexForMaterial[materialId][0] = 63;
	gSponzaTextureIndexForMaterial[materialId][1] = 64;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 65;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	// 25 : Material__47 - it seems missing
	gSponzaTextureIndexForMaterial[materialId][0] = 19;
	gSponzaTextureIndexForMaterial[materialId][1] = 20;
	gSponzaTextureIndexForMaterial[materialId][2] = NoMetallic;
	gSponzaTextureIndexForMaterial[materialId][3] = 21;
	gSponzaTextureIndexForMaterial[materialId][4] = AO;
	materialId++;

	ASSERT(materialId == TOTAL_MATERIALS);
}

class HybridRaytracing : public IApp
{
public:
	HybridRaytracing()
	{
#ifndef METAL
		//set window size
		mSettings.mWidth = 1920;
		mSettings.mHeight = 1080;
#endif

#ifdef TARGET_IOS
		mSettings.mContentScaleFactor = 1.f;
#endif
	}

	bool Init()
	{
		// FILE PATHS
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_SHADER_BINARIES, "CompiledShaders");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_GPU_CONFIG, "GPUCfg");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_TEXTURES, "Textures");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_MESHES, "Meshes");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_FONTS, "Fonts");
		fsSetPathForResourceDir(pSystemFileIO, RM_CONTENT, RD_SCRIPTS, "Scripts");
		fsSetPathForResourceDir(pSystemFileIO, RM_DEBUG, RD_SCREENSHOTS, "Screenshots");

		INIT_STRUCT(gGpuSettings);

		ExtendedSettings extendedSettings = {};
		extendedSettings.mNumSettings = ESettings::Count;
		extendedSettings.pSettings = (uint32_t*)&gGpuSettings;
		extendedSettings.ppSettingNames = gSettingNames;

		RendererDesc settings;
		memset(&settings, 0, sizeof(settings));
		settings.pExtendedSettings = &extendedSettings;
		initRenderer(GetName(), &settings, &pRenderer);

		//check for init success
		if (!pRenderer)
			return false;

		if (!gGpuSettings.mBindlessSupported)
		{
			LOGF(LogLevel::eERROR, "Visibility Buffer does not run on this device. Doesn't support enough bindless texture entries");
			requestShutdown();
		}

		QueueDesc queueDesc = {};
		queueDesc.mType = QUEUE_TYPE_GRAPHICS;
		queueDesc.mFlag = QUEUE_FLAG_INIT_MICROPROFILE;
		addQueue(pRenderer, &queueDesc, &pGraphicsQueue);

		GpuCmdRingDesc cmdRingDesc = {};
		cmdRingDesc.pQueue = pGraphicsQueue;
		cmdRingDesc.mPoolCount = gDataBufferCount;
		cmdRingDesc.mCmdPerPoolCount = 1;
		cmdRingDesc.mAddSyncPrimitives = true;
		addGpuCmdRing(pRenderer, &cmdRingDesc, &gGraphicsCmdRing);

		addSemaphore(pRenderer, &pImageAcquiredSemaphore);

		initResourceLoaderInterface(pRenderer);

		// Load fonts
		FontDesc font = {};
		font.pFontPath = "TitilliumText/TitilliumText-Bold.otf";
		fntDefineFonts(&font, 1, &gFontID);

		FontSystemDesc fontRenderDesc = {};
		fontRenderDesc.pRenderer = pRenderer;
		if (!initFontSystem(&fontRenderDesc))
			return false; // report?

		// Initialize Forge User Interface Rendering
		UserInterfaceDesc uiRenderDesc = {};
		uiRenderDesc.pRenderer = pRenderer;
		initUserInterface(&uiRenderDesc);

		// Initialize micro profiler and its UI.
		ProfilerDesc profiler = {};
		profiler.pRenderer = pRenderer;
		profiler.mWidthUI = mSettings.mWidth;
		profiler.mHeightUI = mSettings.mHeight;
		initProfiler(&profiler);

		gGpuProfileToken = addGpuProfiler(pRenderer, pGraphicsQueue, "Graphics");

		//Create sampler state objects
		{ //point sampling with clamping
			{ SamplerDesc samplerDesc = { FILTER_NEAREST, FILTER_NEAREST, MIPMAP_MODE_NEAREST, ADDRESS_MODE_CLAMP_TO_EDGE,
										ADDRESS_MODE_CLAMP_TO_EDGE, ADDRESS_MODE_CLAMP_TO_EDGE };
			addSampler(pRenderer, &samplerDesc, &pSamplerPointClamp);
			}

			//linear sampling with wrapping
			{
				SamplerDesc samplerDesc = { FILTER_LINEAR,       FILTER_LINEAR,       MIPMAP_MODE_LINEAR,
											ADDRESS_MODE_REPEAT, ADDRESS_MODE_REPEAT, ADDRESS_MODE_REPEAT };
				addSampler(pRenderer, &samplerDesc, &pSamplerLinearWrap);

				// trilinear anisotropic sampling
				samplerDesc.mMipLodBias = 0.0f;
				samplerDesc.mSetLodRange = false;
				samplerDesc.mMinLod = 0.0f;
				samplerDesc.mMaxLod = 0.0f;
				samplerDesc.mMaxAnisotropy = 8.0f;
				addSampler(pRenderer, &samplerDesc, &pSamplerTrilinearAniso);
			}

			// linear mipless sampling with clamping
			{
				SamplerDesc samplerDesc = { FILTER_LINEAR, FILTER_LINEAR, MIPMAP_MODE_LINEAR ,
											ADDRESS_MODE_CLAMP_TO_EDGE, ADDRESS_MODE_CLAMP_TO_EDGE, ADDRESS_MODE_CLAMP_TO_EDGE };
				samplerDesc.mMipLodBias = 0.f;
				samplerDesc.mMaxAnisotropy = 0.f;
				addSampler(pRenderer, &samplerDesc, &pSamplerMiplessLinear);
			}
		}

		//Create Constant buffers
		{
			BufferLoadDesc camUniDesc = {};
			camUniDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
			camUniDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
			camUniDesc.mDesc.mSize = sizeof(CameraUniform);
			camUniDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
			camUniDesc.pData = &gCameraUniformData;
			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				camUniDesc.ppBuffer = &pBufferCameraUniform[i];
				addResource(&camUniDesc, NULL);
			}

			//Vis buffer per-frame constant buffer
			{
				BufferLoadDesc vbConstantUBDesc = {};
				vbConstantUBDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
				vbConstantUBDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
				vbConstantUBDesc.mDesc.mSize = sizeof(PerFrameVBConstants);
				vbConstantUBDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
				vbConstantUBDesc.mDesc.pName = "PerFrameVBConstants Buffer Desc";
				vbConstantUBDesc.pData = NULL;

				for (uint32_t i = 0; i < gDataBufferCount; ++i)
				{
					vbConstantUBDesc.ppBuffer = &pBufferVBConstants[i];
					addResource(&vbConstantUBDesc, NULL);
				}
			}

			// Mesh transform constant buffer
			BufferLoadDesc ubDesc = {};
			ubDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
			ubDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
			ubDesc.mDesc.mSize = sizeof(MeshInfoUniformBlock);
			ubDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
			ubDesc.pData = NULL;

			for (uint32_t j = 0; j < MESH_COUNT; ++j)
			{
				for (uint32_t i = 0; i < gDataBufferCount; ++i)
				{
					ubDesc.ppBuffer = &pBufferMeshTransforms[j][i];
					addResource(&ubDesc, NULL);
				}
			}

			//Shadow pass per-pass constant buffer
			{
				BufferLoadDesc ubDesc = {};
				ubDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
				ubDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
				ubDesc.mDesc.mSize = sizeof(ShadowpassUniformBuffer);
				ubDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
				ubDesc.pData = NULL;
				for (uint32_t i = 0; i < gDataBufferCount; ++i)
				{
					ubDesc.ppBuffer = &pShadowpassUniformBuffer[i];
					addResource(&ubDesc, NULL);
				}
			}

			//Lighting pass per-pass constant buffer
			{
				BufferLoadDesc ubDesc = {};
				ubDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
				ubDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
				ubDesc.mDesc.mSize = sizeof(LightpassUniformBuffer);
				ubDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
				ubDesc.pData = NULL;
				for (uint32_t i = 0; i < gDataBufferCount; ++i)
				{
					ubDesc.ppBuffer = &pLightpassUniformBuffer[i];
					addResource(&ubDesc, NULL);
				}
			}
		}

		UIComponentDesc guiDesc = {};
		guiDesc.mStartPosition = vec2(mSettings.mWidth * 0.01f, mSettings.mHeight * 0.2f);;
		uiCreateComponent(GetName(), &guiDesc, &pGuiWindow);

		SliderFloatWidget lightRotXSlider;
		lightRotXSlider.pData = &gLightRotationX;
		lightRotXSlider.mMin = (float)-M_PI;
		lightRotXSlider.mMax = (float)M_PI;
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Light Rotation X", &lightRotXSlider, WIDGET_TYPE_SLIDER_FLOAT));

		SliderFloatWidget lightRotZSlider;
		lightRotZSlider.pData = &gLightRotationZ;
		lightRotZSlider.mMin = (float)-M_PI;
		lightRotZSlider.mMax = (float)M_PI;
		luaRegisterWidget(uiCreateComponentWidget(pGuiWindow, "Light Rotation Z", &lightRotZSlider, WIDGET_TYPE_SLIDER_FLOAT));

		SyncToken token = {};
		if (!LoadSponza(&token))
			return false;

		waitForToken(&token);

		gMeshCount = SponzaProp.Geom->mDrawArgCount;
		gMaterialCount = SponzaProp.Geom->mDrawArgCount;
		pFilterContainers = (FilterContainer*)tf_calloc(gMeshCount, sizeof(FilterContainer));
		gDiffuseMapsStorage = (Texture**)tf_malloc(sizeof(Texture*) * gMaterialCount);

		//adding albedo material textures
		for (uint32_t i = 0; i < gMaterialCount; ++i)
		{
			int materialId = gMaterialIds[i];
			int albedoTextureIndex = gSponzaTextureIndexForMaterial[materialId][0];
			TextureLoadDesc textureDesc = {};
			textureDesc.pFileName = pMaterialImageFileNames[albedoTextureIndex];
			textureDesc.ppTexture = &gDiffuseMapsStorage[i];
			// Textures representing color should be stored in SRGB or HDR format
			textureDesc.mCreationFlag = TEXTURE_CREATION_FLAG_SRGB;
			addResource(&textureDesc, NULL);
		}

		// Cluster creation
		VisibilityBufferDesc vbDesc = {};
		vbDesc.mFilterBatchCount = FILTER_BATCH_COUNT;
		vbDesc.mNumFrames = gDataBufferCount;
		vbDesc.mNumBuffers = 1; // We don't use Async Compute for triangle filtering, 1 buffer is enough
		vbDesc.mNumGeometrySets = NUM_GEOMETRY_SETS;
		vbDesc.mNumViews = NUM_CULLING_VIEWPORTS;
		vbDesc.mMaxDrawsIndirect = MAX_DRAWS_INDIRECT;
		vbDesc.mIndirectElementCount = INDIRECT_DRAW_ARGUMENTS_STRUCT_NUM_ELEMENTS;
		vbDesc.mDrawArgCount = gMeshCount;
		vbDesc.mIndexCount = SponzaProp.Geom->mIndexCount;
		vbDesc.mFilterBatchSize = FILTER_BATCH_SIZE;
		vbDesc.mMaxPrimitivesPerDrawIndirect = MAX_PRIMITIVES_PER_DRAW_INDIRECT;
		initVisibilityBuffer(pRenderer, &vbDesc, &pVisibilityBuffer);

		// Calculate clusters
		for (uint32_t i = 0; i < gMeshCount; ++i)
		{
			FilterContainerDescriptor desc = {};
			desc.mType = FILTER_CONTAINER_TYPE_CLUSTER;
			desc.mBaseIndex = (SponzaProp.Geom->pDrawArgs + i)->mStartIndex;
			desc.mInstanceIndex = INSTANCE_INDEX_NONE;

			desc.mGeometrySet = GEOMSET_OPAQUE;

			desc.mIndexCount = (SponzaProp.Geom->pDrawArgs + i)->mIndexCount;
			desc.mMeshIndex = i;

			desc.mIsTwoSided = false;
			desc.pPositions = (float3*)SponzaProp.GeomData->pShadow->pAttributes[SEMANTIC_POSITION];
			desc.pIndices = (uint32_t*)SponzaProp.GeomData->pShadow->pIndices;
			addVBFilterContainer(&desc, &pFilterContainers[i]);
		}

		MeshConstants* meshConstants =
			(MeshConstants*)tf_malloc(gMeshCount * sizeof(MeshConstants));


		for (uint32_t i = 0; i < gMeshCount; ++i)
		{
			meshConstants[i].indexOffset = SponzaProp.Geom->pDrawArgs[i].mStartIndex;
			meshConstants[i].vertexOffset = SponzaProp.Geom->pDrawArgs[i].mVertexOffset;
			meshConstants[i].materialID = i;
			meshConstants[i].twoSided = 0;
		}

		BufferLoadDesc meshConstantDesc = {};
		meshConstantDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER;
		meshConstantDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
		meshConstantDesc.mDesc.mElementCount = gMeshCount;
		meshConstantDesc.mDesc.mStructStride = sizeof(MeshConstants);
		meshConstantDesc.mDesc.mSize = meshConstantDesc.mDesc.mElementCount * meshConstantDesc.mDesc.mStructStride;
		meshConstantDesc.ppBuffer = &pBufferMeshConstants;
		meshConstantDesc.pData = meshConstants;
		meshConstantDesc.mDesc.pName = "Mesh Constant desc";
		addResource(&meshConstantDesc, NULL);

		for (uint32_t frameIdx = 0; frameIdx < gDataBufferCount; ++frameIdx)
		{
			// alpha tested materials can be split here
			gPerFrameData[frameIdx].gDrawCount = gMeshCount;
		}

		CreateBVHBuffers();

		const CameraMotionParameters cmp{ 200.0f, 250.0f, 300.0f };
		//make the camera point towards the centre of the scene;
		const vec3 midpoint = 0.5f * (gWholeSceneBBox.MaxBounds + gWholeSceneBBox.MinBounds);
		const vec3 camPos = midpoint - vec3(1050, 350, 0);
		const vec3 lookAt = midpoint - vec3(0, 450, 0);

		pCameraController = initFpsCameraController(camPos, lookAt);

		pCameraController->setMotionParameters(cmp);

		InputSystemDesc inputDesc = {};
		inputDesc.pRenderer = pRenderer;
		inputDesc.pWindow = pWindow;
		inputDesc.pJoystickTexture = "circlepad.tex";
		if (!initInputSystem(&inputDesc))
			return false;

		// App Actions
		InputActionDesc actionDesc = {DefaultInputActions::DUMP_PROFILE_DATA, [](InputActionContext* ctx) {  dumpProfileData(((Renderer*)ctx->pUserData)->pName); return true; }, pRenderer};
		addInputAction(&actionDesc);
		actionDesc = { DefaultInputActions::TOGGLE_FULLSCREEN, [](InputActionContext* ctx) {
			WindowDesc* winDesc = ((IApp*)ctx->pUserData)->pWindow;
			if (winDesc->fullScreen)
				winDesc->borderlessWindow ? setBorderless(winDesc, getRectWidth(&winDesc->clientRect), getRectHeight(&winDesc->clientRect)) : setWindowed(winDesc, getRectWidth(&winDesc->clientRect), getRectHeight(&winDesc->clientRect));
			else
				setFullscreen(winDesc);
			return true;
		}, this };
		addInputAction(&actionDesc);
		actionDesc = {DefaultInputActions::EXIT, [](InputActionContext* ctx) { requestShutdown(); return true; }};
		addInputAction(&actionDesc);
		InputActionCallback onAnyInput = [](InputActionContext* ctx)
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
		actionDesc = {DefaultInputActions::CAPTURE_INPUT, [](InputActionContext* ctx) {setEnableCaptureInput(!uiIsFocused() && INPUT_ACTION_PHASE_CANCELED != ctx->mPhase);	return true;}, NULL};
		addInputAction(&actionDesc);
		actionDesc = {DefaultInputActions::ROTATE_CAMERA, [](InputActionContext* ctx) { return onCameraInput(ctx, 1); }, NULL};
		addInputAction(&actionDesc);
		actionDesc = {DefaultInputActions::TRANSLATE_CAMERA, [](InputActionContext* ctx) { return onCameraInput(ctx, 0); }, NULL};
		addInputAction(&actionDesc);
		actionDesc = {DefaultInputActions::RESET_CAMERA, [](InputActionContext* ctx) { if (!uiWantTextInput()) pCameraController->resetView(); return true; }};
		addInputAction(&actionDesc);
		GlobalInputActionDesc globalInputActionDesc = {GlobalInputActionDesc::ANY_BUTTON_ACTION, onAnyInput, this };
		setGlobalInputAction(&globalInputActionDesc);

		gFrameIndex = 0;

		tf_free(meshConstants);

		return true;
	}

	void Exit()
	{
		exitInputSystem();
		exitCameraController(pCameraController);

		exitProfiler();

		exitUserInterface();

		exitFontSystem();

		removeSampler(pRenderer, pSamplerLinearWrap);
		removeSampler(pRenderer, pSamplerPointClamp);
		removeSampler(pRenderer, pSamplerTrilinearAniso);
		removeSampler(pRenderer, pSamplerMiplessLinear);

		for (uint32_t i = 0; i < gDataBufferCount; ++i)
		{
			removeResource(pBufferCameraUniform[i]);

			removeResource(pShadowpassUniformBuffer[i]);
			removeResource(pLightpassUniformBuffer[i]);

			removeResource(pBufferVBConstants[i]);

			for (int32_t k = 0; k < MESH_COUNT; ++k)
			{
				removeResource(pBufferMeshTransforms[k][i]);
			}
		}

		removeResource(pBufferMeshConstants);

		for (uint32_t i = 0; i < gMeshCount; ++i)
		{
			removeVBFilterContainer(&pFilterContainers[i]);
		}
		tf_free(pFilterContainers);

		removeSemaphore(pRenderer, pImageAcquiredSemaphore);
		removeGpuCmdRing(pRenderer, &gGraphicsCmdRing);

		//Delete Sponza resources
		removeResource(SponzaProp.Geom);
		removeResource(SponzaProp.GeomData);
		removeResource(SponzaProp.pConstantBuffer);
		SponzaProp = {};

		for (uint32_t i = 0; i < gMaterialCount; ++i)
		{
			removeResource(gDiffuseMapsStorage[i]);
		}
		tf_free(gDiffuseMapsStorage);

		removeResource(BVHBoundingBoxesBuffer);

		exitVisibilityBuffer(pVisibilityBuffer);

		exitResourceLoaderInterface(pRenderer);
		removeQueue(pRenderer, pGraphicsQueue);
		exitRenderer(pRenderer);
		pRenderer = NULL;
	}

	//Loads sponza textures and Sponza mesh
	bool LoadSponza(SyncToken* token)
	{
		//load Sponza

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

		SponzaProp.WorldMatrix = mat4::identity();

		GeometryLoadDesc loadDesc = {};
		loadDesc.pFileName = gModel_Sponza_File;
		loadDesc.ppGeometry = &SponzaProp.Geom;
		loadDesc.ppGeometryData = &SponzaProp.GeomData;
		loadDesc.pVertexLayout = &vertexLayout;
		loadDesc.mFlags = GEOMETRY_LOAD_FLAG_SHADOWED;
		addResource(&loadDesc, token);

		//set constant buffer for sponza
		{
			static UniformObjData data = {};
			data.mWorldMat = SponzaProp.WorldMatrix;

			BufferLoadDesc desc = {};
			desc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
			desc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
			desc.mDesc.mSize = sizeof(UniformObjData);
			desc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
			desc.pData = &data;
			desc.ppBuffer = &SponzaProp.pConstantBuffer;
			addResource(&desc, NULL);
		}

		AssignSponzaTextures();

		return true;
	}

	void CreateBVHBuffers()
	{
		//create buffers for BVH

		BVHNode* bvhNodes;
		BVHNode* bvhRoot;
		{
			uint32_t boxCount;
			AABBox *triBBoxes;
			AABBListCreate(SponzaProp, &boxCount, &triBBoxes);
			const size_t nodeCount = (size_t)boxCount * 2 - 1;
			bvhNodes = (BVHNode*)tf_malloc(nodeCount * sizeof(BVHNode));
			gCurrentBvhNode = bvhNodes;
			bvhRoot = createBVHNodeSHA(triBBoxes, triBBoxes + boxCount);
			AABBListClear(triBBoxes);
		}

		removeGeometryShadowData(SponzaProp.GeomData);

		gWholeSceneBBox = bvhRoot->BoundingBox;

		const int maxNoofElements = 1000000;
		uint8_t* bvhTreeNodes = (uint8_t*)tf_malloc(maxNoofElements * sizeof(BVHLeafBBox));

		int dataOffset = 0;
		int index = 0;
		writeBVHTree(bvhRoot, bvhRoot, bvhTreeNodes, dataOffset, index);

		//terminate BVH tree
		BVHNodeBBox* bbox = (BVHNodeBBox*)(bvhTreeNodes + dataOffset);
		bbox->MinBounds.w = 0;
		dataOffset += sizeof(BVHNodeBBox);

		SyncToken token = {};
		BufferLoadDesc desc = {};
		desc.mDesc.mFormat = TinyImageFormat_R32G32B32A32_SFLOAT;
		desc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER;
		desc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
		desc.mDesc.mSize = dataOffset;
		desc.mDesc.mFlags = BUFFER_CREATION_FLAG_NONE;
		desc.mDesc.mElementCount = (uint32_t)(desc.mDesc.mSize / sizeof(float4));
		desc.mDesc.mStructStride = sizeof(float4);
		desc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
		desc.pData = bvhTreeNodes;
		desc.ppBuffer = &BVHBoundingBoxesBuffer;
		addResource(&desc, &token);
		waitForToken(&token);
		tf_free(bvhTreeNodes);
		tf_free(bvhNodes);
		gCurrentBvhNode = NULL;
	}

	void addRenderTargets()
	{
		{
			const ClearValue colorClearWhite = { {1.0f, 1.0f, 1.0f, 1.0f} };

			// Add visibility buffer render target
			{
				RenderTargetDesc vbRTDesc = {};
				vbRTDesc.mArraySize = 1;
				vbRTDesc.mClearValue = colorClearWhite;
				vbRTDesc.mDepth = 1;
				vbRTDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
				vbRTDesc.mFormat = TinyImageFormat_R8G8B8A8_UNORM;
				vbRTDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
				vbRTDesc.mWidth = mSettings.mWidth;
				vbRTDesc.mHeight = mSettings.mHeight;
				vbRTDesc.mSampleCount = SAMPLE_COUNT_1;
				vbRTDesc.mSampleQuality = 0;
				vbRTDesc.mFlags = TEXTURE_CREATION_FLAG_ESRAM | TEXTURE_CREATION_FLAG_VR_MULTIVIEW;
				vbRTDesc.pName = "VB RT";
				addRenderTarget(pRenderer, &vbRTDesc, &pRenderTargetVBPass);
			}

			// Add depth buffer
			{
				RenderTargetDesc depthRT = {};
				depthRT.mArraySize = 1;
				depthRT.mClearValue = { {0.0f, 0} };
				depthRT.mDepth = 1;
				depthRT.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
				depthRT.mFormat = TinyImageFormat_D32_SFLOAT;
				depthRT.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
				depthRT.mHeight = mSettings.mHeight;
				depthRT.mSampleCount = SAMPLE_COUNT_1;
				depthRT.mSampleQuality = 0;
				depthRT.mWidth = mSettings.mWidth;
				depthRT.pName = "Depth RT";
				addRenderTarget(pRenderer, &depthRT, &pRenderTargetDepth);
			}

			// Add Shadow Pass render target
			{
				TextureLoadDesc textureDesc = {};
				TextureDesc     desc = {};
				desc.mWidth = mSettings.mWidth;
				desc.mHeight = mSettings.mHeight;
				desc.mDepth = 1;
				desc.mArraySize = 1;
				desc.mMipLevels = 1;
				desc.mFormat = TinyImageFormat_R8_UNORM;
				desc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
				desc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE | DESCRIPTOR_TYPE_RW_TEXTURE;
				desc.mSampleCount = SAMPLE_COUNT_1;
				textureDesc.pDesc = &desc;
				textureDesc.ppTexture = &pTextures[Texture_RaytracedShadows];
				addResource(&textureDesc, NULL);
			}

			// Add Lighting Pass render target
			{
				TextureLoadDesc textureDesc = {};
				TextureDesc     desc = {};
				desc.mWidth = mSettings.mWidth;
				desc.mHeight = mSettings.mHeight;
				desc.mDepth = 1;
				desc.mArraySize = 1;
				desc.mMipLevels = 1;
				desc.mFormat = TinyImageFormat_B10G11R11_UFLOAT;
				desc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
				desc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE | DESCRIPTOR_TYPE_RW_TEXTURE;
				desc.mSampleCount = SAMPLE_COUNT_1;
				textureDesc.pDesc = &desc;
				textureDesc.ppTexture = &pTextures[Texture_Lighting];
				addResource(&textureDesc, NULL);
			}

			// Add Composite Pass render target
			{
				TextureLoadDesc textureDesc = {};
				TextureDesc     desc = {};
				desc.mWidth = mSettings.mWidth;
				desc.mHeight = mSettings.mHeight;
				desc.mDepth = 1;
				desc.mArraySize = 1;
				desc.mMipLevels = 1;
				desc.mFormat = TinyImageFormat_B10G11R11_UFLOAT;
				desc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
				desc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE | DESCRIPTOR_TYPE_RW_TEXTURE;
				desc.mSampleCount = SAMPLE_COUNT_1;
				textureDesc.pDesc = &desc;
				textureDesc.ppTexture = &pTextures[Texture_Composite];
				addResource(&textureDesc, NULL);
			}
		}
	}

	void removeRenderTargets()
	{
		removeRenderTarget(pRenderer, pRenderTargetVBPass);

		removeResource(pTextures[Texture_Lighting]);
		removeResource(pTextures[Texture_Composite]);
		removeResource(pTextures[Texture_RaytracedShadows]);
	}

	bool Load(ReloadDesc* pReloadDesc)
	{
		if (pReloadDesc->mType & RELOAD_TYPE_SHADER)
		{
			addShaders();
			addRootSignatures();
			addDescriptorSets();
		}

		if (pReloadDesc->mType & (RELOAD_TYPE_RESIZE | RELOAD_TYPE_RENDERTARGET))
		{
			if (!addSwapChain())
				return false;

			addRenderTargets();
		}

		if (pReloadDesc->mType & (RELOAD_TYPE_SHADER | RELOAD_TYPE_RENDERTARGET))
		{
			addPipelines();
		}

		if (pReloadDesc->mType == RELOAD_TYPE_ALL)
		{
			pCameraController->resetView();
		}

		waitForAllResourceLoads();

		prepareDescriptorSets();

		UserInterfaceLoadDesc uiLoad = {};
		uiLoad.mColorFormat = pSwapChain->ppRenderTargets[0]->mFormat;
		uiLoad.mHeight = mSettings.mHeight;
		uiLoad.mWidth = mSettings.mWidth;
		uiLoad.mLoadType = pReloadDesc->mType;
		loadUserInterface(&uiLoad);

		FontSystemLoadDesc fontLoad = {};
		fontLoad.mColorFormat = pSwapChain->ppRenderTargets[0]->mFormat;
		fontLoad.mHeight = mSettings.mHeight;
		fontLoad.mWidth = mSettings.mWidth;
		fontLoad.mLoadType = pReloadDesc->mType;
		loadFontSystem(&fontLoad);

		initScreenshotInterface(pRenderer, pGraphicsQueue);

		return true;
	}

	void Unload(ReloadDesc* pReloadDesc)
	{
		waitQueueIdle(pGraphicsQueue);

		unloadFontSystem(pReloadDesc->mType);
		unloadUserInterface(pReloadDesc->mType);

		if (pReloadDesc->mType & (RELOAD_TYPE_SHADER | RELOAD_TYPE_RENDERTARGET))
		{
			removePipelines();
		}

		if (pReloadDesc->mType & (RELOAD_TYPE_RESIZE | RELOAD_TYPE_RENDERTARGET))
		{
			removeSwapChain(pRenderer, pSwapChain);
			removeRenderTarget(pRenderer, pRenderTargetDepth);
			removeRenderTargets();
		}

		if (pReloadDesc->mType & RELOAD_TYPE_SHADER)
		{
			removeDescriptorSets();
			removeRootSignatures();
			removeShaders();
		}

		exitScreenshotInterface();
	}

	void Update(float deltaTime)
	{
		updateInputSystem(deltaTime, mSettings.mWidth, mSettings.mHeight);

		pCameraController->update(deltaTime);

		Vector4 lightDir = { 0, 1, 0, 0 };
		mat4    lightRotMat = mat4::rotationX(gLightRotationX) * mat4::rotationZ(gLightRotationZ);

		lightDir = lightRotMat * lightDir;

		mat4 viewMat = pCameraController->getViewMatrix();
		/************************************************************************/
		// Update Camera
		/************************************************************************/
		const uint32_t width = mSettings.mWidth;
		const uint32_t height = mSettings.mHeight;

		float aspectInverse = (float)height / (float)width;
		constexpr float horizontal_fov = PI / 2.0f;
		constexpr float nearValue = 0.1f;
		constexpr float farValue = 6000.f;
		CameraMatrix projMat = CameraMatrix::perspectiveReverseZ(horizontal_fov, aspectInverse, nearValue, farValue);

		gCameraUniformData.mView = viewMat;
		gCameraUniformData.mProject = projMat;
		gCameraUniformData.mViewProject = projMat * viewMat;
		gCameraUniformData.mInvProj = CameraMatrix::inverse(projMat);
		gCameraUniformData.mInvView = inverse(viewMat);
		gCameraUniformData.mInvViewProject = CameraMatrix::inverse(gCameraUniformData.mViewProject);
		gCameraUniformData.mNear = nearValue;
		gCameraUniformData.mFarNearDiff = farValue - nearValue;    // if OpenGL convention was used this would be 2x the value
		gCameraUniformData.mFarNear = nearValue * farValue;
		gCameraUniformData.mCameraPos = vec4(pCameraController->getViewPosition(), 1.0f);

		gCameraUniformData.mTwoOverRes = vec2(1.5f / width, 1.5f / height);

		for (int32_t i = 0; i < MESH_COUNT; ++i)
		{
			gMeshInfoUniformData[i][gFrameIndex].mWorldMat = SponzaProp.WorldMatrix;
			gMeshInfoUniformData[i][gFrameIndex].mWorldViewProjMat = gCameraUniformData.mViewProject * gMeshInfoUniformData[i][gFrameIndex].mWorldMat;
		}

		//update Shadow pass constant buffer
		{
			gShadowPassUniformData.mRTSize = vec4(
				(float)mSettings.mWidth,
				(float)mSettings.mHeight,
				1.0f / mSettings.mWidth,
				1.0f / mSettings.mHeight);

			gShadowPassUniformData.mLightDir = lightDir;
		}

		//update Lighting pass constant buffer
		{
			gLightPassUniformData.mRTSize = vec4(
				(float)mSettings.mWidth,
				(float)mSettings.mHeight,
				1.0f / mSettings.mWidth,
				1.0f / mSettings.mHeight);
			gLightPassUniformData.mLightDir = lightDir;
		}

		//update Composite pass constant buffer
		{
			gDefaultPassUniformData.mRTSize = vec4(
				(float)mSettings.mWidth,
				(float)mSettings.mHeight,
				1.0f / mSettings.mWidth,
				1.0f / mSettings.mHeight);
		}

		gVBConstants[gFrameIndex].transform[VIEW_CAMERA].mvp = gCameraUniformData.mViewProject.getPrimaryMatrix() * gMeshInfoUniformData[0][gFrameIndex].mWorldMat;
		gVBConstants[gFrameIndex].cullingViewports[VIEW_CAMERA].windowSize = { (float)mSettings.mWidth, (float)mSettings.mHeight };
		gVBConstants[gFrameIndex].cullingViewports[VIEW_CAMERA].sampleCount = 1;

		gFrameNumber++;

		//uiSetComponentActive(pDebugTexturesWindow, gShowDebugTargets);
	}

	void drawVisibilityBufferPass(Cmd* cmd)
	{
		RenderTargetBarrier barriers[] = { 
			{ pRenderTargetVBPass, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_RENDER_TARGET },
			{ pRenderTargetDepth, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE }
		};
		cmdResourceBarrier(cmd, 0, NULL, 0, NULL, 2, barriers);

		LoadActionsDesc loadActions = {};
		loadActions.mLoadActionsColor[0] = LOAD_ACTION_CLEAR;
		loadActions.mClearColorValues[0] = pRenderTargetVBPass->mClearValue;
		loadActions.mLoadActionDepth = LOAD_ACTION_CLEAR;
		loadActions.mClearDepth = pRenderTargetDepth->mClearValue;

		cmdBindRenderTargets(cmd, 1, &pRenderTargetVBPass, pRenderTargetDepth, &loadActions, NULL, NULL, -1, -1);
		cmdSetViewport(cmd, 0.0f, 0.0f, (float)pRenderTargetVBPass->mWidth, (float)pRenderTargetVBPass->mHeight, 0.0f, 1.0f);
		cmdSetScissor(cmd, 0, 0, pRenderTargetVBPass->mWidth, pRenderTargetVBPass->mHeight);

		Buffer* pIndexBuffer = pVisibilityBuffer->ppFilteredIndexBuffer[VIEW_CAMERA];
		//Buffer* pIndirectMaterialBuffer = pVisibilityBuffer->ppIndirectDataIndexBuffer[0];

		cmdBindIndexBuffer(cmd, pIndexBuffer, INDEX_TYPE_UINT32, 0);


		Buffer* pVertexBuffersPosTex[] = { SponzaProp.Geom->pVertexBuffers[0],
			SponzaProp.Geom->pVertexBuffers[1] };

		cmdBindPipeline(cmd, pPipelineVBPass);

		cmdBindDescriptorSet(cmd, gFrameIndex, pDescriptorSetVBPass);
		cmdBindVertexBuffer(cmd, 2, pVertexBuffersPosTex, SponzaProp.Geom->mVertexStrides, NULL);

		cmdBeginGpuTimestampQuery(cmd, gGpuProfileToken, "VB pass Opaque");

		uint64_t indirectBufferByteOffset = GET_INDIRECT_DRAW_ELEM_INDEX(VIEW_CAMERA, GEOMSET_OPAQUE, 0) * sizeof(uint32_t);
		uint64_t indirectBufferCounterByteOffset = indirectBufferByteOffset + DRAW_COUNTER_SLOT_OFFSET_IN_BYTES;
		Buffer* pIndirectBufferPositionOnly = pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[0];
		cmdExecuteIndirect(
			cmd, pCmdSignatureVBPass, gPerFrameData[gFrameIndex].gDrawCount, pIndirectBufferPositionOnly, indirectBufferByteOffset, pIndirectBufferPositionOnly,
			indirectBufferCounterByteOffset);

		cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);

		cmdEndGpuTimestampQuery(cmd, gGpuProfileToken);
	}

	void Draw()
	{
		if (pSwapChain->mEnableVsync != mSettings.mVSyncEnabled)
		{
			waitQueueIdle(pGraphicsQueue);
			::toggleVSync(pRenderer, &pSwapChain);
		}

		uint32_t swapchainImageIndex;
		acquireNextImage(pRenderer, pSwapChain, pImageAcquiredSemaphore, NULL, &swapchainImageIndex);

		RenderTarget* pRenderTarget = pSwapChain->ppRenderTargets[swapchainImageIndex];
		GpuCmdRingElement elem = getNextGpuCmdRingElement(&gGraphicsCmdRing, true, 1);
		FenceStatus   fenceStatus;
		getFenceStatus(pRenderer, elem.pFence, &fenceStatus);
		if (FENCE_STATUS_INCOMPLETE == fenceStatus)
			waitForFences(pRenderer, 1, &elem.pFence);

		gPerFrameData[gFrameIndex].gEyeObjectSpace[VIEW_CAMERA] = (gCameraUniformData.mInvView
			* vec4(0.f, 0.f, 0.f, 1.f)).getXYZ();
		gPerFrameData[gFrameIndex].gEyeObjectSpace[VIEW_SHADOW] = gPerFrameData[gFrameIndex].gEyeObjectSpace[VIEW_CAMERA];

		gVBConstants[gFrameIndex].transform[VIEW_SHADOW].mvp = gVBConstants[VIEW_CAMERA].transform[VIEW_SHADOW].mvp;
		gVBConstants[gFrameIndex].cullingViewports[VIEW_SHADOW] = gVBConstants[gFrameIndex].cullingViewports[VIEW_CAMERA];

		/************************************************************************/
		// Update uniform buffers
		/************************************************************************/
		for (uint32_t j = 0; j < MESH_COUNT; ++j)
		{
			BufferUpdateDesc viewProjCbv = { pBufferMeshTransforms[j][gFrameIndex] };
			beginUpdateResource(&viewProjCbv);
			memcpy(viewProjCbv.pMappedData, &gMeshInfoUniformData[j][gFrameIndex], sizeof(MeshInfoUniformBlock));
			endUpdateResource(&viewProjCbv);
		}
		
		BufferUpdateDesc cameraCbv = { pBufferCameraUniform[gFrameIndex] };
		beginUpdateResource(&cameraCbv);
		memcpy(cameraCbv.pMappedData, &gCameraUniformData, sizeof(CameraUniform));
		endUpdateResource(&cameraCbv);

		BufferUpdateDesc desc = { pShadowpassUniformBuffer[gFrameIndex] };
		beginUpdateResource(&desc);
		memcpy(desc.pMappedData, &gShadowPassUniformData, sizeof(gShadowPassUniformData));
		endUpdateResource(&desc);

		desc = { pLightpassUniformBuffer[gFrameIndex] };
		beginUpdateResource(&desc);
		memcpy(desc.pMappedData, &gLightPassUniformData, sizeof(gLightPassUniformData));
		endUpdateResource(&desc);

		BufferUpdateDesc updateVisibilityBufferConstantDesc = { pBufferVBConstants[gFrameIndex] };
		beginUpdateResource(&updateVisibilityBufferConstantDesc);
		memcpy(updateVisibilityBufferConstantDesc.pMappedData, &gVBConstants[gFrameIndex], sizeof(PerFrameVBConstants));
		endUpdateResource(&updateVisibilityBufferConstantDesc);

		resetCmdPool(pRenderer, elem.pCmdPool);

		Cmd* cmd = elem.pCmds[0];
		beginCmd(cmd);

		cmdBeginGpuFrameProfile(cmd, gGpuProfileToken);

		// Visibility Prepass *********************************************************************************
		{
			TriangleFilteringPassDesc triangleFilteringDesc = {};
			triangleFilteringDesc.pFilterContainers = pFilterContainers;
			triangleFilteringDesc.mNumContainers = gMeshCount;
			triangleFilteringDesc.mCullClusters = false;

			triangleFilteringDesc.mNumCullingViewports = NUM_CULLING_VIEWPORTS;
			triangleFilteringDesc.pViewportObjectSpace = gPerFrameData[gFrameIndex].gEyeObjectSpace;

			triangleFilteringDesc.pPipelineClearBuffers = pPipelineClearBuffers;
			triangleFilteringDesc.pPipelineTriangleFiltering = pPipelineTriangleFiltering;
			triangleFilteringDesc.pPipelineBatchCompaction = pPipelineBatchCompaction;

			triangleFilteringDesc.pDescriptorSetClearBuffers = pDescriptorSetClearBuffers;
			triangleFilteringDesc.pDescriptorSetTriangleFiltering = pDescriptorSetTriangleFiltering[0];
			triangleFilteringDesc.pDescriptorSetTriangleFilteringPerFrame = pDescriptorSetTriangleFiltering[1];
			triangleFilteringDesc.pDescriptorSetBatchCompaction = pDescriptorSetBatchCompaction;

			triangleFilteringDesc.mFrameIndex = gFrameIndex;
			triangleFilteringDesc.mBuffersIndex = 0;  // We don't use Async Compute for triangle filtering, we just have 1 buffer
			triangleFilteringDesc.mGpuProfileToken = gGpuProfileToken;
			triangleFilteringDesc.mClearThreadCount = CLEAR_THREAD_COUNT;
			FilteringStats stats = cmdVisibilityBufferTriangleFilteringPass(pVisibilityBuffer, cmd, &triangleFilteringDesc);

			gPerFrameData[gFrameIndex].gDrawCount = stats.mTotalDrawCount;
			{
				const uint32_t numBarriers = NUM_CULLING_VIEWPORTS + 2;
				uint32_t       index = 0;
				BufferBarrier  barriers2[numBarriers] = {};
				barriers2[index++] = { pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[0],
					RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
				for (uint32_t i = 0; i < NUM_CULLING_VIEWPORTS; ++i)
				{
					barriers2[index++] = { pVisibilityBuffer->ppFilteredIndexBuffer[i],
						RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDEX_BUFFER | RESOURCE_STATE_SHADER_RESOURCE };
				}
				barriers2[index++] = { pVisibilityBuffer->ppIndirectDataIndexBuffer[0], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE };
				cmdResourceBarrier(cmd, index, barriers2, 0, NULL, 0, NULL);
			}

			drawVisibilityBufferPass(cmd);

			cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);
			// Transfer DepthBuffer and normals to SRV State
			RenderTargetBarrier barriers[] =
			{
				{ pRenderTargetDepth, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE },
				{ pRenderTargetVBPass, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_SHADER_RESOURCE }
			};
			TextureBarrier uav = { pTextures[Texture_RaytracedShadows], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
			cmdResourceBarrier(cmd, 0, NULL, 1, &uav, 2, barriers);
		}

		// Raytraced shadow pass ************************************************************************
		{
			cmdBeginGpuTimestampQuery(cmd, gGpuProfileToken, "Raytraced shadow Pass");

			cmdBindPipeline(cmd, pPipeline[RaytracedShadows]);
			cmdBindDescriptorSet(cmd, Texture_RaytracedShadows, pDescriptorSetCompNonFreq);
			cmdBindDescriptorSet(cmd, gDataBufferCount * Texture_RaytracedShadows + gFrameIndex, pDescriptorSetCompFreq);

			const uint32_t threadGroupSizeX = mSettings.mWidth / 8 + 1;
			const uint32_t threadGroupSizeY = mSettings.mHeight / 8 + 1;

			cmdDispatch(cmd, threadGroupSizeX, threadGroupSizeY, 1);

			cmdEndGpuTimestampQuery(cmd, gGpuProfileToken);
		}

		// Lighting pass *********************************************************************************
		{
			cmdBeginGpuTimestampQuery(cmd, gGpuProfileToken, "Lighting Pass");

			// Transfer shadowbuffer to SRV and lightbuffer to UAV states
			TextureBarrier barriers[] =
			{
				{ pTextures[Texture_RaytracedShadows], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE },
				{ pTextures[Texture_Lighting], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS }
			};

			cmdResourceBarrier(cmd, 0, NULL, 2, barriers, 0, NULL);

			cmdBindPipeline(cmd, pPipeline[Lighting]);
			cmdBindDescriptorSet(cmd, Texture_Lighting, pDescriptorSetCompNonFreq);
			cmdBindDescriptorSet(cmd, gDataBufferCount * Texture_Lighting + gFrameIndex, pDescriptorSetCompFreq);

			const uint32_t threadGroupSizeX = mSettings.mWidth / 16 + 1;
			const uint32_t threadGroupSizeY = mSettings.mHeight / 16 + 1;

			cmdDispatch(cmd, threadGroupSizeX, threadGroupSizeY, 1);

			cmdEndGpuTimestampQuery(cmd, gGpuProfileToken);
		}

		// Composite pass *********************************************************************************
		{
			cmdBeginGpuTimestampQuery(cmd, gGpuProfileToken, "Composite Pass");

			// Transfer albedo and lighting to SRV State
			TextureBarrier barriers[] =
			{
				{ pTextures[Texture_Lighting], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE },
				{ pTextures[Texture_Composite], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS }
			};
			cmdResourceBarrier(cmd, 0, NULL, 2, barriers, 0, NULL);

			cmdBindPipeline(cmd, pPipeline[Composite]);
			cmdBindDescriptorSet(cmd, Texture_Composite, pDescriptorSetCompNonFreq);

			const uint32_t threadGroupSizeX = mSettings.mWidth / 16 + 1;
			const uint32_t threadGroupSizeY = mSettings.mHeight / 16 + 1;

			cmdDispatch(cmd, threadGroupSizeX, threadGroupSizeY, 1);

			cmdEndGpuTimestampQuery(cmd, gGpuProfileToken);

			RenderTargetBarrier rtBarrier = { pRenderTarget, RESOURCE_STATE_PRESENT, RESOURCE_STATE_RENDER_TARGET };
			barriers[0] = { pTextures[Texture_Composite], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };

			cmdResourceBarrier(cmd, 0, NULL, 1, barriers, 1, &rtBarrier);
		}

		// Copy results to the backbuffer & draw text *****************************************************************
		{
			LoadActionsDesc loadActions = {};
			cmdBindRenderTargets(cmd, 1, &pRenderTarget, NULL, &loadActions, NULL, NULL, -1, -1);
			cmdSetViewport(cmd, 0.0f, 0.0f, (float)pRenderTarget->mWidth, (float)pRenderTarget->mHeight, 0.0f, 1.0f);
			cmdSetScissor(cmd, 0, 0, pRenderTarget->mWidth, pRenderTarget->mHeight);

			cmdBeginGpuTimestampQuery(cmd, gGpuProfileToken, "Copy to Backbuffer Pass");

			// Draw  results
			cmdBindPipeline(cmd, pPipeline[CopyToBackbuffer]);
			cmdBindDescriptorSet(cmd, 1, pDescriptorSetNonFreq);

			//draw fullscreen triangle
			cmdDraw(cmd, 3, 0);

			cmdEndGpuTimestampQuery(cmd, gGpuProfileToken);

			cmdBeginDebugMarker(cmd, 0, 1, 0, "Draw UI");

			gFrameTimeDraw.mFontColor = 0xff00ffff;
			gFrameTimeDraw.mFontSize = 18.0f;
			gFrameTimeDraw.mFontID = gFontID;
			float2 txtSize = cmdDrawCpuProfile(cmd, float2(8, 15), &gFrameTimeDraw);
			cmdDrawGpuProfile(cmd, float2(8.f, txtSize.y + 75.f), gGpuProfileToken, &gFrameTimeDraw);

			cmdDrawUserInterface(cmd);
			cmdEndDebugMarker(cmd);

			cmdBindRenderTargets(cmd, 0, NULL, NULL, NULL, NULL, NULL, -1, -1);
		}

		{
			const uint32_t numBarriers = NUM_CULLING_VIEWPORTS + 2;
			uint32_t index = 0;
			RenderTargetBarrier barrierPresent = { pRenderTarget, RESOURCE_STATE_RENDER_TARGET, RESOURCE_STATE_PRESENT };
			BufferBarrier barriers2[numBarriers] = {};
			barriers2[index++] = { pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[0],
					RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
			for (uint32_t i = 0; i < NUM_CULLING_VIEWPORTS; ++i)
			{
				barriers2[index++] = { pVisibilityBuffer->ppFilteredIndexBuffer[i],
					RESOURCE_STATE_INDEX_BUFFER | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
			}
			barriers2[index++] = { pVisibilityBuffer->ppIndirectDataIndexBuffer[0], RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
			cmdResourceBarrier(cmd, numBarriers, barriers2, 0, NULL, 1, &barrierPresent);
		}
		cmdEndGpuFrameProfile(cmd, gGpuProfileToken);
		endCmd(cmd);

		FlushResourceUpdateDesc flushUpdateDesc = {};
		flushUpdateDesc.mNodeIndex = 0;
		flushResourceUpdates(&flushUpdateDesc);
		Semaphore* waitSemaphores[2] = { pImageAcquiredSemaphore, flushUpdateDesc.pOutSubmittedSemaphore };

		QueueSubmitDesc submitDesc = {};
		submitDesc.mCmdCount = 1;
		submitDesc.mSignalSemaphoreCount = 1;
		submitDesc.mWaitSemaphoreCount = TF_ARRAY_COUNT(waitSemaphores);
		submitDesc.ppCmds = &cmd;
		submitDesc.ppSignalSemaphores = &elem.pSemaphore;
		submitDesc.ppWaitSemaphores = waitSemaphores;
		submitDesc.pSignalFence = elem.pFence;
		queueSubmit(pGraphicsQueue, &submitDesc);
		QueuePresentDesc presentDesc = {};
		presentDesc.mIndex = swapchainImageIndex;
		presentDesc.mWaitSemaphoreCount = 1;
		presentDesc.ppWaitSemaphores = &elem.pSemaphore;
		presentDesc.pSwapChain = pSwapChain;
		presentDesc.mSubmitDone = true;
		queuePresent(pGraphicsQueue, &presentDesc);
		flipProfiler();

		gFrameIndex = (gFrameIndex + 1) % gDataBufferCount;
	}

	const char* GetName() { return "09a_HybridRaytracing"; }

	void prepareDescriptorSets()
	{
		// Clear Buffers
		{
			uint32_t clearParamsCount = 0;
			DescriptorData clearParams[2] = {};
			clearParams[clearParamsCount].pName = "indirectDrawArgsBuffer";
			clearParams[clearParamsCount++].ppBuffers = &pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[0];
			clearParams[clearParamsCount].pName = "uncompactedDrawArgsRW";
			clearParams[clearParamsCount++].ppBuffers = &pVisibilityBuffer->ppUncompactedDrawArgumentsBuffer[0];
			updateDescriptorSet(pRenderer, 0, pDescriptorSetClearBuffers, clearParamsCount, clearParams);
		}
		// Triangle Filtering
		{
			DescriptorData filterParams[3] = {};
			filterParams[0].pName = "vertexPositionBuffer";
			filterParams[0].ppBuffers = &SponzaProp.Geom->pVertexBuffers[0];
			filterParams[1].pName = "indexDataBuffer";
			filterParams[1].ppBuffers = &SponzaProp.Geom->pIndexBuffer;
			filterParams[2].pName = "meshConstantsBuffer";
			filterParams[2].ppBuffers = &pBufferMeshConstants;
			updateDescriptorSet(pRenderer, 0, pDescriptorSetTriangleFiltering[0], 3, filterParams);

			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				DescriptorData filterParams[3] = {};
				filterParams[0].pName = "filteredIndicesBuffer";
				filterParams[0].mCount = NUM_CULLING_VIEWPORTS;
				filterParams[0].ppBuffers = &pVisibilityBuffer->ppFilteredIndexBuffer[0];
				filterParams[1].pName = "uncompactedDrawArgsRW";
				filterParams[1].ppBuffers = &pVisibilityBuffer->ppUncompactedDrawArgumentsBuffer[0];
				filterParams[2].pName = "PerFrameVBConstants";
				filterParams[2].ppBuffers = &pBufferVBConstants[i];
				updateDescriptorSet(pRenderer, i, pDescriptorSetTriangleFiltering[1], 3, filterParams);
			}
		}
		// Batch Compaction
		{
			uint32_t batchCompactionParams = 0;
			DescriptorData compactParams[4] = {};
			compactParams[batchCompactionParams].pName = "indirectDrawArgsBuffer";
			compactParams[batchCompactionParams].mBindICB = true;
			compactParams[batchCompactionParams].pICBName = "icb";
			compactParams[batchCompactionParams++].ppBuffers = &pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[0];
			compactParams[batchCompactionParams].pName = "uncompactedDrawArgs";
			compactParams[batchCompactionParams++].ppBuffers = &pVisibilityBuffer->ppUncompactedDrawArgumentsBuffer[0];
			compactParams[batchCompactionParams].pName = "indirectMaterialBuffer";
			compactParams[batchCompactionParams++].ppBuffers = &pVisibilityBuffer->ppIndirectDataIndexBuffer[0];
			if (pRenderer->pGpu->mSettings.mIndirectCommandBuffer)
			{
				// Required to generate ICB (to bind index buffer)
				compactParams[batchCompactionParams].pName = "filteredIndicesBuffer";
				compactParams[batchCompactionParams].mCount = NUM_CULLING_VIEWPORTS;
				compactParams[batchCompactionParams++].ppBuffers = &pVisibilityBuffer->ppFilteredIndexBuffer[0];
			}

			updateDescriptorSet(pRenderer, 0, pDescriptorSetBatchCompaction, batchCompactionParams, compactParams);
		}

		// VB Pass
		{
			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				DescriptorData objectParams[1] = {};
				objectParams[0].pName = "objectUniformBlock";
				objectParams[0].ppBuffers = &pBufferMeshTransforms[0][i];
				// use if alpha tested geom set is used
				//objectParams[1].pName = "indirectMaterialBuffer";
				//objectParams[1].ppBuffers = &pVisibilityBuffer->ppIndirectDataIndexBuffer[0];
				updateDescriptorSet(pRenderer, i, pDescriptorSetVBPass, 1, objectParams);
			}
		}

		DescriptorDataRange dataRange = { GET_INDIRECT_DRAW_ELEM_INDEX(VIEW_CAMERA, 0, 0) * sizeof(uint32_t),
					MAX_DRAWS_INDIRECT_ELEMENTS * sizeof(uint32_t), sizeof(uint32_t) };

		// Lighting
		{
			DescriptorData params[6] = {};
			params[0].pName = "vbPassTexture";
			params[0].ppTextures = &pRenderTargetVBPass->pTexture;
			params[1].pName = "vertexPos";
			params[1].ppBuffers = &SponzaProp.Geom->pVertexBuffers[0];
			params[2].pName = "vertexTexCoord";
			params[2].ppBuffers = &SponzaProp.Geom->pVertexBuffers[1];
			params[3].pName = "vertexNormal";
			params[3].ppBuffers = &SponzaProp.Geom->pVertexBuffers[2];
			params[4].pName = "shadowbuffer";
			params[4].ppTextures = &pTextures[Texture_RaytracedShadows];
			params[5].pName = "outputRT";
			params[5].ppTextures = &pTextures[Texture_Lighting];
			updateDescriptorSet(pRenderer, Texture_Lighting, pDescriptorSetCompNonFreq, 6, params);
			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				DescriptorData params[5] = {};
				params[0].pName = "cbPerPass";
				params[0].ppBuffers = &pLightpassUniformBuffer[i];
				params[1].pName = "cameraUniformBlock";
				params[1].ppBuffers = &pBufferCameraUniform[i];
				params[2].pName = "indirectMaterialBuffer";
				params[2].ppBuffers = &pVisibilityBuffer->ppIndirectDataIndexBuffer[0];
				params[3].pName = "filteredIndexBuffer";
				params[3].ppBuffers = &pVisibilityBuffer->ppFilteredIndexBuffer[VIEW_CAMERA];
				params[4].pName = "indirectDrawArgs";
				params[4].pRanges = &dataRange;
				params[4].ppBuffers = &pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[0];
				updateDescriptorSet(pRenderer, Texture_Lighting*gDataBufferCount + i, pDescriptorSetCompFreq, 5, params);
			}
		}

		// Raytraced Shadows
		{
			DescriptorData params[7] = {};
			params[0].pName = "depthBuffer";
			params[0].ppTextures = &pRenderTargetDepth->pTexture;
			params[1].pName = "vbPassTexture";
			params[1].ppTextures = &pRenderTargetVBPass->pTexture;
			params[2].pName = "vertexPos";
			params[2].ppBuffers = &SponzaProp.Geom->pVertexBuffers[0];
			params[3].pName = "vertexTexCoord";
			params[3].ppBuffers = &SponzaProp.Geom->pVertexBuffers[1];
			params[4].pName = "vertexNormal";
			params[4].ppBuffers = &SponzaProp.Geom->pVertexBuffers[2];
			params[5].pName = "BVHTree";
			params[5].ppBuffers = &BVHBoundingBoxesBuffer;
			params[6].pName = "outputShadowRT";
			params[6].ppTextures = &pTextures[Texture_RaytracedShadows];
			updateDescriptorSet(pRenderer, Texture_RaytracedShadows, pDescriptorSetCompNonFreq, 7, params);
			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				DescriptorData params[5] = {};
				params[0].pName = "cbPerPass";
				params[0].ppBuffers = &pShadowpassUniformBuffer[i];
				params[1].pName = "cameraUniformBlock";
				params[1].ppBuffers = &pBufferCameraUniform[i];
				params[2].pName = "indirectMaterialBuffer";
				params[2].ppBuffers = &pVisibilityBuffer->ppIndirectDataIndexBuffer[0];
				params[3].pName = "filteredIndexBuffer";
				params[3].ppBuffers = &pVisibilityBuffer->ppFilteredIndexBuffer[VIEW_CAMERA];
				params[4].pName = "indirectDrawArgs";
				params[4].pRanges = &dataRange;
				params[4].ppBuffers = &pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[0];
				updateDescriptorSet(pRenderer, Texture_RaytracedShadows*gDataBufferCount + i, pDescriptorSetCompFreq, 5, params);
			}
		}

		// Composite
		{
			DescriptorData params[6] = {};
			params[0].pName = "vbPassTexture";
			params[0].ppTextures = &pRenderTargetVBPass->pTexture;
			params[1].pName = "diffuseMaps";
			params[1].mCount = gMaterialCount;
			params[1].ppTextures = gDiffuseMapsStorage;
			params[2].pName = "vertexPos";
			params[2].ppBuffers = &SponzaProp.Geom->pVertexBuffers[0];
			params[3].pName = "vertexTexCoord";
			params[3].ppBuffers = &SponzaProp.Geom->pVertexBuffers[1];
			params[4].pName = "lightbuffer";
			params[4].ppTextures = &pTextures[Texture_Lighting];
			params[5].pName = "outputRT";
			params[5].ppTextures = &pTextures[Texture_Composite];
			updateDescriptorSet(pRenderer, Texture_Composite, pDescriptorSetCompNonFreq, 6, params);
			for (uint32_t i = 0; i < gDataBufferCount; ++i)
			{
				DescriptorData params[5] = {};
				params[0].pName = "cbPerPass";
				params[0].ppBuffers = &pShadowpassUniformBuffer[i];
				params[1].pName = "cameraUniformBlock";
				params[1].ppBuffers = &pBufferCameraUniform[i];
				params[2].pName = "indirectMaterialBuffer";
				params[2].ppBuffers = &pVisibilityBuffer->ppIndirectDataIndexBuffer[0];
				params[3].pName = "filteredIndexBuffer";
				params[3].ppBuffers = &pVisibilityBuffer->ppFilteredIndexBuffer[VIEW_CAMERA];
				params[4].pName = "indirectDrawArgs";
				params[4].pRanges = &dataRange;
				params[4].ppBuffers = &pVisibilityBuffer->ppFilteredIndirectDrawArgumentsBuffers[0];
				updateDescriptorSet(pRenderer, Texture_Composite* gDataBufferCount + i, pDescriptorSetCompFreq, 5, params);
			}
		}

		// Display
		{
			DescriptorData params[1] = {};
			params[0].pName = "inputRT";
			params[0].ppTextures = &pTextures[Texture_Composite];
			updateDescriptorSet(pRenderer, 1, pDescriptorSetNonFreq, 1, params);
		}
	}

	bool addSwapChain()
	{
		SwapChainDesc swapChainDesc = {};
		swapChainDesc.mWindowHandle = pWindow->handle;
		swapChainDesc.ppPresentQueues = &pGraphicsQueue;
		swapChainDesc.mPresentQueueCount = 1;
		swapChainDesc.mWidth = mSettings.mWidth;
		swapChainDesc.mHeight = mSettings.mHeight;
		swapChainDesc.mImageCount = getRecommendedSwapchainImageCount(pRenderer, &pWindow->handle);
		swapChainDesc.mColorFormat = getRecommendedSwapchainFormat(true, true);
		swapChainDesc.mEnableVsync = false;
		::addSwapChain(pRenderer, &swapChainDesc, &pSwapChain);

		return pSwapChain != NULL;
	}

	void addDescriptorSets()
	{
		// Clear buffers
		DescriptorSetDesc setDesc = { pRootSignatureClearBuffers, DESCRIPTOR_UPDATE_FREQ_NONE, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetClearBuffers);
		// Triangle filtering
		setDesc = { pRootSignatureTriangleFiltering, DESCRIPTOR_UPDATE_FREQ_NONE, 1 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetTriangleFiltering[0]);
		setDesc = { pRootSignatureTriangleFiltering, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetTriangleFiltering[1]);
		// Batch compaction
		setDesc = { pRootSignatureBatchCompaction, DESCRIPTOR_UPDATE_FREQ_NONE, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetBatchCompaction);

		// vb pass
		setDesc = { pRootSignatureVBPass, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetVBPass);

		// display
		setDesc = { pRootSignature, DESCRIPTOR_UPDATE_FREQ_NONE, 2 };
		addDescriptorSet(pRenderer, &setDesc, &pDescriptorSetNonFreq);

		// Textures
		DescriptorSetDesc compDesc = { pRootSignatureComp, DESCRIPTOR_UPDATE_FREQ_NONE, TextureCount };
		addDescriptorSet(pRenderer, &compDesc, &pDescriptorSetCompNonFreq);
		compDesc = { pRootSignatureComp, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gDataBufferCount * TextureCount };
		addDescriptorSet(pRenderer, &compDesc, &pDescriptorSetCompFreq);
	}

	void removeDescriptorSets()
	{
		removeDescriptorSet(pRenderer, pDescriptorSetClearBuffers);
		removeDescriptorSet(pRenderer, pDescriptorSetTriangleFiltering[0]);
		removeDescriptorSet(pRenderer, pDescriptorSetTriangleFiltering[1]);
		removeDescriptorSet(pRenderer, pDescriptorSetBatchCompaction);
		removeDescriptorSet(pRenderer, pDescriptorSetVBPass);

		removeDescriptorSet(pRenderer, pDescriptorSetNonFreq);

		removeDescriptorSet(pRenderer, pDescriptorSetCompNonFreq);
		removeDescriptorSet(pRenderer, pDescriptorSetCompFreq);
	}

	void addRootSignatures()
	{
		RootSignatureDesc clearBuffersRootDesc = { &pShaderClearBuffers, 1 };
		addRootSignature(pRenderer, &clearBuffersRootDesc, &pRootSignatureClearBuffers);

		RootSignatureDesc triangleFilteringRootDesc = { &pShaderTriangleFiltering, 1 };
		addRootSignature(pRenderer, &triangleFilteringRootDesc, &pRootSignatureTriangleFiltering);

		RootSignatureDesc batchCompactionRootDesc = { &pShaderBatchCompaction, 1 };
		addRootSignature(pRenderer, &batchCompactionRootDesc, &pRootSignatureBatchCompaction);

		RootSignatureDesc vbPassRootDesc = {};
		vbPassRootDesc.mShaderCount = 1;
		vbPassRootDesc.ppShaders = &pShaderVBPass;
#ifndef TARGET_IOS
		vbPassRootDesc.mMaxBindlessTextures = TOTAL_IMGS;
#endif
		addRootSignature(pRenderer, &vbPassRootDesc, &pRootSignatureVBPass);

		const char* pStaticSamplers[] = { "samplerLinear" };
		RootSignatureDesc rootDesc = {};
		rootDesc.mStaticSamplerCount = 1;
		rootDesc.ppStaticSamplerNames = pStaticSamplers;
		rootDesc.ppStaticSamplers = &pSamplerLinearWrap;
		rootDesc.mShaderCount = 1;
		rootDesc.ppShaders = &pShader[CopyToBackbuffer];
		addRootSignature(pRenderer, &rootDesc, &pRootSignature);

		uint32_t indirectArgCount = 0;
		IndirectArgumentDescriptor indirectArgs[2] = {};
		if (pRenderer->pGpu->mSettings.mIndirectRootConstant)
		{
			indirectArgs[0].mType = INDIRECT_CONSTANT;
			indirectArgs[0].mIndex = getDescriptorIndexFromName(pRootSignatureVBPass, "indirectRootConstant");
			indirectArgs[0].mByteSize = sizeof(uint32_t);
			++indirectArgCount;
		}
		indirectArgs[indirectArgCount++].mType = INDIRECT_DRAW_INDEX;
		CommandSignatureDesc vbPassDesc = { pRootSignatureVBPass, indirectArgs, indirectArgCount };
		addIndirectCommandSignature(pRenderer, &vbPassDesc, &pCmdSignatureVBPass);

		Sampler* compSamplers[] = {
			pSamplerTrilinearAniso, pSamplerMiplessLinear
		};
		const char* pStaticCompSamplers[] = { "textureSampler", "clampMiplessLinearSampler" };
		Shader* compShaders[] = { pShader[Lighting], pShader[Composite], pShader[RaytracedShadows] };

		RootSignatureDesc rootCompDesc = {};
		rootCompDesc.mShaderCount = 3;
		rootCompDesc.ppShaders = compShaders;
		rootCompDesc.mStaticSamplerCount = 2;
		rootCompDesc.ppStaticSamplers = compSamplers;
		rootCompDesc.ppStaticSamplerNames = pStaticCompSamplers;
#ifndef TARGET_IOS
		rootCompDesc.mMaxBindlessTextures = TOTAL_IMGS;
#endif
		addRootSignature(pRenderer, &rootCompDesc, &pRootSignatureComp);
	}

	void removeRootSignatures()
	{
		removeRootSignature(pRenderer, pRootSignature);
		removeRootSignature(pRenderer, pRootSignatureVBPass);
		removeRootSignature(pRenderer, pRootSignatureComp);
		removeRootSignature(pRenderer, pRootSignatureClearBuffers);
		removeRootSignature(pRenderer, pRootSignatureTriangleFiltering);
		removeRootSignature(pRenderer, pRootSignatureBatchCompaction);

		removeIndirectCommandSignature(pRenderer, pCmdSignatureVBPass);
	}

	void addShaders()
    {
	    // Load shaders for Vis Buffer
		ShaderLoadDesc clearBuffersShaderDesc = {};
		clearBuffersShaderDesc.mStages[0].pFileName =
			pRenderer->pGpu->mSettings.mIndirectCommandBuffer ? "clearVisibilityBuffers_icb.comp" : "clearVisibilityBuffers.comp";
		addShader(pRenderer, &clearBuffersShaderDesc, &pShaderClearBuffers);

		ShaderLoadDesc triangleFilteringShaderDesc = {};
		triangleFilteringShaderDesc.mStages[0].pFileName =
			pRenderer->pGpu->mSettings.mIndirectCommandBuffer ? "triangleFiltering_icb.comp" : "triangleFiltering.comp";
		addShader(pRenderer, &triangleFilteringShaderDesc, &pShaderTriangleFiltering);

		ShaderLoadDesc batchCompactionShaderDesc = {};
		batchCompactionShaderDesc.mStages[0].pFileName =
			pRenderer->pGpu->mSettings.mIndirectCommandBuffer ? "batchCompaction_icb.comp" : "batchCompaction.comp";
		addShader(pRenderer, &batchCompactionShaderDesc, &pShaderBatchCompaction);

#if defined(VULKAN)
		// Some vulkan driver doesn't generate glPrimitiveID without a geometry pass (steam deck as 03/30/2023)
		bool addGeometryPassThrough = gGpuSettings.mAddGeometryPassThrough && pRenderer->mRendererApi == RENDERER_API_VULKAN;
#else
		bool addGeometryPassThrough = false;
#endif
		// No SV_PrimitiveID in pixel shader on ORBIS. Only available in gs stage so we need
#if defined(ORBIS) || defined(PROSPERO)
		addGeometryPassThrough = true;
#endif

	    ShaderLoadDesc shaderVBrepass       = {};
		shaderVBrepass.mStages[0].pFileName = "visibilityBufferPass.vert";
		shaderVBrepass.mStages[0].mFlags =
			SHADER_STAGE_LOAD_FLAG_ENABLE_PS_PRIMITIVEID | SHADER_STAGE_LOAD_FLAG_ENABLE_VR_MULTIVIEW;
		shaderVBrepass.mStages[1].pFileName = "visibilityBufferPass.frag";
		shaderVBrepass.mStages[1].mFlags =
			SHADER_STAGE_LOAD_FLAG_ENABLE_PS_PRIMITIVEID | SHADER_STAGE_LOAD_FLAG_ENABLE_VR_MULTIVIEW;
		if (addGeometryPassThrough)
		{
			// a passthrough gs
			shaderVBrepass.mStages[2].pFileName = "visibilityBufferPass.geom";
		}
	    addShader(pRenderer, &shaderVBrepass, &pShaderVBPass);

	    // shader for Shadow pass
	    ShaderLoadDesc shadowsShader       = {};
	    shadowsShader.mStages[0].pFileName = "raytracedShadowsPass.comp";
	    addShader(pRenderer, &shadowsShader, &pShader[RaytracedShadows]);

	    // shader for Lighting pass
	    ShaderLoadDesc lightingShader       = {};
	    lightingShader.mStages[0].pFileName = "lightingPass.comp";
	    addShader(pRenderer, &lightingShader, &pShader[Lighting]);

	    // shader for Composite pass
	    ShaderLoadDesc compositeShader       = {};
	    compositeShader.mStages[0].pFileName = "compositePass.comp";
	    addShader(pRenderer, &compositeShader, &pShader[Composite]);

	    // Load shaders for copy to backbufferpass
	    ShaderLoadDesc copyShader       = {};
	    copyShader.mStages[0].pFileName = "display.vert";
	    copyShader.mStages[1].pFileName = "display.frag";
	    addShader(pRenderer, &copyShader, &pShader[CopyToBackbuffer]);
    }

    void removeShaders()
	{
		removeShader(pRenderer, pShaderClearBuffers);
		removeShader(pRenderer, pShaderTriangleFiltering);
		removeShader(pRenderer, pShaderBatchCompaction);
		removeShader(pRenderer, pShaderVBPass);
		removeShader(pRenderer, pShader[Lighting]);
		removeShader(pRenderer, pShader[Composite]);
		removeShader(pRenderer, pShader[RaytracedShadows]);
		removeShader(pRenderer, pShader[CopyToBackbuffer]);
	}

	void addPipelines()
	{
		//Create rasteriser state objects
		RasterizerStateDesc rasterStateCullNoneDesc = { CULL_MODE_NONE };
		RasterizerStateDesc rasterStateDesc = { CULL_MODE_FRONT, 0, -3.0f };

		//Create depth state objects
		DepthStateDesc depthStateDesc = {};
		depthStateDesc.mDepthTest = true;
		depthStateDesc.mDepthWrite = true;
		depthStateDesc.mDepthFunc = CMP_GEQUAL;

		DepthStateDesc depthStateNoneDesc = {};
		depthStateNoneDesc.mDepthTest = false;
		depthStateNoneDesc.mDepthWrite = false;
		depthStateNoneDesc.mDepthFunc = CMP_ALWAYS;

		VertexLayout vertexLayoutPositionOnly = {};
		vertexLayoutPositionOnly.mBindingCount = 1;
		vertexLayoutPositionOnly.mAttribCount = 1;
		vertexLayoutPositionOnly.mAttribs[0].mSemantic = SEMANTIC_POSITION;
		vertexLayoutPositionOnly.mAttribs[0].mFormat = TinyImageFormat_R32G32B32_SFLOAT;
		vertexLayoutPositionOnly.mAttribs[0].mBinding = 0;
		vertexLayoutPositionOnly.mAttribs[0].mLocation = 0;
		vertexLayoutPositionOnly.mAttribs[0].mOffset = 0;

		//add vis buffer pipeline
		{
			/************************************************************************/
			// Setup the resources needed for the Visibility Buffer Pipeline
			/******************************/
			PipelineDesc desc = {};
			desc.mGraphicsDesc = {};
			desc.mType = PIPELINE_TYPE_GRAPHICS;
			GraphicsPipelineDesc& vbPassPipelineSettings = desc.mGraphicsDesc;
			vbPassPipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
			vbPassPipelineSettings.mRenderTargetCount = 1;
			vbPassPipelineSettings.pDepthState = &depthStateDesc;
			vbPassPipelineSettings.pColorFormats = &pRenderTargetVBPass->mFormat;
			vbPassPipelineSettings.mSampleCount = pRenderTargetVBPass->mSampleCount;
			vbPassPipelineSettings.mSampleQuality = pRenderTargetVBPass->mSampleQuality;
			vbPassPipelineSettings.mDepthStencilFormat = pRenderTargetDepth->mFormat;
			vbPassPipelineSettings.pRootSignature = pRootSignatureVBPass;
			vbPassPipelineSettings.pVertexLayout = &vertexLayoutPositionOnly;
			vbPassPipelineSettings.mSupportIndirectCommandBuffer = true;
			vbPassPipelineSettings.pRasterizerState = &rasterStateDesc;
			vbPassPipelineSettings.pShaderProgram = pShaderVBPass;
	#if defined(XBOX)
			ExtendedGraphicsPipelineDesc edescs[2] = {};
			edescs[0].type = EXTENDED_GRAPHICS_PIPELINE_TYPE_SHADER_LIMITS;
			initExtendedGraphicsShaderLimits(&edescs[0].shaderLimitsDesc);
			edescs[0].shaderLimitsDesc.maxWavesWithLateAllocParameterCache = 16;

			edescs[1].type = EXTENDED_GRAPHICS_PIPELINE_TYPE_DEPTH_STENCIL_OPTIONS;
			edescs[1].pixelShaderOptions.outOfOrderRasterization = PIXEL_SHADER_OPTION_OUT_OF_ORDER_RASTERIZATION_ENABLE_WATER_MARK_7;
			edescs[1].pixelShaderOptions.depthBeforeShader = PIXEL_SHADER_OPTION_DEPTH_BEFORE_SHADER_ENABLE;

			desc.mExtensionCount = 2;
			desc.pPipelineExtensions = edescs;
	#endif
			addPipeline(pRenderer, &desc, &pPipelineVBPass);
			desc.mExtensionCount = 0;
			desc.mGraphicsDesc = {};

			desc.mType = PIPELINE_TYPE_COMPUTE;
			desc.mComputeDesc = {};

			ComputePipelineDesc& clearBufferPipelineSettings = desc.mComputeDesc;
			clearBufferPipelineSettings.pShaderProgram = pShaderClearBuffers;
			clearBufferPipelineSettings.pRootSignature = pRootSignatureClearBuffers;
			addPipeline(pRenderer, &desc, &pPipelineClearBuffers);

			desc.mComputeDesc = {};
			ComputePipelineDesc& triangleFilteringPipelineSettings = desc.mComputeDesc;
			triangleFilteringPipelineSettings.pShaderProgram = pShaderTriangleFiltering;
			triangleFilteringPipelineSettings.pRootSignature = pRootSignatureTriangleFiltering;
			addPipeline(pRenderer, &desc, &pPipelineTriangleFiltering);

			desc.mComputeDesc = {};
			ComputePipelineDesc& batchCompactionPipelineSettings = desc.mComputeDesc;
			batchCompactionPipelineSettings.pShaderProgram = pShaderBatchCompaction;
			batchCompactionPipelineSettings.pRootSignature = pRootSignatureBatchCompaction;
			addPipeline(pRenderer, &desc, &pPipelineBatchCompaction);
		}

		//create shadows pipeline
		{
			PipelineDesc desc = {};
			desc.mType = PIPELINE_TYPE_COMPUTE;
			ComputePipelineDesc& pipelineDesc = desc.mComputeDesc;
			pipelineDesc.pRootSignature = pRootSignatureComp;
			pipelineDesc.pShaderProgram = pShader[RaytracedShadows];
			addPipeline(pRenderer, &desc, &pPipeline[RaytracedShadows]);
		}

		//create lighting pipeline
		{
			PipelineDesc desc = {};
			desc.mType = PIPELINE_TYPE_COMPUTE;
			ComputePipelineDesc& pipelineDesc = desc.mComputeDesc;
			pipelineDesc.pRootSignature = pRootSignatureComp;
			pipelineDesc.pShaderProgram = pShader[Lighting];
			addPipeline(pRenderer, &desc, &pPipeline[Lighting]);
		}

		//create composite pipeline
		{
			PipelineDesc desc = {};
			desc.mType = PIPELINE_TYPE_COMPUTE;
			ComputePipelineDesc& pipelineDesc = desc.mComputeDesc;
			pipelineDesc.pRootSignature = pRootSignatureComp;
			pipelineDesc.pShaderProgram = pShader[Composite];
			addPipeline(pRenderer, &desc, &pPipeline[Composite]);
		}

		//create copy to backbuffer pipeline
		{
			PipelineDesc desc = {};
			desc.mType = PIPELINE_TYPE_GRAPHICS;
			GraphicsPipelineDesc& pipelineSettings = desc.mGraphicsDesc;
			pipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
			pipelineSettings.mRenderTargetCount = 1;
			pipelineSettings.pRasterizerState = &rasterStateCullNoneDesc;
			pipelineSettings.pDepthState = &depthStateNoneDesc;

			pipelineSettings.pColorFormats = &pSwapChain->ppRenderTargets[0]->mFormat;
			pipelineSettings.mSampleCount = pSwapChain->ppRenderTargets[0]->mSampleCount;
			pipelineSettings.mSampleQuality = pSwapChain->ppRenderTargets[0]->mSampleQuality;

			pipelineSettings.pRootSignature = pRootSignature;
			pipelineSettings.pShaderProgram = pShader[CopyToBackbuffer];

			addPipeline(pRenderer, &desc, &pPipeline[CopyToBackbuffer]);
		}
	}

	void removePipelines()
	{
		removePipeline(pRenderer, pPipelineClearBuffers);
		removePipeline(pRenderer, pPipelineTriangleFiltering);
		removePipeline(pRenderer, pPipelineBatchCompaction);
		removePipeline(pRenderer, pPipelineVBPass);
		removePipeline(pRenderer, pPipeline[RaytracedShadows]);
		removePipeline(pRenderer, pPipeline[Lighting]);
		removePipeline(pRenderer, pPipeline[Composite]);
		removePipeline(pRenderer, pPipeline[CopyToBackbuffer]);
	}
};

DEFINE_APPLICATION_MAIN(HybridRaytracing)
