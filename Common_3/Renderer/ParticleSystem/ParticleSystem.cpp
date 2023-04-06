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

#include "../Interfaces/IParticleSystem.h"

#include "../../../Common_3/Graphics/Interfaces/IGraphics.h"
#include "../../../Common_3/Resources/ResourceLoader/Interfaces/IResourceLoader.h"
#include "../../../Common_3/Application/Interfaces/IProfiler.h"
#include "../../../Common_3/Utilities/Interfaces/ILog.h"
#include "../../../Common_3/Utilities/Interfaces/ITime.h"

#include "../../../Common_3/Utilities/ThirdParty/OpenSource/Nothings/stb_ds.h"

#include "../../../Common_3/Utilities/Interfaces/IMemory.h"

#if defined(FORGE_DEBUG)
#define BEGIN_GPU_TIMESTAMP(_cmd, _token, _name)	cmdBeginGpuTimestampQuery(_cmd, _token, _name)
#define END_GPU_TIMESTAMP(_cmd, _token)				cmdEndGpuTimestampQuery(_cmd, _token)
#else
#define BEGIN_GPU_TIMESTAMP(_cmd, _token, _name) do{} while(0)
#define END_GPU_TIMESTAMP(_cmd, _token)          do{} while(0)
#endif

#define SORT_SHADER_VARIANTS 11
FORGE_CONSTEXPR static const uint16_t gSortShaderVariantGroupSizes[] = { 1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024 };

static const uint32_t gImageCount = 3;

typedef struct EmitterAlphaParticleData
{
	uint32_t mAlphaSpriteParticleCount[EMITTER_SECTION_COUNT] = { 0 };
	uint32_t mAlphaMeshParticleCount[EMITTER_SECTION_COUNT * MAX_SPRITE_MESHES] = { 0 };
} EmitterAlphaParticleData;

typedef struct EmitterSecondaryChildData
{
	uint32_t mSecondaryEmitterPrefabID;
	uint32_t mMaxSecondaryEmitters;
} EmitterSecondaryChildData;

typedef struct EmitterInitMap
{
	uint64_t key;   // entity id
	uint32_t value; // staged emitter data index
} EmitterInitMap;

typedef struct EmitterUpdateMap
{
	uint64_t key;   // emitter entity value
	uint32_t value; // index into update staging buffer data 
} EmitterUpdateMap;

typedef struct EmitterAlphaTrackingMap
{
	uint64_t key;                   // emitter entity value
	EmitterAlphaParticleData value; // data on how many alpha particles this emitter has
} EmitterAlphaTrackingMap;

typedef struct EmitterSecondaryTrackingMap
{
	uint64_t key;                    // emitter entity value
	EmitterSecondaryChildData value; // pertinent tracking data for this emitter's possible secondary emitters
} EmitterSecondaryTrackingMap;

// We need to split simulation passes into different root sigs for lowend devices (ie. iOS) due to max amount of resources that can be bound
// TF TODO: there needs to be a better way of doing any of this...?? (need to abstract boiler plate code to  properly manage sig roots, desc sets resources in a cross-platform manner)
#define PARTICLES_COMMON_RESOURCES_SUBSET					1 << 0
#define PARTICLES_CAM_DISTS_RESOURCES_SUBSET				1 << 1
#define PARTICLES_DRAW_ARGS_RESOURCES_SUBSET				1 << 2
#define PARTICLES_DISPATCH_SIM_ARGS_RESOURCES_SUBSET		1 << 3
#define PARTICLES_EMISSION_INIT_SIM_ARGS_RESOURCES_SUBSET	1 << 4
#define PARTICLES_GEOMETRY_RESOURCES_SUBSET					1 << 5
#define PARTICLES_GEOMETRY_INDEX_COUNT_RESOURCES_SUBSET		1 << 6
#define PARTICLES_ALIVE_DRAW_LISTS_RESOURCES_SUBSET			1 << 7
#define PARTICLES_DEPTH_RESOURCES_SUBSET					1 << 8
#define PARTICLES_ALIVE_LIST_RESOURCES_SUBSET				1 << 9
#define PARTICLES_DEAD_LIST_RESOURCES_SUBSET				1 << 10
#define PARTICLES_KILL_LIST_RESOURCES_SUBSET				1 << 11
#define PARTICLES_EMITTER_ID_STACKS_RESOURCES_SUBSET		1 << 12
#define PARTICLES_SPRITE_PAGE_ID_STACKS_RESOURCES_SUBSET	1 << 13
#define PARTICLES_SPRITE_PAGE_FREE_LISTS_RESOURCES_SUBSET	1 << 14
#define PARTICLES_STAGING_RESOURCES_SUBSET					1 << 15
#define PARTICLES_EMITTER_PREFABS_RESOURCES_SUBSET			1 << 16
#define PARTICLES_EMITTER_EVENTS_RESOURCES_SUBSET			1 << 17
#define PARTICLES_SPRITE_RENDER_DATA_RESOURCES_SUBSET		1 << 18
#define PARTICLES_SPRITE_CONSTANTS_RESOURCES_SUBSET			1 << 19
#define PARTICLES_PER_FRAME_CONSTANTS_RESOURCES_SUBSET		1 << 20

// The sim root sigs resources dependencies on resources
#define PARTICLES_NUM_SIM_ROOT_SIGS 5
static const uint32_t gSimRootSigsDependencies[PARTICLES_NUM_SIM_ROOT_SIGS] =
{
	// For each of these, the resources defined will be in a unique AB on Metal.  32 max for iOS Apple3.

	// COMMON RESOURCES 
	PARTICLES_COMMON_RESOURCES_SUBSET |	PARTICLES_SPRITE_RENDER_DATA_RESOURCES_SUBSET | PARTICLES_EMITTER_EVENTS_RESOURCES_SUBSET | 
	PARTICLES_EMITTER_PREFABS_RESOURCES_SUBSET | PARTICLES_CAM_DISTS_RESOURCES_SUBSET | PARTICLES_EMISSION_INIT_SIM_ARGS_RESOURCES_SUBSET | 
	PARTICLES_ALIVE_DRAW_LISTS_RESOURCES_SUBSET | PARTICLES_ALIVE_LIST_RESOURCES_SUBSET | PARTICLES_DEAD_LIST_RESOURCES_SUBSET | 
	PARTICLES_KILL_LIST_RESOURCES_SUBSET | PARTICLES_EMITTER_ID_STACKS_RESOURCES_SUBSET,

	// SIM COLLISION
	PARTICLES_COMMON_RESOURCES_SUBSET | PARTICLES_SPRITE_RENDER_DATA_RESOURCES_SUBSET | PARTICLES_EMITTER_EVENTS_RESOURCES_SUBSET | 
	PARTICLES_DEPTH_RESOURCES_SUBSET | PARTICLES_ALIVE_LIST_RESOURCES_SUBSET | PARTICLES_SPRITE_CONSTANTS_RESOURCES_SUBSET |
	PARTICLES_PER_FRAME_CONSTANTS_RESOURCES_SUBSET,

	// SIM EMIT
	PARTICLES_COMMON_RESOURCES_SUBSET | PARTICLES_SPRITE_RENDER_DATA_RESOURCES_SUBSET | PARTICLES_GEOMETRY_RESOURCES_SUBSET	| 
	PARTICLES_GEOMETRY_INDEX_COUNT_RESOURCES_SUBSET | PARTICLES_ALIVE_LIST_RESOURCES_SUBSET | PARTICLES_DEAD_LIST_RESOURCES_SUBSET |
	PARTICLES_SPRITE_CONSTANTS_RESOURCES_SUBSET,

	// SIM KICKOFF
	PARTICLES_COMMON_RESOURCES_SUBSET | PARTICLES_EMITTER_EVENTS_RESOURCES_SUBSET | PARTICLES_DRAW_ARGS_RESOURCES_SUBSET | 
	PARTICLES_DISPATCH_SIM_ARGS_RESOURCES_SUBSET | PARTICLES_EMISSION_INIT_SIM_ARGS_RESOURCES_SUBSET | PARTICLES_GEOMETRY_INDEX_COUNT_RESOURCES_SUBSET | 
	PARTICLES_EMITTER_ID_STACKS_RESOURCES_SUBSET | PARTICLES_SPRITE_PAGE_FREE_LISTS_RESOURCES_SUBSET | PARTICLES_STAGING_RESOURCES_SUBSET |
	PARTICLES_SPRITE_PAGE_ID_STACKS_RESOURCES_SUBSET | PARTICLES_SPRITE_CONSTANTS_RESOURCES_SUBSET,

	// SIM UPDATE
	PARTICLES_COMMON_RESOURCES_SUBSET | PARTICLES_SPRITE_RENDER_DATA_RESOURCES_SUBSET | PARTICLES_DRAW_ARGS_RESOURCES_SUBSET | 
	PARTICLES_CAM_DISTS_RESOURCES_SUBSET | PARTICLES_ALIVE_DRAW_LISTS_RESOURCES_SUBSET | PARTICLES_ALIVE_LIST_RESOURCES_SUBSET | 
	PARTICLES_DEAD_LIST_RESOURCES_SUBSET | PARTICLES_KILL_LIST_RESOURCES_SUBSET | PARTICLES_SPRITE_CONSTANTS_RESOURCES_SUBSET
};

// Sim shader dependencies index into gSimRootSigsDependencies so we can create the correct root sigs / desc sets
#define PARTICLES_SIM_CLEAR_DRAW_ARGS_ROOT_SIG_INDEX				0
#define PARTICLES_SIM_CLEAR_SIM_ARGS_ROOT_SIG_INDEX					0
#define PARTICLES_SIM_EXIT_ROOT_SIG_INDEX							0
#define PARTICLES_SIM_FINISH_ROOT_SIG_INDEX							0
#define PARTICLES_SIM_INIT_ROOT_SIG_INDEX							0
#define PARTICLES_SIM_KILL_ROOT_SIG_INDEX							0
#define PARTICLES_SIM_SORT_ROOT_SIG_INDEX							0
#define PARTICLES_SIM_COLLISION_ROOT_SIG_INDEX						1
#define PARTICLES_SIM_EMIT_ROOT_SIG_INDEX							2
#define PARTICLES_SIM_KICKOFF_ROOT_SIG_INDEX						3
#define PARTICLES_SIM_UPDATE_ROOT_SIG_INDEX							4


struct ParticlesPrivate
{
	Shader* pShaderSpriteRendering = nullptr;
	Shader* pShaderSpriteMeshRendering = nullptr;
	Shader* pShaderSpriteInit = nullptr;
	Shader* pShaderSpriteClearInitDispArgs = nullptr;
	Shader* pShaderSpriteExit = nullptr;
	Shader* pShaderSpriteEmit = nullptr;
	Shader* pShaderSpriteClearEmitDispArgs = nullptr;
	Shader* pShaderSpriteClear = nullptr;
	Shader* pShaderSpriteKickoff = nullptr;
	Shader* pShaderSpriteUpdate = nullptr;
	Shader* pShaderSpriteCollision = nullptr;
	Shader* ppShaderSpriteSort[SORT_SHADER_VARIANTS * 2] = { nullptr };
	Shader* pShaderSpriteKill = nullptr;
	Shader* pShaderSpriteFinish = nullptr;
	Shader* pShaderSpriteRainBlockerCollision = nullptr;
	Shader* pShaderForceFieldSpriteRendering = nullptr;
	Shader* pShaderForceFieldMeshRendering = nullptr;
	uint32_t mShaderSortVariantCount = 0; // gSortShaderVariantGroupSizes[mShaderSortVariantCount - 1] is the maximum group size supported by the selected GPU
	uint32_t mShaderSortMaxGroupSize = 0;

	Sampler* pSamplerPointWrap = nullptr;

	RootSignature* pRootSignatureSpriteRendering = nullptr;
	
	RootSignature* pRootSignaturesSpriteSimulation[PARTICLES_NUM_SIM_ROOT_SIGS] = { nullptr };
	uint32_t mSpriteSimulationPushConstantIndices[PARTICLES_NUM_SIM_ROOT_SIGS] = { 0 };
	DescriptorSet* pDescriptorSetsSpriteSimulation[PARTICLES_NUM_SIM_ROOT_SIGS] = { nullptr };
	CommandSignature* pCmdSignaturesSpriteSimulationPass[PARTICLES_NUM_SIM_ROOT_SIGS] = { nullptr };
	DescriptorSet* pDescriptorSetsSpriteConstantsSimulation[PARTICLES_NUM_SIM_ROOT_SIGS] = { nullptr };

	Pipeline* pPipelineSpriteRendering[PARTICLE_BLEND_STATE_TOTAL_COUNT] = { nullptr };
	Pipeline* pPipelineSpriteMeshRendering[PARTICLE_BLEND_STATE_TOTAL_COUNT] = { nullptr };
	Pipeline* pPipelineSpriteInit = nullptr;
	Pipeline* pPipelineSpriteClearInitDispArgs = nullptr;
	Pipeline* pPipelineSpriteExit = nullptr;
	Pipeline* pPipelineSpriteKickoff = nullptr;
	Pipeline* pPipelineSpriteEmit = nullptr;
	Pipeline* pPipelineSpriteClearEmitDispArgs = nullptr;
	Pipeline* pPipelineSpriteClear = nullptr;
	Pipeline* pPipelineSpriteUpdate = nullptr;
	Pipeline* pPipelineSpriteCollision = nullptr;
	Pipeline* pPipelineSpriteKill = nullptr;
	Pipeline* pPipelineSpriteFinish = nullptr;
	Pipeline* ppPipelineSpriteSort[SORT_SHADER_VARIANTS * 2] = { nullptr }; // times 2 because of sprite and mesh shaders, valid shaders expand indexes [0, mShaderSortVariantCount * 2)
	Pipeline* pPipelineSpriteRainBlockerCollision = nullptr;

	DescriptorSet* pDescriptorSetSpriteConstantsRendering = nullptr;
	DescriptorSet* pDescriptorSetSpriteRendering = nullptr;
	DescriptorSet* pDescriptorSetForceFieldSpriteRendering = nullptr;
	
	ParticlePerFrameConstants mPerFrameConstants[gImageCount] = {};
	SpriteConstantData mSpriteConstants[gImageCount] = {};

	EmitterData* pEmitterPrefabs = nullptr;
	uint32_t mEmitterPrefabCount = 0;

	EmitterInitMap* pEmitterEntityToStageInitMap = nullptr;
	EmitterData* pEmittersStagedForInit = nullptr;
	uint32_t mEmittersToStageForInitCount = 0;
	uint32_t mEmittersStagedForInitCount = 0;

	EmitterUpdateMap* pEmitterUpdateMap = nullptr;
	EmitterData* pEmittersStagedForUpdate = nullptr;
	uint32_t mEmittersStagedForUpdateCount = 0;

	uint32_t* pEmittersStagedForExit = nullptr;
	uint32_t mEmittersToStageForExitCount = 0;
	uint32_t mEmittersStagedForExitCount = 0;

	EmitterAlphaTrackingMap* pEmitterAlphaTrackingMap = nullptr;
	EmitterSecondaryTrackingMap* pEmitterSecondaryTrackingMap = nullptr;

	uint32_t mActiveEmitterCount = 0;

	ParticleSystemQualitySetting mCurrentEffectsLevel = PS_QUALITY_LOW;

	uint32_t mMaxSprites = 0;
	uint32_t mMaxSpriteSettings[4] = {
		128 * 1024, 256 * 1024, 512 * 1024, 1024 * 1024
	};

	uint32_t mMaxEmitters = 0;
	uint32_t mMaxEmitterSettings[4] = {
		128, 256, 512, 1024
	};

	Buffer* pGlobalSimulationDataBuffer = nullptr;

	Buffer* pEmitterIdStackBuffers = nullptr;
	Buffer* pSpritePageBlockIdStackBuffers = nullptr;
	Buffer* pSpritePageFreeListBuffers = nullptr;

	Buffer* pEmitterIdBuffers = nullptr;

	Buffer* pEmitterDataBuffers = nullptr;
	
	Buffer* pEmitterLifeDataBuffers = nullptr;

	Buffer* pSpriteRenderDataBuffers = nullptr;
	Buffer* pSpriteAliveListBuffers = nullptr;
	Buffer* pSpriteAliveDrawListBuffers = nullptr;
	Buffer* pSpriteMeshAliveDrawListBuffers = nullptr;
	Buffer* pSpriteDeadListBuffers = nullptr;
	Buffer* pSpriteKillListBuffers = nullptr;
	Buffer* pCameraDistanceBuffers = nullptr;
	Buffer* pSpriteConstantBuffer[gImageCount] = { nullptr };
	Buffer* pSpriteQuadIndexBuffer = nullptr;
	Buffer* pMeshIndexCountBuffer = nullptr;
	Buffer* pEmitterEventBuffers = nullptr;
	Buffer* pEmitterPrefabBuffer = nullptr;

	Buffer* pEmitterInitStagingBuffer = nullptr;
	Buffer* pEmitterUpdateStagingBuffer = nullptr;
	Buffer* pEmitterExitStagingBuffer = nullptr;

	const uint32_t mSpriteQuadIndexData[6] = { 0, 1, 2, 2, 3, 0 };

	Buffer* pEmitterEmissionArgumentBuffers = nullptr;
	Buffer* pEmitterInitializationArgumentBuffers = nullptr;
	Buffer* pEmitterSimulationArgumentBuffers = nullptr;

	CommandSignature* pCmdSignatureSpriteDrawPass = nullptr;
	Buffer* pSpriteIndirectDrawArgumentBuffers = nullptr;
	Buffer* pMeshIndirectDrawArgumentBuffers = nullptr;

	SpriteSimulationPushConstants mSpriteSimulationPushConstants = {};
	uint32_t mSpriteRenderingPushConstantIndex = 0;

	Mutex mMutex = {};

	float mDeltaTime = 0.0f;
	float mAccumulatedTime = 0.0f;

	uint32_t mResolutionWidth = 0;
	uint32_t mResolutionHeight = 0;

	uint32_t mCullTileWidth = 0;
	uint32_t mCullTileHeight = 0;

	uint32_t mPossibleAlphaSpriteParticles[EMITTER_SECTION_COUNT] = { 0 };
	uint32_t mPossibleAlphaMeshParticles[EMITTER_SECTION_COUNT * MAX_SPRITE_MESHES] = { 0 };

	uint32_t mPossiblePrimaryEmitters = 0;
	uint32_t mPossibleSecondaryEmitters = 0;

	Buffer*  pPerFrameUniformConstantsBuffers[gImageCount] = { nullptr };

	// Outside data. 

	Renderer* pRenderer = nullptr;

	RenderTarget* pDepthBuffer = nullptr;
	RenderTarget* pRainBlockerMap = nullptr;
	RenderTarget* pScreenRenderTarget = nullptr;

	TinyImageFormat mSwapColorFormat = TinyImageFormat::TinyImageFormat_UNDEFINED;
	TinyImageFormat mDepthFormat = TinyImageFormat::TinyImageFormat_UNDEFINED;
	uint32_t        mColorSampleQuality = 0;

	ProfileToken mGpuProfileToken = 0;
} gParticlesPrivate;


void SYNC(Buffer* pBuffer, Cmd* pCmd)
{
	BufferBarrier spriteDataBarrier = { pBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &spriteDataBarrier, 0, nullptr, 0, nullptr);
}

void SYNC(Buffer** pBuffers, uint32_t cnt, Cmd* pCmd)
{
	const uint32_t maxBuffers = 32;
	BufferBarrier barriers[maxBuffers];

	ASSERT(cnt < maxBuffers);

	uint32_t actualCnt = min(maxBuffers, cnt);
	for (size_t i = 0; i < actualCnt; ++i)
	{
		barriers[i] = { pBuffers[i], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS };
	}
	cmdResourceBarrier(pCmd, actualCnt, barriers, 0, nullptr, 0, nullptr);
}


//------------------------------------------------------------------------------
// Emitter GPU Page Allocator
//------------------------------------------------------------------------------

static uint32_t SupportedSortShaderVariants(Renderer* pRenderer)
{
	COMPILE_ASSERT(TF_ARRAY_COUNT(gSortShaderVariantGroupSizes) == SORT_SHADER_VARIANTS);

	const uint32_t groupLocalSizeX = gParticlesPrivate.pRenderer->pSettings->mMaxComputeThreads[0];
	ASSERT(groupLocalSizeX >= 1 && "We won't be able to select any of the sort compute shaders");

	for (uint32_t i = 0; i < SORT_SHADER_VARIANTS; ++i)
	{
		if (groupLocalSizeX < gSortShaderVariantGroupSizes[i])
			return i;
	}

	return SORT_SHADER_VARIANTS;
}

//------------------------------------------------------------------------------
// Particle System Resources
//------------------------------------------------------------------------------

