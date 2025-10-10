/*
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

#include "../ResourceLoader/Interfaces/IResourceLoader.h"
#include "Interfaces/IStreaming.h"
#include "../../Utilities/ThirdParty/OpenSource/Nothings/stb_ds.h"

typedef struct StreamingZone
{ //-V802
    vec3             mMin;
    vec3             mMax;
    vec3             mCenter;
    TextureID        colorTexID;
    TextureLoadDesc* pColorLoadDesc;
    TextureID        normTexID;
    TextureLoadDesc* pNormLoadDesc;
    TextureID        specTexID;
    TextureLoadDesc* pSpecTexLoadDesc;
    uint32_t         mLastLoaded;
} StreamingZone;

typedef struct RemovalRequest
{
    uint32_t  delay;
    TextureID texID;
    Texture*  pTexture;
} RemovalRequest;

typedef struct LoadRequest
{
    TextureID texID;
    uint32_t  orderedIndex;
    SyncToken loadToken;
} LoadRequest;

typedef struct Streamer
{
    StreamingZone* pZones;
    uint32_t       mZonesCount;
    uint32_t       mTotalTextureCount;
    uint32_t       mLiveCount;
    uint32_t       mLiveCountMax;
    int            mLastLoadedIndex;
    Mutex          mMutex;

    StreamingSystemState mState;

    uint8_t*   pTextureReferenceCount;
    Texture**  ppAllTextures;
    Texture**  ppOrderedTextures;
    HeapChunk* pAllocations;
    bool*      pTexLoadedForMesh;

    uint32_t        mRemovalDelay;
    RemovalRequest* pRemovalQueue;

    LoadRequest* pLoadRequestQueue;

    // default 1x1 textures that are used when textures are not loaded
    Texture* pDefaultTexture;

    ResourceHeap*  pTexturesHeap;
    HeapAllocator* pTexturesHeapAllocator;
    Buffer*        pDebugDrawVertexBuffer;

    Renderer* pRenderer;
    uint32_t  mUpdateCount;
} Streamer;

FORGE_RENDERER_API void addStreamer(const Package* desc, Streamer** ppStreamer);
FORGE_RENDERER_API void removeStreamer(Streamer* pStreamer);
void                    processRemovals();

#define STREAMING_MAX_FREE_BLOCKS 1024
Streamer* gStreamer = NULL;

void prepareStreamingDebugVertexBuffer()
{
    SyncToken token = {};
    uint32_t  debugVertexDataSize = gStreamer->mZonesCount * 12 * 2 * sizeof(float3);

    float3* linesVertexData = (float3*)tf_calloc(1, debugVertexDataSize);

    float3* currVertex = linesVertexData;

    for (uint32_t i = 0; i < gStreamer->mZonesCount; i++)
    {
        StreamingZone* zone = gStreamer->pZones + i;

        // the 8 extreme bounds..
        vec3 LeftBottomBack(zone->mMin.x, zone->mMin.y, zone->mMin.z);
        vec3 RightBottomBack(zone->mMax.x, zone->mMin.y, zone->mMin.z);

        vec3 LeftTopBack(zone->mMin.x, zone->mMax.y, zone->mMin.z);
        vec3 RightTopBack(zone->mMax.x, zone->mMax.y, zone->mMin.z);

        vec3 LeftBottomFront(zone->mMin.x, zone->mMin.y, zone->mMax.z);
        vec3 RightBottomFront(zone->mMax.x, zone->mMin.y, zone->mMax.z);

        vec3 LeftTopFront(zone->mMin.x, zone->mMax.y, zone->mMax.z);
        vec3 RightTopFront(zone->mMax.x, zone->mMax.y, zone->mMax.z);

        // top 4 lines
        currVertex->x = LeftTopBack.x;
        currVertex->y = LeftTopBack.y;
        currVertex->z = LeftTopBack.z;
        currVertex++;
        currVertex->x = RightTopBack.x;
        currVertex->y = RightTopBack.y;
        currVertex->z = RightTopBack.z;
        currVertex++;

        currVertex->x = RightTopBack.x;
        currVertex->y = RightTopBack.y;
        currVertex->z = RightTopBack.z;
        currVertex++;
        currVertex->x = RightTopFront.x;
        currVertex->y = RightTopFront.y;
        currVertex->z = RightTopFront.z;
        currVertex++;

        currVertex->x = RightTopFront.x;
        currVertex->y = RightTopFront.y;
        currVertex->z = RightTopFront.z;
        currVertex++;
        currVertex->x = LeftTopFront.x;
        currVertex->y = LeftTopFront.y;
        currVertex->z = LeftTopFront.z;
        currVertex++;

        currVertex->x = LeftTopFront.x;
        currVertex->y = LeftTopFront.y;
        currVertex->z = LeftTopFront.z;
        currVertex++;
        currVertex->x = LeftTopBack.x;
        currVertex->y = LeftTopBack.y;
        currVertex->z = LeftTopBack.z;
        currVertex++;

        // bottom 4 lines
        currVertex->x = LeftBottomBack.x;
        currVertex->y = LeftBottomBack.y;
        currVertex->z = LeftBottomBack.z;
        currVertex++;
        currVertex->x = RightBottomBack.x;
        currVertex->y = RightBottomBack.y;
        currVertex->z = RightBottomBack.z;
        currVertex++;

        currVertex->x = RightBottomBack.x;
        currVertex->y = RightBottomBack.y;
        currVertex->z = RightBottomBack.z;
        currVertex++;
        currVertex->x = RightBottomFront.x;
        currVertex->y = RightBottomFront.y;
        currVertex->z = RightBottomFront.z;
        currVertex++;

        currVertex->x = RightBottomFront.x;
        currVertex->y = RightBottomFront.y;
        currVertex->z = RightBottomFront.z;
        currVertex++;
        currVertex->x = LeftBottomFront.x;
        currVertex->y = LeftBottomFront.y;
        currVertex->z = LeftBottomFront.z;
        currVertex++;

        currVertex->x = LeftBottomFront.x;
        currVertex->y = LeftBottomFront.y;
        currVertex->z = LeftBottomFront.z;
        currVertex++;
        currVertex->x = LeftBottomBack.x;
        currVertex->y = LeftBottomBack.y;
        currVertex->z = LeftBottomBack.z;
        currVertex++;

        // 4 vertical lines going from top to bottom
        currVertex->x = LeftBottomBack.x;
        currVertex->y = LeftBottomBack.y;
        currVertex->z = LeftBottomBack.z;
        currVertex++;
        currVertex->x = LeftTopBack.x;
        currVertex->y = LeftTopBack.y;
        currVertex->z = LeftTopBack.z;
        currVertex++;

        currVertex->x = RightBottomBack.x;
        currVertex->y = RightBottomBack.y;
        currVertex->z = RightBottomBack.z;
        currVertex++;
        currVertex->x = RightTopBack.x;
        currVertex->y = RightTopBack.y;
        currVertex->z = RightTopBack.z;
        currVertex++;

        currVertex->x = RightBottomFront.x;
        currVertex->y = RightBottomFront.y;
        currVertex->z = RightBottomFront.z;
        currVertex++;
        currVertex->x = RightTopFront.x;
        currVertex->y = RightTopFront.y;
        currVertex->z = RightTopFront.z;
        currVertex++;

        currVertex->x = LeftBottomFront.x;
        currVertex->y = LeftBottomFront.y;
        currVertex->z = LeftBottomFront.z;
        currVertex++;
        currVertex->x = LeftTopFront.x;
        currVertex->y = LeftTopFront.y;
        currVertex->z = LeftTopFront.z;
        currVertex++;
    }

    uint64_t       debugDrawDataSize = debugVertexDataSize;
    BufferLoadDesc lineVbDesc = {};
    lineVbDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_VERTEX_BUFFER;
    lineVbDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
    lineVbDesc.mDesc.mSize = debugDrawDataSize;
    lineVbDesc.pData = linesVertexData;
    lineVbDesc.ppBuffer = &gStreamer->pDebugDrawVertexBuffer;
    addResource(&lineVbDesc, &token);

    waitForToken(&token);
    tf_free(linesVertexData);
}

void prepareStreamingDefaultTextures()
{
    TextureDesc textureDesc = {};
    textureDesc.mArraySize = 1;
    textureDesc.mMipLevels = 1;
    textureDesc.mWidth = 1;
    textureDesc.mHeight = 1;
    textureDesc.mDepth = 1;
    textureDesc.mFormat = TinyImageFormat_R8G8B8A8_UNORM;
    textureDesc.mStartState = RESOURCE_STATE_COMMON;
    textureDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;
    textureDesc.mSampleCount = SAMPLE_COUNT_1;
    textureDesc.mFlags = TEXTURE_CREATION_FLAG_FORCE_2D;
    SyncToken       token = {};
    uint32_t        grayRGBA = 0xff808080;
    uint32_t*       pDestPixel = NULL;
    TextureLoadDesc desc = {};
    desc.pDesc = &textureDesc;
    desc.ppTexture = &gStreamer->pDefaultTexture;
    addResource(&desc, &token);
    TextureUpdateDesc updateDesc = { gStreamer->pDefaultTexture, 0, 1, 0, 1, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
    beginUpdateResource(&updateDesc);
    pDestPixel = (uint32_t*)updateDesc.getSubresourceUpdateDesc(0, 0).pMappedData;
    *pDestPixel = grayRGBA;
    endUpdateResource(&updateDesc);
    waitForToken(&token);
}

void initStreamingInterface(StreamingDesc* pDesc)
{
    gStreamer->mLiveCountMax = pDesc->mLiveCountMax;
    gStreamer->ppAllTextures = (Texture**)tf_calloc(gStreamer->mLiveCountMax, sizeof(Texture*));
    gStreamer->mTotalTextureCount = pDesc->mTotalTextureCount;
    gStreamer->ppOrderedTextures = (Texture**)tf_calloc(gStreamer->mTotalTextureCount, sizeof(Texture*));
    gStreamer->pRenderer = pDesc->pRenderer;
    gStreamer->pRemovalQueue = NULL;
    gStreamer->pLoadRequestQueue = NULL;
    gStreamer->mRemovalDelay = pDesc->mRemovalDelay;
    gStreamer->mLiveCount = 0;

    prepareStreamingDefaultTextures();
    prepareStreamingDebugVertexBuffer();

    for (uint32_t index = 0; index < gStreamer->mTotalTextureCount; index++)
    {
        gStreamer->ppOrderedTextures[index] = gStreamer->pDefaultTexture;
    }

    // create the VRAM heap for textures
    ResourceHeapDesc heapDesc = {};
    heapDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
    heapDesc.mDescriptors = DESCRIPTOR_TYPE_TEXTURE;

    // TODO: investigate these flags
#ifdef DIRECT3D12
#ifdef XBOXONE
    heapDesc.mFlags = RESOURCE_HEAP_FLAG_ALLOW_ALL_BUFFERS_AND_TEXTURES;
#else
    heapDesc.mFlags = RESOURCE_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES;
#endif
#else
    heapDesc.mFlags = RESOURCE_HEAP_FLAG_ALLOW_ALL_BUFFERS_AND_TEXTURES;
#endif

#ifdef METAL
    heapDesc.mAlignment = 256 * 1024; // align to 256 k
#else
    heapDesc.mAlignment = 64 * 1024; // align to 64 k
#endif
    heapDesc.mSize = pDesc->mTexturesHeapSize;
    heapDesc.pName = "Streaming textures heap";
    addResourceHeap(gStreamer->pRenderer, &heapDesc, &gStreamer->pTexturesHeap);

    HeapAllocatorDesc heapAllocatorDesc = {};
    heapAllocatorDesc.mSize = pDesc->mTexturesHeapSize;
    heapAllocatorDesc.mMaxChunksCount = STREAMING_MAX_FREE_BLOCKS;
    heapAllocatorDesc.mAlignement = heapDesc.mAlignment;

    addHeapAllocator(&heapAllocatorDesc, &gStreamer->pTexturesHeapAllocator);
}

void exitStreamingInterface()
{
    while (arrlenu(gStreamer->pRemovalQueue) > 0)
    {
        processRemovals();
    }
    removeHeapAllocator(gStreamer->pTexturesHeapAllocator);
    removeResourceHeap(gStreamer->pRenderer, gStreamer->pTexturesHeap);
    for (uint32_t i = 0; i < gStreamer->mZonesCount; i++)
    {
        StreamingZone* currZone = gStreamer->pZones + i;
        if (gStreamer->pTextureReferenceCount[currZone->colorTexID] > 0)
        {
            if (currZone->colorTexID != TEX_IDX_INVALID)
            {
                if (gStreamer->ppAllTextures[currZone->colorTexID])
                {
                    removeResource(gStreamer->ppAllTextures[currZone->colorTexID]);
                    gStreamer->pTextureReferenceCount[currZone->colorTexID] = 0;
                }
            }
        }
        if (gStreamer->pTextureReferenceCount[currZone->normTexID] > 0)
        {
            if (currZone->normTexID != TEX_IDX_INVALID)
            {
                if (gStreamer->ppAllTextures[currZone->normTexID])
                {
                    removeResource(gStreamer->ppAllTextures[currZone->normTexID]);
                    gStreamer->pTextureReferenceCount[currZone->normTexID] = 0;
                }
            }
        }
        if (gStreamer->pTextureReferenceCount[currZone->specTexID] > 0)
        {
            if (currZone->specTexID != TEX_IDX_INVALID)
            {
                if (gStreamer->ppAllTextures[currZone->specTexID])
                {
                    removeResource(gStreamer->ppAllTextures[currZone->specTexID]);
                    gStreamer->pTextureReferenceCount[currZone->specTexID] = 0;
                }
            }
        }
    }
    removeResource(gStreamer->pDebugDrawVertexBuffer);
    removeResource(gStreamer->pDefaultTexture);
    removeStreamer(gStreamer);
}

void getStreamingState(StreamingState* pStreamingState)
{
    pStreamingState->pDefaultTexture = gStreamer->pDefaultTexture;

    pStreamingState->mHeapSize = gStreamer->pTexturesHeapAllocator->mTotalSize;
    pStreamingState->mLiveTexturesCount = gStreamer->mLiveCount;
    pStreamingState->mUsedHeapMemory = gStreamer->pTexturesHeapAllocator->mUsedMemory;
    pStreamingState->mFreeChunksCount = gStreamer->pTexturesHeapAllocator->mFreeChunksCount;

    pStreamingState->ppOrderedTextures = gStreamer->ppOrderedTextures;
    pStreamingState->mState = gStreamer->mState;
}

void addStreamer(const Package* pPackage, Streamer** ppStreamer)
{
    Streamer*      pStreamer = (Streamer*)tf_calloc(1, sizeof(Streamer));
    StreamingZone* streamingZones = NULL;
    size_t         streamingZonesSize = 0;

    uint32_t zonesCount = 0;
    uint32_t texCount = 0;
    for (uint32_t geoIndex = 0; geoIndex < pPackage->pPackageMetadata->mGeoCount; geoIndex++)
    {
        streamingZonesSize += pPackage->pTextureMetadata[geoIndex].mMeshCount * sizeof(StreamingZone);
        streamingZones = (StreamingZone*)tf_realloc(streamingZones, streamingZonesSize);
        for (uint32_t meshIndex = 0; meshIndex < pPackage->pTextureMetadata[geoIndex].mMeshCount; meshIndex++)
        {
            StreamZone* pCurrZone = pPackage->pTextureMetadata[geoIndex].pStreamZones + meshIndex;
            streamingZones[zonesCount + meshIndex].mMin = pCurrZone->mMin;
            streamingZones[zonesCount + meshIndex].mMax = pCurrZone->mMax;
            streamingZones[zonesCount + meshIndex].mCenter = pCurrZone->mCenter;
            TextureBundleID texBundleID = pPackage->pTextureMetadata[geoIndex].pTextureBundleIDs[meshIndex];
            streamingZones[zonesCount + meshIndex].colorTexID = GET_COLOR_TEXID(texBundleID);
            streamingZones[zonesCount + meshIndex].normTexID = GET_NORMAL_TEXID(texBundleID);
            streamingZones[zonesCount + meshIndex].specTexID = GET_SPEC_TEXID(texBundleID);
            streamingZones[zonesCount + meshIndex].pColorLoadDesc =
                &pPackage->pTextureData[streamingZones[zonesCount + meshIndex].colorTexID];
            streamingZones[zonesCount + meshIndex].pNormLoadDesc =
                &pPackage->pTextureData[streamingZones[zonesCount + meshIndex].normTexID];
            streamingZones[zonesCount + meshIndex].pSpecTexLoadDesc =
                &pPackage->pTextureData[streamingZones[zonesCount + meshIndex].specTexID];
        }
        zonesCount += (uint32_t)pPackage->pTextureMetadata[geoIndex].mMeshCount;
        texCount += (uint32_t)pPackage->pTextureMetadata[geoIndex].mTextureCount;
    }
    pStreamer->mZonesCount = zonesCount;
    pStreamer->pTexLoadedForMesh = (bool*)tf_calloc(zonesCount, sizeof(bool));
    pStreamer->pZones = streamingZones;
    pStreamer->pTextureReferenceCount = (uint8_t*)tf_calloc(texCount, sizeof(uint8_t));
    pStreamer->pAllocations = (HeapChunk*)tf_calloc(texCount, sizeof(HeapChunk));
    pStreamer->mUpdateCount = 0;
    initMutex(&pStreamer->mMutex);
    *ppStreamer = pStreamer;
}

void onStreamingGeometryLoaded(const Package* pPackage) { addStreamer(pPackage, &gStreamer); }

void removeStreamer(Streamer* pStreamer)
{
    ASSERT(pStreamer);
    exitMutex(&pStreamer->mMutex);
    arrfree(gStreamer->pRemovalQueue);
    arrfree(gStreamer->pLoadRequestQueue);
    tf_free(pStreamer->ppOrderedTextures);
    tf_free(pStreamer->ppAllTextures);
    tf_free(pStreamer->pZones);
    tf_free(pStreamer->pTextureReferenceCount);
    tf_free(pStreamer->pAllocations);
    tf_free(pStreamer->pTexLoadedForMesh);
    tf_free(pStreamer);
}

void cmdStreamingDebugDraw(Cmd* cmd)
{
    const uint32_t strides = sizeof(float3);
    uint32_t       vertex_count = gStreamer->mZonesCount * 12 * 2;
    cmdBindVertexBuffer(cmd, 1, &gStreamer->pDebugDrawVertexBuffer, &strides, nullptr);
    cmdDraw(cmd, vertex_count, 0);
}

int closestStreamingBoxIndex(const StreamingUpdateDesc* pStreamingLocation)
{
    float fClosestDistance = FLT_MAX;
    int   closestBoxIndex = -1;

    for (uint32_t i = 0; i < gStreamer->mZonesCount; i++)
    {
        StreamingZone* currZone = gStreamer->pZones + i;

        float currDistance = length(currZone->mCenter - pStreamingLocation->mCameraPosition);
        if (currDistance < fClosestDistance)
        {
            if (gStreamer->pTexLoadedForMesh[i] == false)
            {
                fClosestDistance = currDistance;
                closestBoxIndex = i;
            }
        }
    }
    return closestBoxIndex;
}

int furthestStreamingBoxIndex(const StreamingUpdateDesc* pStreamingLocation)
{
    float fFurthestDistance = 0.0f;
    int   furthestBoxIndex = -1;

    for (uint32_t i = 0; i < gStreamer->mZonesCount; i++)
    {
        StreamingZone* currZone = gStreamer->pZones + i;
        float          currDistance = length(currZone->mCenter - pStreamingLocation->mCameraPosition);
        if (currDistance > fFurthestDistance)
        {
            if (gStreamer->pTexLoadedForMesh[i])
            {
                fFurthestDistance = currDistance;
                furthestBoxIndex = i;
            }
        }
    }
    return furthestBoxIndex;
}

// Pixel coverage data is populated using the pixel coverage compute shader
// where each texture id in order in the array contains roughly how many pixels are using it in the TVB
// the highest numbers is the set id covering most pixels
int highestPixelCoverageIndex(const StreamingUpdateDesc* pStreamingLocation)
{
    uint32_t pixelCoverage = 0;
    int      highPixelCoverageIndex = -1;

    // pinned ones get highest priority
    for (uint32_t i = 0; i < pStreamingLocation->mPinnedMaterialsCount; i++)
    {
        uint32_t pinnedMaterialID = pStreamingLocation->pPinnedMaterialIDs[i];
        if (gStreamer->pTexLoadedForMesh[pinnedMaterialID] == false)
        {
            return pinnedMaterialID;
        }
    }

    for (uint32_t i = 0; i < gStreamer->mZonesCount; i++)
    {
        uint32_t currCoverage = pStreamingLocation->pPixelCoverageData[i];

        if (currCoverage > 0)
        {
            if (pixelCoverage <= currCoverage)
            {
                if (gStreamer->pTexLoadedForMesh[i] == false)
                {
                    pixelCoverage = currCoverage;
                    highPixelCoverageIndex = i;
                }
            }
        }
    }
    return highPixelCoverageIndex;
}

int lowestPixelCoverageIndex(const StreamingUpdateDesc* pStreamingLocation)
{
    uint32_t pixelCoverage = 0xffffffff;
    uint32_t lastLoaded = (uint32_t)-1;
    int      lowestPixelCoverageIndex = -1;
    for (uint32_t i = 0; i < gStreamer->mZonesCount; i++)
    {
        StreamingZone* currZone = gStreamer->pZones + i;

        if (gStreamer->pTexLoadedForMesh[i])
        {
            uint32_t currCoverage = pStreamingLocation->pPixelCoverageData[i];
            if (pixelCoverage > currCoverage || (pixelCoverage == currCoverage && currZone->mLastLoaded < lastLoaded))
            {
                pixelCoverage = currCoverage;
                lowestPixelCoverageIndex = i;
                lastLoaded = currZone->mLastLoaded;
            }
        }
    }
    return lowestPixelCoverageIndex;
}

void OnStreamingTextureLoaded(const OnTextureLoadedData* loadedTexture, ResourcePlacement* pPlacement)
{
    acquireMutex(&gStreamer->mMutex);
    TextureID* pTexID = (TextureID*)loadedTexture->pUserData;

    if (pTexID)
    {
        HeapChunk heapChunk = {};

        heapAllocatorAlloc(gStreamer->pTexturesHeapAllocator, loadedTexture->mSize, &heapChunk);
        gStreamer->pAllocations[*pTexID].mOffset = heapChunk.mOffset;
        gStreamer->pAllocations[*pTexID].mSize = loadedTexture->mSize;

        pPlacement->pHeap = gStreamer->pTexturesHeap;
        pPlacement->mOffset = heapChunk.mOffset;
    }
    else
    {
        pPlacement->pHeap = NULL;
    }
    releaseMutex(&gStreamer->mMutex);
}

uint8_t loadTextureWithID(TextureID* pLoadTexID, TextureLoadDesc* pLoadDesc, SyncToken* pOutToken)
{
    uint8_t loaded = 0;

    // If this texture hasn't been loaded before, then load it
    if (gStreamer->pTextureReferenceCount[*pLoadTexID] == 0)
    {
        pLoadDesc->mOnTextureLoaded = OnStreamingTextureLoaded;
        pLoadDesc->pUserData = pLoadTexID;
        pLoadDesc->ppTexture = &gStreamer->ppAllTextures[*pLoadTexID];
        addResource(pLoadDesc, pOutToken);
        loaded = 1;
    }

    // Increase the reference count for this texture
    gStreamer->pTextureReferenceCount[*pLoadTexID]++;
    return loaded;
}

void requestStreamLoad(uint32_t closestBoxIndex)
{
    // Check removal queue for texture
    bool haveTextures = false;
    bool haveNorms = false;
    bool haveSpecs = false;
    acquireMutex(&gStreamer->mMutex);
    StreamingZone* requestedZone = gStreamer->pZones + closestBoxIndex;
    uint8_t        numLoaded = 0;
    const uint32_t loadTexID = closestBoxIndex * TEXTURES_PER_MESH;

    gStreamer->pTexLoadedForMesh[closestBoxIndex] = true;
    for (uint32_t i = 0; i < arrlenu(gStreamer->pRemovalQueue); i++)
    {
        RemovalRequest* pRequest = gStreamer->pRemovalQueue + i;
        if (pRequest->texID == requestedZone->colorTexID)
        {
            ASSERT(pRequest->pTexture);
            gStreamer->ppAllTextures[requestedZone->colorTexID] = pRequest->pTexture;
            arrdelswap(gStreamer->pRemovalQueue, i);
            i -= 1;
            haveTextures = true;
            numLoaded++;
            LoadRequest loadRequest = { requestedZone->colorTexID, loadTexID, 0 };
            arrput(gStreamer->pLoadRequestQueue, loadRequest);
        }
        else if (pRequest->texID == requestedZone->normTexID)
        {
            ASSERT(pRequest->pTexture);
            gStreamer->ppAllTextures[requestedZone->normTexID] = pRequest->pTexture;
            arrdelswap(gStreamer->pRemovalQueue, i);
            i -= 1;
            haveNorms = true;
            numLoaded++;
            LoadRequest loadRequest = { requestedZone->normTexID, loadTexID + 1, 0 };
            arrput(gStreamer->pLoadRequestQueue, loadRequest);
        }
        else if (pRequest->texID == requestedZone->specTexID)
        {
            ASSERT(pRequest->pTexture);
            gStreamer->ppAllTextures[requestedZone->specTexID] = pRequest->pTexture;
            arrdelswap(gStreamer->pRemovalQueue, i);
            i -= 1;
            haveSpecs = true;
            numLoaded++;
            LoadRequest loadRequest = { requestedZone->specTexID, loadTexID + 2, 0 };
            arrput(gStreamer->pLoadRequestQueue, loadRequest);
        }
    }

    if (!haveTextures && requestedZone->colorTexID != TEX_IDX_INVALID)
    {
        // request loading a material ( 3 textures )
        TextureLoadDesc* pDesc = requestedZone->pColorLoadDesc;
        // Textures representing color should be stored in SRGB or HDR format
        pDesc->mCreationFlag = TEXTURE_CREATION_FLAG_SRGB;
        LoadRequest loadRequest = { requestedZone->colorTexID, loadTexID, 0 };
        numLoaded += loadTextureWithID(&requestedZone->colorTexID, pDesc, &loadRequest.loadToken);
        arrput(gStreamer->pLoadRequestQueue, loadRequest);
    }

    if (!haveNorms && requestedZone->normTexID != TEX_IDX_INVALID)
    {
        TextureLoadDesc* pDesc = requestedZone->pNormLoadDesc;
        LoadRequest      loadRequest = { requestedZone->normTexID, loadTexID + 1, 0 };
        numLoaded += loadTextureWithID(&requestedZone->normTexID, pDesc, &loadRequest.loadToken);
        arrput(gStreamer->pLoadRequestQueue, loadRequest);
    }

    if (!haveSpecs && requestedZone->specTexID != TEX_IDX_INVALID)
    {
        TextureLoadDesc* pDesc = requestedZone->pSpecTexLoadDesc;
        LoadRequest      loadRequest = { requestedZone->specTexID, loadTexID + 2, 0 };
        numLoaded += loadTextureWithID(&requestedZone->specTexID, pDesc, &loadRequest.loadToken);
        arrput(gStreamer->pLoadRequestQueue, loadRequest);
    }

    gStreamer->mLiveCount += numLoaded;

    releaseMutex(&gStreamer->mMutex);
}

uint8_t unloadTextureWithID(TextureID unloadTexID, uint32_t orderedIndex, Texture* pTexture)
{
    uint8_t unloaded = 0;

    if (pTexture == gStreamer->pDefaultTexture)
    {
        // Attempting to unload default texture. Skip this.
        return 0;
    }

    if (gStreamer->pTextureReferenceCount[unloadTexID] > 1)
    {
        // Decrease the reference count for this texture
        gStreamer->pTextureReferenceCount[unloadTexID]--;
    }
    else if (gStreamer->pTextureReferenceCount[unloadTexID] == 1)
    {
        // If this texture only has one reference remaining we can remove it
        RemovalRequest request;
        request.delay = gStreamer->mRemovalDelay;
        request.pTexture = pTexture;
        request.texID = unloadTexID;
        arrput(gStreamer->pRemovalQueue, request);
        unloaded = 1;
        gStreamer->pTextureReferenceCount[unloadTexID]--;

        gStreamer->ppAllTextures[unloadTexID] = gStreamer->pDefaultTexture;
        LoadRequest loadRequest = { unloadTexID, orderedIndex, 0 };
        arrput(gStreamer->pLoadRequestQueue, loadRequest);
    }

    return unloaded;
}

void requestStreamUnload(int furthestBoxIndex)
{
    acquireMutex(&gStreamer->mMutex);
    StreamingZone* requestedZone = gStreamer->pZones + furthestBoxIndex;
    uint32_t       unloadID = furthestBoxIndex * TEXTURES_PER_MESH;
    uint8_t        unloadedCount = 0;
    gStreamer->pTexLoadedForMesh[furthestBoxIndex] = false;

    Texture* pRemoveTexture = gStreamer->ppAllTextures[requestedZone->colorTexID];
    unloadedCount += unloadTextureWithID(requestedZone->colorTexID, unloadID, pRemoveTexture);

    pRemoveTexture = gStreamer->ppAllTextures[requestedZone->normTexID];
    unloadedCount += unloadTextureWithID(requestedZone->normTexID, unloadID + 1, pRemoveTexture);

    pRemoveTexture = gStreamer->ppAllTextures[requestedZone->specTexID];
    unloadedCount += unloadTextureWithID(requestedZone->specTexID, unloadID + 2, pRemoveTexture);

    gStreamer->mLiveCount -= unloadedCount;

    requestedZone->mLastLoaded = gStreamer->mUpdateCount;
    releaseMutex(&gStreamer->mMutex);
}

void processRemovals()
{
    acquireMutex(&gStreamer->mMutex);
    for (uint32_t i = 0; i < arrlenu(gStreamer->pRemovalQueue); i++)
    {
        RemovalRequest* pRequest = gStreamer->pRemovalQueue + i;
        pRequest->delay--;
        if (pRequest->delay == 0)
        {
            // If this texture only has one reference remaining we can remove it
            removeResource(pRequest->pTexture);
            heapAllocatorFree(gStreamer->pTexturesHeapAllocator, gStreamer->pAllocations[pRequest->texID].mOffset,
                              gStreamer->pAllocations[pRequest->texID].mSize);
            arrdelswap(gStreamer->pRemovalQueue, i);
            i -= 1;
        }
    }
    releaseMutex(&gStreamer->mMutex);
}

bool updateOrderedTextureList()
{
    bool updatedTextureList = false;
    acquireMutex(&gStreamer->mMutex);
    for (uint32_t i = 0; i < arrlenu(gStreamer->pLoadRequestQueue); i++)
    {
        LoadRequest* pLoadReq = gStreamer->pLoadRequestQueue + i;

        if (pLoadReq->loadToken == 0 || isTokenCompleted(&pLoadReq->loadToken))
        {
            if (gStreamer->ppAllTextures[pLoadReq->texID])
            {
                updatedTextureList = true;
                gStreamer->ppOrderedTextures[pLoadReq->orderedIndex] = gStreamer->ppAllTextures[pLoadReq->texID];
            }
            arrdelswap(gStreamer->pLoadRequestQueue, i);
            i -= 1;
        }
    }
    releaseMutex(&gStreamer->mMutex);
    return updatedTextureList;
}

bool updateStreaming(const StreamingUpdateDesc* pDesc)
{
    processRemovals();

    const uint32_t maxRequests = 2;
    bool           isIdle = true;

    for (uint32_t i = 0; i < maxRequests; i++)
    {
        int bestBoxIndex = -1;
        bestBoxIndex = pDesc->mMode == StreamingPixelCoverage ? highestPixelCoverageIndex(pDesc) : closestStreamingBoxIndex(pDesc);

        if (pDesc->mMaxLiveMaterials == gStreamer->mLiveCountMax)
        {
            // simple way to allow converging to happen
            // if we are requesting same streaming box and don't need to unload, we don't need to proceed
            if (bestBoxIndex == gStreamer->mLastLoadedIndex && gStreamer->mLiveCount <= gStreamer->mLiveCountMax)
            {
                break;
            }
        }

        gStreamer->mLiveCountMax = pDesc->mMaxLiveMaterials;

        if (bestBoxIndex > -1)
        {
            if (gStreamer->mLiveCount <= gStreamer->mLiveCountMax)
            {
                requestStreamLoad(bestBoxIndex);
                isIdle = false;
                gStreamer->mLastLoadedIndex = bestBoxIndex;
            }
        }

        // unload if we have more than max
        if (gStreamer->mLiveCount > gStreamer->mLiveCountMax)
        {
            int worstBoxIndex = pDesc->mMode == StreamingPixelCoverage ? lowestPixelCoverageIndex(pDesc) : furthestStreamingBoxIndex(pDesc);

            if (worstBoxIndex > -1)
            {
                requestStreamUnload(worstBoxIndex);
                isIdle = false;
            }
        }
    }

    gStreamer->mState = isIdle ? StreamingIdle : StreamingActive;
    gStreamer->mUpdateCount++;

    bool updatedOrderedList = updateOrderedTextureList();
    return updatedOrderedList;
}
