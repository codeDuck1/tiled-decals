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

 //#define ENABLE_PARTICLES 1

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

struct ParticlesPrivate
{
	Shader* pShaderSpriteRendering = nullptr;
	Shader* pShaderSpriteMeshRendering = nullptr;
	Shader* pShaderSpriteInit = nullptr;
	Shader* pShaderSpriteExit = nullptr;
	Shader* pShaderSpriteEmit = nullptr;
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
	RootSignature* pRootSignatureSpriteSimulation = nullptr;

	Pipeline* pPipelineSpriteRendering[PARTICLE_BLEND_STATE_TOTAL_COUNT] = { nullptr };
	Pipeline* pPipelineSpriteMeshRendering[PARTICLE_BLEND_STATE_TOTAL_COUNT] = { nullptr };
	Pipeline* pPipelineSpriteInit = nullptr;
	Pipeline* pPipelineSpriteExit = nullptr;
	Pipeline* pPipelineSpriteKickoff = nullptr;
	Pipeline* pPipelineSpriteEmit = nullptr;
	Pipeline* pPipelineSpriteClear = nullptr;
	Pipeline* pPipelineSpriteUpdate = nullptr;
	Pipeline* pPipelineSpriteCollision = nullptr;
	Pipeline* pPipelineSpriteKill = nullptr;
	Pipeline* pPipelineSpriteFinish = nullptr;
	Pipeline* ppPipelineSpriteSort[SORT_SHADER_VARIANTS * 2] = { nullptr }; // times 2 because of sprite and mesh shaders, valid shaders expand indexes [0, mShaderSortVariantCount * 2)
	Pipeline* pPipelineSpriteRainBlockerCollision = nullptr;

	DescriptorSet* pDescriptorSetSprite[2] = { nullptr };
	DescriptorSet* pDescriptorSetSpriteRendering = nullptr;
	DescriptorSet* pDescriptorSetForceFieldSpriteRendering = nullptr;
	DescriptorSet* pDescriptorSetSpriteSimulation = nullptr;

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

	Buffer* pEmitterIdStackBuffers[EMITTER_SECTION_COUNT] = { nullptr };
	Buffer* pSpritePageBlockIdStackBuffers[EMITTER_SECTION_COUNT] = { nullptr };
	Buffer* pSpritePageFreeListBuffers[EMITTER_SECTION_COUNT] = { nullptr };

	Buffer* pEmitterIdBuffers[EMITTER_SECTION_COUNT * PARTICLE_DISPATCH_INDEX_COUNT] = { nullptr };

	Buffer* pPrimaryEmitterDataBuffer = {};
	Buffer* pSecondaryEmitterDataBuffer = nullptr;

	Buffer* pPrimaryEmitterLifeDataBuffer = nullptr;
	Buffer* pSecondaryEmitterLifeDataBuffer = nullptr;

	Buffer* pSpriteRenderDataBuffers[EMITTER_SECTION_COUNT] = { nullptr };
	Buffer* pSpriteAliveListBuffers[EMITTER_SECTION_COUNT * SPRITE_ALIVE_LIST_COUNT] = { nullptr };
	Buffer* pSpriteAliveDrawListBuffers[EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT] = { nullptr };
	Buffer* pSpriteMeshAliveDrawListBuffers[EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES] = { nullptr };
	Buffer* pSpriteDeadListBuffers[EMITTER_SECTION_COUNT] = { nullptr };
	Buffer* pSpriteKillListBuffers[EMITTER_SECTION_COUNT] = { nullptr };
	Buffer* pCameraDistanceBuffers[EMITTER_SECTION_COUNT] = { nullptr };
	Buffer* pSpriteConstantBuffer[gImageCount] = { nullptr };
	Buffer* pSpriteQuadIndexBuffer = nullptr;
	Buffer* pMeshIndexCountBuffer = nullptr;
	Buffer* pPrimaryEmitterEventBuffer = nullptr;
	Buffer* pSecondaryEmitterEventBuffer = nullptr;
	Buffer* pEmitterPrefabBuffer = nullptr;

	Buffer* pEmitterInitStagingBuffer = nullptr;
	Buffer* pEmitterUpdateStagingBuffer = nullptr;
	Buffer* pEmitterExitStagingBuffer = nullptr;

	const uint32_t mSpriteQuadIndexData[6] = { 0, 1, 2, 2, 3, 0 };

	CommandSignature* pCmdSignatureSpriteSimulationPass = nullptr;
	Buffer* pEmitterEmissionArgumentBuffers[EMITTER_SECTION_COUNT] = { nullptr };
	Buffer* pEmitterInitializationArgumentBuffers[EMITTER_SECTION_COUNT] = { nullptr };
	Buffer* pEmitterSimulationArgumentBuffers[EMITTER_SECTION_COUNT * PARTICLE_DISPATCH_INDEX_COUNT] = { nullptr };

	CommandSignature* pCmdSignatureSpriteDrawPass = nullptr;
	Buffer* pSpriteIndirectDrawArgumentBuffers[EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT] = { nullptr };
	Buffer* pMeshIndirectDrawArgumentBuffers[EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES] = { nullptr };

	SpriteSimulationPushConstants mSpriteSimulationPushConstants = {};
	uint32_t mSpriteSimulationPushConstantIndex = 0;
	uint32_t mSpriteRenderingPushConstantIndex = 0;

	Mutex mMutex;

	float mDeltaTime = 0.0f;
	float mAccumulatedTime = 0.0f;

	uint32_t mResolutionWidth;
	uint32_t mResolutionHeight;

	uint32_t mCullTileWidth;
	uint32_t mCullTileHeight;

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

	TinyImageFormat mSwapColorFormat;
	TinyImageFormat mDepthFormat;
	uint32_t        mColorSampleQuality;
	
	ProfileToken mGpuProfileToken = 0;
} gParticlesPrivate;

//------------------------------------------------------------------------------
// Emitter GPU Page Allocator
//------------------------------------------------------------------------------