void Particles_AddSimulationBuffers()
{
	ASSERT(gParticlesPrivate.mMaxSprites > 0);

	// BUFFERS

	SyncToken token = {};

	GlobalParticleSimulationData globalSimData = {};
	globalSimData.mEmitterDeadCount[EMITTER_SECTION_PRIMARY] = gParticlesPrivate.mMaxEmitters;
	globalSimData.mEmitterDeadCount[EMITTER_SECTION_SECONDARY] = gParticlesPrivate.mMaxEmitters;
	globalSimData.mEmitterIdsInStack[EMITTER_SECTION_PRIMARY] = gParticlesPrivate.mMaxEmitters;
	globalSimData.mEmitterIdsInStack[EMITTER_SECTION_SECONDARY] = gParticlesPrivate.mMaxEmitters;
	globalSimData.mSpritePageBlockIdsInStack[EMITTER_SECTION_PRIMARY] = gParticlesPrivate.mMaxEmitters - 1;   // Always at least one block.
	globalSimData.mSpritePageBlockIdsInStack[EMITTER_SECTION_SECONDARY] = gParticlesPrivate.mMaxEmitters - 1; // Always at least one block.
	globalSimData.mSpritePageTotalCounts[EMITTER_SECTION_PRIMARY] = gParticlesPrivate.mMaxSprites / SPRITE_PAGE_SIZE;
	globalSimData.mSpritePageTotalCounts[EMITTER_SECTION_SECONDARY] = gParticlesPrivate.mMaxSprites / SPRITE_PAGE_SIZE;
	globalSimData.mSpritePageFreeCounts[EMITTER_SECTION_PRIMARY] = gParticlesPrivate.mMaxSprites / SPRITE_PAGE_SIZE;
	globalSimData.mSpritePageFreeCounts[EMITTER_SECTION_SECONDARY] = gParticlesPrivate.mMaxSprites / SPRITE_PAGE_SIZE;

	BufferLoadDesc globalSimDesc = {};
	globalSimDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	globalSimDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	globalSimDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	globalSimDesc.mDesc.mElementCount = 1;
	globalSimDesc.mDesc.mStructStride = sizeof(GlobalParticleSimulationData);
	globalSimDesc.mDesc.mSize = globalSimDesc.mDesc.mElementCount * globalSimDesc.mDesc.mStructStride;
	globalSimDesc.mDesc.pName = "Global Particle Simulation Data";
	globalSimDesc.pData = &globalSimData;
	globalSimDesc.ppBuffer = &gParticlesPrivate.pGlobalSimulationDataBuffer;
	addResource(&globalSimDesc, nullptr);

	BufferLoadDesc stagingBufferDesc = {};
	stagingBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	stagingBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
	stagingBufferDesc.mDesc.mStartState = RESOURCE_STATE_GENERIC_READ;
	stagingBufferDesc.mDesc.mElementCount = MAX_NEW_EMITTERS_PER_FRAME;
	stagingBufferDesc.mDesc.mStructStride = sizeof(EmitterData);
	stagingBufferDesc.mDesc.mSize = stagingBufferDesc.mDesc.mElementCount * stagingBufferDesc.mDesc.mStructStride;
	stagingBufferDesc.pData = nullptr;
	stagingBufferDesc.mForceReset = true;
	stagingBufferDesc.mDesc.pName = "Primary Emitter Initialization Staging Buffer";
	stagingBufferDesc.ppBuffer = &gParticlesPrivate.pEmitterInitStagingBuffer;
	addResource(&stagingBufferDesc, nullptr);
	stagingBufferDesc.mDesc.pName = "Primary Emitter Update Staging Buffer";
	stagingBufferDesc.ppBuffer = &gParticlesPrivate.pEmitterUpdateStagingBuffer;
	addResource(&stagingBufferDesc, nullptr);

	stagingBufferDesc.mDesc.mElementCount = MAX_NEW_EMITTERS_PER_FRAME;
	stagingBufferDesc.mDesc.mStructStride = sizeof(uint32_t);
	stagingBufferDesc.mDesc.mSize = stagingBufferDesc.mDesc.mElementCount * stagingBufferDesc.mDesc.mStructStride;
	stagingBufferDesc.mDesc.pName = "Primary Emitter Exit Staging Buffer";
	stagingBufferDesc.ppBuffer = &gParticlesPrivate.pEmitterExitStagingBuffer;
	addResource(&stagingBufferDesc, nullptr);

	BufferLoadDesc simulationArgBufferDesc = {};
	simulationArgBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_INDIRECT_BUFFER | DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	simulationArgBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	simulationArgBufferDesc.mDesc.mElementCount = 1;
	simulationArgBufferDesc.mDesc.mStructStride = sizeof(SpriteComputeArgs);
	simulationArgBufferDesc.mDesc.mStartState = RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | RESOURCE_STATE_SHADER_RESOURCE | RESOURCE_STATE_INDIRECT_ARGUMENT;
	simulationArgBufferDesc.mDesc.mSize = simulationArgBufferDesc.mDesc.mElementCount * simulationArgBufferDesc.mDesc.mStructStride;
	simulationArgBufferDesc.pData = nullptr;
	simulationArgBufferDesc.mForceReset = true;

	simulationArgBufferDesc.mDesc.pName = "Sim Args Buffers";
	simulationArgBufferDesc.mDesc.mElementCount = EMITTER_SECTION_COUNT * PARTICLE_DISPATCH_INDEX_COUNT;
	simulationArgBufferDesc.mDesc.mSize = simulationArgBufferDesc.mDesc.mElementCount * simulationArgBufferDesc.mDesc.mStructStride;
	simulationArgBufferDesc.ppBuffer = &gParticlesPrivate.pEmitterSimulationArgumentBuffers;
	addResource(&simulationArgBufferDesc, &token);

	simulationArgBufferDesc.mDesc.pName = "Emission Argument Buffers";
	simulationArgBufferDesc.mDesc.mElementCount = gParticlesPrivate.mMaxEmitters * EMITTER_SECTION_COUNT;
	simulationArgBufferDesc.mDesc.mSize = simulationArgBufferDesc.mDesc.mElementCount * simulationArgBufferDesc.mDesc.mStructStride;
	simulationArgBufferDesc.ppBuffer = &gParticlesPrivate.pEmitterEmissionArgumentBuffers;
	addResource(&simulationArgBufferDesc, &token);

	simulationArgBufferDesc.mDesc.pName = "Initialization Argument Buffers";
	simulationArgBufferDesc.mDesc.mElementCount = gParticlesPrivate.mMaxEmitters * EMITTER_SECTION_COUNT;
	simulationArgBufferDesc.mDesc.mSize = simulationArgBufferDesc.mDesc.mElementCount * simulationArgBufferDesc.mDesc.mStructStride;
	simulationArgBufferDesc.ppBuffer = &gParticlesPrivate.pEmitterInitializationArgumentBuffers;
	addResource(&simulationArgBufferDesc, &token);

	BufferLoadDesc spriteRenderDataDesc = {};
	spriteRenderDataDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	spriteRenderDataDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	spriteRenderDataDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	spriteRenderDataDesc.mDesc.mElementCount = gParticlesPrivate.mMaxSprites * EMITTER_SECTION_COUNT;
	spriteRenderDataDesc.mDesc.mStructStride = sizeof(SpriteRenderData);
	spriteRenderDataDesc.mDesc.mSize = spriteRenderDataDesc.mDesc.mElementCount * spriteRenderDataDesc.mDesc.mStructStride;
	spriteRenderDataDesc.pData = nullptr;
	spriteRenderDataDesc.mForceReset = true;
	simulationArgBufferDesc.mDesc.pName = "Sprite Render Data Buffers";
	spriteRenderDataDesc.ppBuffer = &gParticlesPrivate.pSpriteRenderDataBuffers;
	addResource(&spriteRenderDataDesc, nullptr);
	
	BufferLoadDesc cameraDistBufferDesc = {};
	cameraDistBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	cameraDistBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	cameraDistBufferDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	cameraDistBufferDesc.mDesc.mElementCount = gParticlesPrivate.mMaxSprites * EMITTER_SECTION_COUNT;
	cameraDistBufferDesc.mDesc.mStructStride = sizeof(float);
	cameraDistBufferDesc.mDesc.mSize = cameraDistBufferDesc.mDesc.mElementCount * cameraDistBufferDesc.mDesc.mStructStride;
	cameraDistBufferDesc.pData = nullptr;
	cameraDistBufferDesc.mForceReset = true;
	cameraDistBufferDesc.mDesc.pName = "Camera Distance Buffers";
	cameraDistBufferDesc.ppBuffer = &gParticlesPrivate.pCameraDistanceBuffers;
	addResource(&cameraDistBufferDesc, nullptr);

	BufferLoadDesc killListDesc = {};
	killListDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	killListDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	killListDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	killListDesc.mDesc.mElementCount = gParticlesPrivate.mMaxSprites * EMITTER_SECTION_COUNT;
	killListDesc.mDesc.mStructStride = sizeof(uint32_t);
	killListDesc.mDesc.mSize = killListDesc.mDesc.mElementCount * killListDesc.mDesc.mStructStride;
	killListDesc.pData = nullptr;
	killListDesc.mForceReset = true;	
	killListDesc.mDesc.pName = "Kill Lists";
	killListDesc.ppBuffer = &gParticlesPrivate.pSpriteKillListBuffers;
	addResource(&killListDesc, nullptr);

	BufferLoadDesc deadListDesc = {};
	deadListDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	deadListDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	deadListDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	deadListDesc.mDesc.mElementCount = gParticlesPrivate.mMaxSprites * EMITTER_SECTION_COUNT;
	deadListDesc.mDesc.mStructStride = sizeof(uint32_t);
	deadListDesc.mDesc.mSize = deadListDesc.mDesc.mElementCount * deadListDesc.mDesc.mStructStride;
	deadListDesc.pData = nullptr;
	deadListDesc.mForceReset = true;
	deadListDesc.mDesc.pName = "Dead Lists";
	deadListDesc.ppBuffer = &gParticlesPrivate.pSpriteDeadListBuffers;
	addResource(&deadListDesc, nullptr);

	BufferLoadDesc aliveListDesc = {};
	aliveListDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	aliveListDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	aliveListDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	aliveListDesc.mDesc.mElementCount = gParticlesPrivate.mMaxSprites * EMITTER_SECTION_COUNT * SPRITE_ALIVE_LIST_COUNT;
	aliveListDesc.mDesc.mStructStride = sizeof(uint32_t);
	aliveListDesc.mDesc.mSize = aliveListDesc.mDesc.mElementCount * aliveListDesc.mDesc.mStructStride;
	aliveListDesc.mDesc.pName = "Alive Lists";
	aliveListDesc.pData = nullptr;
	aliveListDesc.mForceReset = true;
	aliveListDesc.ppBuffer = &gParticlesPrivate.pSpriteAliveListBuffers;
	addResource(&aliveListDesc, nullptr);


	aliveListDesc.mDesc.pName = "Alive Draw Lists";
	aliveListDesc.mDesc.mElementCount = gParticlesPrivate.mMaxSprites * EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT;
	aliveListDesc.mDesc.mSize = aliveListDesc.mDesc.mElementCount * aliveListDesc.mDesc.mStructStride;
	aliveListDesc.ppBuffer = &gParticlesPrivate.pSpriteAliveDrawListBuffers;
	addResource(&aliveListDesc, nullptr);

	aliveListDesc.mDesc.pName = "Mesh Alive Draw Lists";
	aliveListDesc.mDesc.mElementCount = gParticlesPrivate.mMaxSprites * EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES;
	aliveListDesc.mDesc.mSize = aliveListDesc.mDesc.mElementCount * aliveListDesc.mDesc.mStructStride;
	aliveListDesc.ppBuffer = &gParticlesPrivate.pSpriteMeshAliveDrawListBuffers;
	addResource(&aliveListDesc, nullptr);


	BufferLoadDesc emitterEventBufferDesc = {};
	emitterEventBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	emitterEventBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	emitterEventBufferDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	emitterEventBufferDesc.mDesc.mElementCount = EMITTER_SECTION_COUNT * EMITTER_EVENTS_DATA_TOTAL_ELEMENTS;
	emitterEventBufferDesc.mDesc.mStructStride = sizeof(EmitterEvent);
	emitterEventBufferDesc.mDesc.mSize = emitterEventBufferDesc.mDesc.mElementCount * emitterEventBufferDesc.mDesc.mStructStride;
	emitterEventBufferDesc.pData = nullptr;
	emitterEventBufferDesc.mForceReset = true;
	emitterEventBufferDesc.mDesc.pName = "Emitter GPU Event Buffers";
	emitterEventBufferDesc.ppBuffer = &gParticlesPrivate.pEmitterEventBuffers;
	addResource(&emitterEventBufferDesc, nullptr);

	BufferLoadDesc meshIndexCountBufferDesc = {};
	meshIndexCountBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	meshIndexCountBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
	meshIndexCountBufferDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	meshIndexCountBufferDesc.mDesc.mElementCount = MAX_SPRITE_MESHES;
	meshIndexCountBufferDesc.mDesc.mStructStride = sizeof(uint32_t);
	meshIndexCountBufferDesc.mDesc.mSize = meshIndexCountBufferDesc.mDesc.mElementCount * meshIndexCountBufferDesc.mDesc.mStructStride;
	meshIndexCountBufferDesc.mDesc.pName = "Mesh Index Counts";
	meshIndexCountBufferDesc.pData = nullptr;
	meshIndexCountBufferDesc.mForceReset = true;
	meshIndexCountBufferDesc.ppBuffer = &gParticlesPrivate.pMeshIndexCountBuffer;
	addResource(&meshIndexCountBufferDesc, nullptr);

	BufferLoadDesc emitterDataDesc = {};
	emitterDataDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	emitterDataDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	emitterDataDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	emitterDataDesc.mDesc.mElementCount = gParticlesPrivate.mMaxEmitters * EMITTER_SECTION_COUNT;
	emitterDataDesc.mDesc.mStructStride = sizeof(EmitterData);
	emitterDataDesc.mDesc.mSize = emitterDataDesc.mDesc.mElementCount * emitterDataDesc.mDesc.mStructStride;
	emitterDataDesc.pData = nullptr;
	emitterDataDesc.mForceReset = true;
	emitterDataDesc.mDesc.pName = "Emitter Data Buffers";
	emitterDataDesc.ppBuffer = &gParticlesPrivate.pEmitterDataBuffers;
	addResource(&emitterDataDesc, nullptr);


	BufferLoadDesc emitterIdDesc = {};
	emitterIdDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	emitterIdDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	emitterIdDesc.mDesc.mStartState = RESOURCE_STATE_COPY_DEST;
	emitterIdDesc.mDesc.mElementCount = gParticlesPrivate.mMaxEmitters * EMITTER_SECTION_COUNT * PARTICLE_DISPATCH_INDEX_COUNT;
	emitterIdDesc.mDesc.mStructStride = sizeof(uint32_t);
	emitterIdDesc.mDesc.mSize = emitterIdDesc.mDesc.mElementCount * emitterIdDesc.mDesc.mStructStride;
	emitterIdDesc.pData = nullptr;
	emitterIdDesc.mForceReset = true;
	emitterIdDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	emitterIdDesc.mDesc.pName = "Emitter ID Data";
	emitterIdDesc.ppBuffer = &gParticlesPrivate.pEmitterIdBuffers;
	addResource(&emitterIdDesc, &token);
	

	uint32_t* pEmitterIdStack = (uint32_t*)tf_calloc(gParticlesPrivate.mMaxEmitters * EMITTER_SECTION_COUNT, sizeof(uint32_t));

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t i = 0; i < gParticlesPrivate.mMaxEmitters; ++i)
		{
			pEmitterIdStack[section * gParticlesPrivate.mMaxEmitters + i] = (gParticlesPrivate.mMaxEmitters - 1) - i;
		}
	}

	BufferLoadDesc idStackDesc = {};
	idStackDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	idStackDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	idStackDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	idStackDesc.mDesc.mElementCount = gParticlesPrivate.mMaxEmitters * EMITTER_SECTION_COUNT;
	idStackDesc.mDesc.mStructStride = sizeof(uint32_t);
	idStackDesc.mDesc.mSize = idStackDesc.mDesc.mElementCount * idStackDesc.mDesc.mStructStride;
	idStackDesc.pData = pEmitterIdStack;
	idStackDesc.mDesc.pName = "Emitter ID Stacks";
	idStackDesc.ppBuffer = &gParticlesPrivate.pEmitterIdStackBuffers;
	addResource(&idStackDesc, nullptr);

	idStackDesc.mDesc.mElementCount = gParticlesPrivate.mMaxEmitters * EMITTER_SECTION_COUNT;
	idStackDesc.mDesc.mStructStride = sizeof(uint32_t);
	idStackDesc.mDesc.mSize = idStackDesc.mDesc.mElementCount * idStackDesc.mDesc.mStructStride;
	idStackDesc.mDesc.pName = "Emitter Sprite Block ID Stacks";
	idStackDesc.ppBuffer = &gParticlesPrivate.pSpritePageBlockIdStackBuffers;
	addResource(&idStackDesc, nullptr);

	// Need one starting node showing full size of buffer is available. 
	SpritePageNode* pFreeListStartData = (SpritePageNode*)tf_calloc(gParticlesPrivate.mMaxEmitters * EMITTER_SECTION_COUNT, sizeof(SpritePageNode));
	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		pFreeListStartData[section * gParticlesPrivate.mMaxEmitters + 0].mNext = 0xFFFFFFFF;
		pFreeListStartData[section * gParticlesPrivate.mMaxEmitters + 0].mPrev = 0xFFFFFFFF;
		pFreeListStartData[section * gParticlesPrivate.mMaxEmitters + 0].mSize = gParticlesPrivate.mMaxSprites / SPRITE_PAGE_SIZE;
		pFreeListStartData[section * gParticlesPrivate.mMaxEmitters + 0].mOffset = 0;
		pFreeListStartData[section * gParticlesPrivate.mMaxEmitters + 0].mID = 0;
	}

	BufferLoadDesc freeListDesc = {};
	freeListDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	freeListDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	freeListDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	freeListDesc.mDesc.mElementCount = gParticlesPrivate.mMaxEmitters * EMITTER_SECTION_COUNT;
	freeListDesc.mDesc.mStructStride = sizeof(SpritePageNode);
	freeListDesc.mDesc.mSize = freeListDesc.mDesc.mElementCount * freeListDesc.mDesc.mStructStride;
	freeListDesc.pData = pFreeListStartData;
	freeListDesc.mDesc.pName = "Sprite Buffer Page Free Lists";
	freeListDesc.ppBuffer = &gParticlesPrivate.pSpritePageFreeListBuffers;
	addResource(&freeListDesc, &token);	

	BufferLoadDesc emitterLifeDataDesc = {};
	emitterLifeDataDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	emitterLifeDataDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	emitterLifeDataDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	emitterLifeDataDesc.mDesc.mElementCount = gParticlesPrivate.mMaxEmitters * EMITTER_SECTION_COUNT;
	emitterLifeDataDesc.mDesc.mStructStride = sizeof(EmitterLifeData);
	emitterLifeDataDesc.mDesc.mSize = emitterLifeDataDesc.mDesc.mElementCount * emitterLifeDataDesc.mDesc.mStructStride;
	emitterLifeDataDesc.pData = nullptr;
	emitterLifeDataDesc.mForceReset = true;
	emitterLifeDataDesc.mDesc.pName = "Emitter Life Data Buffers";
	emitterLifeDataDesc.ppBuffer = &gParticlesPrivate.pEmitterLifeDataBuffers;
	addResource(&emitterLifeDataDesc, &token);	

	for (uint32_t i = 0; i < gImageCount; ++i)
	{
		BufferLoadDesc spriteConstantsDesc = {};
		spriteConstantsDesc.mDesc.mSize = sizeof(SpriteConstantData);
		spriteConstantsDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		spriteConstantsDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
		spriteConstantsDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
		spriteConstantsDesc.mDesc.pName = "Sprite Constants";
		spriteConstantsDesc.pData = nullptr;
		spriteConstantsDesc.mForceReset = true;
		spriteConstantsDesc.ppBuffer = &gParticlesPrivate.pSpriteConstantBuffer[i];
		addResource(&spriteConstantsDesc, nullptr);

		BufferLoadDesc perFrameConstantsDesc = {};
		perFrameConstantsDesc.mDesc.mSize = sizeof(ParticlePerFrameConstants);
		perFrameConstantsDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
		perFrameConstantsDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
		perFrameConstantsDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
		perFrameConstantsDesc.mDesc.pName = "Particle Per Frame Constants";
		perFrameConstantsDesc.pData = nullptr;
		perFrameConstantsDesc.mForceReset = true;
		perFrameConstantsDesc.ppBuffer = &gParticlesPrivate.pPerFrameUniformConstantsBuffers[i];
		addResource(&perFrameConstantsDesc, nullptr);
	}

	BufferLoadDesc indirectBufferDesc = {};
	indirectBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_INDIRECT_BUFFER | DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	indirectBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	indirectBufferDesc.mDesc.mElementCount = 1;
	indirectBufferDesc.mDesc.mStructStride = sizeof(SpriteDrawArgs);
	indirectBufferDesc.mDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
	indirectBufferDesc.mDesc.mSize = indirectBufferDesc.mDesc.mElementCount * indirectBufferDesc.mDesc.mStructStride;
	indirectBufferDesc.pData = nullptr;
	indirectBufferDesc.mForceReset = true;

	indirectBufferDesc.mDesc.pName = "Sprite Indirect Draw Buffers";
	indirectBufferDesc.ppBuffer = &gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers;
	indirectBufferDesc.mDesc.mElementCount = EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT;
	indirectBufferDesc.mDesc.mSize = indirectBufferDesc.mDesc.mElementCount * indirectBufferDesc.mDesc.mStructStride;
	addResource(&indirectBufferDesc, &token);

	indirectBufferDesc.mDesc.pName = "Sprite Mesh Indirect Draw Buffers";
	indirectBufferDesc.ppBuffer = &gParticlesPrivate.pMeshIndirectDrawArgumentBuffers;
	indirectBufferDesc.mDesc.mElementCount = EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES;
	indirectBufferDesc.mDesc.mSize = indirectBufferDesc.mDesc.mElementCount * indirectBufferDesc.mDesc.mStructStride;
	addResource(&indirectBufferDesc, &token);

	waitForToken(&token);
	tf_free(pFreeListStartData);
	tf_free(pEmitterIdStack);

	BufferLoadDesc emitterPrefabBufferDesc = {};
	emitterPrefabBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	emitterPrefabBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
	emitterPrefabBufferDesc.mDesc.mElementCount = MAX_EMITTER_PREFABS;
	emitterPrefabBufferDesc.mDesc.mStructStride = sizeof(EmitterData);
	emitterPrefabBufferDesc.mDesc.mSize = emitterPrefabBufferDesc.mDesc.mElementCount * emitterPrefabBufferDesc.mDesc.mStructStride;
	emitterPrefabBufferDesc.mDesc.mStartState = RESOURCE_STATE_GENERIC_READ;
	emitterPrefabBufferDesc.ppBuffer = &gParticlesPrivate.pEmitterPrefabBuffer;
	emitterPrefabBufferDesc.pData = nullptr;
	emitterPrefabBufferDesc.mForceReset = true;
	emitterPrefabBufferDesc.mDesc.pName = "Emitter Prefab Buffer";
	addResource(&emitterPrefabBufferDesc, nullptr);

	BufferLoadDesc indexBufferDesc = {};
	indexBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_INDEX_BUFFER;
	indexBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	indexBufferDesc.mDesc.mElementCount = 6;
	indexBufferDesc.mDesc.mStructStride = sizeof(uint32_t);
	indexBufferDesc.mDesc.mSize = indexBufferDesc.mDesc.mElementCount * indexBufferDesc.mDesc.mStructStride;
	indexBufferDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	indexBufferDesc.ppBuffer = &gParticlesPrivate.pSpriteQuadIndexBuffer;
	indexBufferDesc.pData = gParticlesPrivate.mSpriteQuadIndexData;
	emitterPrefabBufferDesc.mDesc.pName = "Index Buffer";
	addResource(&indexBufferDesc, nullptr);
}

