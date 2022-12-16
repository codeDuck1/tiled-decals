#pragma once

#include "../../Application/Config.h"
#include "../../Utilities/Math/MathTypes.h"

typedef struct Renderer Renderer;
typedef struct PipelineCache PipelineCache;
typedef struct Pipeline Pipeline;
typedef struct DescriptorSet DescriptorSet;
typedef struct Queue Queue;
typedef struct Cmd Cmd;
typedef struct CmdPool CmdPool;
typedef struct CommandSignature CommandSignature;
typedef struct RenderTarget RenderTarget;
typedef struct IndirectDrawIndexArguments IndirectDrawIndexArguments;

typedef struct Texture Texture;
typedef struct Buffer Buffer;
typedef struct GPURingBuffer GPURingBuffer;

typedef struct FilterBatchData FilterBatchData;

// Clusters
typedef struct Cluster Cluster;
typedef struct ClusterCompact ClusterCompact;
typedef struct ClusterContainer
{
	uint32_t        mClusterCount;
	uint32_t		mGeometrySet;
	ClusterCompact* clusterCompacts;
	Cluster*        clusters;
} ClusterContainer;

typedef struct FilterBatchChunk
{
	uint32_t mCurrentBatchCount;
	uint32_t mCurrentDrawCallCount;
} FilterBatchChunk;

FORGE_API void addClusterToBatchChunk(const ClusterCompact* cluster, uint32_t batchStart, uint32_t accumDrawCount, uint32_t accumNumTriangles, uint32_t meshIndex,
	FilterBatchChunk* batchChunk, FilterBatchData* batches, uint32_t geometrySet);

FORGE_API bool cullCluster(const Cluster* cluster, vec3* pViewPositions, uint32_t numViews);

typedef struct CreateClusterDescriptor
{
	float3* pPositions;
	uint32_t* pIndices;
	IndirectDrawIndexArguments* pDraw;
	uint32_t mClusterSize; // Set as CLUSTER_SIZE, this should be equal to the amount of triangles that will be processed in parallel by the triangle filter shader
	bool isTwoSided;
} CreateClusterDescriptor;

FORGE_API void createClusters(ClusterContainer* pMesh, CreateClusterDescriptor* pDesc);
FORGE_API void destroyClusters(ClusterContainer* pMesh);

// Visibility buffer

typedef struct VisibilityBufferCullDesc
{
	FilterBatchChunk* pFilterBatchChunks;

	Pipeline* pPipelineTriangleFiltering;
	DescriptorSet* pDescriptorSetFilterTriangles;

	Buffer* pFilterBatchDataBuffer;
	uint32_t mNumFilterBatchChunks;

	uint64_t mGpuProfileToken;

} VisibilityBufferCullDesc;

typedef struct VisibilityBuffer
{
	Buffer** ppUncompactedDrawArgumentsBuffer;
	Buffer** ppFilteredIndirectDrawArgumentsBuffers;
	Buffer** ppFilteredIndexBuffer;
	Buffer** ppIndirectDataIndexBuffer;
} VisibilityBuffer;

typedef struct VisibilityBufferDesc
{
	uint32_t mNumBuffers; // Number of buffers requested based on image count

	uint32_t mIndirectElementCount;
	uint32_t mDrawArgCount;
	uint32_t mIndexCount;

	uint32_t mMaxDrawsIndirect;
	uint32_t mBatchCount;
	uint32_t mMaxPrimitivesPerDrawIndirect;
	uint32_t mClusterSize;

	uint32_t mNumGeometrySets;
	uint32_t mNumViews;

} VisibilityBufferDesc;

FORGE_API bool initVisibilityBuffer(Renderer* pRenderer, const VisibilityBufferDesc* pDesc, VisibilityBuffer** ppVisibilityBuffer);
FORGE_API void exitVisibilityBuffer(VisibilityBuffer* pVisibilityBuffer);

// TODO: reduce required items
typedef struct TriangleFilteringPassDesc
{
	uint32_t mNumClusterGroups;
	ClusterContainer* pClusterGroups;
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
	uint32_t mFrameIndex;
	uint32_t mClearThreadCount;

} TriangleFilteringPassDesc;

typedef struct FilteringStats
{
	uint32_t mTotalClusters;
	uint32_t mCulledClusters;
	uint32_t mDrawCount;
} FilterPassStats;

FORGE_API FilteringStats cmdVisibilityBufferTriangleFilteringPass(VisibilityBuffer* pVisibilityBuffer, Cmd* pCmd, TriangleFilteringPassDesc* pDesc);