static uint32_t SupportedSortShaderVariants(Renderer* pRenderer)
{
	COMPILE_ASSERT(TF_ARRAY_COUNT(gSortShaderVariantGroupSizes) == SORT_SHADER_VARIANTS);

	const uint32_t groupLocalSizeX = gParticlesPrivate.pRenderer->pActiveGpuSettings->mMaxComputeThreads[0];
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
	simulationArgBufferDesc.mDesc.mStartState = RESOURCE_STATE_UNORDERED_ACCESS;
	simulationArgBufferDesc.mDesc.mSize = simulationArgBufferDesc.mDesc.mElementCount * simulationArgBufferDesc.mDesc.mStructStride;
	simulationArgBufferDesc.pData = nullptr;
	simulationArgBufferDesc.mForceReset = true;

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t dispatch = 0; dispatch < PARTICLE_DISPATCH_INDEX_COUNT; ++dispatch)
		{
			uint32_t index = section * PARTICLE_DISPATCH_INDEX_COUNT + dispatch;

			simulationArgBufferDesc.mDesc.mElementCount = 1;
			simulationArgBufferDesc.mDesc.mSize = simulationArgBufferDesc.mDesc.mElementCount * simulationArgBufferDesc.mDesc.mStructStride;
			simulationArgBufferDesc.ppBuffer = &gParticlesPrivate.pEmitterSimulationArgumentBuffers[index];
			addResource(&simulationArgBufferDesc, &token);
		}

		simulationArgBufferDesc.mDesc.pName = "Emission Argument Buffers";
		simulationArgBufferDesc.mDesc.mElementCount = gParticlesPrivate.mMaxEmitters;
		simulationArgBufferDesc.mDesc.mSize = simulationArgBufferDesc.mDesc.mElementCount * simulationArgBufferDesc.mDesc.mStructStride;
		simulationArgBufferDesc.ppBuffer = &gParticlesPrivate.pEmitterEmissionArgumentBuffers[section];
		addResource(&simulationArgBufferDesc, &token);
		simulationArgBufferDesc.mDesc.pName = "Initialization Argument Buffers";
		simulationArgBufferDesc.ppBuffer = &gParticlesPrivate.pEmitterInitializationArgumentBuffers[section];
		addResource(&simulationArgBufferDesc, &token);
	}

	BufferLoadDesc spriteRenderDataDesc = {};
	spriteRenderDataDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	spriteRenderDataDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	spriteRenderDataDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	spriteRenderDataDesc.mDesc.mElementCount = gParticlesPrivate.mMaxSprites;
	spriteRenderDataDesc.mDesc.mStructStride = sizeof(SpriteRenderData);
	spriteRenderDataDesc.mDesc.mSize = spriteRenderDataDesc.mDesc.mElementCount * spriteRenderDataDesc.mDesc.mStructStride;
	spriteRenderDataDesc.mDesc.pName = "Sprite Render Data";
	spriteRenderDataDesc.pData = nullptr;
	spriteRenderDataDesc.mForceReset = true;
	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		spriteRenderDataDesc.ppBuffer = &gParticlesPrivate.pSpriteRenderDataBuffers[section];
		addResource(&spriteRenderDataDesc, nullptr);
	}

	BufferLoadDesc cameraDistBufferDesc = {};
	cameraDistBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	cameraDistBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	cameraDistBufferDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	cameraDistBufferDesc.mDesc.mElementCount = gParticlesPrivate.mMaxSprites;
	cameraDistBufferDesc.mDesc.mStructStride = sizeof(float);
	cameraDistBufferDesc.mDesc.mSize = cameraDistBufferDesc.mDesc.mElementCount * cameraDistBufferDesc.mDesc.mStructStride;
	cameraDistBufferDesc.mDesc.pName = "Camera Distances";
	cameraDistBufferDesc.pData = nullptr;
	cameraDistBufferDesc.mForceReset = true;

	BufferLoadDesc deadListDesc = {};
	deadListDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	deadListDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	deadListDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	deadListDesc.mDesc.mElementCount = gParticlesPrivate.mMaxSprites;
	deadListDesc.mDesc.mStructStride = sizeof(uint32_t);
	deadListDesc.mDesc.mSize = deadListDesc.mDesc.mElementCount * deadListDesc.mDesc.mStructStride;
	deadListDesc.mDesc.pName = "Dead List";
	deadListDesc.pData = nullptr;
	deadListDesc.mForceReset = true;

	BufferLoadDesc killListDesc = {};
	killListDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	killListDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	killListDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	killListDesc.mDesc.mElementCount = gParticlesPrivate.mMaxSprites;
	killListDesc.mDesc.mStructStride = sizeof(uint32_t);
	killListDesc.mDesc.mSize = killListDesc.mDesc.mElementCount * killListDesc.mDesc.mStructStride;
	killListDesc.mDesc.pName = "Kill List";
	killListDesc.pData = nullptr;
	killListDesc.mForceReset = true;

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		cameraDistBufferDesc.ppBuffer = &gParticlesPrivate.pCameraDistanceBuffers[section];
		addResource(&cameraDistBufferDesc, nullptr);

		deadListDesc.ppBuffer = &gParticlesPrivate.pSpriteDeadListBuffers[section];
		addResource(&deadListDesc, nullptr);

		killListDesc.ppBuffer = &gParticlesPrivate.pSpriteKillListBuffers[section];
		addResource(&killListDesc, nullptr);
	}

	BufferLoadDesc aliveListDesc = {};
	aliveListDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	aliveListDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	aliveListDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	aliveListDesc.mDesc.mElementCount = gParticlesPrivate.mMaxSprites;
	aliveListDesc.mDesc.mStructStride = sizeof(uint32_t);
	aliveListDesc.mDesc.mSize = aliveListDesc.mDesc.mElementCount * aliveListDesc.mDesc.mStructStride;
	aliveListDesc.mDesc.pName = "Alive List";
	aliveListDesc.pData = nullptr;
	aliveListDesc.mForceReset = true;

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t list = 0; list < SPRITE_ALIVE_LIST_COUNT; ++list)
		{
			uint32_t listIndex = section * SPRITE_ALIVE_LIST_COUNT + list;

			aliveListDesc.ppBuffer = &gParticlesPrivate.pSpriteAliveListBuffers[listIndex];
			addResource(&aliveListDesc, nullptr);
		}
	}

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_TOTAL_COUNT; ++blend)
		{
			uint32_t spriteIndex = section * PARTICLE_BLEND_STATE_TOTAL_COUNT + blend;

			aliveListDesc.mDesc.pName = "Alive Draw List";
			aliveListDesc.ppBuffer = &gParticlesPrivate.pSpriteAliveDrawListBuffers[spriteIndex];
			addResource(&aliveListDesc, nullptr);

			for (uint32_t mesh = 0; mesh < MAX_SPRITE_MESHES; ++mesh)
			{
				uint32_t meshIndex = (section * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES) + (blend * MAX_SPRITE_MESHES) + mesh;

				aliveListDesc.mDesc.pName = "Mesh Alive Draw List";
				aliveListDesc.ppBuffer = &gParticlesPrivate.pSpriteMeshAliveDrawListBuffers[meshIndex];
				addResource(&aliveListDesc, nullptr);
			}
		}
	}

	BufferLoadDesc emitterEventBufferDesc = {};
	emitterEventBufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	emitterEventBufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	emitterEventBufferDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	emitterEventBufferDesc.mDesc.mElementCount = (MAX_EMITTER_EVENTS_PER_FRAME + 1);
	emitterEventBufferDesc.mDesc.mStructStride = sizeof(EmitterEvent);
	emitterEventBufferDesc.mDesc.mSize = emitterEventBufferDesc.mDesc.mElementCount * emitterEventBufferDesc.mDesc.mStructStride;
	emitterEventBufferDesc.pData = nullptr;
	emitterEventBufferDesc.mForceReset = true;
	emitterEventBufferDesc.mDesc.pName = "Primary Emitter GPU Event Data";
	emitterEventBufferDesc.ppBuffer = &gParticlesPrivate.pPrimaryEmitterEventBuffer;
	addResource(&emitterEventBufferDesc, &token);
	emitterEventBufferDesc.mDesc.pName = "Secondary Emitter GPU Event Data";
	emitterEventBufferDesc.ppBuffer = &gParticlesPrivate.pSecondaryEmitterEventBuffer;
	addResource(&emitterEventBufferDesc, &token);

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
	emitterDataDesc.mDesc.mElementCount = gParticlesPrivate.mMaxEmitters;
	emitterDataDesc.mDesc.mStructStride = sizeof(EmitterData);
	emitterDataDesc.mDesc.mSize = emitterDataDesc.mDesc.mElementCount * emitterDataDesc.mDesc.mStructStride;
	emitterDataDesc.pData = nullptr;
	emitterDataDesc.mForceReset = true;
	emitterDataDesc.mDesc.pName = "Primary Emitter Data";
	emitterDataDesc.ppBuffer = &gParticlesPrivate.pPrimaryEmitterDataBuffer;
	addResource(&emitterDataDesc, nullptr);

	emitterDataDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	emitterDataDesc.mDesc.pName = "Secondary Emitter Data";
	emitterDataDesc.ppBuffer = &gParticlesPrivate.pSecondaryEmitterDataBuffer;
	addResource(&emitterDataDesc, nullptr);

	BufferLoadDesc emitterIdDesc = {};
	emitterIdDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	emitterIdDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	emitterIdDesc.mDesc.mStartState = RESOURCE_STATE_COPY_DEST;
	emitterIdDesc.mDesc.mElementCount = gParticlesPrivate.mMaxEmitters;
	emitterIdDesc.mDesc.mStructStride = sizeof(uint32_t);
	emitterIdDesc.mDesc.mSize = emitterIdDesc.mDesc.mElementCount * emitterIdDesc.mDesc.mStructStride;
	emitterIdDesc.pData = nullptr;
	emitterIdDesc.mForceReset = true;

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t dispatch = 0; dispatch < PARTICLE_DISPATCH_INDEX_COUNT; ++dispatch)
		{
			uint32_t index = section * PARTICLE_DISPATCH_INDEX_COUNT + dispatch;

			emitterIdDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
			emitterIdDesc.mDesc.pName = "Emitter ID Data";
			emitterIdDesc.ppBuffer = &gParticlesPrivate.pEmitterIdBuffers[index];
			addResource(&emitterIdDesc, &token);
		}
	}

	uint32_t* pEmitterIdStack = (uint32_t*)tf_calloc(gParticlesPrivate.mMaxEmitters, sizeof(uint32_t));

	for (uint32_t i = 0; i < gParticlesPrivate.mMaxEmitters; ++i)
	{
		pEmitterIdStack[i] = (gParticlesPrivate.mMaxEmitters - 1) - i;
	}

	BufferLoadDesc idStackDesc = {};
	idStackDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	idStackDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	idStackDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	idStackDesc.mDesc.mElementCount = gParticlesPrivate.mMaxEmitters;
	idStackDesc.mDesc.mStructStride = sizeof(uint32_t);
	idStackDesc.mDesc.mSize = idStackDesc.mDesc.mElementCount * idStackDesc.mDesc.mStructStride;
	idStackDesc.pData = pEmitterIdStack;
	idStackDesc.mDesc.pName = "Primary Emitter ID Stack";
	idStackDesc.ppBuffer = &gParticlesPrivate.pEmitterIdStackBuffers[EMITTER_SECTION_PRIMARY];
	addResource(&idStackDesc, nullptr);
	idStackDesc.mDesc.pName = "Secondary Emitter ID Stack";
	idStackDesc.ppBuffer = &gParticlesPrivate.pEmitterIdStackBuffers[EMITTER_SECTION_SECONDARY];
	addResource(&idStackDesc, nullptr);

	idStackDesc.mDesc.pName = "Primary Emitter Sprite Block ID Stack";
	idStackDesc.ppBuffer = &gParticlesPrivate.pSpritePageBlockIdStackBuffers[EMITTER_SECTION_PRIMARY];
	addResource(&idStackDesc, nullptr);
	idStackDesc.mDesc.pName = "Secondary Emitter Sprite Block ID Stack";
	idStackDesc.ppBuffer = &gParticlesPrivate.pSpritePageBlockIdStackBuffers[EMITTER_SECTION_SECONDARY];
	addResource(&idStackDesc, nullptr);

	// Need one starting node showing full size of buffer is available. 
	SpritePageNode* pFreeListStartData = (SpritePageNode*)tf_calloc(gParticlesPrivate.mMaxEmitters, sizeof(SpritePageNode));
	pFreeListStartData[0].mNext = 0xFFFFFFFF;
	pFreeListStartData[0].mPrev = 0xFFFFFFFF;
	pFreeListStartData[0].mSize = gParticlesPrivate.mMaxSprites / SPRITE_PAGE_SIZE;
	pFreeListStartData[0].mOffset = 0;
	pFreeListStartData[0].mID = 0;

	BufferLoadDesc freeListDesc = {};
	freeListDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	freeListDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	freeListDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	freeListDesc.mDesc.mElementCount = gParticlesPrivate.mMaxEmitters;
	freeListDesc.mDesc.mStructStride = sizeof(SpritePageNode);
	freeListDesc.mDesc.mSize = freeListDesc.mDesc.mElementCount * freeListDesc.mDesc.mStructStride;
	freeListDesc.pData = pFreeListStartData;
	freeListDesc.mDesc.pName = "Primary Sprite Buffer Page Free List";
	freeListDesc.ppBuffer = &gParticlesPrivate.pSpritePageFreeListBuffers[EMITTER_SECTION_PRIMARY];
	addResource(&freeListDesc, &token);
	freeListDesc.mDesc.pName = "Secondary Sprite Buffer Page Free List";
	freeListDesc.ppBuffer = &gParticlesPrivate.pSpritePageFreeListBuffers[EMITTER_SECTION_SECONDARY];
	addResource(&freeListDesc, &token);

	BufferLoadDesc emitterLifeDataDesc = {};
	emitterLifeDataDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER | DESCRIPTOR_TYPE_RW_BUFFER;
	emitterLifeDataDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
	emitterLifeDataDesc.mDesc.mStartState = RESOURCE_STATE_SHADER_RESOURCE;
	emitterLifeDataDesc.mDesc.mElementCount = gParticlesPrivate.mMaxEmitters;
	emitterLifeDataDesc.mDesc.mStructStride = sizeof(EmitterLifeData);
	emitterLifeDataDesc.mDesc.mSize = emitterLifeDataDesc.mDesc.mElementCount * emitterLifeDataDesc.mDesc.mStructStride;
	emitterLifeDataDesc.pData = nullptr;
	emitterLifeDataDesc.mForceReset = true;
	emitterLifeDataDesc.mDesc.pName = "Primary Emitter Life Data";
	emitterLifeDataDesc.ppBuffer = &gParticlesPrivate.pPrimaryEmitterLifeDataBuffer;
	addResource(&emitterLifeDataDesc, &token);
	emitterLifeDataDesc.mDesc.pName = "Secondary Emitter Life Data";
	emitterLifeDataDesc.ppBuffer = &gParticlesPrivate.pSecondaryEmitterLifeDataBuffer;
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

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_TOTAL_COUNT; ++blend)
		{
			uint32_t spriteIndex = section * PARTICLE_BLEND_STATE_TOTAL_COUNT + blend;

			indirectBufferDesc.mDesc.pName = "Sprite Indirect Draw Buffer";
			indirectBufferDesc.ppBuffer = &gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers[spriteIndex];
			addResource(&indirectBufferDesc, &token);

			for (uint32_t mesh = 0; mesh < MAX_SPRITE_MESHES; ++mesh)
			{
				uint32_t meshIndex = (section * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES) + (blend * MAX_SPRITE_MESHES) + mesh;

				indirectBufferDesc.mDesc.pName = "Sprite Mesh Indirect Draw Buffer";
				indirectBufferDesc.ppBuffer = &gParticlesPrivate.pMeshIndirectDrawArgumentBuffers[meshIndex];
				addResource(&indirectBufferDesc, &token);
			}
		}
	}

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
	addResource(&indexBufferDesc, nullptr);
}