void Particles_RemoveSimulationBuffers()
{
	removeResource(gParticlesPrivate.pEmitterEventBuffers);
	removeResource(gParticlesPrivate.pEmitterPrefabBuffer);
	removeResource(gParticlesPrivate.pMeshIndexCountBuffer);
	removeResource(gParticlesPrivate.pSpriteQuadIndexBuffer);

	removeResource(gParticlesPrivate.pEmitterInitStagingBuffer);
	removeResource(gParticlesPrivate.pEmitterUpdateStagingBuffer);
	removeResource(gParticlesPrivate.pEmitterExitStagingBuffer);

	removeResource(gParticlesPrivate.pSpriteRenderDataBuffers);
	removeResource(gParticlesPrivate.pSpriteAliveListBuffers);
	removeResource(gParticlesPrivate.pSpriteDeadListBuffers);
	removeResource(gParticlesPrivate.pSpriteKillListBuffers);

	removeResource(gParticlesPrivate.pCameraDistanceBuffers);
	removeResource(gParticlesPrivate.pEmitterLifeDataBuffers);

	removeResource(gParticlesPrivate.pEmitterIdStackBuffers);	

	removeResource(gParticlesPrivate.pSpritePageBlockIdStackBuffers);
	
	removeResource(gParticlesPrivate.pSpritePageFreeListBuffers);
	
	removeResource(gParticlesPrivate.pEmitterInitializationArgumentBuffers);
	removeResource(gParticlesPrivate.pEmitterEmissionArgumentBuffers);
	removeResource(gParticlesPrivate.pEmitterSimulationArgumentBuffers);
	removeResource(gParticlesPrivate.pEmitterIdBuffers);

	removeResource(gParticlesPrivate.pMeshIndirectDrawArgumentBuffers);
	removeResource(gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers);

	removeResource(gParticlesPrivate.pSpriteAliveDrawListBuffers);
	removeResource(gParticlesPrivate.pSpriteMeshAliveDrawListBuffers);

	for (uint32_t i = 0; i < gImageCount; ++i)
	{
		removeResource(gParticlesPrivate.pSpriteConstantBuffer[i]);
		removeResource(gParticlesPrivate.pPerFrameUniformConstantsBuffers[i]);
	}

	removeResource(gParticlesPrivate.pEmitterDataBuffers);
	removeResource(gParticlesPrivate.pGlobalSimulationDataBuffer);
}


void Particles_DrawForceFieldPass(RenderTarget* pTarget, Cmd* pCmd, DescriptorSet* pTextureDescriptorSet,
	Geometry** ppParticleMeshes, uint32_t particleMeshCount, const uint32_t frameIndex)
{
	// Sprite indirect draw arg barriers. 
	// Depth buffer barrier.
	RenderTargetBarrier depthBufferBarrier = { gParticlesPrivate.pDepthBuffer, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE };
	BufferBarrier spriteIndirectBufferBarriers = { gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
	cmdResourceBarrier(pCmd, 1, &spriteIndirectBufferBarriers, 0, nullptr, 1, &depthBufferBarrier);

	// Mesh indirect draw arg barriers. 
	BufferBarrier meshIndirectBufferBarrier = { gParticlesPrivate.pMeshIndirectDrawArgumentBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
	cmdResourceBarrier(pCmd, 1, &meshIndirectBufferBarrier, 0, nullptr, 0, nullptr);

	SYNC(gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers, pCmd);
	SYNC(gParticlesPrivate.pMeshIndirectDrawArgumentBuffers, pCmd);

	LoadActionsDesc loadActions = {};
	loadActions.mLoadActionsColor[0] = LOAD_ACTION_LOAD;

	cmdBindRenderTargets(pCmd, 1, &pTarget, nullptr, &loadActions, nullptr, nullptr, -1, -1);
	cmdSetViewport(
		pCmd, 0.0f, 0.0f, (float)pTarget->mWidth, (float)pTarget->mHeight, 0.0f, 1.0f);
	cmdSetScissor(pCmd, 0, 0, pTarget->mWidth, pTarget->mHeight);

	SpriteRenderingPushConstants constants = {};

	// Render sprite force field particles.
	uint32_t index = PARTICLE_BLEND_EXT_FORCE_FIELD;

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Render Force Field Sprites");
	constants.mMaxEmitters = gParticlesPrivate.mMaxEmitters;
	constants.mMaxSprites = gParticlesPrivate.mMaxSprites;
	constants.mAlphaCutout = 0;
	constants.mAlphaCutoffValue = 0.0f;
	constants.mDrawListOffset = (index * gParticlesPrivate.mMaxSprites);

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteRendering[PARTICLE_BLEND_EXT_FORCE_FIELD]);

	cmdBindDescriptorSet(pCmd, 0, pTextureDescriptorSet);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteConstantsRendering);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteRendering);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetForceFieldSpriteRendering);
	cmdBindIndexBuffer(pCmd, gParticlesPrivate.pSpriteQuadIndexBuffer, INDEX_TYPE_UINT32, 0);
	cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteRendering, gParticlesPrivate.mSpriteRenderingPushConstantIndex, &constants);
	cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteDrawPass, 1, gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers, index * sizeof(SpriteDrawArgs), nullptr, 0);

	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	// Render mesh force field particles. 

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Render Force Field Meshes");

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteMeshRendering[PARTICLE_BLEND_EXT_FORCE_FIELD]);

	cmdBindDescriptorSet(pCmd, 0, pTextureDescriptorSet);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteConstantsRendering);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteRendering);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetForceFieldSpriteRendering);


	for (uint32_t j = 0; j < particleMeshCount; ++j)
	{
		if (ppParticleMeshes[j] == nullptr)
		{
			continue;
		}

		uint32_t index = PARTICLE_BLEND_EXT_FORCE_FIELD * MAX_SPRITE_MESHES + j;
		constants.mDrawListOffset = (PARTICLE_BLEND_EXT_FORCE_FIELD * MAX_SPRITE_MESHES * gParticlesPrivate.mMaxSprites) + (j * gParticlesPrivate.mMaxSprites);
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteRendering, gParticlesPrivate.mSpriteRenderingPushConstantIndex, &constants);

		cmdBindVertexBuffer(pCmd, ppParticleMeshes[j]->mVertexBufferCount, ppParticleMeshes[j]->pVertexBuffers, ppParticleMeshes[j]->mVertexStrides, nullptr);
		cmdBindIndexBuffer(pCmd, ppParticleMeshes[j]->pIndexBuffer, ppParticleMeshes[j]->mIndexType, 0);


		cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteDrawPass, 1, gParticlesPrivate.pMeshIndirectDrawArgumentBuffers, index * sizeof(SpriteDrawArgs), nullptr, 0);
	}

	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	cmdBindRenderTargets(pCmd, 0, nullptr, nullptr, nullptr, nullptr, nullptr, -1, -1);

	// Mesh indirect draw arg barriers.
	meshIndirectBufferBarrier = { gParticlesPrivate.pMeshIndirectDrawArgumentBuffers, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &meshIndirectBufferBarrier, 0, nullptr, 0, nullptr);

	// Sprite indirect draw arg barriers. 
	// Depth buffer barrier.
	depthBufferBarrier = { gParticlesPrivate.pDepthBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE };
	spriteIndirectBufferBarriers = { gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &spriteIndirectBufferBarriers, 0, nullptr, 1, &depthBufferBarrier);
}

void Particles_DrawPass(RenderTarget* pTarget, Cmd* pCmd, DescriptorSet* pTextureDescriptorSet,
	Geometry** ppParticleMeshes, uint32_t particleMeshCount, const uint32_t frameIndex)
{
	// Sprite indirect draw arg barriers. 

	BufferBarrier spriteIndirectBufferBarrier = { gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };	
	cmdResourceBarrier(pCmd, 1, &spriteIndirectBufferBarrier, 0, nullptr, 0, nullptr);

	// Mesh indirect draw arg barriers. 

	BufferBarrier meshIndirectBufferBarrier = { gParticlesPrivate.pMeshIndirectDrawArgumentBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
	cmdResourceBarrier(pCmd, 1, &meshIndirectBufferBarrier, 0, nullptr, 0, nullptr);

	Buffer* syncRsrces[] = {
		gParticlesPrivate.pSpriteRenderDataBuffers,
		gParticlesPrivate.pEmitterDataBuffers,
		gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers,
		gParticlesPrivate.pMeshIndirectDrawArgumentBuffers,
		gParticlesPrivate.pSpriteAliveDrawListBuffers,
		gParticlesPrivate.pSpriteMeshAliveDrawListBuffers
	};
	SYNC(syncRsrces, TF_ARRAY_COUNT(syncRsrces), pCmd);
		
	// Begin rendering.

	LoadActionsDesc loadActions = {};
	loadActions.mLoadActionsColor[0] = LOAD_ACTION_LOAD;
	loadActions.mLoadActionDepth = LOAD_ACTION_LOAD;

	cmdBindRenderTargets(pCmd, 1, &pTarget, gParticlesPrivate.pDepthBuffer, &loadActions, nullptr, nullptr, -1, -1);
	cmdSetViewport(pCmd, 0.0f, 0.0f, (float)pTarget->mWidth, (float)pTarget->mHeight, 0.0f, 1.0f);
	cmdSetScissor(pCmd, 0, 0, pTarget->mWidth, pTarget->mHeight);

	SpriteRenderingPushConstants constants = {};
	constants.mMaxEmitters = gParticlesPrivate.mMaxEmitters;
	constants.mMaxSprites = gParticlesPrivate.mMaxSprites;

	// Render sprite particles. 

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Render Sprites");

	cmdBindIndexBuffer(pCmd, gParticlesPrivate.pSpriteQuadIndexBuffer, INDEX_TYPE_UINT32, 0);

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		constants.mSimSection = section;

		for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_COUNT; ++blend)
		{
			cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteRendering[blend]);

			cmdBindDescriptorSet(pCmd, 0, pTextureDescriptorSet);
			cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteConstantsRendering);
			cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteRendering);
				
			constants.mAlphaCutout = (blend == PARTICLE_BLEND_STATE_CUTOUT) ? 1 : 0;
			constants.mAlphaCutoffValue = (blend == PARTICLE_BLEND_STATE_CUTOUT) ? 0.35f : 0.0f;
			constants.mDrawListOffset = (section * PARTICLE_BLEND_STATE_TOTAL_COUNT * gParticlesPrivate.mMaxSprites) + (blend * gParticlesPrivate.mMaxSprites);

			cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteRendering, gParticlesPrivate.mSpriteRenderingPushConstantIndex, &constants);

			cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteDrawPass, 1, gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers, (section * PARTICLE_BLEND_STATE_TOTAL_COUNT + blend) * sizeof(SpriteDrawArgs), nullptr, 0);
		}
	}

	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	// Render mesh particles. 

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Render Meshes");

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		constants.mSimSection = section;

		for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_COUNT; ++blend)
		{
			constants.mAlphaCutout = (blend == PARTICLE_BLEND_STATE_CUTOUT) ? 1 : 0;
			constants.mAlphaCutoffValue = (blend == PARTICLE_BLEND_STATE_CUTOUT) ? 0.2f : 0.0f;

			cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteMeshRendering[blend]);

			cmdBindDescriptorSet(pCmd, 0, pTextureDescriptorSet);
			cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteConstantsRendering);
			cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteRendering);

			for (uint32_t mesh = 0; mesh < particleMeshCount; ++mesh)
			{
				if (ppParticleMeshes[mesh] == nullptr)
				{
					continue;
				}
				
				constants.mDrawListOffset = (section * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES * gParticlesPrivate.mMaxSprites) + (blend * MAX_SPRITE_MESHES * gParticlesPrivate.mMaxSprites) + (mesh * gParticlesPrivate.mMaxSprites);
				cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteRendering, gParticlesPrivate.mSpriteRenderingPushConstantIndex, &constants);

				cmdBindVertexBuffer(pCmd, ppParticleMeshes[mesh]->mVertexBufferCount, ppParticleMeshes[mesh]->pVertexBuffers, ppParticleMeshes[mesh]->mVertexStrides, nullptr);
				cmdBindIndexBuffer(pCmd, ppParticleMeshes[mesh]->pIndexBuffer, ppParticleMeshes[mesh]->mIndexType, 0);

				uint32_t offset = (section * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES) + (blend * MAX_SPRITE_MESHES) + mesh;
				cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteDrawPass, 1, gParticlesPrivate.pMeshIndirectDrawArgumentBuffers, offset * sizeof(SpriteDrawArgs), nullptr, 0);
			}
		}
	}

	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	cmdBindRenderTargets(pCmd, 0, nullptr, nullptr, nullptr, nullptr, nullptr, -1, -1);

	// Mesh indirect draw arg barriers. 
	meshIndirectBufferBarrier = { gParticlesPrivate.pMeshIndirectDrawArgumentBuffers, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &meshIndirectBufferBarrier, 0, nullptr, 0, nullptr);

	// Sprite indirect draw arg barriers. 
	spriteIndirectBufferBarrier = { gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &spriteIndirectBufferBarrier, 0, nullptr, 0, nullptr);
}

void Particles_KickoffSimulation(Cmd* pCmd, const uint32_t frameIndex, bool preventInitStage)
{
	SpriteSimulationPushConstants constants = {};
	constants.mEmitterStagedCounts = 0;
	constants.mMaxEmitters = gParticlesPrivate.mMaxEmitters;
	constants.mMaxSprites = gParticlesPrivate.mMaxSprites;

	if (!preventInitStage && gParticlesPrivate.mEmittersToStageForInitCount > 0)
	{
		// Pack 8 bit stage count values into 1 push constant DWORD. 
		constants.mEmitterStagedCounts |= ((gParticlesPrivate.mEmittersToStageForInitCount & PARTICLE_STAGE_BIT_MASK) << PARTICLE_INIT_STAGE_BIT_SHIFT);

		gParticlesPrivate.mEmittersStagedForInitCount = gParticlesPrivate.mEmittersToStageForInitCount;
		gParticlesPrivate.mEmittersToStageForInitCount = 0;

		hmfree(gParticlesPrivate.pEmitterEntityToStageInitMap);
	}

	if (gParticlesPrivate.mEmittersStagedForUpdateCount > 0)
	{
		// Pack 8 bit stage count values into 1 push constant DWORD. 
		constants.mEmitterStagedCounts |= ((gParticlesPrivate.mEmittersStagedForUpdateCount & PARTICLE_STAGE_BIT_MASK) << PARTICLE_UPDATE_STAGE_BIT_SHIFT);

		gParticlesPrivate.mEmittersStagedForUpdateCount = 0;
		hmfree(gParticlesPrivate.pEmitterUpdateMap);
	}

	if (gParticlesPrivate.mEmittersToStageForExitCount > 0)
	{
		// Pack 8 bit stage count values into 1 push constant DWORD. 
		constants.mEmitterStagedCounts |= ((gParticlesPrivate.mEmittersToStageForExitCount & PARTICLE_STAGE_BIT_MASK) << PARTICLE_EXIT_STAGE_BIT_SHIFT);

		gParticlesPrivate.mEmittersStagedForExitCount = gParticlesPrivate.mEmittersToStageForExitCount;
		gParticlesPrivate.mEmittersToStageForExitCount = 0;
	}

	// KICKOFF

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteKickoff);
	if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_KICKOFF_ROOT_SIG_INDEX])
		cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_KICKOFF_ROOT_SIG_INDEX]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteSimulation[PARTICLES_SIM_KICKOFF_ROOT_SIG_INDEX]);

	BufferBarrier dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers, RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | RESOURCE_STATE_SHADER_RESOURCE | RESOURCE_STATE_INDIRECT_ARGUMENT, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

	BufferBarrier emissionArgBarrier = { gParticlesPrivate.pEmitterEmissionArgumentBuffers, RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | RESOURCE_STATE_SHADER_RESOURCE | RESOURCE_STATE_INDIRECT_ARGUMENT, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &emissionArgBarrier, 0, nullptr, 0, nullptr);

	BufferBarrier initArgBarrier = { gParticlesPrivate.pEmitterInitializationArgumentBuffers, RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | RESOURCE_STATE_SHADER_RESOURCE | RESOURCE_STATE_INDIRECT_ARGUMENT, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &initArgBarrier, 0, nullptr, 0, nullptr);

	// Primary.
	{
		constants.mSimSection = EMITTER_SECTION_PRIMARY;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_KICKOFF_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_KICKOFF_ROOT_SIG_INDEX], &constants);
		cmdDispatch(pCmd, 1, 1, 1);	
	}

	// Secondary.
	{
		constants.mSimSection = EMITTER_SECTION_SECONDARY;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_KICKOFF_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_KICKOFF_ROOT_SIG_INDEX], &constants);
		cmdDispatch(pCmd, 1, 1, 1);
	}

	dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | RESOURCE_STATE_SHADER_RESOURCE | RESOURCE_STATE_INDIRECT_ARGUMENT };
	cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

	emissionArgBarrier = { gParticlesPrivate.pEmitterEmissionArgumentBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | RESOURCE_STATE_SHADER_RESOURCE | RESOURCE_STATE_INDIRECT_ARGUMENT };
	cmdResourceBarrier(pCmd, 1, &emissionArgBarrier, 0, nullptr, 0, nullptr);

	initArgBarrier = { gParticlesPrivate.pEmitterInitializationArgumentBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | RESOURCE_STATE_SHADER_RESOURCE | RESOURCE_STATE_INDIRECT_ARGUMENT };
	cmdResourceBarrier(pCmd, 1, &initArgBarrier, 0, nullptr, 0, nullptr);
}

