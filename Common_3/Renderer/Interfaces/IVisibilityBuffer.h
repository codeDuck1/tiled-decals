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

typedef struct Renderer Renderer;
typedef struct Pipeline Pipeline;
typedef struct DescriptorSet DescriptorSet;
typedef struct Cmd Cmd;
typedef struct IndirectDrawIndexArguments IndirectDrawIndexArguments;

typedef struct Buffer Buffer;

typedef enum FilterContainerType
{
	FILTER_CONTAINER_TYPE_CLUSTER, // Clusters will be generated for this container type, which are able to be culled before triangle filter pass
	FILTER_CONTAINER_TYPE_LIST,
} FilterContainerType;

typedef struct Cluster Cluster;

typedef struct FilterContainer
{
	FilterContainerType mType;
	uint32_t mGeometrySet;
	uint32_t mMeshIndex;
	uint32_t mInstanceIndex;
	uint32_t mFilterBatchCount;
	uint32_t mTriangleCount;
	Cluster* pClusters;  // if valid points to an array of exactly mFilterBatchCount elements

} FilterContainer;

typedef struct FilterContainerDescriptor
{
	FilterContainerType mType;
	uint32_t mMeshIndex;
	uint32_t mIndexCount;
	uint32_t mGeometrySet;

	uint32_t mBaseIndex;
	uint32_t mInstanceIndex;

	// Required data for FILTER_CONTAINER_TYPE_CLUSTER used for generating clusters
	const float3* pPositions;
	const uint32_t* pIndices;
	bool mIsTwoSided;

} FilterContainerDescriptor;

FORGE_RENDERER_API void addVBFilterContainer(FilterContainerDescriptor* pDesc, FilterContainer** ppContainer);
FORGE_RENDERER_API void removeVBFilterContainer(FilterContainer* pContainer);

// Visibility buffer
typedef struct VisibilityBuffer
{
	Buffer** ppUncompactedDrawArgumentsBuffer;
	Buffer** ppFilteredIndirectDrawArgumentsBuffers;
	Buffer** ppFilteredIndexBuffer;
	Buffer** ppIndirectDataIndexBuffer;
} VisibilityBuffer;

typedef struct VisibilityBufferDesc
{
	// Number of images for double/triple buffering.
	// This is used to allocate buffers for data comming from the CPU.
	uint32_t mNumFrames;

	// If the app uses async compute for triangle filtering this should be the same as mNumFrames.
	// If the app doesn't use async compute, this should be 1 and TriangleFilteringPassDesc::mBufferIndex musht be always 0.
	// This is used to allocate GPU only buffers for data we genenrate on the GPU for Triangle Filtering and Batch Compaction stages.
	uint32_t mNumBuffers;

	uint32_t mIndirectElementCount;
	uint32_t mDrawArgCount;
	uint32_t mIndexCount;

	uint32_t mMaxDrawsIndirect;
	uint32_t mMaxPrimitivesPerDrawIndirect;
	uint32_t mFilterBatchCount;  // Set as FILTER_BATCH_COUNT, defines the limit to the amount of triangle batches we can process on the GPU
	uint32_t mFilterBatchSize; // Set as FILTER_BATCH_SIZE, this should be equal to the amount of triangles that will be processed in parallel by the triangle filter shader

	uint32_t mNumGeometrySets;
	uint32_t mNumViews;

} VisibilityBufferDesc;

FORGE_RENDERER_API  bool initVisibilityBuffer(Renderer* pRenderer, const VisibilityBufferDesc* pDesc, VisibilityBuffer** ppVisibilityBuffer);
FORGE_RENDERER_API  void exitVisibilityBuffer(VisibilityBuffer* pVisibilityBuffer);

// TODO: reduce required items
typedef struct TriangleFilteringPassDesc
{
	uint32_t mNumContainers;
	FilterContainer** ppFilterContainers;
	bool mCullClusters;
	uint32_t mNumCullingViewports;
	vec3* pViewportObjectSpace;

	Pipeline* pPipelineClearBuffers;
	Pipeline* pPipelineTriangleFiltering;
	Pipeline* pPipelineBatchCompaction;

	DescriptorSet* pDescriptorSetTriangleFiltering;
	DescriptorSet* pDescriptorSetTriangleFilteringPerFrame;
	DescriptorSet* pDescriptorSetClearBuffers;
	DescriptorSet* pDescriptorSetBatchCompaction;

	uint64_t mGpuProfileToken;
	uint32_t mClearThreadCount;

	uint32_t mFrameIndex;
	uint32_t mBuffersIndex; // See comment in VisibilityBufferDesc::mNumBuffers

} TriangleFilteringPassDesc;

typedef struct FilteringStats
{
	uint32_t mTotalBatches;
	uint32_t mCulledBatches;
	uint32_t mDrawCount;
} FilterPassStats;

FORGE_RENDERER_API  FilteringStats cmdVisibilityBufferTriangleFilteringPass(VisibilityBuffer* pVisibilityBuffer, Cmd* pCmd, TriangleFilteringPassDesc* pDesc);