void Particles_RemoveSimulationBuffers()
{
	removeResource(gParticlesPrivate.pPrimaryEmitterEventBuffer);
	removeResource(gParticlesPrivate.pSecondaryEmitterEventBuffer);
	removeResource(gParticlesPrivate.pEmitterPrefabBuffer);
	removeResource(gParticlesPrivate.pMeshIndexCountBuffer);
	removeResource(gParticlesPrivate.pSpriteQuadIndexBuffer);

	removeResource(gParticlesPrivate.pEmitterInitStagingBuffer);
	removeResource(gParticlesPrivate.pEmitterUpdateStagingBuffer);
	removeResource(gParticlesPrivate.pEmitterExitStagingBuffer);

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		removeResource(gParticlesPrivate.pSpriteRenderDataBuffers[section]);
		removeResource(gParticlesPrivate.pSpriteDeadListBuffers[section]);
		removeResource(gParticlesPrivate.pSpriteKillListBuffers[section]);
		removeResource(gParticlesPrivate.pCameraDistanceBuffers[section]);

		for (uint32_t list = 0; list < SPRITE_ALIVE_LIST_COUNT; ++list)
		{
			uint32_t listIndex = section * SPRITE_ALIVE_LIST_COUNT + list;

			removeResource(gParticlesPrivate.pSpriteAliveListBuffers[listIndex]);
		}
	}

	removeResource(gParticlesPrivate.pPrimaryEmitterLifeDataBuffer);

	removeResource(gParticlesPrivate.pEmitterIdStackBuffers[EMITTER_SECTION_PRIMARY]);
	removeResource(gParticlesPrivate.pEmitterIdStackBuffers[EMITTER_SECTION_SECONDARY]);

	removeResource(gParticlesPrivate.pSpritePageBlockIdStackBuffers[EMITTER_SECTION_PRIMARY]);
	removeResource(gParticlesPrivate.pSpritePageBlockIdStackBuffers[EMITTER_SECTION_SECONDARY]);

	removeResource(gParticlesPrivate.pSpritePageFreeListBuffers[EMITTER_SECTION_PRIMARY]);
	removeResource(gParticlesPrivate.pSpritePageFreeListBuffers[EMITTER_SECTION_SECONDARY]);

	removeResource(gParticlesPrivate.pSecondaryEmitterDataBuffer);
	removeResource(gParticlesPrivate.pSecondaryEmitterLifeDataBuffer);

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t dispatch = 0; dispatch < PARTICLE_DISPATCH_INDEX_COUNT; ++dispatch)
		{
			uint32_t index = section * PARTICLE_DISPATCH_INDEX_COUNT + dispatch;

			removeResource(gParticlesPrivate.pEmitterSimulationArgumentBuffers[index]);
			removeResource(gParticlesPrivate.pEmitterIdBuffers[index]);
		}

		removeResource(gParticlesPrivate.pEmitterEmissionArgumentBuffers[section]);
		removeResource(gParticlesPrivate.pEmitterInitializationArgumentBuffers[section]);
	}

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_TOTAL_COUNT; ++blend)
		{
			uint32_t spriteIndex = section * PARTICLE_BLEND_STATE_TOTAL_COUNT + blend;

			removeResource(gParticlesPrivate.pSpriteAliveDrawListBuffers[spriteIndex]);
			removeResource(gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers[spriteIndex]);

			for (uint32_t mesh = 0; mesh < MAX_SPRITE_MESHES; ++mesh)
			{
				uint32_t meshIndex = (section * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES) + (blend * MAX_SPRITE_MESHES) + mesh;

				removeResource(gParticlesPrivate.pSpriteMeshAliveDrawListBuffers[meshIndex]);
				removeResource(gParticlesPrivate.pMeshIndirectDrawArgumentBuffers[meshIndex]);

			}
		}
	}

	for (uint32_t i = 0; i < gImageCount; ++i)
	{
		removeResource(gParticlesPrivate.pSpriteConstantBuffer[i]);
		removeResource(gParticlesPrivate.pPerFrameUniformConstantsBuffers[i]);
	}

	removeResource(gParticlesPrivate.pPrimaryEmitterDataBuffer);
	removeResource(gParticlesPrivate.pGlobalSimulationDataBuffer);
}


void Particles_DrawForceFieldPass(RenderTarget* pTarget, Cmd* pCmd, DescriptorSet* pTextureDescriptorSet, 
	Geometry** ppParticleMeshes, uint32_t particleMeshCount, const uint32_t frameIndex)
{
	// Sprite indirect draw arg barriers. 
	// Depth buffer barrier.
	RenderTargetBarrier depthBufferBarrier = { gParticlesPrivate.pDepthBuffer, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE };
	BufferBarrier spriteIndirectBufferBarriers = { gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers[PARTICLE_BLEND_EXT_FORCE_FIELD], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
	cmdResourceBarrier(pCmd, 1, &spriteIndirectBufferBarriers, 0, nullptr, 1, &depthBufferBarrier);

	// Mesh indirect draw arg barriers. 
	BufferBarrier meshIndirectBufferBarriers[MAX_SPRITE_MESHES] = {};
	for (uint32_t j = 0; j < MAX_SPRITE_MESHES; ++j)
	{
		uint32_t index = PARTICLE_BLEND_EXT_FORCE_FIELD * MAX_SPRITE_MESHES + j;
		meshIndirectBufferBarriers[j] = { gParticlesPrivate.pMeshIndirectDrawArgumentBuffers[index], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
	}
	cmdResourceBarrier(pCmd, MAX_SPRITE_MESHES, meshIndirectBufferBarriers, 0, nullptr, 0, nullptr);

	LoadActionsDesc loadActions = {};
	loadActions.mLoadActionsColor[0] = LOAD_ACTION_LOAD;

	cmdBindRenderTargets(pCmd, 1, &pTarget, nullptr, &loadActions, nullptr, nullptr, -1, -1);
	cmdSetViewport(
		pCmd, 0.0f, 0.0f, (float)pTarget->mWidth, (float)pTarget->mHeight, 0.0f, 1.0f);
	cmdSetScissor(pCmd, 0, 0, pTarget->mWidth, pTarget->mHeight);

	SpriteRenderingPushConstants constants = {};

	// Render sprite force field particles. 

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Render Force Field Sprites");
	constants.mAlphaCutout = 0;
	constants.mAlphaCutoffValue = 0.0f;
	constants.mDrawListID = PARTICLE_BLEND_EXT_FORCE_FIELD;

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteRendering[PARTICLE_BLEND_EXT_FORCE_FIELD]);

	cmdBindDescriptorSet(pCmd, 0, pTextureDescriptorSet);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSprite[1]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteRendering);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetForceFieldSpriteRendering);
	cmdBindIndexBuffer(pCmd, gParticlesPrivate.pSpriteQuadIndexBuffer, INDEX_TYPE_UINT32, 0);
	cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteRendering, gParticlesPrivate.mSpriteRenderingPushConstantIndex, &constants);
	cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteDrawPass, 1, gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers[PARTICLE_BLEND_EXT_FORCE_FIELD], 0, nullptr, 0);

	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	// Render mesh force field particles. 

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Render Force Field Meshes");

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteMeshRendering[PARTICLE_BLEND_EXT_FORCE_FIELD]);

	cmdBindDescriptorSet(pCmd, 0, pTextureDescriptorSet);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSprite[1]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteRendering);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetForceFieldSpriteRendering);

	for (uint32_t j = 0; j < particleMeshCount; ++j)
	{
		if (ppParticleMeshes[j] == nullptr)
		{
			continue;
		}

		cmdBindVertexBuffer(pCmd, ppParticleMeshes[j]->mVertexBufferCount, ppParticleMeshes[j]->pVertexBuffers, ppParticleMeshes[j]->mVertexStrides, nullptr);
		cmdBindIndexBuffer(pCmd, ppParticleMeshes[j]->pIndexBuffer, ppParticleMeshes[j]->mIndexType, 0);

		uint32_t index = PARTICLE_BLEND_EXT_FORCE_FIELD * MAX_SPRITE_MESHES + j;
		constants.mDrawListID = index;

		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteRendering, gParticlesPrivate.mSpriteRenderingPushConstantIndex, &constants);
		cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteDrawPass, 1, gParticlesPrivate.pMeshIndirectDrawArgumentBuffers[index], 0, nullptr, 0);
	}

	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	cmdBindRenderTargets(pCmd, 0, nullptr, nullptr, nullptr, nullptr, nullptr, -1, -1);

	// Mesh indirect draw arg barriers. 
	for (uint32_t j = 0; j < MAX_SPRITE_MESHES; ++j)
	{
		uint32_t index = PARTICLE_BLEND_EXT_FORCE_FIELD * MAX_SPRITE_MESHES + j;
		meshIndirectBufferBarriers[j] = { gParticlesPrivate.pMeshIndirectDrawArgumentBuffers[index], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
	}
	cmdResourceBarrier(pCmd, MAX_SPRITE_MESHES, meshIndirectBufferBarriers, 0, nullptr, 0, nullptr);

	// Sprite indirect draw arg barriers. 
	// Depth buffer barrier.
	depthBufferBarrier = { gParticlesPrivate.pDepthBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE };
	spriteIndirectBufferBarriers = { gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers[PARTICLE_BLEND_EXT_FORCE_FIELD], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
	cmdResourceBarrier(pCmd, 1, &spriteIndirectBufferBarriers, 0, nullptr, 1, &depthBufferBarrier);
}

void Particles_DrawPass(RenderTarget* pTarget, Cmd* pCmd, DescriptorSet* pTextureDescriptorSet,
	Geometry** ppParticleMeshes, uint32_t particleMeshCount, const uint32_t frameIndex)
{
	// Sprite indirect draw arg barriers. 

	BufferBarrier spriteIndirectBufferBarriers[EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_COUNT] = {};
	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_COUNT; ++blend)
		{
			uint32_t barrierIndex = section * PARTICLE_BLEND_STATE_COUNT + blend;
			uint32_t spriteIndex = section * PARTICLE_BLEND_STATE_TOTAL_COUNT + blend;

			spriteIndirectBufferBarriers[barrierIndex] = { gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers[spriteIndex], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
		}
	}
	cmdResourceBarrier(pCmd, EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_COUNT, spriteIndirectBufferBarriers, 0, nullptr, 0, nullptr);

	// Mesh indirect draw arg barriers. 

	BufferBarrier meshIndirectBufferBarriers[EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_COUNT * MAX_SPRITE_MESHES] = {};
	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_COUNT; ++blend)
		{
			for (uint32_t mesh = 0; mesh < MAX_SPRITE_MESHES; ++mesh)
			{
				uint32_t barrierIndex = (section * PARTICLE_BLEND_STATE_COUNT * MAX_SPRITE_MESHES) + (blend * MAX_SPRITE_MESHES) + mesh;
				uint32_t meshIndex = (section * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES) + (blend * MAX_SPRITE_MESHES) + mesh;

				meshIndirectBufferBarriers[barrierIndex] = { gParticlesPrivate.pMeshIndirectDrawArgumentBuffers[meshIndex], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
			}
		}
	}
	cmdResourceBarrier(pCmd, EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_COUNT * MAX_SPRITE_MESHES, meshIndirectBufferBarriers, 0, nullptr, 0, nullptr);

	// Begin rendering.

	LoadActionsDesc loadActions = {};
	loadActions.mLoadActionsColor[0] = LOAD_ACTION_LOAD;
	loadActions.mLoadActionDepth = LOAD_ACTION_LOAD;

	cmdBindRenderTargets(pCmd, 1, &pTarget, gParticlesPrivate.pDepthBuffer, &loadActions, nullptr, nullptr, -1, -1);
	cmdSetViewport(pCmd, 0.0f, 0.0f, (float)pTarget->mWidth, (float)pTarget->mHeight, 0.0f, 1.0f);
	cmdSetScissor(pCmd, 0, 0, pTarget->mWidth, pTarget->mHeight);

	SpriteRenderingPushConstants constants = {};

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
			cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSprite[1]);
			cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteRendering);

			uint32_t drawListID = section * PARTICLE_BLEND_STATE_TOTAL_COUNT + blend;
			constants.mAlphaCutout = (blend == PARTICLE_BLEND_STATE_CUTOUT) ? 1 : 0;
			constants.mAlphaCutoffValue = (blend == PARTICLE_BLEND_STATE_CUTOUT) ? 0.35f : 0.0f;
			constants.mDrawListID = drawListID;

			cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteRendering, gParticlesPrivate.mSpriteRenderingPushConstantIndex, &constants);
			cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteDrawPass, 1, gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers[drawListID], 0, nullptr, 0);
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

			for (uint32_t mesh = 0; mesh < particleMeshCount; ++mesh)
			{
				if (ppParticleMeshes[mesh] == nullptr)
				{
					continue;
				}

				cmdBindVertexBuffer(pCmd, ppParticleMeshes[mesh]->mVertexBufferCount, ppParticleMeshes[mesh]->pVertexBuffers, ppParticleMeshes[mesh]->mVertexStrides, nullptr);
				cmdBindIndexBuffer(pCmd, ppParticleMeshes[mesh]->pIndexBuffer, ppParticleMeshes[mesh]->mIndexType, 0);

				uint32_t drawListID = (section * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES) + (blend * MAX_SPRITE_MESHES) + mesh;
				constants.mDrawListID = drawListID;

				cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteRendering, gParticlesPrivate.mSpriteRenderingPushConstantIndex, &constants);