void Particles_ExitDeadEmitters(Cmd* pCmd, const uint32_t frameIndex)
{
	uint32_t primarySimArgIndex = EMITTER_SECTION_PRIMARY * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_EXIT;
	uint32_t secondarySimArgIndex = EMITTER_SECTION_SECONDARY * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_EXIT;

	// Sync resources
	Buffer* syncRsrces[] = {
		gParticlesPrivate.pEmitterLifeDataBuffers,
		gParticlesPrivate.pEmitterSimulationArgumentBuffers,
		gParticlesPrivate.pGlobalSimulationDataBuffer,
		gParticlesPrivate.pEmitterIdBuffers,
	};
	SYNC(syncRsrces, TF_ARRAY_COUNT(syncRsrces), pCmd);


	SpriteSimulationPushConstants constants = {};
	constants.mMaxEmitters = gParticlesPrivate.mMaxEmitters;
	constants.mMaxSprites = gParticlesPrivate.mMaxSprites;

	// EXIT

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteExit);
	if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_EXIT_ROOT_SIG_INDEX])
		cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_EXIT_ROOT_SIG_INDEX]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteSimulation[PARTICLES_SIM_EXIT_ROOT_SIG_INDEX]);

	// Primary.
	{
		constants.mSimSection = EMITTER_SECTION_PRIMARY;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_EXIT_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_EXIT_ROOT_SIG_INDEX], &constants);
		cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignaturesSpriteSimulationPass[PARTICLES_SIM_EXIT_ROOT_SIG_INDEX], 1, gParticlesPrivate.pEmitterSimulationArgumentBuffers, primarySimArgIndex * sizeof(SpriteComputeArgs), nullptr, 0);
	}

	// Secondary.
	{		
		constants.mSimSection = EMITTER_SECTION_SECONDARY;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_EXIT_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_EXIT_ROOT_SIG_INDEX], &constants);
		cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignaturesSpriteSimulationPass[PARTICLES_SIM_EXIT_ROOT_SIG_INDEX], 1, gParticlesPrivate.pEmitterSimulationArgumentBuffers, secondarySimArgIndex * sizeof(SpriteComputeArgs), nullptr, 0);
	}

	// Reset staged emitter count. 
	gParticlesPrivate.mActiveEmitterCount -= gParticlesPrivate.mEmittersStagedForExitCount;
	gParticlesPrivate.mEmittersStagedForExitCount = 0;
}

void Particles_InitNewEmitters(Cmd* pCmd, uint32_t* pParticleMeshIndexCounts, uint32_t particleMeshCount, const uint32_t frameIndex)
{	
	// Sync resources
	Buffer* syncRsrces[] = {
		gParticlesPrivate.pGlobalSimulationDataBuffer,
		gParticlesPrivate.pEmitterInitializationArgumentBuffers,
		gParticlesPrivate.pEmitterLifeDataBuffers,
		gParticlesPrivate.pEmitterDataBuffers,
		gParticlesPrivate.pEmitterIdBuffers,
		gParticlesPrivate.pSpriteDeadListBuffers,
		gParticlesPrivate.pSpriteKillListBuffers,
		gParticlesPrivate.pSpriteAliveListBuffers
	};
	SYNC(syncRsrces, TF_ARRAY_COUNT(syncRsrces), pCmd);

	SpriteSimulationPushConstants constants = {};
	constants.mMaxEmitters = gParticlesPrivate.mMaxEmitters;
	constants.mMaxSprites = gParticlesPrivate.mMaxSprites;
	
	// INIT

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteInit);
	if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_INIT_ROOT_SIG_INDEX])
		cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_INIT_ROOT_SIG_INDEX]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteSimulation[PARTICLES_SIM_INIT_ROOT_SIG_INDEX]);

	// Primary. 
	{
		constants.mSimSection = EMITTER_SECTION_PRIMARY;
		for (uint32_t emitter = 0; emitter < gParticlesPrivate.mEmittersStagedForInitCount; ++emitter)
		{
			constants.mEmitterId = emitter;

			cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_INIT_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_INIT_ROOT_SIG_INDEX], &constants);
			cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignaturesSpriteSimulationPass[PARTICLES_SIM_INIT_ROOT_SIG_INDEX], 1, gParticlesPrivate.pEmitterInitializationArgumentBuffers, (EMITTER_SECTION_PRIMARY * gParticlesPrivate.mMaxEmitters + emitter) * sizeof(SpriteComputeArgs), nullptr, 0);
		}
	}
		
	// Secondary.
	{
		constants.mSimSection = EMITTER_SECTION_SECONDARY;
		for (uint32_t emitter = 0; emitter < gParticlesPrivate.mPossibleSecondaryEmitters; ++emitter)
		{
			constants.mEmitterId = emitter;

			cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_INIT_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_INIT_ROOT_SIG_INDEX], &constants);
			cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignaturesSpriteSimulationPass[PARTICLES_SIM_INIT_ROOT_SIG_INDEX], 1, gParticlesPrivate.pEmitterInitializationArgumentBuffers, (EMITTER_SECTION_SECONDARY * gParticlesPrivate.mMaxEmitters + emitter) * sizeof(SpriteComputeArgs), nullptr, 0);
		}
	}

	// Clear dispatch args
	{
		cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteClearInitDispArgs);
		if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_CLEAR_SIM_ARGS_ROOT_SIG_INDEX])
			cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_CLEAR_SIM_ARGS_ROOT_SIG_INDEX]);
		cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteSimulation[PARTICLES_SIM_CLEAR_SIM_ARGS_ROOT_SIG_INDEX]);

		BufferBarrier dispatchArgBarrier = { gParticlesPrivate.pEmitterInitializationArgumentBuffers, RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | RESOURCE_STATE_SHADER_RESOURCE | RESOURCE_STATE_INDIRECT_ARGUMENT, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);
		
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_CLEAR_SIM_ARGS_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_CLEAR_SIM_ARGS_ROOT_SIG_INDEX], &constants);
		cmdDispatch(pCmd, gParticlesPrivate.mMaxEmitters / SPRITE_PAGE_GROUP_SIZE, 1, 1);

		dispatchArgBarrier = { gParticlesPrivate.pEmitterInitializationArgumentBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | RESOURCE_STATE_SHADER_RESOURCE | RESOURCE_STATE_INDIRECT_ARGUMENT };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);
	}
	
	// Reset staged emitter count. 
	gParticlesPrivate.mActiveEmitterCount += gParticlesPrivate.mEmittersStagedForInitCount;
	gParticlesPrivate.mEmittersStagedForInitCount = 0;

	// Mesh index counts. 
	{
		BufferUpdateDesc meshIndexCountUpdateDesc = { gParticlesPrivate.pMeshIndexCountBuffer, 0, particleMeshCount * sizeof(uint32_t) };
		beginUpdateResource(&meshIndexCountUpdateDesc);
		uint32_t* pGpuDest = (uint32_t*)meshIndexCountUpdateDesc.pMappedData;
		memcpy((void*)pGpuDest, (void*)pParticleMeshIndexCounts, particleMeshCount * sizeof(uint32_t));
		endUpdateResource(&meshIndexCountUpdateDesc, nullptr);
	}
}

void Particles_EmitParticles(Cmd* pCmd, DescriptorSet* pMeshDescriptorSet, const uint32_t frameIndex)
{		
	// Sync resources
	Buffer* syncRsrces[] = {
		gParticlesPrivate.pGlobalSimulationDataBuffer,
		gParticlesPrivate.pEmitterEmissionArgumentBuffers,
		gParticlesPrivate.pEmitterIdBuffers,
		gParticlesPrivate.pEmitterDataBuffers,
		gParticlesPrivate.pEmitterLifeDataBuffers,
		gParticlesPrivate.pSpriteDeadListBuffers,
		gParticlesPrivate.pSpriteAliveListBuffers
	};
	SYNC(syncRsrces, TF_ARRAY_COUNT(syncRsrces), pCmd);	
			
	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteEmit);
	cmdBindDescriptorSet(pCmd, 0, pMeshDescriptorSet);
	if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_EMIT_ROOT_SIG_INDEX])
		cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_EMIT_ROOT_SIG_INDEX]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteSimulation[PARTICLES_SIM_EMIT_ROOT_SIG_INDEX]);

	SpriteSimulationPushConstants constants = {};
	constants.mMaxEmitters = gParticlesPrivate.mMaxEmitters;
	constants.mMaxSprites = gParticlesPrivate.mMaxSprites;

	// EMIT

	// Primary.
	{
		BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Emit Primary");

		constants.mSimSection = EMITTER_SECTION_PRIMARY;
				
		for (uint32_t emitter = 0; emitter < gParticlesPrivate.mActiveEmitterCount; ++emitter)
		{
			constants.mEmitterId = emitter;

			cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_EMIT_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_EMIT_ROOT_SIG_INDEX], &constants);
			cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignaturesSpriteSimulationPass[PARTICLES_SIM_EMIT_ROOT_SIG_INDEX], 1, gParticlesPrivate.pEmitterEmissionArgumentBuffers, (EMITTER_SECTION_PRIMARY * gParticlesPrivate.mMaxEmitters + emitter) * sizeof(SpriteComputeArgs), nullptr, 0);
		}
		
		END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);
	}
		
	// Secondary.
	{
		BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Emit Secondary");

		constants.mSimSection = EMITTER_SECTION_SECONDARY;
				
		for (uint32_t emitter = 0; emitter < gParticlesPrivate.mPossibleSecondaryEmitters; ++emitter)
		{
			constants.mEmitterId = emitter;

			cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_EMIT_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_EMIT_ROOT_SIG_INDEX], &constants);
			cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignaturesSpriteSimulationPass[PARTICLES_SIM_EMIT_ROOT_SIG_INDEX], 1, gParticlesPrivate.pEmitterEmissionArgumentBuffers, (EMITTER_SECTION_SECONDARY * gParticlesPrivate.mMaxEmitters + emitter) * sizeof(SpriteComputeArgs), nullptr, 0);
		}
		
		END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);
	}

	// Clear dispatch args
	{
		cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteClearEmitDispArgs);
		if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_CLEAR_SIM_ARGS_ROOT_SIG_INDEX])
			cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_CLEAR_SIM_ARGS_ROOT_SIG_INDEX]);
		cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteSimulation[PARTICLES_SIM_CLEAR_SIM_ARGS_ROOT_SIG_INDEX]);

		BufferBarrier dispatchArgBarrier = { gParticlesPrivate.pEmitterEmissionArgumentBuffers, RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | RESOURCE_STATE_SHADER_RESOURCE | RESOURCE_STATE_INDIRECT_ARGUMENT, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_CLEAR_SIM_ARGS_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_CLEAR_SIM_ARGS_ROOT_SIG_INDEX], &constants);
		cmdDispatch(pCmd, gParticlesPrivate.mMaxEmitters / SPRITE_PAGE_GROUP_SIZE, 1, 1);

		dispatchArgBarrier = { gParticlesPrivate.pEmitterEmissionArgumentBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | RESOURCE_STATE_SHADER_RESOURCE | RESOURCE_STATE_INDIRECT_ARGUMENT };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);
	}
}

void Particles_ClearDrawLists(Cmd* pCmd, const uint32_t frameIndex)
{
	SYNC(gParticlesPrivate.pSpriteAliveDrawListBuffers, pCmd);
	SYNC(gParticlesPrivate.pSpriteMeshAliveDrawListBuffers, pCmd);

	SpriteSimulationPushConstants constants = {};
	constants.mMaxEmitters = gParticlesPrivate.mMaxEmitters;
	constants.mMaxSprites = gParticlesPrivate.mMaxSprites;

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteClear);
	if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_CLEAR_DRAW_ARGS_ROOT_SIG_INDEX])
		cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_CLEAR_DRAW_ARGS_ROOT_SIG_INDEX]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteSimulation[PARTICLES_SIM_CLEAR_DRAW_ARGS_ROOT_SIG_INDEX]);
	cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_CLEAR_DRAW_ARGS_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_CLEAR_DRAW_ARGS_ROOT_SIG_INDEX], &constants);
	cmdDispatch(pCmd, gParticlesPrivate.mMaxSprites / SPRITE_PAGE_SIZE, 1, 1);
}

void Particles_CollideParticles(Cmd* pCmd, const uint32_t frameIndex)
{
	// Sync resources
	Buffer* syncRsrces[] = {
		gParticlesPrivate.pGlobalSimulationDataBuffer,
		gParticlesPrivate.pEmitterDataBuffers,
		gParticlesPrivate.pEmitterLifeDataBuffers,
		gParticlesPrivate.pEmitterIdBuffers,
		gParticlesPrivate.pSpriteRenderDataBuffers,
		gParticlesPrivate.pEmitterEventBuffers,
		gParticlesPrivate.pSpriteAliveListBuffers
	};
	SYNC(syncRsrces, TF_ARRAY_COUNT(syncRsrces), pCmd);	
	
	SpriteSimulationPushConstants constants = {};
	constants.mMaxEmitters = gParticlesPrivate.mMaxEmitters;
	constants.mMaxSprites = gParticlesPrivate.mMaxSprites;

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteCollision);
	if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_COLLISION_ROOT_SIG_INDEX])
		cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_COLLISION_ROOT_SIG_INDEX]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteSimulation[PARTICLES_SIM_COLLISION_ROOT_SIG_INDEX]);

	SYNC(gParticlesPrivate.pEmitterSimulationArgumentBuffers, pCmd);
	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		uint32_t simArgIndex = section * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_COLLIDE;

		constants.mSimSection = section;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_COLLISION_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_COLLISION_ROOT_SIG_INDEX], &constants);
		cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignaturesSpriteSimulationPass[PARTICLES_SIM_COLLISION_ROOT_SIG_INDEX], 1, gParticlesPrivate.pEmitterSimulationArgumentBuffers, simArgIndex * sizeof(SpriteComputeArgs), nullptr, 0);
	}
}

void Particles_CollideEmittersRainBlockers(Cmd* pCmd, const uint32_t frameIndex)
{
	// Sync resources
	Buffer* syncRsrces[] = {
		gParticlesPrivate.pGlobalSimulationDataBuffer,
		gParticlesPrivate.pEmitterDataBuffers,
		gParticlesPrivate.pEmitterLifeDataBuffers,
		gParticlesPrivate.pEmitterIdBuffers,
		gParticlesPrivate.pSpriteRenderDataBuffers,
		gParticlesPrivate.pEmitterEventBuffers,
		gParticlesPrivate.pSpriteAliveListBuffers
	};
	SYNC(syncRsrces, TF_ARRAY_COUNT(syncRsrces), pCmd);	
	
	SpriteSimulationPushConstants constants = {};
	constants.mMaxEmitters = gParticlesPrivate.mMaxEmitters;
	constants.mMaxSprites = gParticlesPrivate.mMaxSprites;

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteRainBlockerCollision);
	if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_COLLISION_ROOT_SIG_INDEX])
		cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_COLLISION_ROOT_SIG_INDEX]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteSimulation[PARTICLES_SIM_COLLISION_ROOT_SIG_INDEX]);

	SYNC(gParticlesPrivate.pEmitterSimulationArgumentBuffers, pCmd);
	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		uint32_t simArgIndex = section * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_COLLIDE_RAIN;

		constants.mSimSection = section;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_COLLISION_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_COLLISION_ROOT_SIG_INDEX], &constants);
		cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignaturesSpriteSimulationPass[PARTICLES_SIM_COLLISION_ROOT_SIG_INDEX], 1, gParticlesPrivate.pEmitterSimulationArgumentBuffers, simArgIndex * sizeof(SpriteComputeArgs), nullptr, 0);
	}
}

void Particles_UpdateParticles(Cmd* pCmd, const uint32_t frameIndex)
{
	// Sync resources
	Buffer* syncRsrces[] = {
		gParticlesPrivate.pGlobalSimulationDataBuffer,
		gParticlesPrivate.pSpriteRenderDataBuffers,
		gParticlesPrivate.pEmitterLifeDataBuffers,
		gParticlesPrivate.pEmitterDataBuffers,
		gParticlesPrivate.pEmitterIdBuffers,
		gParticlesPrivate.pSpriteAliveListBuffers
	};
	SYNC(syncRsrces, TF_ARRAY_COUNT(syncRsrces), pCmd);	
	
	SpriteSimulationPushConstants constants = {};
	constants.mMaxEmitters = gParticlesPrivate.mMaxEmitters;
	constants.mMaxSprites = gParticlesPrivate.mMaxSprites;

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteUpdate);
	if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_UPDATE_ROOT_SIG_INDEX])
		cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_UPDATE_ROOT_SIG_INDEX]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteSimulation[PARTICLES_SIM_UPDATE_ROOT_SIG_INDEX]);

	SYNC(gParticlesPrivate.pEmitterSimulationArgumentBuffers, pCmd);
	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		uint32_t simArgIndex = section * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_UPDATE;

		constants.mSimSection = section;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_UPDATE_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_UPDATE_ROOT_SIG_INDEX], &constants);
		cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignaturesSpriteSimulationPass[PARTICLES_SIM_UPDATE_ROOT_SIG_INDEX], 1, gParticlesPrivate.pEmitterSimulationArgumentBuffers, simArgIndex * sizeof(SpriteComputeArgs), nullptr, 0);
	}
}

void Particles_KillParticles(Cmd* pCmd, const uint32_t frameIndex)
{
	// Sync resources
	Buffer* syncRsrces[] = {
		gParticlesPrivate.pGlobalSimulationDataBuffer,
		gParticlesPrivate.pEmitterIdBuffers,
		gParticlesPrivate.pEmitterLifeDataBuffers,
		gParticlesPrivate.pSpriteKillListBuffers,
		gParticlesPrivate.pSpriteRenderDataBuffers,
	};
	SYNC(syncRsrces, TF_ARRAY_COUNT(syncRsrces), pCmd);
	
	SpriteSimulationPushConstants constants = {};
	constants.mMaxEmitters = gParticlesPrivate.mMaxEmitters;
	constants.mMaxSprites = gParticlesPrivate.mMaxSprites;

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteKill);
	if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_KILL_ROOT_SIG_INDEX])
		cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_KILL_ROOT_SIG_INDEX]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteSimulation[PARTICLES_SIM_KILL_ROOT_SIG_INDEX]);

	SYNC(gParticlesPrivate.pEmitterSimulationArgumentBuffers, pCmd);
	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		uint32_t simArgIndex = section * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_KILL;

		constants.mSimSection = section;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_KILL_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_KILL_ROOT_SIG_INDEX], &constants);
		cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignaturesSpriteSimulationPass[PARTICLES_SIM_KILL_ROOT_SIG_INDEX], 1, gParticlesPrivate.pEmitterSimulationArgumentBuffers, simArgIndex * sizeof(SpriteComputeArgs), nullptr, 0);
	}
}

uint32_t RoundUpToPower2(uint32_t value)
{
	uint32_t ret = value;

	ret--;
	ret |= ret >> 1;
	ret |= ret >> 2;
	ret |= ret >> 4;
	ret |= ret >> 8;
	ret |= ret >> 16;
	ret++;

	return ret;
}

void Particles_SortSpriteParticles(Cmd* pCmd, const uint32_t frameIndex)
{
	// Sync resources
	Buffer* syncRsrces[] = {
		gParticlesPrivate.pSpriteAliveDrawListBuffers,
		gParticlesPrivate.pCameraDistanceBuffers,
	};
	SYNC(syncRsrces, TF_ARRAY_COUNT(syncRsrces), pCmd);

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		uint32_t n = RoundUpToPower2(gParticlesPrivate.mPossibleAlphaSpriteParticles[section]);
		if (n < 2)
		{
			continue;
		}

		uint32_t variantCount = gParticlesPrivate.mShaderSortVariantCount;
		uint32_t maxGroupSize = 1 << (variantCount - 1);
		
		uint32_t groupThreadCount = 1;
		if (n < maxGroupSize * 2)
		{
			groupThreadCount = n / 2;
		}
		else
		{
			groupThreadCount = maxGroupSize;
		}

		uint32_t h = (groupThreadCount * 2);
		ASSERT(h <= n);
		ASSERT(h % 2 == 0);

		uint32_t dispatchX = n / (groupThreadCount * 2);
		uint32_t pipelineOffset = 0;
		uint32_t pipeline = pipelineOffset + (uint32_t)log2(groupThreadCount);
				
		cmdBindPipeline(pCmd, gParticlesPrivate.ppPipelineSpriteSort[pipeline]);
		if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_SORT_ROOT_SIG_INDEX])
			cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_SORT_ROOT_SIG_INDEX]);
		cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteSimulation[PARTICLES_SIM_SORT_ROOT_SIG_INDEX]);

		// LOCAL BITONIC MERGE SORT
		SpriteSimulationPushConstants constants = {};
		constants.mMaxEmitters = gParticlesPrivate.mMaxEmitters;
		constants.mSortH = h;
		constants.mSortAlgorithm = SORT_ALG_LOCAL_BMS;
		constants.mListToSortOffset = (section * PARTICLE_BLEND_STATE_TOTAL_COUNT * gParticlesPrivate.mMaxSprites) + (PARTICLE_BLEND_STATE_ALPHA * gParticlesPrivate.mMaxSprites);
		constants.mMaxSprites = gParticlesPrivate.mMaxSprites;
		constants.mSimSection = section;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], &constants);
		cmdDispatch(pCmd, dispatchX, 1, 1);

		h *= 2;

		while (h <= n)
		{
			SYNC(gParticlesPrivate.pSpriteAliveDrawListBuffers, pCmd);

			// BIG FLIP
			constants.mSortH = h;
			constants.mSortAlgorithm = SORT_ALG_BIG_FLIP;
			cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], &constants);
			cmdDispatch(pCmd, dispatchX, 1, 1);

			for (uint32_t hh = h / 2; hh > 1; hh /= 2)
			{
				if (hh <= (groupThreadCount * 2))
				{
					SYNC(gParticlesPrivate.pSpriteAliveDrawListBuffers, pCmd);

					// LOCAL DISPERSE
					constants.mSortH = hh;
					constants.mSortAlgorithm = SORT_ALG_LOCAL_DISPERSE;
					cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], &constants);
					cmdDispatch(pCmd, dispatchX, 1, 1);

					break;
				}
				else
				{
					SYNC(gParticlesPrivate.pSpriteAliveDrawListBuffers, pCmd);

					// BIG DISPERSE
					constants.mSortH = hh;
					constants.mSortAlgorithm = SORT_ALG_BIG_DISPERSE;
					cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], &constants);
					cmdDispatch(pCmd, dispatchX, 1, 1);
				}
			}

			h *= 2;
		}
	}
}

