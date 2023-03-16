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

#pragma once

#include "../../Application/Config.h"
#include "../../Utilities/Math/MathTypes.h"

#define NO_FSL_DEFINITIONS
#include "../ParticleSystem/Shaders/particle_defs.h.fsl"

typedef struct Renderer Renderer;
typedef struct Pipeline Pipeline;
typedef struct DescriptorSet DescriptorSet;
typedef struct Cmd Cmd;

typedef struct Geometry Geometry;

typedef struct RootSignature RootSignature;
typedef struct RenderTarget RenderTarget; 

typedef uint64_t ProfileToken;

typedef enum ParticleSystemQualitySetting
{
	PS_QUALITY_LOW = 0,
	PS_QUALITY_MEDIUM,
	PS_QUALITY_HIGH,
	PS_QUALITY_ULTRA,

} ParticleSystemQualitySetting;

typedef struct ParticleSystemInitDesc
{
	Renderer* pRenderer = nullptr; 

} ParticleSystemInitDesc;

typedef struct ParticleSystemLoadDesc
{
	RootSignature* pRenderingRootSignature = nullptr;
	RootSignature* pSimulationRootSignature = nullptr;

	RenderTarget* pDepthBuffer = nullptr;
	RenderTarget* pRainBlockerMap = nullptr;
	RenderTarget* pScreenRenderTarget = nullptr;
	
	int32_t mSwapWidth = 0;
	int32_t mSwapHeight = 0;

	uint32_t mSwapColorFormat = 0;
	uint32_t mDepthFormat = 0;
	uint32_t mColorSampleQuality = 0;

	ParticleSystemQualitySetting mQuality = ParticleSystemQualitySetting::PS_QUALITY_LOW;

	bool mUseRhCoords = false;
} ParticleSystemLoadDesc;

typedef struct ParticleSystemUpdateDesc
{
	ParticlePerFrameConstants* pFrameConstants = nullptr;

	float3   mViewOrigin = {};
	uint32_t mFrameIndex = 0;

	bool     mPreventInitStage = false;
} ParticleSystemUpdateDesc;

typedef struct ParticleSystemSimulateDesc
{
	DescriptorSet* pMeshDescriptorSet = nullptr;

	uint32_t*      pParticleMeshIndexCounts = nullptr;
	uint32_t       mParticleMeshCount = 0;

	uint32_t       mFrameIndex = 0;
	ProfileToken   mProfileToken = {};
				  
	bool           mRainBlockerCollision = false; 
	bool           mPreventInitStage = false;

} ParticleSystemSimulateDesc;

typedef struct ParticleSystemDrawDesc
{
	RenderTarget*  pRenderTarget = nullptr; 
	DescriptorSet* pTextureDescriptorSet = nullptr;

	Geometry**     ppParticleMeshes = nullptr;
	uint32_t       mParticleMeshCount = 0; 

	uint32_t       mFrameIndex = 0; 
	ProfileToken   mProfileToken = {};

	bool           mDrawForceField = false;
} ParticleSystemDrawDesc;

FORGE_RENDERER_API bool initParticleSystem(ParticleSystemInitDesc* pDesc, bool isResetting = false);

FORGE_RENDERER_API void exitParticleSystem(bool isResetting = false);

FORGE_RENDERER_API bool loadParticleSystem(ParticleSystemLoadDesc* pDesc, const ReloadDesc* pReload);

FORGE_RENDERER_API void unloadParticleSystem(const ReloadDesc* pReload);

FORGE_RENDERER_API void updateParticleSystem(float deltaTime);

FORGE_RENDERER_API void updateParticleSystemUniformBuffers(ParticleSystemUpdateDesc* pDesc);

FORGE_RENDERER_API void cmdSimulateParticleSystem(Cmd* pCmd, ParticleSystemSimulateDesc* pDesc);

FORGE_RENDERER_API void cmdDrawParticleSystem(Cmd* pCmd, ParticleSystemDrawDesc* pDesc);

FORGE_RENDERER_API uint32_t registerParticleSystemEmitterPrefab(EmitterData* pPrefabData);

FORGE_RENDERER_API void addParticleSystemEmitter(EmitterData* pEmitterData, uint64_t emitterEntity);

FORGE_RENDERER_API void addParticleSystemEmitterFromPrefab(uint32_t prefabID, uint64_t emitterEntity);

FORGE_RENDERER_API void removeParticleSystemEmitter(uint64_t emitterEntity);

FORGE_RENDERER_API void updateParticleSystemEmitter(EmitterData* pUpdatedData, uint64_t emitterEntity);

FORGE_RENDERER_API void updateParticleSystemEmitterPrefab(EmitterData* pUpdatedData, uint32_t prefabID);