#if !defined(PROSPERO) //TODO PROSPERO remove
				cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteDrawPass, 1, gParticlesPrivate.pMeshIndirectDrawArgumentBuffers[drawListID], 0, nullptr, 0);
#endif
			}
		}
	}

	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	cmdBindRenderTargets(pCmd, 0, nullptr, nullptr, nullptr, nullptr, nullptr, -1, -1);

	// Mesh indirect draw arg barriers. 

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_COUNT; ++blend)
		{
			for (uint32_t mesh = 0; mesh < MAX_SPRITE_MESHES; ++mesh)
			{
				uint32_t barrierIndex = (section * PARTICLE_BLEND_STATE_COUNT * MAX_SPRITE_MESHES) + (blend * MAX_SPRITE_MESHES) + mesh;
				uint32_t meshIndex = (section * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES) + (blend * MAX_SPRITE_MESHES) + mesh;

				meshIndirectBufferBarriers[barrierIndex] = { gParticlesPrivate.pMeshIndirectDrawArgumentBuffers[meshIndex], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
			}
		}
	}
	cmdResourceBarrier(pCmd, EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_COUNT * MAX_SPRITE_MESHES, meshIndirectBufferBarriers, 0, nullptr, 0, nullptr);

	// Sprite indirect draw arg barriers. 

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_COUNT; ++blend)
		{
			uint32_t barrierIndex = section * PARTICLE_BLEND_STATE_COUNT + blend;
			uint32_t spriteIndex = section * PARTICLE_BLEND_STATE_TOTAL_COUNT + blend;

			spriteIndirectBufferBarriers[barrierIndex] = { gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers[spriteIndex], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		}
	}
	cmdResourceBarrier(pCmd, EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_COUNT, spriteIndirectBufferBarriers, 0, nullptr, 0, nullptr);
}

#define SYNC(buffer) spriteDataBarriers[0] = { buffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE }; \
                     cmdResourceBarrier(pCmd, 1, spriteDataBarriers, 0, nullptr, 0, nullptr);                                            \
                     spriteDataBarriers[0] = { buffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS }; \
                     cmdResourceBarrier(pCmd, 1, spriteDataBarriers, 0, nullptr, 0, nullptr);

void Particles_KickoffSimulation(Cmd* pCmd, const uint32_t frameIndex, bool preventInitStage)
{
	SpriteSimulationPushConstants constants = {};
	constants.mEmitterStagedCounts = 0;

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
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSprite[0]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteSimulation);

	BufferBarrier dispatchArgBarrier;

	// Primary.
	{
		uint32_t simArgIndex = EMITTER_SECTION_PRIMARY * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_KICKOFF;
		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		constants.mSimSection = EMITTER_SECTION_PRIMARY;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
		cmdDispatch(pCmd, 1, 1, 1);

		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);
	}

	// Secondary.
	{
		uint32_t simArgIndex = EMITTER_SECTION_SECONDARY * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_KICKOFF;
		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		constants.mSimSection = EMITTER_SECTION_SECONDARY;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
		cmdDispatch(pCmd, 1, 1, 1);
		
		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);
	}
}

void Particles_ExitDeadEmitters(Cmd* pCmd, const uint32_t frameIndex)
{
	BufferBarrier spriteDataBarriers[1];
	BufferBarrier dispatchArgBarrier;

	SpriteSimulationPushConstants constants = {};

	// EXIT

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteExit);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSprite[0]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteSimulation);

	// Primary.
	{
		uint32_t simArgIndex = EMITTER_SECTION_PRIMARY * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_EXIT;
		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		constants.mSimSection = EMITTER_SECTION_PRIMARY;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
		cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteSimulationPass, 1, gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], 0, nullptr, 0);

		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);
	}

	// Secondary.
	{
		uint32_t simArgIndex = EMITTER_SECTION_SECONDARY * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_EXIT;
		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		constants.mSimSection = EMITTER_SECTION_SECONDARY;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
		cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteSimulationPass, 1, gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], 0, nullptr, 0);

		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);
	}

	// Reset staged emitter count. 
	gParticlesPrivate.mActiveEmitterCount -= gParticlesPrivate.mEmittersStagedForExitCount;
	gParticlesPrivate.mEmittersStagedForExitCount = 0;

	SYNC(gParticlesPrivate.pPrimaryEmitterLifeDataBuffer);
	SYNC(gParticlesPrivate.pSecondaryEmitterLifeDataBuffer);
}

void Particles_InitNewEmitters(Cmd* pCmd, uint32_t* pParticleMeshIndexCounts, uint32_t particleMeshCount, const uint32_t frameIndex)
{
	BufferBarrier spriteDataBarriers[1];
	BufferBarrier dispatchArgBarrier;

	SpriteSimulationPushConstants constants = {};

	// INIT

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteInit);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSprite[0]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteSimulation);

	// Primary. 
	{
		constants.mSimSection = EMITTER_SECTION_PRIMARY;

		dispatchArgBarrier = { gParticlesPrivate.pEmitterInitializationArgumentBuffers[EMITTER_SECTION_PRIMARY], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		for (uint32_t emitter = 0; emitter < gParticlesPrivate.mEmittersStagedForInitCount; ++emitter)
		{
			constants.mEmitterId = emitter;

			cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
			cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteSimulationPass, 1, gParticlesPrivate.pEmitterInitializationArgumentBuffers[EMITTER_SECTION_PRIMARY], emitter * sizeof(SpriteComputeArgs), nullptr, 0);
		}

		dispatchArgBarrier = { gParticlesPrivate.pEmitterInitializationArgumentBuffers[EMITTER_SECTION_PRIMARY], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);
	}

	// Secondary.
	{
		constants.mSimSection = EMITTER_SECTION_SECONDARY;

		dispatchArgBarrier = { gParticlesPrivate.pEmitterInitializationArgumentBuffers[EMITTER_SECTION_SECONDARY], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		for (uint32_t emitter = 0; emitter < gParticlesPrivate.mPossibleSecondaryEmitters; ++emitter)
		{
			constants.mEmitterId = emitter;
		
			cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
			cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteSimulationPass, 1, gParticlesPrivate.pEmitterInitializationArgumentBuffers[EMITTER_SECTION_SECONDARY], emitter * sizeof(SpriteComputeArgs), nullptr, 0);
		}

		dispatchArgBarrier = { gParticlesPrivate.pEmitterInitializationArgumentBuffers[EMITTER_SECTION_SECONDARY], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);
	}

	// Reset staged emitter count. 
	gParticlesPrivate.mActiveEmitterCount += gParticlesPrivate.mEmittersStagedForInitCount;
	gParticlesPrivate.mEmittersStagedForInitCount = 0;

	SYNC(gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_PRIMARY]);
	SYNC(gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_SECONDARY]);
	SYNC(gParticlesPrivate.pPrimaryEmitterLifeDataBuffer);
	SYNC(gParticlesPrivate.pSecondaryEmitterLifeDataBuffer);

	// Mesh index counts. 
	{
		BufferUpdateDesc meshIndexCountUpdateDesc = { gParticlesPrivate.pMeshIndexCountBuffer, 0, particleMeshCount * sizeof(uint32_t) };
		beginUpdateResource(&meshIndexCountUpdateDesc);
		uint32_t* pGpuDest = (uint32_t*)meshIndexCountUpdateDesc.pMappedData;
		memcpy(pGpuDest, pParticleMeshIndexCounts, particleMeshCount * sizeof(uint32_t));
		endUpdateResource(&meshIndexCountUpdateDesc, nullptr);
	}
}

void Particles_EmitParticles(Cmd* pCmd, DescriptorSet* pMeshDescriptorSet, const uint32_t frameIndex)
{
	BufferBarrier spriteDataBarriers[1];
	SYNC(gParticlesPrivate.pPrimaryEmitterLifeDataBuffer);
	SYNC(gParticlesPrivate.pSecondaryEmitterLifeDataBuffer);

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteEmit);
	cmdBindDescriptorSet(pCmd, 0, pMeshDescriptorSet);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSprite[0]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteSimulation);

	SpriteSimulationPushConstants constants = {};

	// EMIT

	// Primary.
	{
		BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Emit Primary");

		constants.mSimSection = EMITTER_SECTION_PRIMARY;

		BufferBarrier dispatchArgBarrier;
		dispatchArgBarrier = { gParticlesPrivate.pEmitterEmissionArgumentBuffers[EMITTER_SECTION_PRIMARY], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		for (uint32_t emitter = 0; emitter < gParticlesPrivate.mActiveEmitterCount; ++emitter)
		{
			constants.mEmitterId = emitter;

			cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
			cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteSimulationPass, 1, gParticlesPrivate.pEmitterEmissionArgumentBuffers[EMITTER_SECTION_PRIMARY], emitter * sizeof(SpriteComputeArgs), nullptr, 0);
		}

		dispatchArgBarrier = { gParticlesPrivate.pEmitterEmissionArgumentBuffers[EMITTER_SECTION_PRIMARY], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);
	}

	// Secondary.
	{
		BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Emit Secondary");

		constants.mSimSection = EMITTER_SECTION_SECONDARY;

		BufferBarrier dispatchArgBarrier;
		dispatchArgBarrier = { gParticlesPrivate.pEmitterEmissionArgumentBuffers[EMITTER_SECTION_SECONDARY], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		for (uint32_t emitter = 0; emitter < gParticlesPrivate.mPossibleSecondaryEmitters; ++emitter)
		{
			constants.mEmitterId = emitter;
		
			cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
			cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteSimulationPass, 1, gParticlesPrivate.pEmitterEmissionArgumentBuffers[EMITTER_SECTION_SECONDARY], emitter * sizeof(SpriteComputeArgs), nullptr, 0);
		}

		dispatchArgBarrier = { gParticlesPrivate.pEmitterEmissionArgumentBuffers[EMITTER_SECTION_SECONDARY], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);
	}

	SYNC(gParticlesPrivate.pPrimaryEmitterLifeDataBuffer);
	SYNC(gParticlesPrivate.pSecondaryEmitterLifeDataBuffer);
	SYNC(gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_PRIMARY]);
	SYNC(gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_SECONDARY]);
}

void Particles_ClearDrawLists(Cmd* pCmd, const uint32_t frameIndex)
{
	BufferBarrier spriteDataBarriers[1];

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteClear);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSprite[0]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteSimulation);
	cmdDispatch(pCmd, gParticlesPrivate.mMaxSprites / SPRITE_PAGE_SIZE, 1, 1);

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_TOTAL_COUNT; ++blend)
		{
			uint32_t spriteIndex = section * PARTICLE_BLEND_STATE_TOTAL_COUNT + blend;

			SYNC(gParticlesPrivate.pSpriteAliveDrawListBuffers[spriteIndex]);

			for (uint32_t mesh = 0; mesh < MAX_SPRITE_MESHES; ++mesh)
			{
				uint32_t meshIndex = (section * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES) + (blend * MAX_SPRITE_MESHES) + mesh;

				SYNC(gParticlesPrivate.pSpriteMeshAliveDrawListBuffers[meshIndex]);
			}
		}
	}
}