void Particles_SortMeshParticles(Cmd* pCmd, const uint32_t frameIndex)
{
	// Sync resources
	SYNC(gParticlesPrivate.pCameraDistanceBuffers, pCmd);

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t mesh = 0; mesh < MAX_SPRITE_MESHES; ++mesh)
		{
			uint32_t possibleCountIndex = section * MAX_SPRITE_MESHES + mesh;
			uint32_t n = RoundUpToPower2(gParticlesPrivate.mPossibleAlphaMeshParticles[possibleCountIndex]);
			if (n < 2)
			{
				continue;
			}

			uint32_t variantCount = gParticlesPrivate.mShaderSortVariantCount;
			uint32_t maxGroupSize = 1 << (variantCount - 1);
			
			SYNC(gParticlesPrivate.pSpriteMeshAliveDrawListBuffers, pCmd);

			uint32_t groupThreadCount = 1;

			if (n < maxGroupSize * 2)
			{
				groupThreadCount = n / 2;
			}
			else
			{
				groupThreadCount = maxGroupSize;
			}

			uint32_t h = (groupThreadCount * 2);
			ASSERT(h <= n);
			ASSERT(h % 2 == 0);

			uint32_t dispatchX = n / (groupThreadCount * 2);
			uint32_t pipelineOffset = variantCount;
			uint32_t pipeline = pipelineOffset + (uint32_t)log2(groupThreadCount);

			cmdBindPipeline(pCmd, gParticlesPrivate.ppPipelineSpriteSort[pipeline]);
			if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_SORT_ROOT_SIG_INDEX])
				cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_SORT_ROOT_SIG_INDEX]);
			cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteSimulation[PARTICLES_SIM_SORT_ROOT_SIG_INDEX]);

			// LOCAL BITONIC MERGE SORT
			SpriteSimulationPushConstants constants = {};
			constants.mMaxEmitters = gParticlesPrivate.mMaxEmitters;
			constants.mSortH = h;
			constants.mSortAlgorithm = SORT_ALG_LOCAL_BMS;
			constants.mListToSortOffset = (section * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES) + (PARTICLE_BLEND_STATE_ALPHA * MAX_SPRITE_MESHES) + (mesh * MAX_SPRITE_MESHES);;
			constants.mMaxSprites = gParticlesPrivate.mMaxSprites;
			constants.mSimSection = section;
			cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], &constants);
			cmdDispatch(pCmd, dispatchX, 1, 1);

			h *= 2;

			while (h <= n)
			{
				SYNC(gParticlesPrivate.pSpriteMeshAliveDrawListBuffers, pCmd);

				// BIG FLIP
				constants.mSortH = h;
				constants.mSortAlgorithm = SORT_ALG_BIG_FLIP;
				cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], &constants);
				cmdDispatch(pCmd, dispatchX, 1, 1);

				for (uint32_t hh = h / 2; hh > 1; hh /= 2)
				{
					if (hh <= (groupThreadCount * 2))
					{
						SYNC(gParticlesPrivate.pSpriteMeshAliveDrawListBuffers, pCmd);

						// LOCAL DISPERSE
						constants.mSortH = hh;
						constants.mSortAlgorithm = SORT_ALG_LOCAL_DISPERSE;
						cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], &constants);
						cmdDispatch(pCmd, dispatchX, 1, 1);

						break;
					}
					else
					{
						SYNC(gParticlesPrivate.pSpriteMeshAliveDrawListBuffers, pCmd);

						// BIG DISPERSE
						constants.mSortH = hh;
						constants.mSortAlgorithm = SORT_ALG_BIG_DISPERSE;
						cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_SORT_ROOT_SIG_INDEX], &constants);
						cmdDispatch(pCmd, dispatchX, 1, 1);
					}
				}

				h *= 2;
			}
		}
	}
}

void Particles_FinishSimulation(Cmd* pCmd, const uint32_t frameIndex)
{
	// Sync resources
	Buffer* syncRsrces[] = {
		gParticlesPrivate.pGlobalSimulationDataBuffer,
		gParticlesPrivate.pEmitterIdBuffers,
		gParticlesPrivate.pEmitterEventBuffers,
		gParticlesPrivate.pEmitterDataBuffers,
		gParticlesPrivate.pEmitterIdStackBuffers,
	};
	SYNC(syncRsrces, TF_ARRAY_COUNT(syncRsrces), pCmd);

	SpriteSimulationPushConstants constants = {};
	constants.mMaxEmitters = gParticlesPrivate.mMaxEmitters;


	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteFinish);
	if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_FINISH_ROOT_SIG_INDEX])
		cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[PARTICLES_SIM_FINISH_ROOT_SIG_INDEX]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetsSpriteSimulation[PARTICLES_SIM_FINISH_ROOT_SIG_INDEX]);

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		constants.mSimSection = section;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_FINISH_ROOT_SIG_INDEX], gParticlesPrivate.mSpriteSimulationPushConstantIndices[PARTICLES_SIM_FINISH_ROOT_SIG_INDEX], &constants);
		cmdDispatch(pCmd, 1, 1, 1);
	}
}

void Particles_SimulationPass(Cmd* pCmd, DescriptorSet* pMeshDescriptorSet, const uint32_t frameIndex,
	uint32_t* pParticleMeshIndexCounts, uint32_t particleMeshCount, bool collideRainBlockers, bool preventInitStage)
{
	// Particle simulation barriers. 

	RenderTargetBarrier depthBufferBarrier = { gParticlesPrivate.pDepthBuffer, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE };
	BufferBarrier spriteDataBarriers[26] = {
		{  gParticlesPrivate.pEmitterLifeDataBuffers, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterEventBuffers, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pMeshIndexCountBuffer, RESOURCE_STATE_GENERIC_READ, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterPrefabBuffer, RESOURCE_STATE_GENERIC_READ, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterDataBuffers, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pSpriteRenderDataBuffers, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterIdStackBuffers, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },		
		{  gParticlesPrivate.pSpritePageBlockIdStackBuffers, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pSpritePageFreeListBuffers, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterInitStagingBuffer, RESOURCE_STATE_GENERIC_READ, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterUpdateStagingBuffer, RESOURCE_STATE_GENERIC_READ, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterExitStagingBuffer, RESOURCE_STATE_GENERIC_READ, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pGlobalSimulationDataBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },

		// Also ensure that all previous writes are completed before starting the simulation
		{  gParticlesPrivate.pEmitterLifeDataBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterEventBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pMeshIndexCountBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterPrefabBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterDataBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pSpriteRenderDataBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterIdStackBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pSpritePageBlockIdStackBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pSpritePageFreeListBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterInitStagingBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterUpdateStagingBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterExitStagingBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pGlobalSimulationDataBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_UNORDERED_ACCESS },
	};
	cmdResourceBarrier(pCmd, TF_ARRAY_COUNT(spriteDataBarriers), spriteDataBarriers, 0, nullptr, 1, &depthBufferBarrier);

	// Emitter ID barriers. 

	BufferBarrier emitterIdBarriers;
	emitterIdBarriers = { gParticlesPrivate.pEmitterIdBuffers, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &emitterIdBarriers, 0, nullptr, 0, nullptr);
	SYNC(gParticlesPrivate.pEmitterIdBuffers, pCmd);

	// List barriers.  
	BufferBarrier aliveListsBarrier = { gParticlesPrivate.pSpriteAliveListBuffers, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &aliveListsBarrier, 0, nullptr, 0, nullptr);
	SYNC(gParticlesPrivate.pSpriteAliveListBuffers, pCmd);

	BufferBarrier killListsBarrier = { gParticlesPrivate.pSpriteKillListBuffers, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &killListsBarrier, 0, nullptr, 0, nullptr);
	SYNC(gParticlesPrivate.pSpriteKillListBuffers, pCmd);

	BufferBarrier deadlListsBarrier = { gParticlesPrivate.pSpriteDeadListBuffers, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &deadlListsBarrier, 0, nullptr, 0, nullptr);
	SYNC(gParticlesPrivate.pSpriteDeadListBuffers, pCmd);

	BufferBarrier camDistBuffersBarrier = { gParticlesPrivate.pCameraDistanceBuffers, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &camDistBuffersBarrier, 0, nullptr, 0, nullptr);
	SYNC(gParticlesPrivate.pCameraDistanceBuffers, pCmd);

	// Sprite draw list barriers. 
	BufferBarrier spriteDrawListsBarriers = { gParticlesPrivate.pSpriteAliveDrawListBuffers, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &spriteDrawListsBarriers, 0, nullptr, 0, nullptr);
	SYNC(gParticlesPrivate.pSpriteAliveDrawListBuffers, pCmd);
	
	// Mesh draw list barriers.
	BufferBarrier meshDrawListsBarriers = { gParticlesPrivate.pSpriteMeshAliveDrawListBuffers, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &meshDrawListsBarriers, 0, nullptr, 0, nullptr);
	SYNC(gParticlesPrivate.pSpriteMeshAliveDrawListBuffers, pCmd);
		
	// Sync all dispath arg buffers
	SYNC(gParticlesPrivate.pEmitterSimulationArgumentBuffers, pCmd);
	SYNC(gParticlesPrivate.pEmitterEmissionArgumentBuffers, pCmd);
	SYNC(gParticlesPrivate.pEmitterInitializationArgumentBuffers, pCmd);
	SYNC(gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers, pCmd);
	SYNC(gParticlesPrivate.pMeshIndirectDrawArgumentBuffers, pCmd);

	// Run simulation. 

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Kickoff Particle Simulation");
	Particles_KickoffSimulation(pCmd, frameIndex, preventInitStage);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Exit Dead Emitters");
	Particles_ExitDeadEmitters(pCmd, frameIndex);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Initialize New Emitters");
	Particles_InitNewEmitters(pCmd, pParticleMeshIndexCounts, particleMeshCount, frameIndex);	
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Emit Particles");
	Particles_EmitParticles(pCmd, pMeshDescriptorSet, frameIndex);	
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Clear Draw Lists");
	Particles_ClearDrawLists(pCmd, frameIndex);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Particle Collision");	
	Particles_CollideParticles(pCmd, frameIndex);	
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	if (collideRainBlockers)
	{
		BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Rain Blocker Collision");		
		Particles_CollideEmittersRainBlockers(pCmd, frameIndex);
		END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);
	}

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Update Particles");	
	Particles_UpdateParticles(pCmd, frameIndex);	
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Kill Particles");	
	Particles_KillParticles(pCmd, frameIndex);	
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Sort Particles");

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Sort Sprites");
	Particles_SortSpriteParticles(pCmd, frameIndex);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Sort Meshes");
	Particles_SortMeshParticles(pCmd, frameIndex);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Finish Particle Simulation");	
	Particles_FinishSimulation(pCmd, frameIndex);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	// Mesh draw list barriers.
	meshDrawListsBarriers = { gParticlesPrivate.pSpriteMeshAliveDrawListBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	cmdResourceBarrier(pCmd, 1, &meshDrawListsBarriers, 0, nullptr, 0, nullptr);

	// Sprite draw list barriers.
	spriteDrawListsBarriers = { gParticlesPrivate.pSpriteAliveDrawListBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	cmdResourceBarrier(pCmd, 1, &spriteDrawListsBarriers, 0, nullptr, 0, nullptr);

	aliveListsBarrier = { gParticlesPrivate.pSpriteAliveListBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	cmdResourceBarrier(pCmd, 1, &aliveListsBarrier, 0, nullptr, 0, nullptr);

	killListsBarrier = { gParticlesPrivate.pSpriteKillListBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	cmdResourceBarrier(pCmd, 1, &killListsBarrier, 0, nullptr, 0, nullptr);

	deadlListsBarrier = { gParticlesPrivate.pSpriteDeadListBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	cmdResourceBarrier(pCmd, 1, &deadlListsBarrier, 0, nullptr, 0, nullptr);

	camDistBuffersBarrier = { gParticlesPrivate.pCameraDistanceBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	cmdResourceBarrier(pCmd, 1, &camDistBuffersBarrier, 0, nullptr, 0, nullptr);

	// Emitter ID barriers. 
	emitterIdBarriers = { gParticlesPrivate.pEmitterIdBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	cmdResourceBarrier(pCmd, 1, &emitterIdBarriers, 0, nullptr, 0, nullptr);

	// Particle simulation barriers. 

	depthBufferBarrier = { gParticlesPrivate.pDepthBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE };
	spriteDataBarriers[0] = { gParticlesPrivate.pEmitterLifeDataBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[1] = { gParticlesPrivate.pEmitterEventBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[2] = { gParticlesPrivate.pMeshIndexCountBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_GENERIC_READ };
	spriteDataBarriers[3] = { gParticlesPrivate.pEmitterDataBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };	
	spriteDataBarriers[4] = { gParticlesPrivate.pEmitterPrefabBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_GENERIC_READ };
	spriteDataBarriers[5] = { gParticlesPrivate.pSpriteRenderDataBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };	
	spriteDataBarriers[6] = { gParticlesPrivate.pEmitterIdStackBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };	
	spriteDataBarriers[7] = { gParticlesPrivate.pSpritePageBlockIdStackBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };	
	spriteDataBarriers[8] = { gParticlesPrivate.pSpritePageFreeListBuffers, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };	
	spriteDataBarriers[9] = { gParticlesPrivate.pEmitterInitStagingBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_GENERIC_READ };
	spriteDataBarriers[10] = { gParticlesPrivate.pEmitterUpdateStagingBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_GENERIC_READ };
	spriteDataBarriers[11] = { gParticlesPrivate.pEmitterExitStagingBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_GENERIC_READ };
	spriteDataBarriers[12] = { gParticlesPrivate.pGlobalSimulationDataBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	cmdResourceBarrier(pCmd, 13, spriteDataBarriers, 0, nullptr, 1, &depthBufferBarrier);
}

void Particles_AddShaders(ParticleSystemLoadDesc* pDesc)
{
	ShaderLoadDesc spriteShaderDesc = {};
	spriteShaderDesc.mStages[0] = { "sprite.vert" };
	spriteShaderDesc.mStages[1] = { "sprite.frag" };
	addShader(gParticlesPrivate.pRenderer, &spriteShaderDesc, &gParticlesPrivate.pShaderSpriteRendering);
	spriteShaderDesc.mStages[0] = { "sprite_mesh.vert" };
	addShader(gParticlesPrivate.pRenderer, &spriteShaderDesc, &gParticlesPrivate.pShaderSpriteMeshRendering);

	spriteShaderDesc = {};
	spriteShaderDesc.mStages[0] = { "sprite.vert" };
	spriteShaderDesc.mStages[1] = { "sprite_force_field.frag" };
	addShader(gParticlesPrivate.pRenderer, &spriteShaderDesc, &gParticlesPrivate.pShaderForceFieldSpriteRendering);

	spriteShaderDesc = {};
	spriteShaderDesc.mStages[0] = { "sprite_mesh.vert" };
	spriteShaderDesc.mStages[1] = { "sprite_force_field.frag" };
	addShader(gParticlesPrivate.pRenderer, &spriteShaderDesc, &gParticlesPrivate.pShaderForceFieldMeshRendering);

	ShaderLoadDesc spriteInitDesc = {};
	spriteInitDesc.mStages[0] = { "sprite_init.comp" };
	addShader(gParticlesPrivate.pRenderer, &spriteInitDesc, &gParticlesPrivate.pShaderSpriteInit);

	ShaderLoadDesc spriteClearInitDispArgsDesc = {};
	spriteClearInitDispArgsDesc.mStages[0] = { "sprite_clear_init_disp_args.comp" };
	addShader(gParticlesPrivate.pRenderer, &spriteClearInitDispArgsDesc, &gParticlesPrivate.pShaderSpriteClearInitDispArgs);

	ShaderLoadDesc spriteExitDesc = {};
	spriteExitDesc.mStages[0] = { "sprite_exit.comp" };
	addShader(gParticlesPrivate.pRenderer, &spriteExitDesc, &gParticlesPrivate.pShaderSpriteExit);

	ShaderLoadDesc spriteKickoffDesc = {};
	spriteKickoffDesc.mStages[0] = { "sprite_kickoff.comp" };
	addShader(gParticlesPrivate.pRenderer, &spriteKickoffDesc, &gParticlesPrivate.pShaderSpriteKickoff);

	ShaderLoadDesc spriteEmitDesc = {};
	spriteEmitDesc.mStages[0] = { "sprite_emit.comp" };
	addShader(gParticlesPrivate.pRenderer, &spriteEmitDesc, &gParticlesPrivate.pShaderSpriteEmit);

	ShaderLoadDesc spriteClearEmitDispArgsDesc = {};
	spriteClearEmitDispArgsDesc.mStages[0] = { "sprite_clear_emit_disp_args.comp" };
	addShader(gParticlesPrivate.pRenderer, &spriteClearEmitDispArgsDesc, &gParticlesPrivate.pShaderSpriteClearEmitDispArgs);

	ShaderLoadDesc spriteClearDesc = {};
	spriteClearDesc.mStages[0] = { "sprite_clear.comp" };
	addShader(gParticlesPrivate.pRenderer, &spriteClearDesc, &gParticlesPrivate.pShaderSpriteClear);

	char shaderName[FS_MAX_PATH] = {};
	const char* waveopsOptimizedShaderSuffix = "";

	// The optimized version uses waveops instructions to select fast paths, we can only load it if the GPU supports it
	if (gParticlesPrivate.pRenderer->pSettings->mWaveOpsSupportFlags & WAVE_OPS_SUPPORT_FLAG_VOTE_BIT)
	{
		LOGF(eINFO, "GPU supports WAVE_OPS_VOTE_BIT, loading optimized particles compute shaders.");
		waveopsOptimizedShaderSuffix = "_optimized";
	}

	snprintf(shaderName, sizeof(shaderName), "sprite_update%s.comp", waveopsOptimizedShaderSuffix);
	ShaderLoadDesc spriteUpdateDesc = {};
	spriteUpdateDesc.mStages[0] = { shaderName };
	addShader(gParticlesPrivate.pRenderer, &spriteUpdateDesc, &gParticlesPrivate.pShaderSpriteUpdate);

	if (pDesc->mUseRhCoords)
		snprintf(shaderName, sizeof(shaderName), "sprite_collision_rh%s.comp", waveopsOptimizedShaderSuffix);
	else
		snprintf(shaderName, sizeof(shaderName), "sprite_collision%s.comp", waveopsOptimizedShaderSuffix);
	ShaderLoadDesc spriteCollisionDesc = {};
	spriteCollisionDesc.mStages[0] = { shaderName };
	addShader(gParticlesPrivate.pRenderer, &spriteCollisionDesc, &gParticlesPrivate.pShaderSpriteCollision);

	if (pDesc->mUseRhCoords)
		snprintf(shaderName, sizeof(shaderName), "sprite_collision_rh_rainblocker%s.comp", waveopsOptimizedShaderSuffix);
	else
		snprintf(shaderName, sizeof(shaderName), "sprite_collision_rainblocker%s.comp", waveopsOptimizedShaderSuffix);
	ShaderLoadDesc spriteCollisionRainBlockerDesc = {};
	spriteCollisionRainBlockerDesc.mStages[0] = { shaderName };
	addShader(gParticlesPrivate.pRenderer, &spriteCollisionRainBlockerDesc, &gParticlesPrivate.pShaderSpriteRainBlockerCollision);

	gParticlesPrivate.mShaderSortVariantCount = SupportedSortShaderVariants(gParticlesPrivate.pRenderer);
	ASSERT(gParticlesPrivate.mShaderSortVariantCount >= 1);
	ASSERT(gParticlesPrivate.mShaderSortVariantCount <= TF_ARRAY_COUNT(gSortShaderVariantGroupSizes));
	gParticlesPrivate.mShaderSortMaxGroupSize = gSortShaderVariantGroupSizes[gParticlesPrivate.mShaderSortVariantCount - 1];

	LOGF(eINFO, "Particles max sort group size is %u", gParticlesPrivate.mShaderSortMaxGroupSize);

	char sortNameBase[32] = {};
	strcpy(sortNameBase, "sprite_sort");
	strcat(sortNameBase, waveopsOptimizedShaderSuffix);

	ShaderLoadDesc spriteSortDesc = {};
	for (uint32_t i = 0; i < gParticlesPrivate.mShaderSortVariantCount; ++i)
	{
		char numStr[12] = {};
		sprintf(numStr, "_%u", i);

		char sortName[64] = {};
		strcpy(sortName, sortNameBase);
		strcat(sortName, numStr);
		strcat(sortName, ".comp");

		spriteSortDesc.mStages[0] = { sortName };
		addShader(gParticlesPrivate.pRenderer, &spriteSortDesc, &gParticlesPrivate.ppShaderSpriteSort[i]);
	}

	strcpy(sortNameBase, "mesh_sort");
	strcat(sortNameBase, waveopsOptimizedShaderSuffix);

	spriteSortDesc = {};
	for (uint32_t i = 0; i < gParticlesPrivate.mShaderSortVariantCount; ++i)
	{
		char numStr[12] = {};
		sprintf(numStr, "_%u", i);

		char sortName[64] = {};
		strcpy(sortName, sortNameBase);
		strcat(sortName, numStr);
		strcat(sortName, ".comp");

		spriteSortDesc.mStages[0] = { sortName };
		addShader(gParticlesPrivate.pRenderer, &spriteSortDesc, &gParticlesPrivate.ppShaderSpriteSort[gParticlesPrivate.mShaderSortVariantCount + i]);
	}

	ShaderLoadDesc spriteKillDesc = {};
	spriteKillDesc.mStages[0] = { "sprite_kill.comp" };
	addShader(gParticlesPrivate.pRenderer, &spriteKillDesc, &gParticlesPrivate.pShaderSpriteKill);

	ShaderLoadDesc spriteFinishDesc = {};
	spriteFinishDesc.mStages[0] = { "sprite_finish.comp" };
	addShader(gParticlesPrivate.pRenderer, &spriteFinishDesc, &gParticlesPrivate.pShaderSpriteFinish);
}

void Particles_RemoveShaders()
{
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteInit);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteClearInitDispArgs);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteExit);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteKickoff);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteEmit);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteClearEmitDispArgs);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteClear);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteUpdate);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteCollision);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteRainBlockerCollision);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteRendering);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderForceFieldSpriteRendering);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderForceFieldMeshRendering);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteMeshRendering);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteKill);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteFinish);

	for (uint32_t i = 0; i < gParticlesPrivate.mShaderSortVariantCount * 2; ++i)
	{
		if (gParticlesPrivate.ppShaderSpriteSort[i]) // If the GPU doesn't support a group size it won't be loaded
			removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.ppShaderSpriteSort[i]);
	}
}

void Particles_AddRootSignatures()
{
	COMPILE_ASSERT(SORT_SHADER_VARIANTS == 11 && "Need to update RootSignature declaration if sort shader variant count changed");
	
	
	// ROOT SIGNATURES
	const char* pSamplerNames[] = { "spriteSampler", "depthSampler" };

	Shader* renderShaders[] = {
		gParticlesPrivate.pShaderSpriteRendering,
		gParticlesPrivate.pShaderSpriteMeshRendering,
		gParticlesPrivate.pShaderForceFieldSpriteRendering,
		gParticlesPrivate.pShaderForceFieldMeshRendering,
	};

	RootSignatureDesc spriteRootDesc = { renderShaders, sizeof(renderShaders) / sizeof(*renderShaders) };
	spriteRootDesc.ppStaticSamplerNames = &pSamplerNames[0];
	spriteRootDesc.ppStaticSamplers = &gParticlesPrivate.pSamplerPointWrap;
	spriteRootDesc.mStaticSamplerCount = 1;
	addRootSignature(gParticlesPrivate.pRenderer, &spriteRootDesc, &gParticlesPrivate.pRootSignatureSpriteRendering);

	gParticlesPrivate.mSpriteRenderingPushConstantIndex = getDescriptorIndexFromName(gParticlesPrivate.pRootSignatureSpriteRendering, "pushConstants");

	{
		const uint32_t simRootSigIndex = 0;
		Shader* spriteShaders[] = {
			gParticlesPrivate.pShaderSpriteInit,
			gParticlesPrivate.pShaderSpriteClearInitDispArgs,
			gParticlesPrivate.pShaderSpriteExit,
			gParticlesPrivate.pShaderSpriteClearEmitDispArgs,
			gParticlesPrivate.pShaderSpriteClear,
			gParticlesPrivate.pShaderSpriteKill,
			gParticlesPrivate.pShaderSpriteFinish,
			gParticlesPrivate.ppShaderSpriteSort[0],
			gParticlesPrivate.ppShaderSpriteSort[1],
			gParticlesPrivate.ppShaderSpriteSort[2],
			gParticlesPrivate.ppShaderSpriteSort[3],
			gParticlesPrivate.ppShaderSpriteSort[4],
			gParticlesPrivate.ppShaderSpriteSort[5],
			gParticlesPrivate.ppShaderSpriteSort[6],
			gParticlesPrivate.ppShaderSpriteSort[7],
			gParticlesPrivate.ppShaderSpriteSort[8],
			gParticlesPrivate.ppShaderSpriteSort[9],
			gParticlesPrivate.ppShaderSpriteSort[10],
		};

		RootSignatureDesc spriteSimRootDesc = { spriteShaders, sizeof(spriteShaders) / sizeof(*spriteShaders) };
		spriteSimRootDesc.mStaticSamplerCount = 0;
		addRootSignature(gParticlesPrivate.pRenderer, &spriteSimRootDesc, &gParticlesPrivate.pRootSignaturesSpriteSimulation[simRootSigIndex]);
		gParticlesPrivate.mSpriteSimulationPushConstantIndices[simRootSigIndex] = getDescriptorIndexFromName(gParticlesPrivate.pRootSignaturesSpriteSimulation[simRootSigIndex], "pushConstants");
	}
	{
		const uint32_t simRootSigIndex = 1;
		Shader* spriteShaders[] = {
			gParticlesPrivate.pShaderSpriteCollision,
			gParticlesPrivate.pShaderSpriteRainBlockerCollision,
		};

		RootSignatureDesc spriteSimRootDesc = { spriteShaders, sizeof(spriteShaders) / sizeof(*spriteShaders) };
		spriteSimRootDesc.ppStaticSamplerNames = &pSamplerNames[1];
		spriteSimRootDesc.ppStaticSamplers = &gParticlesPrivate.pSamplerPointWrap;
		spriteSimRootDesc.mStaticSamplerCount = 1;
		addRootSignature(gParticlesPrivate.pRenderer, &spriteSimRootDesc, &gParticlesPrivate.pRootSignaturesSpriteSimulation[simRootSigIndex]);
		gParticlesPrivate.mSpriteSimulationPushConstantIndices[simRootSigIndex] = getDescriptorIndexFromName(gParticlesPrivate.pRootSignaturesSpriteSimulation[simRootSigIndex], "pushConstants");
	}
	{
		const uint32_t simRootSigIndex = 2;
		Shader* spriteShaders[] = {
			gParticlesPrivate.pShaderSpriteEmit
		};

		RootSignatureDesc spriteSimRootDesc = { spriteShaders, sizeof(spriteShaders) / sizeof(*spriteShaders) };
		spriteSimRootDesc.mStaticSamplerCount = 0;
		addRootSignature(gParticlesPrivate.pRenderer, &spriteSimRootDesc, &gParticlesPrivate.pRootSignaturesSpriteSimulation[simRootSigIndex]);
		gParticlesPrivate.mSpriteSimulationPushConstantIndices[simRootSigIndex] = getDescriptorIndexFromName(gParticlesPrivate.pRootSignaturesSpriteSimulation[simRootSigIndex], "pushConstants");
	}
	{
		const uint32_t simRootSigIndex = 3;
		Shader* spriteShaders[] = {
			gParticlesPrivate.pShaderSpriteKickoff
		};

		RootSignatureDesc spriteSimRootDesc = { spriteShaders, sizeof(spriteShaders) / sizeof(*spriteShaders) };
		spriteSimRootDesc.mStaticSamplerCount = 0;
		addRootSignature(gParticlesPrivate.pRenderer, &spriteSimRootDesc, &gParticlesPrivate.pRootSignaturesSpriteSimulation[simRootSigIndex]);
		gParticlesPrivate.mSpriteSimulationPushConstantIndices[simRootSigIndex] = getDescriptorIndexFromName(gParticlesPrivate.pRootSignaturesSpriteSimulation[simRootSigIndex], "pushConstants");
	}
	{
		const uint32_t simRootSigIndex = 4;
		Shader* spriteShaders[] = {
			gParticlesPrivate.pShaderSpriteUpdate
		};

		RootSignatureDesc spriteSimRootDesc = { spriteShaders, sizeof(spriteShaders) / sizeof(*spriteShaders) };
		spriteSimRootDesc.mStaticSamplerCount = 0;
		addRootSignature(gParticlesPrivate.pRenderer, &spriteSimRootDesc, &gParticlesPrivate.pRootSignaturesSpriteSimulation[simRootSigIndex]);
		gParticlesPrivate.mSpriteSimulationPushConstantIndices[simRootSigIndex] = getDescriptorIndexFromName(gParticlesPrivate.pRootSignaturesSpriteSimulation[simRootSigIndex], "pushConstants");
	}
	

	// INDIRECT COMMAND SIGNATURES

	// Simulate.

	uint32_t indirectArgCount = 0;
	IndirectArgumentDescriptor simIndirectArgs[2] = {};
	simIndirectArgs[indirectArgCount++].mType = INDIRECT_DISPATCH;

	for (uint32_t i = 0; i < PARTICLES_NUM_SIM_ROOT_SIGS; ++i)
	{
		CommandSignatureDesc simPassDesc = { gParticlesPrivate.pRootSignaturesSpriteSimulation[i], simIndirectArgs, indirectArgCount };
		addIndirectCommandSignature(gParticlesPrivate.pRenderer, &simPassDesc, &gParticlesPrivate.pCmdSignaturesSpriteSimulationPass[i]);
	}

	// Draw.

	indirectArgCount = 0;
	IndirectArgumentDescriptor drawIndirectArgs[2] = {};
	drawIndirectArgs[indirectArgCount++].mType = INDIRECT_DRAW_INDEX;

	CommandSignatureDesc drawPassDesc = { gParticlesPrivate.pRootSignatureSpriteRendering, drawIndirectArgs, indirectArgCount };
	addIndirectCommandSignature(gParticlesPrivate.pRenderer, &drawPassDesc, &gParticlesPrivate.pCmdSignatureSpriteDrawPass);

	DepthStateDesc depthStateDesc = {};
	depthStateDesc.mDepthTest = true;
	depthStateDesc.mDepthFunc = CMP_GEQUAL;
	depthStateDesc.mDepthWrite = false;

	BlendStateDesc alphaBlendState = {};
	alphaBlendState.mBlendModes[0] = BM_ADD;
	alphaBlendState.mBlendAlphaModes[0] = BM_ADD;
	alphaBlendState.mSrcFactors[0] = BC_SRC_ALPHA;
	alphaBlendState.mSrcAlphaFactors[0] = BC_SRC_ALPHA;
	alphaBlendState.mDstFactors[0] = BC_ONE_MINUS_SRC_ALPHA;
	alphaBlendState.mDstAlphaFactors[0] = BC_ONE_MINUS_SRC_ALPHA;
	alphaBlendState.mColorWriteMasks[0] = COLOR_MASK_ALL;
	alphaBlendState.mRenderTargetMask = BLEND_STATE_TARGET_0;
	alphaBlendState.mIndependentBlend = false;

	BlendStateDesc alphaAddState = {};
	alphaAddState.mBlendModes[0] = BM_ADD;
	alphaAddState.mBlendAlphaModes[0] = BM_ADD;
	alphaAddState.mSrcFactors[0] = BC_SRC_ALPHA;
	alphaAddState.mSrcAlphaFactors[0] = BC_ONE;
	alphaAddState.mDstFactors[0] = BC_ONE;
	alphaAddState.mDstAlphaFactors[0] = BC_ONE;
	alphaAddState.mColorWriteMasks[0] = COLOR_MASK_ALL;
	alphaAddState.mRenderTargetMask = BLEND_STATE_TARGET_0;
	alphaAddState.mIndependentBlend = false;

	BlendStateDesc alphaCutoutState = {};
	alphaCutoutState.mBlendModes[0] = BM_ADD;
	alphaCutoutState.mBlendAlphaModes[0] = BM_ADD;
	alphaCutoutState.mSrcFactors[0] = BC_ONE;
	alphaCutoutState.mSrcAlphaFactors[0] = BC_ONE;
	alphaCutoutState.mDstFactors[0] = BC_ZERO;
	alphaCutoutState.mDstAlphaFactors[0] = BC_ZERO;
	alphaCutoutState.mColorWriteMasks[0] = COLOR_MASK_ALL;
	alphaCutoutState.mRenderTargetMask = BLEND_STATE_TARGET_0;
	alphaCutoutState.mIndependentBlend = false;

	BlendStateDesc blendStates[PARTICLE_BLEND_STATE_COUNT] =
	{
		alphaBlendState,
		alphaAddState,
		alphaCutoutState,
	};

	RasterizerStateDesc rasterizerStateCullNoneDesc = { CULL_MODE_NONE };

	PipelineDesc pipelineDesc = {}; // TODO: use pipeline cache
	pipelineDesc.mType = PIPELINE_TYPE_GRAPHICS;

	GraphicsPipelineDesc& spriteRenderPipelineSettings = pipelineDesc.mGraphicsDesc;
	spriteRenderPipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
	spriteRenderPipelineSettings.mRenderTargetCount = 1;
	spriteRenderPipelineSettings.pDepthState = &depthStateDesc;
	spriteRenderPipelineSettings.pRasterizerState = &rasterizerStateCullNoneDesc;
	spriteRenderPipelineSettings.pRootSignature = gParticlesPrivate.pRootSignatureSpriteRendering;
	spriteRenderPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteRendering;
	spriteRenderPipelineSettings.mSampleCount = SAMPLE_COUNT_1;
	spriteRenderPipelineSettings.pColorFormats = &gParticlesPrivate.mSwapColorFormat;
	spriteRenderPipelineSettings.mDepthStencilFormat = gParticlesPrivate.mDepthFormat;
	spriteRenderPipelineSettings.mSampleQuality = gParticlesPrivate.mColorSampleQuality;
	spriteRenderPipelineSettings.mSupportIndirectCommandBuffer = true;

	for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_COUNT; ++blend)
	{
		spriteRenderPipelineSettings.pBlendState = &blendStates[blend];
		addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteRendering[blend]);
	}

	// Mesh particle pipelines.
	VertexLayout layout = {};
	layout.mBindingCount = 1;
	layout.mAttribCount = 1;
	layout.mAttribs[0].mSemantic = SEMANTIC_POSITION;
	layout.mAttribs[0].mFormat = TinyImageFormat_R32G32B32_SFLOAT;
	layout.mAttribs[0].mBinding = 0;
	layout.mAttribs[0].mLocation = 0;
	layout.mAttribs[0].mOffset = 0;
	spriteRenderPipelineSettings.pVertexLayout = &layout;
	spriteRenderPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteMeshRendering;

	for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_COUNT; ++blend)
	{
		spriteRenderPipelineSettings.pBlendState = &blendStates[blend];
		addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteMeshRendering[blend]);
	}

	// Sprite Force Field pipeline.
	{
		depthStateDesc.mDepthTest = false;
		depthStateDesc.mDepthWrite = false;
		depthStateDesc.mDepthFunc = CMP_GEQUAL;
		spriteRenderPipelineSettings.pBlendState = &blendStates[PARTICLE_BLEND_STATE_ALPHA];
		spriteRenderPipelineSettings.pVertexLayout = nullptr;

		spriteRenderPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderForceFieldSpriteRendering;
		spriteRenderPipelineSettings.mDepthStencilFormat = TinyImageFormat_UNDEFINED;

		addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteRendering[PARTICLE_BLEND_EXT_FORCE_FIELD]);
	}

	// Mesh Force Field pipeline.
	{
		depthStateDesc.mDepthTest = false;
		depthStateDesc.mDepthWrite = false;
		depthStateDesc.mDepthFunc = CMP_GEQUAL;
		spriteRenderPipelineSettings.pBlendState = &blendStates[PARTICLE_BLEND_STATE_ALPHA];
		spriteRenderPipelineSettings.pVertexLayout = &layout;

		spriteRenderPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderForceFieldMeshRendering;
		spriteRenderPipelineSettings.mDepthStencilFormat = TinyImageFormat_UNDEFINED;

		addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteMeshRendering[PARTICLE_BLEND_EXT_FORCE_FIELD]);
	}

	pipelineDesc = {};
	pipelineDesc.pCache = nullptr; // TODO use cache
	pipelineDesc.mType = PIPELINE_TYPE_COMPUTE;

	ComputePipelineDesc& simPipelineSettings = pipelineDesc.mComputeDesc;
	simPipelineSettings = { 0 };
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteInit;
	simPipelineSettings.pRootSignature = gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_INIT_ROOT_SIG_INDEX];
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteInit);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteClearInitDispArgs;
	simPipelineSettings.pRootSignature = gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_CLEAR_SIM_ARGS_ROOT_SIG_INDEX];
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteClearInitDispArgs);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteExit;
	simPipelineSettings.pRootSignature = gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_EXIT_ROOT_SIG_INDEX];
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteExit);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteKickoff;
	simPipelineSettings.pRootSignature = gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_KICKOFF_ROOT_SIG_INDEX];
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteKickoff);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteEmit;
	simPipelineSettings.pRootSignature = gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_EMIT_ROOT_SIG_INDEX];
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteEmit);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteClearEmitDispArgs;
	simPipelineSettings.pRootSignature = gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_CLEAR_SIM_ARGS_ROOT_SIG_INDEX];
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteClearEmitDispArgs);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteUpdate;
	simPipelineSettings.pRootSignature = gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_UPDATE_ROOT_SIG_INDEX];
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteUpdate);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteCollision;
	simPipelineSettings.pRootSignature = gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_COLLISION_ROOT_SIG_INDEX];
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteCollision);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteRainBlockerCollision;
	simPipelineSettings.pRootSignature = gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_COLLISION_ROOT_SIG_INDEX];
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteRainBlockerCollision);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteClear;
	simPipelineSettings.pRootSignature = gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_CLEAR_DRAW_ARGS_ROOT_SIG_INDEX];
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteClear);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteKill;
	simPipelineSettings.pRootSignature = gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_KILL_ROOT_SIG_INDEX];
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteKill);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteFinish;
	simPipelineSettings.pRootSignature = gParticlesPrivate.pRootSignaturesSpriteSimulation[PARTICLES_SIM_FINISH_ROOT_SIG_INDEX];
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteFinish);

	for (uint32_t i = 0; i < gParticlesPrivate.mShaderSortVariantCount * 2; ++i)
	{
		ASSERT(gParticlesPrivate.ppShaderSpriteSort[i]);
		simPipelineSettings.pShaderProgram = gParticlesPrivate.ppShaderSpriteSort[i];
		addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.ppPipelineSpriteSort[i]);
	}
}

void Particles_RemoveRootSignatures()
{
	removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteInit);
	removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteClearInitDispArgs);
	removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteExit);
	removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteKickoff);
	removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteEmit);
	removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteClearEmitDispArgs);
	removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteClear);
	removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteUpdate);
	removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteCollision);
	removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteKill);
	removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteFinish);

	for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_TOTAL_COUNT; ++blend)
	{
		removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteRendering[blend]);
		removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteMeshRendering[blend]);
	}
	removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteRainBlockerCollision);

	for (uint32_t i = 0; i < gParticlesPrivate.mShaderSortVariantCount * 2; ++i)
	{
		removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.ppPipelineSpriteSort[i]);
	}

	removeIndirectCommandSignature(gParticlesPrivate.pRenderer, gParticlesPrivate.pCmdSignatureSpriteDrawPass);

	removeRootSignature(gParticlesPrivate.pRenderer, gParticlesPrivate.pRootSignatureSpriteRendering);

	for (uint32_t i = 0; i < PARTICLES_NUM_SIM_ROOT_SIGS; ++i)
	{
		removeRootSignature(gParticlesPrivate.pRenderer, gParticlesPrivate.pRootSignaturesSpriteSimulation[i]);
		removeIndirectCommandSignature(gParticlesPrivate.pRenderer, gParticlesPrivate.pCmdSignaturesSpriteSimulationPass[i]);
	}
}