void Particles_CollideParticles(Cmd* pCmd, const uint32_t frameIndex)
{
	SpriteSimulationPushConstants constants = {};

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteCollision);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSprite[0]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteSimulation);

	BufferBarrier dispatchArgBarrier;

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		uint32_t simArgIndex = section * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_COLLIDE;
		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		constants.mSimSection = section;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
		cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteSimulationPass, 1, gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], 0, nullptr, 0);

		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);
	}
}

void Particles_CollideEmittersRainBlockers(Cmd* pCmd, const uint32_t frameIndex)
{
	SpriteSimulationPushConstants constants = {};

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteRainBlockerCollision);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSprite[0]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteSimulation);

	BufferBarrier dispatchArgBarrier;

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		uint32_t simArgIndex = section * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_COLLIDE_RAIN;
		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		constants.mSimSection = section;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
		cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteSimulationPass, 1, gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], 0, nullptr, 0);

		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);
	}
}

void Particles_UpdateParticles(Cmd* pCmd, const uint32_t frameIndex)
{
	SpriteSimulationPushConstants constants = {};

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteUpdate);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSprite[0]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteSimulation);

	BufferBarrier dispatchArgBarrier;

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		uint32_t simArgIndex = section * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_UPDATE;
		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		constants.mSimSection = section;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
		cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteSimulationPass, 1, gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], 0, nullptr, 0);

		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);
	}
}

void Particles_KillParticles(Cmd* pCmd, const uint32_t frameIndex)
{
	SpriteSimulationPushConstants constants = {};

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteKill);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSprite[0]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteSimulation);

	BufferBarrier dispatchArgBarrier;

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		uint32_t simArgIndex = section * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_KILL;
		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		constants.mSimSection = section;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
		cmdExecuteIndirect(pCmd, gParticlesPrivate.pCmdSignatureSpriteSimulationPass, 1, gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], 0, nullptr, 0);

		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);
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
	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		uint32_t n = RoundUpToPower2(gParticlesPrivate.mPossibleAlphaSpriteParticles[section]);
		if (n < 2)
		{
			continue;
		}

		uint32_t variantCount = gParticlesPrivate.mShaderSortVariantCount;
		uint32_t maxGroupSize = 1 << (variantCount - 1);

		uint32_t spriteList = section * PARTICLE_BLEND_STATE_TOTAL_COUNT + PARTICLE_BLEND_STATE_ALPHA;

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

		BufferBarrier spriteDataBarriers[1];

		cmdBindPipeline(pCmd, gParticlesPrivate.ppPipelineSpriteSort[pipeline]);
		cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSprite[0]);
		cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteSimulation);

		// LOCAL BITONIC MERGE SORT
		SpriteSimulationPushConstants constants = {};
		constants.mSortH = h;
		constants.mSortAlgorithm = SORT_ALG_LOCAL_BMS;
		constants.mListToSort = spriteList;
		constants.mMaxSprites = gParticlesPrivate.mMaxSprites;
		constants.mSimSection = section;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
		cmdDispatch(pCmd, dispatchX, 1, 1);

		h *= 2;

		while (h <= n)
		{
			SYNC(gParticlesPrivate.pSpriteAliveDrawListBuffers[PARTICLE_BLEND_STATE_ALPHA]);

			// BIG FLIP
			constants.mSortH = h;
			constants.mSortAlgorithm = SORT_ALG_BIG_FLIP;
			cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
			cmdDispatch(pCmd, dispatchX, 1, 1);

			for (uint32_t hh = h / 2; hh > 1; hh /= 2)
			{
				if (hh <= (groupThreadCount * 2))
				{
					SYNC(gParticlesPrivate.pSpriteAliveDrawListBuffers[PARTICLE_BLEND_STATE_ALPHA]);

					// LOCAL DISPERSE
					constants.mSortH = hh;
					constants.mSortAlgorithm = SORT_ALG_LOCAL_DISPERSE;
					cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
					cmdDispatch(pCmd, dispatchX, 1, 1);

					break;
				}
				else
				{
					SYNC(gParticlesPrivate.pSpriteAliveDrawListBuffers[PARTICLE_BLEND_STATE_ALPHA]);

					// BIG DISPERSE
					constants.mSortH = hh;
					constants.mSortAlgorithm = SORT_ALG_BIG_DISPERSE;
					cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
					cmdDispatch(pCmd, dispatchX, 1, 1);
				}
			}

			h *= 2;
		}
	}
}

void Particles_SortMeshParticles(Cmd* pCmd, const uint32_t frameIndex)
{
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

			uint32_t meshList = (section * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES) + (PARTICLE_BLEND_STATE_ALPHA * MAX_SPRITE_MESHES) + mesh;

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

			BufferBarrier spriteDataBarriers[1];

			cmdBindPipeline(pCmd, gParticlesPrivate.ppPipelineSpriteSort[pipeline]);
			cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSprite[0]);
			cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteSimulation);

			// LOCAL BITONIC MERGE SORT
			SpriteSimulationPushConstants constants = {};
			constants.mSortH = h;
			constants.mSortAlgorithm = SORT_ALG_LOCAL_BMS;
			constants.mListToSort = meshList;
			constants.mMaxSprites = gParticlesPrivate.mMaxSprites;
			constants.mSimSection = section;
			cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
			cmdDispatch(pCmd, dispatchX, 1, 1);

			h *= 2;

			while (h <= n)
			{
				SYNC(gParticlesPrivate.pSpriteMeshAliveDrawListBuffers[meshList]);

				// BIG FLIP
				constants.mSortH = h;
				constants.mSortAlgorithm = SORT_ALG_BIG_FLIP;
				cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
				cmdDispatch(pCmd, dispatchX, 1, 1);

				for (uint32_t hh = h / 2; hh > 1; hh /= 2)
				{
					if (hh <= (groupThreadCount * 2))
					{
						SYNC(gParticlesPrivate.pSpriteMeshAliveDrawListBuffers[meshList]);

						// LOCAL DISPERSE
						constants.mSortH = hh;
						constants.mSortAlgorithm = SORT_ALG_LOCAL_DISPERSE;
						cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
						cmdDispatch(pCmd, dispatchX, 1, 1);

						break;
					}
					else
					{
						SYNC(gParticlesPrivate.pSpriteMeshAliveDrawListBuffers[meshList]);

						// BIG DISPERSE
						constants.mSortH = hh;
						constants.mSortAlgorithm = SORT_ALG_BIG_DISPERSE;
						cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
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
	SpriteSimulationPushConstants constants = {};

	cmdBindPipeline(pCmd, gParticlesPrivate.pPipelineSpriteFinish);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSprite[0]);
	cmdBindDescriptorSet(pCmd, frameIndex, gParticlesPrivate.pDescriptorSetSpriteSimulation);

	BufferBarrier dispatchArgBarrier;

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		uint32_t simArgIndex = section * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_FINISH;
		uint32_t exitArgIndex = section * PARTICLE_DISPATCH_INDEX_COUNT + PARTICLE_DISPATCH_INDEX_EXIT;

		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);

		constants.mSimSection = section;
		cmdBindPushConstants(pCmd, gParticlesPrivate.pRootSignatureSpriteSimulation, gParticlesPrivate.mSpriteSimulationPushConstantIndex, &constants);
		cmdDispatch(pCmd, 1, 1, 1);

		dispatchArgBarrier = { gParticlesPrivate.pEmitterSimulationArgumentBuffers[simArgIndex], RESOURCE_STATE_INDIRECT_ARGUMENT | RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		cmdResourceBarrier(pCmd, 1, &dispatchArgBarrier, 0, nullptr, 0, nullptr);
	}
}