void CreateSimDescSet(const uint32_t simRootSigDepIndex, DescriptorData* descDataInOut, const uint32_t descDataArrSize, uint32_t& numParamsOut)
{
	DescriptorData commonParams[4] = {};
	commonParams[0].pName = "globalSimulationData";
	commonParams[0].ppBuffers = &gParticlesPrivate.pGlobalSimulationDataBuffer;	
	commonParams[1].pName = "emitterData";
	commonParams[1].ppBuffers = &gParticlesPrivate.pEmitterDataBuffers;
	commonParams[1].mCount = 1;
	commonParams[2].pName = "emitterLifeData";
	commonParams[2].ppBuffers = &gParticlesPrivate.pEmitterLifeDataBuffers;
	commonParams[2].mCount = 1;
	commonParams[3].pName = "emitterIdData";
	commonParams[3].ppBuffers = &gParticlesPrivate.pEmitterIdBuffers;
	commonParams[3].mCount = 1;


	DescriptorData spriteRenderDataParams[1] = {};
	spriteRenderDataParams[0].pName = "spriteRenderData";
	spriteRenderDataParams[0].ppBuffers = &gParticlesPrivate.pSpriteRenderDataBuffers;
	spriteRenderDataParams[0].mCount = 1;

	DescriptorData emitterEventParams[1] = {};
	emitterEventParams[0].pName = "emitterEventData";
	emitterEventParams[0].ppBuffers = &gParticlesPrivate.pEmitterEventBuffers;
	emitterEventParams[0].mCount = 1;

	DescriptorData prefabsParams[1] = {};
	prefabsParams[0].pName = "emitterPrefabs";
	prefabsParams[0].ppBuffers = &gParticlesPrivate.pEmitterPrefabBuffer;

	DescriptorData camDistsParams[1] = {};
	camDistsParams[0].pName = "cameraDistanceBuffers";
	camDistsParams[0].ppBuffers = &gParticlesPrivate.pCameraDistanceBuffers;
	camDistsParams[0].mCount = 1;

	DescriptorData drawArgsParams[2] = {};
	drawArgsParams[0].pName = "spriteIndirectDrawArgBuffers";
	drawArgsParams[0].ppBuffers = &gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers;
	drawArgsParams[0].mCount = 1;
	drawArgsParams[1].pName = "meshIndirectDrawArgBuffers";
	drawArgsParams[1].ppBuffers = &gParticlesPrivate.pMeshIndirectDrawArgumentBuffers;
	drawArgsParams[1].mCount = 1;

	DescriptorData simDispatchArgsParams[1] = {};
	simDispatchArgsParams[0].pName = "simulationDispatchArgBuffers";
	simDispatchArgsParams[0].ppBuffers = &gParticlesPrivate.pEmitterSimulationArgumentBuffers;
	simDispatchArgsParams[0].mCount = 1;

	DescriptorData simEmitInitArgsParams[2] = {};
	simEmitInitArgsParams[0].pName = "emissionDispatchArgBuffers";
	simEmitInitArgsParams[0].ppBuffers = &gParticlesPrivate.pEmitterEmissionArgumentBuffers;
	simEmitInitArgsParams[0].mCount = 1;
	simEmitInitArgsParams[1].pName = "initializationDispatchArgBuffers";
	simEmitInitArgsParams[1].ppBuffers = &gParticlesPrivate.pEmitterInitializationArgumentBuffers;
	simEmitInitArgsParams[1].mCount = 1;

	DescriptorData geomIndexCntParams[1] = {};
	geomIndexCntParams[0].pName = "meshIndexCountBuffer";
	geomIndexCntParams[0].ppBuffers = &gParticlesPrivate.pMeshIndexCountBuffer;

	DescriptorData aliveDrawListsParams[2] = {};
	aliveDrawListsParams[0].pName = "aliveDrawLists";
	aliveDrawListsParams[0].ppBuffers = &gParticlesPrivate.pSpriteAliveDrawListBuffers;
	aliveDrawListsParams[0].mCount = 1;
	aliveDrawListsParams[1].pName = "meshAliveDrawLists";
	aliveDrawListsParams[1].ppBuffers = &gParticlesPrivate.pSpriteMeshAliveDrawListBuffers;
	aliveDrawListsParams[1].mCount = 1;

	DescriptorData depthParams[2] = {};
	depthParams[0].pName = "depthBuffer";
	depthParams[0].ppTextures = &gParticlesPrivate.pDepthBuffer->pTexture;
	depthParams[1].pName = "rainBlockersBuffer";
	depthParams[1].ppTextures = gParticlesPrivate.pRainBlockerMap ? &gParticlesPrivate.pRainBlockerMap->pTexture : &gParticlesPrivate.pDepthBuffer->pTexture;

	DescriptorData aliveParams[1] = {};
	aliveParams[0].pName = "aliveLists";
	aliveParams[0].ppBuffers = &gParticlesPrivate.pSpriteAliveListBuffers;
	aliveParams[0].mCount = 1;

	DescriptorData killParams[1] = {};
	killParams[0].pName = "killLists";
	killParams[0].ppBuffers = &gParticlesPrivate.pSpriteKillListBuffers;
	killParams[0].mCount = 1;

	DescriptorData deadParams[1] = {};
	deadParams[0].pName = "deadLists";
	deadParams[0].ppBuffers = &gParticlesPrivate.pSpriteDeadListBuffers;
	deadParams[0].mCount = 1;

	DescriptorData emitterIdStacksParams[1] = {};
	emitterIdStacksParams[0].pName = "emitterIdStacks";
	emitterIdStacksParams[0].ppBuffers = &gParticlesPrivate.pEmitterIdStackBuffers;
	emitterIdStacksParams[0].mCount = 1;

	DescriptorData spritePageIdStacksParams[1] = {};
	spritePageIdStacksParams[0].pName = "spritePageBlockIdStacks";
	spritePageIdStacksParams[0].ppBuffers = &gParticlesPrivate.pSpritePageBlockIdStackBuffers;
	spritePageIdStacksParams[0].mCount = 1;

	DescriptorData spritePageParams[1] = {};
	spritePageParams[0].pName = "spritePageFreeLists";
	spritePageParams[0].ppBuffers = &gParticlesPrivate.pSpritePageFreeListBuffers;
	spritePageParams[0].mCount = 1;

	DescriptorData stagingParams[3] = {};
	stagingParams[0].pName = "initStagingBuffer";
	stagingParams[0].ppBuffers = &gParticlesPrivate.pEmitterInitStagingBuffer;
	stagingParams[1].pName = "updateStagingBuffer";
	stagingParams[1].ppBuffers = &gParticlesPrivate.pEmitterUpdateStagingBuffer;
	stagingParams[2].pName = "exitStagingBuffer";
	stagingParams[2].ppBuffers = &gParticlesPrivate.pEmitterExitStagingBuffer;

	ASSERT(gParticlesPrivate.pDescriptorSetsSpriteSimulation[simRootSigDepIndex]);
	ASSERT(descDataInOut);
	ASSERT(descDataArrSize > 0);
	ASSERT(simRootSigDepIndex < PARTICLES_NUM_SIM_ROOT_SIGS);

	uint32_t curParamIndex = 0;
	
	if (PARTICLES_COMMON_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(commonParams); ++i)
		{
			descDataInOut[curParamIndex++] = commonParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_CAM_DISTS_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(camDistsParams); ++i)
		{
			descDataInOut[curParamIndex++] = camDistsParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_DRAW_ARGS_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(drawArgsParams); ++i)
		{
			descDataInOut[curParamIndex++] = drawArgsParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_DISPATCH_SIM_ARGS_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(simDispatchArgsParams); ++i)
		{
			descDataInOut[curParamIndex++] = simDispatchArgsParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_EMISSION_INIT_SIM_ARGS_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(simEmitInitArgsParams); ++i)
		{
			descDataInOut[curParamIndex++] = simEmitInitArgsParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_GEOMETRY_INDEX_COUNT_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(geomIndexCntParams); ++i)
		{
			descDataInOut[curParamIndex++] = geomIndexCntParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_ALIVE_DRAW_LISTS_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(aliveDrawListsParams); ++i)
		{
			descDataInOut[curParamIndex++] = aliveDrawListsParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_DEPTH_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(depthParams); ++i)
		{
			descDataInOut[curParamIndex++] = depthParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_ALIVE_LIST_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(aliveParams); ++i)
		{
			descDataInOut[curParamIndex++] = aliveParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_KILL_LIST_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(killParams); ++i)
		{
			descDataInOut[curParamIndex++] = killParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_DEAD_LIST_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(deadParams); ++i)
		{
			descDataInOut[curParamIndex++] = deadParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_EMITTER_ID_STACKS_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(emitterIdStacksParams); ++i)
		{
			descDataInOut[curParamIndex++] = emitterIdStacksParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_SPRITE_PAGE_FREE_LISTS_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(spritePageParams); ++i)
		{
			descDataInOut[curParamIndex++] = spritePageParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_STAGING_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(stagingParams); ++i)
		{
			descDataInOut[curParamIndex++] = stagingParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_EMITTER_PREFABS_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(prefabsParams); ++i)
		{
			descDataInOut[curParamIndex++] = prefabsParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_EMITTER_EVENTS_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(emitterEventParams); ++i)
		{
			descDataInOut[curParamIndex++] = emitterEventParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_SPRITE_RENDER_DATA_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(spriteRenderDataParams); ++i)
		{
			descDataInOut[curParamIndex++] = spriteRenderDataParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}

	if (PARTICLES_SPRITE_PAGE_ID_STACKS_RESOURCES_SUBSET & gSimRootSigsDependencies[simRootSigDepIndex])
	{
		for (uint32_t i = 0; i < TF_ARRAY_COUNT(spritePageIdStacksParams); ++i)
		{
			descDataInOut[curParamIndex++] = spritePageIdStacksParams[i];
			ASSERT(curParamIndex < descDataArrSize);
		}
	}
	
	numParamsOut = curParamIndex;
}

void Particles_AddDescriptorSets()
{
	DescriptorSetDesc descriptorSetDesc = {};

	for (uint32_t i = 0; i < PARTICLES_NUM_SIM_ROOT_SIGS; ++i)
	{
		descriptorSetDesc = { gParticlesPrivate.pRootSignaturesSpriteSimulation[i], DESCRIPTOR_UPDATE_FREQ_NONE, gImageCount };
		addDescriptorSet(gParticlesPrivate.pRenderer, &descriptorSetDesc, &gParticlesPrivate.pDescriptorSetsSpriteSimulation[i]);

		if (gSimRootSigsDependencies[i] & (PARTICLES_SPRITE_CONSTANTS_RESOURCES_SUBSET | PARTICLES_PER_FRAME_CONSTANTS_RESOURCES_SUBSET))
		{
			descriptorSetDesc = { gParticlesPrivate.pRootSignaturesSpriteSimulation[i], DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gImageCount };
			addDescriptorSet(gParticlesPrivate.pRenderer, &descriptorSetDesc, &gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[i]);
		}
		else
			gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[i] = nullptr;
	}

	descriptorSetDesc = { gParticlesPrivate.pRootSignatureSpriteRendering, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gImageCount };
	addDescriptorSet(gParticlesPrivate.pRenderer, &descriptorSetDesc, &gParticlesPrivate.pDescriptorSetSpriteConstantsRendering);

	descriptorSetDesc = { gParticlesPrivate.pRootSignatureSpriteRendering, DESCRIPTOR_UPDATE_FREQ_NONE, gImageCount };
	addDescriptorSet(gParticlesPrivate.pRenderer, &descriptorSetDesc, &gParticlesPrivate.pDescriptorSetSpriteRendering);

	descriptorSetDesc = { gParticlesPrivate.pRootSignatureSpriteRendering, DESCRIPTOR_UPDATE_FREQ_PER_DRAW, gImageCount };
	addDescriptorSet(gParticlesPrivate.pRenderer, &descriptorSetDesc, &gParticlesPrivate.pDescriptorSetForceFieldSpriteRendering);

	for (uint32_t curImgCnt = 0; curImgCnt < gImageCount; ++curImgCnt)
	{
		for (uint32_t simRootSigIndex = 0; simRootSigIndex < PARTICLES_NUM_SIM_ROOT_SIGS; ++simRootSigIndex)
		{
			const uint32_t maxParams = 50;
			DescriptorData params[maxParams] = {};
			uint32_t numParams = 0;

			CreateSimDescSet(simRootSigIndex, params, maxParams, numParams);
			updateDescriptorSet(gParticlesPrivate.pRenderer, curImgCnt, gParticlesPrivate.pDescriptorSetsSpriteSimulation[simRootSigIndex], numParams, params);
		}
	}

	for (uint32_t i = 0; i < gImageCount; ++i)
	{
		DescriptorData params[8] = {};
		params[0].pName = "spriteRenderData";
		params[0].ppBuffers = &gParticlesPrivate.pSpriteRenderDataBuffers;
		params[0].mCount = 1;
		params[1].pName = "emitterData";
		params[1].ppBuffers = &gParticlesPrivate.pEmitterDataBuffers;
		params[1].mCount = 1;
		params[2].pName = "aliveDrawLists";
		params[2].ppBuffers = &gParticlesPrivate.pSpriteAliveDrawListBuffers;
		params[2].mCount = 1;
		params[3].pName = "meshAliveDrawLists";
		params[3].ppBuffers = &gParticlesPrivate.pSpriteMeshAliveDrawListBuffers;
		params[3].mCount = 1;
		params[4].pName = "depthBuffer";
		params[4].ppTextures = &gParticlesPrivate.pDepthBuffer->pTexture;
		params[5].pName = "screenTexture";
		params[5].ppTextures = gParticlesPrivate.pScreenRenderTarget ? &gParticlesPrivate.pScreenRenderTarget->pTexture : &gParticlesPrivate.pDepthBuffer->pTexture; //TODO: take previous frame buffer for low end instead;	
		params[6].pName = "SpriteConstants";
		params[6].ppBuffers = &gParticlesPrivate.pSpriteConstantBuffer[i];
		params[7].pName = "ParticlePerFrameConstants";
		params[7].ppBuffers = &gParticlesPrivate.pPerFrameUniformConstantsBuffers[i];
		updateDescriptorSet(gParticlesPrivate.pRenderer, i, gParticlesPrivate.pDescriptorSetSpriteRendering, 4, params);
		updateDescriptorSet(gParticlesPrivate.pRenderer, i, gParticlesPrivate.pDescriptorSetForceFieldSpriteRendering, 2, params + 4);

		for (uint32_t simRootSigIndex = 0; simRootSigIndex < PARTICLES_NUM_SIM_ROOT_SIGS; ++simRootSigIndex)
		{
			if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[simRootSigIndex])
			{
				if ((gSimRootSigsDependencies[simRootSigIndex] & (PARTICLES_SPRITE_CONSTANTS_RESOURCES_SUBSET | PARTICLES_PER_FRAME_CONSTANTS_RESOURCES_SUBSET)) == (PARTICLES_SPRITE_CONSTANTS_RESOURCES_SUBSET | PARTICLES_PER_FRAME_CONSTANTS_RESOURCES_SUBSET))
					updateDescriptorSet(gParticlesPrivate.pRenderer, i, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[simRootSigIndex], 2, params + 6);
				else if (gSimRootSigsDependencies[simRootSigIndex] & PARTICLES_SPRITE_CONSTANTS_RESOURCES_SUBSET)
					updateDescriptorSet(gParticlesPrivate.pRenderer, i, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[simRootSigIndex], 1, params + 6);
				else if (gSimRootSigsDependencies[simRootSigIndex] & PARTICLES_PER_FRAME_CONSTANTS_RESOURCES_SUBSET)
					updateDescriptorSet(gParticlesPrivate.pRenderer, i, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[simRootSigIndex], 1, params + 7);
			}
		}

		updateDescriptorSet(gParticlesPrivate.pRenderer, i, gParticlesPrivate.pDescriptorSetSpriteConstantsRendering, 2, params + 6);
	}
}

void Particles_RemoveDescriptorSets()
{
	for (uint32_t i = 0; i < PARTICLES_NUM_SIM_ROOT_SIGS; ++i)
	{
		removeDescriptorSet(gParticlesPrivate.pRenderer, gParticlesPrivate.pDescriptorSetsSpriteSimulation[i]);
		if (gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[i])
			removeDescriptorSet(gParticlesPrivate.pRenderer, gParticlesPrivate.pDescriptorSetsSpriteConstantsSimulation[i]);
	}

	removeDescriptorSet(gParticlesPrivate.pRenderer, gParticlesPrivate.pDescriptorSetSpriteConstantsRendering);
	removeDescriptorSet(gParticlesPrivate.pRenderer, gParticlesPrivate.pDescriptorSetSpriteRendering);
	removeDescriptorSet(gParticlesPrivate.pRenderer, gParticlesPrivate.pDescriptorSetForceFieldSpriteRendering);
}

void Particles_UpdateSpriteRenderingUniformBuffers(const uint32_t frameIndex, bool preventInitStage)
{
	SyncToken token = {};

	// Per-frame Constants
	{
		BufferUpdateDesc perFrameConstantUpdateDesc = { gParticlesPrivate.pPerFrameUniformConstantsBuffers[frameIndex], 0, sizeof(ParticlePerFrameConstants) };
		beginUpdateResource(&perFrameConstantUpdateDesc);
		ParticlePerFrameConstants* constantData = (ParticlePerFrameConstants*)perFrameConstantUpdateDesc.pMappedData;
		memcpy((void*)constantData, (void*)(&gParticlesPrivate.mPerFrameConstants[frameIndex]), sizeof(ParticlePerFrameConstants));
		endUpdateResource(&perFrameConstantUpdateDesc, &token);
		waitForToken(&token);
	}

	// Sprite Constants
	{
		BufferUpdateDesc spriteConstantUpdateDesc = { gParticlesPrivate.pSpriteConstantBuffer[frameIndex], 0, sizeof(SpriteConstantData) };
		beginUpdateResource(&spriteConstantUpdateDesc);
		SpriteConstantData* constantData = (SpriteConstantData*)spriteConstantUpdateDesc.pMappedData;
		memcpy((void*)constantData, (void*)(&gParticlesPrivate.mSpriteConstants[frameIndex]), sizeof(SpriteConstantData));
		endUpdateResource(&spriteConstantUpdateDesc, &token);
		waitForToken(&token);
	}

	// Emitter Prefabs
	uint32_t prefabCount = gParticlesPrivate.mEmitterPrefabCount;
	if (prefabCount > 0)
	{
		BufferUpdateDesc prefabUpdateDesc = { gParticlesPrivate.pEmitterPrefabBuffer, 0, prefabCount * sizeof(EmitterData) };
		beginUpdateResource(&prefabUpdateDesc);
		EmitterData* pGpuDest = (EmitterData*)prefabUpdateDesc.pMappedData;
		memcpy((void*)pGpuDest, (void*)gParticlesPrivate.pEmitterPrefabs, prefabCount * sizeof(EmitterData));
		endUpdateResource(&prefabUpdateDesc, &token);
		waitForToken(&token);
	}

	// Emitter Initialization Staging.
	uint32_t toStageCountInit = gParticlesPrivate.mEmittersToStageForInitCount;
	if (!preventInitStage && toStageCountInit > 0)
	{
		BufferUpdateDesc stagingInitDesc = { gParticlesPrivate.pEmitterInitStagingBuffer, 0, toStageCountInit * sizeof(EmitterData) };
		beginUpdateResource(&stagingInitDesc);
		EmitterData* pGpuDest = (EmitterData*)stagingInitDesc.pMappedData;
		memcpy((void*)pGpuDest, (void*)gParticlesPrivate.pEmittersStagedForInit, toStageCountInit * sizeof(EmitterData));
		endUpdateResource(&stagingInitDesc, &token);
		waitForToken(&token);
	}

	// Emitter Update Staging.
	uint32_t toStageCountUpdate = gParticlesPrivate.mEmittersStagedForUpdateCount;
	if (toStageCountUpdate)
	{
		BufferUpdateDesc stagingUpdateDesc = { gParticlesPrivate.pEmitterUpdateStagingBuffer, 0, toStageCountUpdate * sizeof(EmitterData) };
		beginUpdateResource(&stagingUpdateDesc);
		EmitterData* pGpuDest = (EmitterData*)stagingUpdateDesc.pMappedData;
		memcpy((void*)pGpuDest, (void*)gParticlesPrivate.pEmittersStagedForUpdate, toStageCountUpdate * sizeof(EmitterData));
		endUpdateResource(&stagingUpdateDesc, &token);
		waitForToken(&token);
	}

	// Emitter Exit Staging.
	uint32_t toStageCountExit = gParticlesPrivate.mEmittersToStageForExitCount;
	if (toStageCountExit)
	{
		BufferUpdateDesc stagingExitDesc = { gParticlesPrivate.pEmitterExitStagingBuffer, 0, toStageCountExit * sizeof(uint32_t) };
		beginUpdateResource(&stagingExitDesc);
		uint32_t* pGpuDest = (uint32_t*)stagingExitDesc.pMappedData;
		memcpy((void*)pGpuDest, (void*)gParticlesPrivate.pEmittersStagedForExit, toStageCountExit * sizeof(uint32_t));
		endUpdateResource(&stagingExitDesc, &token);
		waitForToken(&token);
	}
}