void Particles_SimulationPass(Cmd* pCmd, DescriptorSet* pMeshDescriptorSet, const uint32_t frameIndex, 
	uint32_t* pParticleMeshIndexCounts, uint32_t particleMeshCount, bool collideRainBlockers, bool preventInitStage)
{
	// Particle simulation barriers. 

	RenderTargetBarrier depthBufferBarrier = { gParticlesPrivate.pDepthBuffer, RESOURCE_STATE_DEPTH_WRITE, RESOURCE_STATE_SHADER_RESOURCE };
	BufferBarrier spriteDataBarriers[20] = {
		{  gParticlesPrivate.pPrimaryEmitterLifeDataBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pPrimaryEmitterEventBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pSecondaryEmitterEventBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pMeshIndexCountBuffer, RESOURCE_STATE_GENERIC_READ, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterPrefabBuffer, RESOURCE_STATE_GENERIC_READ, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pPrimaryEmitterDataBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pSecondaryEmitterDataBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_PRIMARY], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_SECONDARY], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterIdStackBuffers[EMITTER_SECTION_PRIMARY], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterIdStackBuffers[EMITTER_SECTION_SECONDARY], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pSpritePageBlockIdStackBuffers[EMITTER_SECTION_PRIMARY], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pSpritePageBlockIdStackBuffers[EMITTER_SECTION_SECONDARY], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pSpritePageFreeListBuffers[EMITTER_SECTION_PRIMARY], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pSpritePageFreeListBuffers[EMITTER_SECTION_SECONDARY], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterInitStagingBuffer, RESOURCE_STATE_GENERIC_READ, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterUpdateStagingBuffer, RESOURCE_STATE_GENERIC_READ, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pEmitterExitStagingBuffer, RESOURCE_STATE_GENERIC_READ, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pGlobalSimulationDataBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
		{  gParticlesPrivate.pSecondaryEmitterLifeDataBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS },
	};
	cmdResourceBarrier(pCmd, 20, spriteDataBarriers, 0, nullptr, 1, &depthBufferBarrier);

	// Emitter ID barriers. 

	BufferBarrier emitterIdBarriers[EMITTER_SECTION_COUNT * PARTICLE_DISPATCH_INDEX_COUNT];
	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t dispatch = 0; dispatch < PARTICLE_DISPATCH_INDEX_COUNT; ++dispatch)
		{
			uint32_t index = section * PARTICLE_DISPATCH_INDEX_COUNT + dispatch;

			emitterIdBarriers[index] = { gParticlesPrivate.pEmitterIdBuffers[index], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		}
	}
	cmdResourceBarrier(pCmd, EMITTER_SECTION_COUNT * PARTICLE_DISPATCH_INDEX_COUNT, emitterIdBarriers, 0, nullptr, 0, nullptr);

	// Alive list barriers. 

	BufferBarrier aliveListBarriers[EMITTER_SECTION_COUNT * SPRITE_ALIVE_LIST_COUNT];
	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t list = 0; list < SPRITE_ALIVE_LIST_COUNT; ++list)
		{
			uint32_t listIndex = section * SPRITE_ALIVE_LIST_COUNT + list;

			aliveListBarriers[listIndex] = { gParticlesPrivate.pSpriteAliveListBuffers[listIndex], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		}
	}
	cmdResourceBarrier(pCmd, EMITTER_SECTION_COUNT * SPRITE_ALIVE_LIST_COUNT, aliveListBarriers, 0, nullptr, 0, nullptr);

	// Per-section barriers. 

	BufferBarrier deadListBarriers[EMITTER_SECTION_COUNT * 3];
	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		deadListBarriers[0 * EMITTER_SECTION_COUNT + section] = { gParticlesPrivate.pSpriteDeadListBuffers[section], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		deadListBarriers[1 * EMITTER_SECTION_COUNT + section] = { gParticlesPrivate.pCameraDistanceBuffers[section], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		deadListBarriers[2 * EMITTER_SECTION_COUNT + section] = { gParticlesPrivate.pSpriteKillListBuffers[section], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
	}
	cmdResourceBarrier(pCmd, EMITTER_SECTION_COUNT * 3, deadListBarriers, 0, nullptr, 0, nullptr);

	// Sprite draw list barriers. 

	BufferBarrier spriteDrawListBarriers[EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT] = {};
	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_TOTAL_COUNT; ++blend)
		{
			uint32_t spriteIndex = section * PARTICLE_BLEND_STATE_TOTAL_COUNT + blend;

			spriteDrawListBarriers[spriteIndex] = { gParticlesPrivate.pSpriteAliveDrawListBuffers[spriteIndex], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
		}
	}
	cmdResourceBarrier(pCmd, EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT, spriteDrawListBarriers, 0, nullptr, 0, nullptr);

	// Mesh draw list barriers.

	BufferBarrier meshDrawListBarriers[EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES] = {};
	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_TOTAL_COUNT; ++blend)
		{
			for (uint32_t mesh = 0; mesh < MAX_SPRITE_MESHES; ++mesh)
			{
				uint32_t meshIndex = (section * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES) + (blend * MAX_SPRITE_MESHES) + mesh;

				meshDrawListBarriers[meshIndex] = { gParticlesPrivate.pSpriteMeshAliveDrawListBuffers[meshIndex], RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_UNORDERED_ACCESS };
			}
		}
	}
	cmdResourceBarrier(pCmd, EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES, meshDrawListBarriers, 0, nullptr, 0, nullptr);

	// Run simulation. 

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Kickoff Particle Simulation");
	Particles_KickoffSimulation(pCmd, frameIndex, preventInitStage);
	SYNC(gParticlesPrivate.pPrimaryEmitterDataBuffer);
	SYNC(gParticlesPrivate.pSecondaryEmitterDataBuffer);
	SYNC(gParticlesPrivate.pGlobalSimulationDataBuffer);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Exit Dead Emitters");
	Particles_ExitDeadEmitters(pCmd, frameIndex);
	SYNC(gParticlesPrivate.pPrimaryEmitterDataBuffer);
	SYNC(gParticlesPrivate.pSecondaryEmitterDataBuffer);
	SYNC(gParticlesPrivate.pGlobalSimulationDataBuffer);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Initialize New Emitters");
	Particles_InitNewEmitters(pCmd, pParticleMeshIndexCounts, particleMeshCount, frameIndex);
	SYNC(gParticlesPrivate.pPrimaryEmitterDataBuffer);
	SYNC(gParticlesPrivate.pSecondaryEmitterDataBuffer);
	SYNC(gParticlesPrivate.pGlobalSimulationDataBuffer);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Emit Particles");
	Particles_EmitParticles(pCmd, pMeshDescriptorSet, frameIndex);
	SYNC(gParticlesPrivate.pGlobalSimulationDataBuffer);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Clear Draw Lists");
	Particles_ClearDrawLists(pCmd, frameIndex);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Particle Collision");
	SYNC(gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_PRIMARY]);
	SYNC(gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_SECONDARY]);
	Particles_CollideParticles(pCmd, frameIndex);
	SYNC(gParticlesPrivate.pGlobalSimulationDataBuffer);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);
	
	if (collideRainBlockers)
	{
		BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Rain Blocker Collision");
		SYNC(gParticlesPrivate.pPrimaryEmitterLifeDataBuffer);
		SYNC(gParticlesPrivate.pSecondaryEmitterLifeDataBuffer);
		SYNC(gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_PRIMARY]);
		SYNC(gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_SECONDARY]);
		Particles_CollideEmittersRainBlockers(pCmd, frameIndex);
		END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);
	}

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Update Particles");
	SYNC(gParticlesPrivate.pPrimaryEmitterLifeDataBuffer);
	SYNC(gParticlesPrivate.pSecondaryEmitterLifeDataBuffer);
	SYNC(gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_PRIMARY]);
	SYNC(gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_SECONDARY]);
	Particles_UpdateParticles(pCmd, frameIndex);
	SYNC(gParticlesPrivate.pGlobalSimulationDataBuffer);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Kill Particles");
	SYNC(gParticlesPrivate.pPrimaryEmitterLifeDataBuffer);
	SYNC(gParticlesPrivate.pSecondaryEmitterLifeDataBuffer);
	SYNC(gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_PRIMARY]);
	SYNC(gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_SECONDARY]);
	Particles_KillParticles(pCmd, frameIndex);
	SYNC(gParticlesPrivate.pGlobalSimulationDataBuffer);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Sort Particles");
	
	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Sort Sprites");
	SYNC(gParticlesPrivate.pSpriteAliveDrawListBuffers[PARTICLE_BLEND_STATE_ALPHA]);
	Particles_SortSpriteParticles(pCmd, frameIndex);
	SYNC(gParticlesPrivate.pGlobalSimulationDataBuffer);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);
	
	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Sort Meshes");
	for (uint32_t mesh = 0; mesh < MAX_SPRITE_MESHES; ++mesh)
	{
		SYNC(gParticlesPrivate.pSpriteMeshAliveDrawListBuffers[mesh]);
	}
	Particles_SortMeshParticles(pCmd, frameIndex);
	SYNC(gParticlesPrivate.pGlobalSimulationDataBuffer);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);
	
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	BEGIN_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken, "Finish Particle Simulation");
	SYNC(gParticlesPrivate.pPrimaryEmitterLifeDataBuffer);
	SYNC(gParticlesPrivate.pSecondaryEmitterLifeDataBuffer);
	Particles_FinishSimulation(pCmd, frameIndex);
	SYNC(gParticlesPrivate.pGlobalSimulationDataBuffer);
	SYNC(gParticlesPrivate.pPrimaryEmitterEventBuffer);
	SYNC(gParticlesPrivate.pSecondaryEmitterEventBuffer);
	SYNC(gParticlesPrivate.pPrimaryEmitterDataBuffer);
	SYNC(gParticlesPrivate.pSecondaryEmitterDataBuffer);
	SYNC(gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_PRIMARY]);
	SYNC(gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_SECONDARY]);
	END_GPU_TIMESTAMP(pCmd, gParticlesPrivate.mGpuProfileToken);

	// Mesh draw list barriers.

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_TOTAL_COUNT; ++blend)
		{
			for (uint32_t mesh = 0; mesh < MAX_SPRITE_MESHES; ++mesh)
			{
				uint32_t meshIndex = (section * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES) + (blend * MAX_SPRITE_MESHES) + mesh;

				meshDrawListBarriers[meshIndex] = { gParticlesPrivate.pSpriteMeshAliveDrawListBuffers[meshIndex], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
			}
		}
	}
	cmdResourceBarrier(pCmd, EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES, meshDrawListBarriers, 0, nullptr, 0, nullptr);

	// Sprite draw list barriers.

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t blend = 0; blend < PARTICLE_BLEND_STATE_TOTAL_COUNT; ++blend)
		{
			uint32_t spriteIndex = section * PARTICLE_BLEND_STATE_TOTAL_COUNT + blend;

			spriteDrawListBarriers[spriteIndex] = { gParticlesPrivate.pSpriteAliveDrawListBuffers[spriteIndex], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
		}
	}
	cmdResourceBarrier(pCmd, EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT, spriteDrawListBarriers, 0, nullptr, 0, nullptr);

	// Per-section barriers. 

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		deadListBarriers[0 * EMITTER_SECTION_COUNT + section] = { gParticlesPrivate.pSpriteDeadListBuffers[section], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
		deadListBarriers[1 * EMITTER_SECTION_COUNT + section] = { gParticlesPrivate.pCameraDistanceBuffers[section], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
		deadListBarriers[2 * EMITTER_SECTION_COUNT + section] = { gParticlesPrivate.pSpriteKillListBuffers[section], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	}
	cmdResourceBarrier(pCmd, EMITTER_SECTION_COUNT * 3, deadListBarriers, 0, nullptr, 0, nullptr);

	// Alive List barriers.

	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t list = 0; list < SPRITE_ALIVE_LIST_COUNT; ++list)
		{
			uint32_t listIndex = section * SPRITE_ALIVE_LIST_COUNT + list;

			aliveListBarriers[listIndex] = { gParticlesPrivate.pSpriteAliveListBuffers[listIndex], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
		}
	}
	cmdResourceBarrier(pCmd, EMITTER_SECTION_COUNT * SPRITE_ALIVE_LIST_COUNT, aliveListBarriers, 0, nullptr, 0, nullptr);

	// Emitter ID barriers. 
	for (uint32_t section = 0; section < EMITTER_SECTION_COUNT; ++section)
	{
		for (uint32_t dispatch = 0; dispatch < PARTICLE_DISPATCH_INDEX_COUNT; ++dispatch)
		{
			uint32_t index = section * PARTICLE_DISPATCH_INDEX_COUNT + dispatch;

			emitterIdBarriers[index] = { gParticlesPrivate.pEmitterIdBuffers[index], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
		}
	}
	cmdResourceBarrier(pCmd, EMITTER_SECTION_COUNT * PARTICLE_DISPATCH_INDEX_COUNT, emitterIdBarriers, 0, nullptr, 0, nullptr);

	// Particle simulation barriers. 

	depthBufferBarrier = { gParticlesPrivate.pDepthBuffer, RESOURCE_STATE_SHADER_RESOURCE, RESOURCE_STATE_DEPTH_WRITE };
	spriteDataBarriers[0] = { gParticlesPrivate.pPrimaryEmitterLifeDataBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[1] = { gParticlesPrivate.pPrimaryEmitterEventBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[2] = { gParticlesPrivate.pSecondaryEmitterEventBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[3] = { gParticlesPrivate.pMeshIndexCountBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_GENERIC_READ };
	spriteDataBarriers[4] = { gParticlesPrivate.pPrimaryEmitterDataBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[5] = { gParticlesPrivate.pSecondaryEmitterDataBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[6] = { gParticlesPrivate.pEmitterPrefabBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_GENERIC_READ };
	spriteDataBarriers[7] = { gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_PRIMARY], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[8] = { gParticlesPrivate.pSpriteRenderDataBuffers[EMITTER_SECTION_SECONDARY], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[9] = { gParticlesPrivate.pEmitterIdStackBuffers[EMITTER_SECTION_PRIMARY], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[10] = { gParticlesPrivate.pEmitterIdStackBuffers[EMITTER_SECTION_SECONDARY], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[11] = { gParticlesPrivate.pSpritePageBlockIdStackBuffers[EMITTER_SECTION_PRIMARY], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[12] = { gParticlesPrivate.pSpritePageBlockIdStackBuffers[EMITTER_SECTION_SECONDARY], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[13] = { gParticlesPrivate.pSpritePageFreeListBuffers[EMITTER_SECTION_PRIMARY], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[14] = { gParticlesPrivate.pSpritePageFreeListBuffers[EMITTER_SECTION_SECONDARY], RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[15] = { gParticlesPrivate.pEmitterInitStagingBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_GENERIC_READ };
	spriteDataBarriers[16] = { gParticlesPrivate.pEmitterUpdateStagingBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_GENERIC_READ };
	spriteDataBarriers[17] = { gParticlesPrivate.pEmitterExitStagingBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_GENERIC_READ };
	spriteDataBarriers[18] = { gParticlesPrivate.pGlobalSimulationDataBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	spriteDataBarriers[19] = { gParticlesPrivate.pSecondaryEmitterLifeDataBuffer, RESOURCE_STATE_UNORDERED_ACCESS, RESOURCE_STATE_SHADER_RESOURCE };
	cmdResourceBarrier(pCmd, 20, spriteDataBarriers, 0, nullptr, 1, &depthBufferBarrier);
}

void Particles_AddShaders()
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

	ShaderLoadDesc spriteExitDesc = {};
	spriteExitDesc.mStages[0] = { "sprite_exit.comp" };
	addShader(gParticlesPrivate.pRenderer, &spriteExitDesc, &gParticlesPrivate.pShaderSpriteExit);

	ShaderLoadDesc spriteKickoffDesc = {};
	spriteKickoffDesc.mStages[0] = { "sprite_kickoff.comp" };
	addShader(gParticlesPrivate.pRenderer, &spriteKickoffDesc, &gParticlesPrivate.pShaderSpriteKickoff);

	ShaderLoadDesc spriteEmitDesc = {};
	spriteEmitDesc.mStages[0] = { "sprite_emit.comp" };
	addShader(gParticlesPrivate.pRenderer, &spriteEmitDesc, &gParticlesPrivate.pShaderSpriteEmit);

	ShaderLoadDesc spriteClearDesc = {};
	spriteClearDesc.mStages[0] = { "sprite_clear.comp" };
	addShader(gParticlesPrivate.pRenderer, &spriteClearDesc, &gParticlesPrivate.pShaderSpriteClear);

	char shaderName[FS_MAX_PATH] = {};
	const char* waveopsOptimizedShaderSuffix = "";

	// The optimized version uses waveops instructions to select fast paths, we can only load it if the GPU supports it
	if (gParticlesPrivate.pRenderer->pActiveGpuSettings->mWaveOpsSupportFlags & WAVE_OPS_SUPPORT_FLAG_VOTE_BIT)
	{
		LOGF(eINFO, "GPU supports WAVE_OPS_VOTE_BIT, loading optimized particles compute shaders.");
		waveopsOptimizedShaderSuffix = "_optimized";
	}

	snprintf(shaderName, sizeof(shaderName), "sprite_update%s.comp", waveopsOptimizedShaderSuffix);
	ShaderLoadDesc spriteUpdateDesc = {};
	spriteUpdateDesc.mStages[0] = { shaderName };
	addShader(gParticlesPrivate.pRenderer, &spriteUpdateDesc, &gParticlesPrivate.pShaderSpriteUpdate);

	snprintf(shaderName, sizeof(shaderName), "sprite_collision%s.comp", waveopsOptimizedShaderSuffix);
	ShaderLoadDesc spriteCollisionDesc = {};
	spriteCollisionDesc.mStages[0] = { shaderName };
	addShader(gParticlesPrivate.pRenderer, &spriteCollisionDesc, &gParticlesPrivate.pShaderSpriteCollision);

	ShaderLoadDesc spriteCollisionRainBlockerDesc = {};
	spriteCollisionRainBlockerDesc.mStages[0] = { "sprite_collision_rainblocker.comp" };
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
		sprintf(numStr, "_%d", i);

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
		sprintf(numStr, "_%d", i);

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
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteExit);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteKickoff);
	removeShader(gParticlesPrivate.pRenderer, gParticlesPrivate.pShaderSpriteEmit);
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

	Shader* spriteShaders[] = {
		gParticlesPrivate.pShaderSpriteInit,
		gParticlesPrivate.pShaderSpriteExit,
		gParticlesPrivate.pShaderSpriteKickoff,
		gParticlesPrivate.pShaderSpriteEmit,
		gParticlesPrivate.pShaderSpriteClear,
		gParticlesPrivate.pShaderSpriteUpdate,
		gParticlesPrivate.pShaderSpriteCollision,
		gParticlesPrivate.pShaderSpriteKill,
		gParticlesPrivate.pShaderSpriteFinish,
		gParticlesPrivate.pShaderSpriteRainBlockerCollision,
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
	COMPILE_ASSERT(SORT_SHADER_VARIANTS == 11 && "Need to update RootSignature declaration if sort shader variant count changed");

	RootSignatureDesc spriteSimRootDesc = { spriteShaders, sizeof(spriteShaders) / sizeof(*spriteShaders) };
	spriteSimRootDesc.ppStaticSamplerNames = &pSamplerNames[1];
	spriteSimRootDesc.ppStaticSamplers = &gParticlesPrivate.pSamplerPointWrap;
	spriteSimRootDesc.mStaticSamplerCount = 1;
	addRootSignature(gParticlesPrivate.pRenderer, &spriteSimRootDesc, &gParticlesPrivate.pRootSignatureSpriteSimulation);

	gParticlesPrivate.mSpriteSimulationPushConstantIndex = getDescriptorIndexFromName(gParticlesPrivate.pRootSignatureSpriteSimulation, "pushConstants");

	// INDIRECT COMMAND SIGNATURES

	// Simulate.

	uint32_t indirectArgCount = 0;
	IndirectArgumentDescriptor simIndirectArgs[2] = {};
	simIndirectArgs[indirectArgCount++].mType = INDIRECT_DISPATCH;

	CommandSignatureDesc simPassDesc = { gParticlesPrivate.pRootSignatureSpriteSimulation, simIndirectArgs, indirectArgCount };
	addIndirectCommandSignature(gParticlesPrivate.pRenderer, &simPassDesc, &gParticlesPrivate.pCmdSignatureSpriteSimulationPass);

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
	alphaBlendState.mMasks[0] = ALL;
	alphaBlendState.mRenderTargetMask = BLEND_STATE_TARGET_0;
	alphaBlendState.mIndependentBlend = false;

	BlendStateDesc alphaAddState = {};
	alphaAddState.mBlendModes[0] = BM_ADD;
	alphaAddState.mBlendAlphaModes[0] = BM_ADD;
	alphaAddState.mSrcFactors[0] = BC_SRC_ALPHA;
	alphaAddState.mSrcAlphaFactors[0] = BC_ONE;
	alphaAddState.mDstFactors[0] = BC_ONE;
	alphaAddState.mDstAlphaFactors[0] = BC_ONE;
	alphaAddState.mMasks[0] = ALL;
	alphaAddState.mRenderTargetMask = BLEND_STATE_TARGET_0;
	alphaAddState.mIndependentBlend = false;

	BlendStateDesc alphaCutoutState = {};
	alphaCutoutState.mBlendModes[0] = BM_ADD;
	alphaCutoutState.mBlendAlphaModes[0] = BM_ADD;
	alphaCutoutState.mSrcFactors[0] = BC_ONE;
	alphaCutoutState.mSrcAlphaFactors[0] = BC_ONE;
	alphaCutoutState.mDstFactors[0] = BC_ZERO;
	alphaCutoutState.mDstAlphaFactors[0] = BC_ZERO;
	alphaCutoutState.mMasks[0] = ALL;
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
	spriteRenderPipelineSettings = { 0 };
	spriteRenderPipelineSettings.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
	spriteRenderPipelineSettings.mRenderTargetCount = 1;
	spriteRenderPipelineSettings.pDepthState = &depthStateDesc;
	spriteRenderPipelineSettings.pRasterizerState = &rasterizerStateCullNoneDesc;
	spriteRenderPipelineSettings.pRootSignature = gParticlesPrivate.pRootSignatureSpriteRendering;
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
	simPipelineSettings.pRootSignature = gParticlesPrivate.pRootSignatureSpriteSimulation;
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteInit);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteExit;
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteExit);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteKickoff;
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteKickoff);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteEmit;
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteEmit);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteUpdate;
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteUpdate);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteCollision;
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteCollision);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteRainBlockerCollision;
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteRainBlockerCollision);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteClear;
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteClear);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteKill;
	addPipeline(gParticlesPrivate.pRenderer, &pipelineDesc, &gParticlesPrivate.pPipelineSpriteKill);
	simPipelineSettings.pShaderProgram = gParticlesPrivate.pShaderSpriteFinish;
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
	removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteExit);
	removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteKickoff);
	removePipeline(gParticlesPrivate.pRenderer, gParticlesPrivate.pPipelineSpriteEmit);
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

	removeIndirectCommandSignature(gParticlesPrivate.pRenderer, gParticlesPrivate.pCmdSignatureSpriteSimulationPass);
	removeIndirectCommandSignature(gParticlesPrivate.pRenderer, gParticlesPrivate.pCmdSignatureSpriteDrawPass);

	removeRootSignature(gParticlesPrivate.pRenderer, gParticlesPrivate.pRootSignatureSpriteSimulation);
	removeRootSignature(gParticlesPrivate.pRenderer, gParticlesPrivate.pRootSignatureSpriteRendering);
}

void Particles_AddDescriptorSets()
{
	DescriptorSetDesc descriptorSetDesc = { gParticlesPrivate.pRootSignatureSpriteSimulation, DESCRIPTOR_UPDATE_FREQ_NONE, gImageCount };
	addDescriptorSet(gParticlesPrivate.pRenderer, &descriptorSetDesc, &gParticlesPrivate.pDescriptorSetSpriteSimulation);

	descriptorSetDesc = { gParticlesPrivate.pRootSignatureSpriteSimulation, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gImageCount };
	addDescriptorSet(gParticlesPrivate.pRenderer, &descriptorSetDesc, &gParticlesPrivate.pDescriptorSetSprite[0]);

	descriptorSetDesc = { gParticlesPrivate.pRootSignatureSpriteRendering, DESCRIPTOR_UPDATE_FREQ_PER_FRAME, gImageCount };
	addDescriptorSet(gParticlesPrivate.pRenderer, &descriptorSetDesc, &gParticlesPrivate.pDescriptorSetSprite[1]);

	descriptorSetDesc = { gParticlesPrivate.pRootSignatureSpriteRendering, DESCRIPTOR_UPDATE_FREQ_NONE, gImageCount };
	addDescriptorSet(gParticlesPrivate.pRenderer, &descriptorSetDesc, &gParticlesPrivate.pDescriptorSetSpriteRendering);

	descriptorSetDesc = { gParticlesPrivate.pRootSignatureSpriteRendering, DESCRIPTOR_UPDATE_FREQ_PER_DRAW, gImageCount };
	addDescriptorSet(gParticlesPrivate.pRenderer, &descriptorSetDesc, &gParticlesPrivate.pDescriptorSetForceFieldSpriteRendering);

	for (uint32_t i = 0; i < gImageCount; ++i)
	{
		Buffer* emitterData[2] = { gParticlesPrivate.pPrimaryEmitterDataBuffer, gParticlesPrivate.pSecondaryEmitterDataBuffer };
		Buffer* emitterLifeData[2] = { gParticlesPrivate.pPrimaryEmitterLifeDataBuffer, gParticlesPrivate.pSecondaryEmitterLifeDataBuffer };
		Buffer* emitterEventData[2] = { gParticlesPrivate.pPrimaryEmitterEventBuffer, gParticlesPrivate.pSecondaryEmitterEventBuffer };

		DescriptorData params[27] = {};
		params[0].pName = "spriteRenderData";
		params[0].ppBuffers = gParticlesPrivate.pSpriteRenderDataBuffers;
		params[0].mCount = EMITTER_SECTION_COUNT;
		params[1].pName = "emitterData";
		params[1].ppBuffers = emitterData;
		params[1].mCount = EMITTER_SECTION_COUNT;
		params[2].pName = "emitterLifeData";
		params[2].ppBuffers = emitterLifeData;
		params[2].mCount = EMITTER_SECTION_COUNT;
		params[3].pName = "emitterEventData";
		params[3].ppBuffers = emitterEventData;
		params[3].mCount = EMITTER_SECTION_COUNT;
		params[4].pName = "aliveLists";
		params[4].ppBuffers = gParticlesPrivate.pSpriteAliveListBuffers;
		params[4].mCount = EMITTER_SECTION_COUNT * SPRITE_ALIVE_LIST_COUNT;
		params[5].pName = "deadLists";
		params[5].ppBuffers = gParticlesPrivate.pSpriteDeadListBuffers;
		params[5].mCount = EMITTER_SECTION_COUNT;
		params[6].pName = "aliveDrawLists";
		params[6].ppBuffers = gParticlesPrivate.pSpriteAliveDrawListBuffers;
		params[6].mCount = EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT;
		params[7].pName = "meshAliveDrawLists";
		params[7].ppBuffers = gParticlesPrivate.pSpriteMeshAliveDrawListBuffers;
		params[7].mCount = EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES;
		params[8].pName = "spriteIndirectDrawArgBuffers";
		params[8].ppBuffers = gParticlesPrivate.pSpriteIndirectDrawArgumentBuffers;
		params[8].mCount = EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT;
		params[9].pName = "meshIndirectDrawArgBuffers";
		params[9].ppBuffers = gParticlesPrivate.pMeshIndirectDrawArgumentBuffers;
		params[9].mCount = EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES;
		params[10].pName = "cameraDistanceBuffers";
		params[10].ppBuffers = gParticlesPrivate.pCameraDistanceBuffers;
		params[10].mCount = EMITTER_SECTION_COUNT;
		params[11].pName = "meshIndexCountBuffer";
		params[11].ppBuffers = &gParticlesPrivate.pMeshIndexCountBuffer;
		params[12].pName = "depthBuffer";
		params[12].ppTextures = &gParticlesPrivate.pDepthBuffer->pTexture;
		params[13].pName = "globalSimulationData";
		params[13].ppBuffers = &gParticlesPrivate.pGlobalSimulationDataBuffer;
		params[14].pName = "emitterPrefabs";
		params[14].ppBuffers = &gParticlesPrivate.pEmitterPrefabBuffer;
		params[15].pName = "emitterIdData";
		params[15].ppBuffers = gParticlesPrivate.pEmitterIdBuffers;
		params[15].mCount = EMITTER_SECTION_COUNT * PARTICLE_DISPATCH_INDEX_COUNT;
		params[16].pName = "simulationDispatchArgBuffers";
		params[16].ppBuffers = gParticlesPrivate.pEmitterSimulationArgumentBuffers;
		params[16].mCount = EMITTER_SECTION_COUNT * PARTICLE_DISPATCH_INDEX_COUNT;
		params[17].pName = "emissionDispatchArgBuffers";
		params[17].ppBuffers = gParticlesPrivate.pEmitterEmissionArgumentBuffers;
		params[17].mCount = EMITTER_SECTION_COUNT;
		params[18].pName = "emitterIdStacks";
		params[18].ppBuffers = gParticlesPrivate.pEmitterIdStackBuffers;
		params[18].mCount = EMITTER_SECTION_COUNT;
		params[19].pName = "spritePageBlockIdStacks";
		params[19].ppBuffers = gParticlesPrivate.pSpritePageBlockIdStackBuffers;
		params[19].mCount = EMITTER_SECTION_COUNT;
		params[20].pName = "spritePageFreeLists";
		params[20].ppBuffers = gParticlesPrivate.pSpritePageFreeListBuffers;
		params[20].mCount = EMITTER_SECTION_COUNT;
		params[21].pName = "initializationDispatchArgBuffers";
		params[21].ppBuffers = gParticlesPrivate.pEmitterInitializationArgumentBuffers;
		params[21].mCount = EMITTER_SECTION_COUNT;
		params[22].pName = "initStagingBuffer";
		params[22].ppBuffers = &gParticlesPrivate.pEmitterInitStagingBuffer;
		params[23].pName = "updateStagingBuffer";
		params[23].ppBuffers = &gParticlesPrivate.pEmitterUpdateStagingBuffer;
		params[24].pName = "exitStagingBuffer";
		params[24].ppBuffers = &gParticlesPrivate.pEmitterExitStagingBuffer;
		params[25].pName = "rainBlockersBuffer";
		params[25].ppTextures = gParticlesPrivate.pRainBlockerMap ? &gParticlesPrivate.pRainBlockerMap->pTexture : &gParticlesPrivate.pDepthBuffer->pTexture;
		params[26].pName = "killLists";
		params[26].ppBuffers = gParticlesPrivate.pSpriteKillListBuffers;
		params[26].mCount = EMITTER_SECTION_COUNT;
		updateDescriptorSet(gParticlesPrivate.pRenderer, i, gParticlesPrivate.pDescriptorSetSpriteSimulation, 27, params);
	}

	for (uint32_t i = 0; i < gImageCount; ++i)
	{
		Buffer* emitterData[2] = { gParticlesPrivate.pPrimaryEmitterDataBuffer, gParticlesPrivate.pSecondaryEmitterDataBuffer };

		DescriptorData params[8] = {};
		params[0].pName = "spriteRenderData";
		params[0].ppBuffers = gParticlesPrivate.pSpriteRenderDataBuffers;
		params[0].mCount = EMITTER_SECTION_COUNT;
		params[1].pName = "emitterData";
		params[1].ppBuffers = emitterData;
		params[1].mCount = EMITTER_SECTION_COUNT;
		params[2].pName = "aliveDrawLists";
		params[2].ppBuffers = gParticlesPrivate.pSpriteAliveDrawListBuffers;
		params[2].mCount = EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT;
		params[3].pName = "meshAliveDrawLists";
		params[3].ppBuffers = gParticlesPrivate.pSpriteMeshAliveDrawListBuffers;
		params[3].mCount = EMITTER_SECTION_COUNT * PARTICLE_BLEND_STATE_TOTAL_COUNT * MAX_SPRITE_MESHES;
		params[4].pName = "depthBuffer";
		params[4].ppTextures = &gParticlesPrivate.pDepthBuffer->pTexture;
		params[5].pName = "screenTexture";
		params[5].ppTextures = gParticlesPrivate.pScreenRenderTarget ? &gParticlesPrivate.pScreenRenderTarget->pTexture : &gParticlesPrivate.pDepthBuffer->pTexture; //TODO: take previous frame buffer for low end instead;
		params[6].pName = "SpriteConstants";
		params[6].ppBuffers = &gParticlesPrivate.pSpriteConstantBuffer[i];
		params[7].pName = "ParticlePerFrameConstants";
		params[7].ppBuffers = &gParticlesPrivate.pPerFrameUniformConstantsBuffers[i];
		updateDescriptorSet(gParticlesPrivate.pRenderer, i, gParticlesPrivate.pDescriptorSetSpriteRendering, 4, params);
		updateDescriptorSet(gParticlesPrivate.pRenderer, i, gParticlesPrivate.pDescriptorSetForceFieldSpriteRendering, 1, params + 4);
		updateDescriptorSet(gParticlesPrivate.pRenderer, i, gParticlesPrivate.pDescriptorSetSprite[0], 2, params + 6);
		updateDescriptorSet(gParticlesPrivate.pRenderer, i, gParticlesPrivate.pDescriptorSetSprite[1], 2, params + 6);
	}
}

void Particles_RemoveDescriptorSets()
{
	removeDescriptorSet(gParticlesPrivate.pRenderer, gParticlesPrivate.pDescriptorSetSprite[0]);
	removeDescriptorSet(gParticlesPrivate.pRenderer, gParticlesPrivate.pDescriptorSetSprite[1]);
	removeDescriptorSet(gParticlesPrivate.pRenderer, gParticlesPrivate.pDescriptorSetSpriteSimulation);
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
		memcpy(constantData, &gParticlesPrivate.mPerFrameConstants[frameIndex], sizeof(ParticlePerFrameConstants));
		endUpdateResource(&perFrameConstantUpdateDesc, &token);
		waitForToken(&token);
	}

	// Sprite Constants
	{
		BufferUpdateDesc spriteConstantUpdateDesc = { gParticlesPrivate.pSpriteConstantBuffer[frameIndex], 0, sizeof(SpriteConstantData) };
		beginUpdateResource(&spriteConstantUpdateDesc);
		SpriteConstantData* constantData = (SpriteConstantData*)spriteConstantUpdateDesc.pMappedData;
		memcpy(constantData, &gParticlesPrivate.mSpriteConstants[frameIndex], sizeof(SpriteConstantData));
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
		memcpy(pGpuDest, gParticlesPrivate.pEmitterPrefabs, prefabCount * sizeof(EmitterData));
		endUpdateResource(&prefabUpdateDesc, &token);
	}

	// Emitter Initialization Staging.
	uint32_t toStageCountInit = gParticlesPrivate.mEmittersToStageForInitCount;
	if (!preventInitStage && toStageCountInit > 0)
	{
		BufferUpdateDesc stagingInitDesc = { gParticlesPrivate.pEmitterInitStagingBuffer, 0, toStageCountInit * sizeof(EmitterData) };
		beginUpdateResource(&stagingInitDesc);
		EmitterData* pGpuDest = (EmitterData*)stagingInitDesc.pMappedData;
		memcpy(pGpuDest, gParticlesPrivate.pEmittersStagedForInit, toStageCountInit * sizeof(EmitterData));
		endUpdateResource(&stagingInitDesc, &token);
	}

	// Emitter Update Staging.
	uint32_t toStageCountUpdate = gParticlesPrivate.mEmittersStagedForUpdateCount;
	if (toStageCountUpdate)
	{
		BufferUpdateDesc stagingUpdateDesc = { gParticlesPrivate.pEmitterUpdateStagingBuffer, 0, toStageCountUpdate * sizeof(EmitterData) };
		beginUpdateResource(&stagingUpdateDesc);
		EmitterData* pGpuDest = (EmitterData*)stagingUpdateDesc.pMappedData;
		memcpy(pGpuDest, gParticlesPrivate.pEmittersStagedForUpdate, toStageCountUpdate * sizeof(EmitterData));
		endUpdateResource(&stagingUpdateDesc, &token);
	}

	// Emitter Exit Staging.
	uint32_t toStageCountExit = gParticlesPrivate.mEmittersToStageForExitCount;
	if (toStageCountExit)
	{
		BufferUpdateDesc stagingExitDesc = { gParticlesPrivate.pEmitterExitStagingBuffer, 0, toStageCountExit * sizeof(uint32_t) };
		beginUpdateResource(&stagingExitDesc);
		uint32_t* pGpuDest = (uint32_t*)stagingExitDesc.pMappedData;
		memcpy(pGpuDest, gParticlesPrivate.pEmittersStagedForExit, toStageCountExit * sizeof(uint32_t));
		endUpdateResource(&stagingExitDesc, &token);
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
		Particles_AddShaders();
		Particles_AddRootSignatures();
	}

	Particles_AddDescriptorSets();

	// Return root sigs to allow users to make their own resource descriptor sets. 
	pDesc->pRenderingRootSignature = gParticlesPrivate.pRootSignatureSpriteRendering;
	pDesc->pSimulationRootSignature = gParticlesPrivate.pRootSignatureSpriteSimulation;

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
	memcpy(perFrameConstants, pDesc->pFrameConstants, sizeof(ParticlePerFrameConstants));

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
	memcpy(&gParticlesPrivate.pEmitterPrefabs[prefabID], pPrefabData, sizeof(EmitterData));

	return prefabID;
}

void addParticleSystemEmitter(EmitterData* pEmitterData, uint64_t emitterEntity)
{
	MutexLock lock(gParticlesPrivate.mMutex);

	// Populate the new emitter's data.
	ASSERT(gParticlesPrivate.mEmittersToStageForInitCount < MAX_NEW_EMITTERS_PER_FRAME);
	EmitterData* newEmitter = &gParticlesPrivate.pEmittersStagedForInit[gParticlesPrivate.mEmittersToStageForInitCount];
	memcpy(newEmitter, pEmitterData, sizeof(EmitterData));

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
	memcpy(&gParticlesPrivate.pEmittersStagedForUpdate[updateIndex], pUpdatedData, sizeof(EmitterData));
}

FORGE_API void assignTextureToEmitterStagedForInit(uint64_t emitterEntity, uint32_t textureID)
{
	MutexLock lock(gParticlesPrivate.mMutex);

	uint32_t stagedIndex = hmget(gParticlesPrivate.pEmitterEntityToStageInitMap, emitterEntity);
	gParticlesPrivate.pEmittersStagedForInit[stagedIndex].mTextureID = textureID;
}