bool initParticleSystem(ParticleSystemInitDesc* pDesc, bool isResetting)
{
	gParticlesPrivate.pRenderer = pDesc->pRenderer;

	// ALLOCATE EMITTER DATA
	if (!isResetting)
	{
		initMutex(&gParticlesPrivate.mMutex);
	}

	SamplerDesc pointWrapDesc = { FILTER_NEAREST, FILTER_NEAREST,
		MIPMAP_MODE_LINEAR,
		ADDRESS_MODE_REPEAT,
		ADDRESS_MODE_REPEAT,
		ADDRESS_MODE_REPEAT
	};
	addSampler(gParticlesPrivate.pRenderer, &pointWrapDesc, &gParticlesPrivate.pSamplerPointWrap);

	return true;
}

void exitParticleSystem(bool isResetting)
{
	if (!isResetting)
	{
		hmfree(gParticlesPrivate.pEmitterUpdateMap);
		hmfree(gParticlesPrivate.pEmitterEntityToStageInitMap);

		hmfree(gParticlesPrivate.pEmitterAlphaTrackingMap);
		hmfree(gParticlesPrivate.pEmitterSecondaryTrackingMap);

		destroyMutex(&gParticlesPrivate.mMutex);
	}

	removeSampler(gParticlesPrivate.pRenderer, gParticlesPrivate.pSamplerPointWrap);
}

bool loadParticleSystem(ParticleSystemLoadDesc* pDesc, const ReloadDesc* pReload)
{
	ASSERT(pDesc->pRenderingRootSignature == nullptr);
	ASSERT(pDesc->pSimulationRootSignature == nullptr);

	gParticlesPrivate.pDepthBuffer = pDesc->pDepthBuffer;
	gParticlesPrivate.pRainBlockerMap = pDesc->pRainBlockerMap;
	gParticlesPrivate.pScreenRenderTarget = pDesc->pScreenRenderTarget;

	gParticlesPrivate.mSwapColorFormat = (TinyImageFormat)pDesc->mSwapColorFormat;
	gParticlesPrivate.mDepthFormat = (TinyImageFormat)pDesc->mDepthFormat;
	gParticlesPrivate.mColorSampleQuality = pDesc->mColorSampleQuality;

	gParticlesPrivate.mResolutionWidth = (uint32_t)pDesc->mSwapWidth;
	gParticlesPrivate.mResolutionHeight = (uint32_t)pDesc->mSwapHeight;

	gParticlesPrivate.mCullTileWidth = (gParticlesPrivate.mResolutionWidth + TILED_CULLING_BLOCKSIZE - 1) / TILED_CULLING_BLOCKSIZE;
	gParticlesPrivate.mCullTileHeight = (gParticlesPrivate.mResolutionHeight + TILED_CULLING_BLOCKSIZE - 1) / TILED_CULLING_BLOCKSIZE;

	gParticlesPrivate.mCurrentEffectsLevel = pDesc->mQuality;

	if (pReload->mType & RELOAD_TYPE_RENDERTARGET)
	{
		gParticlesPrivate.mMaxEmitters = gParticlesPrivate.mMaxEmitterSettings[gParticlesPrivate.mCurrentEffectsLevel];
		gParticlesPrivate.mMaxSprites = gParticlesPrivate.mMaxSpriteSettings[gParticlesPrivate.mCurrentEffectsLevel];

		gParticlesPrivate.pEmitterPrefabs = (EmitterData*)tf_calloc(MAX_EMITTER_PREFABS, sizeof(EmitterData));

		gParticlesPrivate.pEmittersStagedForInit = (EmitterData*)tf_calloc(MAX_NEW_EMITTERS_PER_FRAME, sizeof(EmitterData));
		gParticlesPrivate.mEmittersToStageForInitCount = 0;
		gParticlesPrivate.mEmittersStagedForInitCount = 0;

		gParticlesPrivate.pEmittersStagedForUpdate = (EmitterData*)tf_calloc(MAX_NEW_EMITTERS_PER_FRAME, sizeof(EmitterData));
		gParticlesPrivate.mEmittersStagedForUpdateCount = 0;

		gParticlesPrivate.pEmittersStagedForExit = (uint32_t*)tf_calloc(MAX_NEW_EMITTERS_PER_FRAME, sizeof(uint32_t));
		gParticlesPrivate.mEmittersToStageForExitCount = 0;
		gParticlesPrivate.mEmittersStagedForExitCount = 0;

		// Add the simulation buffers.

		Particles_AddSimulationBuffers();
	}

	if (pReload->mType & RELOAD_TYPE_SHADER)
	{
		Particles_AddShaders(pDesc);
		Particles_AddRootSignatures();
	}

	Particles_AddDescriptorSets();

	// Return root sigs to allow users to make their own resource descriptor sets. 
	pDesc->pRenderingRootSignature = gParticlesPrivate.pRootSignatureSpriteRendering;

	// Ensure that there is only one root sig with the PARTICLES_GEOMETRY_RESOURCES_SUBSET flag
	// This is the one the user should make use for creating the descriptor set with geometry dependencies
	pDesc->pSimulationRootSignature = nullptr;
	for (uint32_t i = 0; i < PARTICLES_NUM_SIM_ROOT_SIGS; ++i)
	{
		if (gSimRootSigsDependencies[i] & PARTICLES_GEOMETRY_RESOURCES_SUBSET)
		{
			ASSERT(!pDesc->pSimulationRootSignature);
			pDesc->pSimulationRootSignature = gParticlesPrivate.pRootSignaturesSpriteSimulation[i];
		}
	}

	return true;
}

void unloadParticleSystem(const ReloadDesc* pReload)
{
	Particles_RemoveDescriptorSets();

	if (pReload->mType & RELOAD_TYPE_SHADER)
	{
		Particles_RemoveRootSignatures();
		Particles_RemoveShaders();
	}

	if (pReload->mType & RELOAD_TYPE_RENDERTARGET)
	{
		Particles_RemoveSimulationBuffers();

		tf_free(gParticlesPrivate.pEmitterPrefabs);

		tf_free(gParticlesPrivate.pEmittersStagedForInit);
		tf_free(gParticlesPrivate.pEmittersStagedForUpdate);
		tf_free(gParticlesPrivate.pEmittersStagedForExit);
	}
}

void updateParticleSystem(float deltaTime)
{
	gParticlesPrivate.mDeltaTime = deltaTime;
	gParticlesPrivate.mAccumulatedTime += deltaTime;
}

void updateParticleSystemUniformBuffers(ParticleSystemUpdateDesc* pDesc)
{
	// Per-frame Uniforms

	ParticlePerFrameConstants* perFrameConstants = gParticlesPrivate.mPerFrameConstants + pDesc->mFrameIndex;
	memcpy((void*)perFrameConstants, (void*)pDesc->pFrameConstants, sizeof(ParticlePerFrameConstants));

	// Sprite Constant Uniforms

	static uint32_t currentAliveListIndex = 0;
	currentAliveListIndex = (currentAliveListIndex + 1) % SPRITE_ALIVE_LIST_COUNT;

	SpriteConstantData* spriteConstants = gParticlesPrivate.mSpriteConstants + pDesc->mFrameIndex;

	spriteConstants->mRand = float4(
		randomFloat(-1.0f, 1.0f),
		randomFloat(-1.0f, 1.0f),
		randomFloat(-1.0f, 1.0f),
		randomFloat(-1.0f, 1.0f)
	);

	spriteConstants->mGravity = -1.0f;
	spriteConstants->mDeltaTime = gParticlesPrivate.mDeltaTime;
	spriteConstants->mCameraPos = float4(pDesc->mViewOrigin.x, pDesc->mViewOrigin.y, pDesc->mViewOrigin.z, 1.0f);
	spriteConstants->mAccumulatedTime = gParticlesPrivate.mAccumulatedTime;
	spriteConstants->mCurrentAliveList = currentAliveListIndex;

	// Update Uniform Buffers

	Particles_UpdateSpriteRenderingUniformBuffers(pDesc->mFrameIndex, pDesc->mPreventInitStage);
}

void cmdSimulateParticleSystem(Cmd* pCmd, ParticleSystemSimulateDesc* pDesc)
{
	ASSERT(pDesc->pMeshDescriptorSet);
	ASSERT(pDesc->pParticleMeshIndexCounts);
	ASSERT(pDesc->mParticleMeshCount <= MAX_SPRITE_MESHES);

	// Simulation passes make use of datastructs that could be modified from different threads while this function is doing work
	MutexLock lock(gParticlesPrivate.mMutex);

	gParticlesPrivate.mGpuProfileToken = pDesc->mProfileToken;

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Particle Simulation");
	Particles_SimulationPass(pCmd, pDesc->pMeshDescriptorSet, pDesc->mFrameIndex,
		pDesc->pParticleMeshIndexCounts, pDesc->mParticleMeshCount,
		pDesc->mRainBlockerCollision, pDesc->mPreventInitStage);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);
}

void cmdDrawParticleSystem(Cmd* pCmd, ParticleSystemDrawDesc* pDesc)
{
	ASSERT(pDesc->pTextureDescriptorSet);
	ASSERT(pDesc->ppParticleMeshes);
	ASSERT(pDesc->mParticleMeshCount <= MAX_SPRITE_MESHES);

	gParticlesPrivate.mGpuProfileToken = pDesc->mProfileToken;

	if (pDesc->mDrawForceField)
	{
		BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Particles Force Field Rendering");
		Particles_DrawForceFieldPass(pDesc->pRenderTarget, pCmd, pDesc->pTextureDescriptorSet,
			pDesc->ppParticleMeshes, pDesc->mParticleMeshCount, pDesc->mFrameIndex);
		END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);
	}
	else
	{
		BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Particle Rendering");
		Particles_DrawPass(pDesc->pRenderTarget, pCmd, pDesc->pTextureDescriptorSet,
			pDesc->ppParticleMeshes, pDesc->mParticleMeshCount, pDesc->mFrameIndex);
		END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);
	}
}

uint32_t registerParticleSystemEmitterPrefab(EmitterData* pPrefabData)
{
	ASSERT(gParticlesPrivate.mEmitterPrefabCount < MAX_EMITTER_PREFABS);

	MutexLock lock(gParticlesPrivate.mMutex);

	uint32_t prefabID = gParticlesPrivate.mEmitterPrefabCount++;
	memcpy((void*)(&gParticlesPrivate.pEmitterPrefabs[prefabID]), (void*)pPrefabData, sizeof(EmitterData));

	return prefabID;
}

void addParticleSystemEmitter(EmitterData* pEmitterData, uint64_t emitterEntity)
{
	MutexLock lock(gParticlesPrivate.mMutex);

	// Populate the new emitter's data.
	ASSERT(gParticlesPrivate.mEmittersToStageForInitCount < MAX_NEW_EMITTERS_PER_FRAME);
	EmitterData* newEmitter = &gParticlesPrivate.pEmittersStagedForInit[gParticlesPrivate.mEmittersToStageForInitCount];
	memcpy((void*)newEmitter, (void*)pEmitterData, sizeof(EmitterData));

	newEmitter->mEntityUID = (uint32_t)emitterEntity;

	// TRACK POSSIBLE ALPHA PARTICLES FOR SORTING.

	EmitterAlphaParticleData alphaData = {};

	// Primary emitter alpha particles.

	if (newEmitter->mRenderMode == EMITTER_RENDER_MODE_MESH)
	{
		uint32_t possibleCountIndex = EMITTER_SECTION_PRIMARY * MAX_SPRITE_MESHES + newEmitter->mParticleMeshID;
		gParticlesPrivate.mPossibleAlphaMeshParticles[possibleCountIndex] += newEmitter->mBlendState == PARTICLE_BLEND_STATE_ALPHA ? newEmitter->mMaxSprites : 0;
		ASSERT(gParticlesPrivate.mPossibleAlphaMeshParticles[possibleCountIndex] <= gParticlesPrivate.mMaxSprites);

		alphaData.mAlphaMeshParticleCount[possibleCountIndex] = newEmitter->mMaxSprites;
	}
	else
	{
		gParticlesPrivate.mPossibleAlphaSpriteParticles[EMITTER_SECTION_PRIMARY] += newEmitter->mBlendState == PARTICLE_BLEND_STATE_ALPHA ? newEmitter->mMaxSprites : 0;
		ASSERT(gParticlesPrivate.mPossibleAlphaSpriteParticles[EMITTER_SECTION_PRIMARY] <= gParticlesPrivate.mMaxSprites);

		alphaData.mAlphaSpriteParticleCount[EMITTER_SECTION_PRIMARY] = newEmitter->mMaxSprites;
	}

	// Secondary emitter alpha particles. 

	if (newEmitter->mMaxSecondaryEmitters > 0)
	{
		EmitterData* pSecondaryPrefab = &gParticlesPrivate.pEmitterPrefabs[newEmitter->mSecondaryEmitterIndex];
		uint32_t possibleSecondaryParticles = newEmitter->mMaxSecondaryEmitters * pSecondaryPrefab->mMaxSprites;

		if (pSecondaryPrefab->mRenderMode == EMITTER_RENDER_MODE_MESH)
		{
			uint32_t possibleCountIndex = EMITTER_SECTION_SECONDARY * MAX_SPRITE_MESHES + pSecondaryPrefab->mParticleMeshID;
			gParticlesPrivate.mPossibleAlphaMeshParticles[possibleCountIndex] += pSecondaryPrefab->mBlendState == PARTICLE_BLEND_STATE_ALPHA ? possibleSecondaryParticles : 0;
			ASSERT(gParticlesPrivate.mPossibleAlphaMeshParticles[possibleCountIndex] <= gParticlesPrivate.mMaxSprites);

			alphaData.mAlphaMeshParticleCount[possibleCountIndex] = possibleSecondaryParticles;
		}
		else
		{
			gParticlesPrivate.mPossibleAlphaSpriteParticles[EMITTER_SECTION_SECONDARY] += pSecondaryPrefab->mBlendState == PARTICLE_BLEND_STATE_ALPHA ? possibleSecondaryParticles : 0;
			ASSERT(gParticlesPrivate.mPossibleAlphaSpriteParticles[EMITTER_SECTION_SECONDARY] <= gParticlesPrivate.mMaxSprites);

			alphaData.mAlphaSpriteParticleCount[EMITTER_SECTION_SECONDARY] = possibleSecondaryParticles;
		}

		// Track some basic secondary emitter data as well.

		EmitterSecondaryChildData secondaryData = {};
		secondaryData.mMaxSecondaryEmitters = newEmitter->mMaxSecondaryEmitters;
		secondaryData.mSecondaryEmitterPrefabID = newEmitter->mSecondaryEmitterIndex;
		hmput(gParticlesPrivate.pEmitterSecondaryTrackingMap, emitterEntity, secondaryData);

		gParticlesPrivate.mPossibleSecondaryEmitters += newEmitter->mMaxSecondaryEmitters;
	}

	hmput(gParticlesPrivate.pEmitterAlphaTrackingMap, emitterEntity, alphaData);

	// Fix divide-by-zero issues.
	{
		newEmitter->mCone.mRadius = newEmitter->mCone.mRadius > 0.0f ? newEmitter->mCone.mRadius : 1.0f;
		newEmitter->mBeamInfo.mParticlesPerBeam = newEmitter->mBeamInfo.mParticlesPerBeam > 0 ? newEmitter->mBeamInfo.mParticlesPerBeam : 1;
	}

	gParticlesPrivate.pEmittersStagedForInit[gParticlesPrivate.mEmittersToStageForInitCount].mPageCount = 0;  // test allocation results.
	gParticlesPrivate.pEmittersStagedForInit[gParticlesPrivate.mEmittersToStageForInitCount].mPageOffset = 0; // test allocation results.
	hmput(gParticlesPrivate.pEmitterEntityToStageInitMap, emitterEntity, gParticlesPrivate.mEmittersToStageForInitCount);
	++gParticlesPrivate.mEmittersToStageForInitCount;

	gParticlesPrivate.mPossiblePrimaryEmitters += 1;
}

void addParticleSystemEmitterFromPrefab(uint32_t prefabID, uint64_t emitterEntity)
{
	EmitterData* pPrefabData = &gParticlesPrivate.pEmitterPrefabs[prefabID];
	addParticleSystemEmitter(pPrefabData, emitterEntity);
}

void removeParticleSystemEmitter(uint64_t emitterEntity)
{
	MutexLock lock(gParticlesPrivate.mMutex);

	ASSERT(gParticlesPrivate.mEmittersToStageForExitCount < MAX_NEW_EMITTERS_PER_FRAME);
	gParticlesPrivate.pEmittersStagedForExit[gParticlesPrivate.mEmittersToStageForExitCount++] = (uint32_t)emitterEntity;

	// Decrement tracked alpha particle counts. 

	ptrdiff_t index = hmgeti(gParticlesPrivate.pEmitterAlphaTrackingMap, emitterEntity);
	if (index != -1)
	{
		EmitterAlphaParticleData alphaData = hmget(gParticlesPrivate.pEmitterAlphaTrackingMap, emitterEntity);

		for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
		{
			for (uint32_t mesh = 0; mesh < MAX_SPRITE_MESHES; ++mesh)
			{
				uint32_t meshIndex = section * MAX_SPRITE_MESHES + mesh;

				gParticlesPrivate.mPossibleAlphaMeshParticles[meshIndex] -= alphaData.mAlphaMeshParticleCount[meshIndex];
			}

			gParticlesPrivate.mPossibleAlphaSpriteParticles[section] -= alphaData.mAlphaSpriteParticleCount[section];
		}

		hmdel(gParticlesPrivate.pEmitterAlphaTrackingMap, emitterEntity);
	}

	// Decrement any tracked secondary emitters.

	index = hmgeti(gParticlesPrivate.pEmitterSecondaryTrackingMap, emitterEntity);
	if (index != -1)
	{
		EmitterSecondaryChildData childData = hmget(gParticlesPrivate.pEmitterSecondaryTrackingMap, emitterEntity);

		gParticlesPrivate.mPossibleSecondaryEmitters -= childData.mMaxSecondaryEmitters;

		hmdel(gParticlesPrivate.pEmitterSecondaryTrackingMap, emitterEntity);
	}

	gParticlesPrivate.mPossiblePrimaryEmitters -= 1;
}

void updateParticleSystemEmitter(EmitterData* pUpdatedData, uint64_t emitterEntity)
{
	MutexLock lock(gParticlesPrivate.mMutex);

	ptrdiff_t index = hmgeti(gParticlesPrivate.pEmitterUpdateMap, emitterEntity);
	if (index == -1)
	{
		ASSERT(gParticlesPrivate.mEmittersStagedForUpdateCount < MAX_NEW_EMITTERS_PER_FRAME);
		hmput(gParticlesPrivate.pEmitterUpdateMap, emitterEntity, gParticlesPrivate.mEmittersStagedForUpdateCount++);
	}

	uint32_t updateIndex = hmget(gParticlesPrivate.pEmitterUpdateMap, emitterEntity);
	memcpy((void*)(&gParticlesPrivate.pEmittersStagedForUpdate[updateIndex]), (void*)pUpdatedData, sizeof(EmitterData));

	// Ensure that if the emitter has the proper data if it is staged for init
	if (hmgeti(gParticlesPrivate.pEmitterEntityToStageInitMap, emitterEntity) != -1)
	{
		uint32_t stagedIndex = hmget(gParticlesPrivate.pEmitterEntityToStageInitMap, emitterEntity);
		gParticlesPrivate.pEmittersStagedForInit[stagedIndex].mTextureID = pUpdatedData->mTextureID;
		gParticlesPrivate.pEmittersStagedForInit[stagedIndex].mEmitMeshID = pUpdatedData->mEmitMeshID;
		gParticlesPrivate.pEmittersStagedForInit[stagedIndex].mParticleMeshID = pUpdatedData->mParticleMeshID;
	}
}

void updateParticleSystemEmitterPrefab(EmitterData* pUpdatedData, uint32_t prefabID)
{
	ASSERT(prefabID < MAX_EMITTER_PREFABS);
	MutexLock lock(gParticlesPrivate.mMutex);
	memcpy((void*)(&gParticlesPrivate.pEmitterPrefabs[prefabID]), (void*)pUpdatedData, sizeof(EmitterData));
}