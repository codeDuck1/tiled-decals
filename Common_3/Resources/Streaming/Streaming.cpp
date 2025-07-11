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

enum StreamingZoneState
{
    StreamStateNotLoaded = 0,
    StreamStateLoaded
};

typedef struct StreamingZone
{
    vec3               mMin;
    vec3               mMax;
    vec3               mCenter;
    StreamingZoneState mState;
    HeapChunk          mAllocations[3];
    uint32_t           mLastLoaded;
} StreamingZone;

typedef struct RemovalRequest
{
    uint32_t delay;
    int      boxIdx;

    Texture* pTexture;
    Texture* pNormal;
    Texture* pSpecular;
} RemovalRequest;

typedef struct Streamer
{
    StreamingZone* pZones;
    uint32_t       mZonesCount;
    uint32_t       mLiveCount;
    uint32_t       mLiveCountMax;
    int            mLastLoadedIndex;
    Mutex          mMutex;

    StreamingSystemState mState;

    uint32_t        mRemovalDelay;
    RemovalRequest* pRemovalQueue;

    Texture** ppTextures;
    Texture** ppNormalMaps;
    Texture** ppSpecularMaps;

    // default 1x1 textures that are used when textures are not loaded
    Texture* pDefaultDiffuseTexture;
    Texture* pDefaultNormalTexture;
    Texture* pDefaultSpecularTexture;

    ResourceHeap*  pTexturesHeap;
    HeapAllocator* pTexturesHeapAllocator;
    Buffer*        pDebugDrawVertexBuffer;

    Renderer* pRenderer;

    GetTextureFilenameFn getTextureFilename;

    uint32_t mUpdateCount;
} Streamer;

FORGE_RENDERER_API void addStreamer(const OnGeometryDataLoadedData* desc, Streamer** ppStreamer);
FORGE_RENDERER_API void removeStreamer(Streamer* pStreamer);
void                    processRemovals();

struct StreamingRequest
{
    uint32_t              mID;
    StreamingResourceType mType;
};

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
    uint32_t        normalRGBA = 0xffff8080;
    uint32_t        whiteRGBA = 0xffffffff;
    uint32_t*       pDestPixel = NULL;
    TextureLoadDesc desc = {};
    desc.pDesc = &textureDesc;
    desc.ppTexture = &gStreamer->pDefaultDiffuseTexture;
    addResource(&desc, &token);
    TextureUpdateDesc updateDesc = { gStreamer->pDefaultDiffuseTexture, 0, 1, 0, 1, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
    beginUpdateResource(&updateDesc);
    pDestPixel = (uint32_t*)updateDesc.getSubresourceUpdateDesc(0, 0).pMappedData;
    *pDestPixel = grayRGBA;
    endUpdateResource(&updateDesc);
    desc.ppTexture = &gStreamer->pDefaultNormalTexture;
    addResource(&desc, &token);
    updateDesc = { gStreamer->pDefaultNormalTexture, 0, 1, 0, 1, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
    beginUpdateResource(&updateDesc);
    pDestPixel = (uint32_t*)updateDesc.getSubresourceUpdateDesc(0, 0).pMappedData;
    *pDestPixel = normalRGBA;
    endUpdateResource(&updateDesc);
    desc.ppTexture = &gStreamer->pDefaultSpecularTexture;
    addResource(&desc, &token);
    updateDesc = { gStreamer->pDefaultSpecularTexture, 0, 1, 0, 1, RESOURCE_STATE_PIXEL_SHADER_RESOURCE };
    beginUpdateResource(&updateDesc);
    pDestPixel = (uint32_t*)updateDesc.getSubresourceUpdateDesc(0, 0).pMappedData;
    *pDestPixel = whiteRGBA;
    endUpdateResource(&updateDesc);
}

void initStreamingInterface(StreamingDesc* pDesc)
{
    gStreamer->getTextureFilename = pDesc->getTextureFilename;

    gStreamer->ppTextures = pDesc->ppTextures;
    gStreamer->ppNormalMaps = pDesc->ppNormalMaps;
    gStreamer->ppSpecularMaps = pDesc->ppSpecularMaps;
    gStreamer->mLiveCountMax = pDesc->mLiveCountMax;
    gStreamer->pRenderer = pDesc->pRenderer;
    gStreamer->pRemovalQueue = NULL;
    gStreamer->mRemovalDelay = pDesc->mRemovalDelay;

    prepareStreamingDefaultTextures();
    prepareStreamingDebugVertexBuffer();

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
        if (currZone->mState == StreamStateLoaded)
        {
            removeResource(gStreamer->ppTextures[i]);
            removeResource(gStreamer->ppNormalMaps[i]);
            removeResource(gStreamer->ppSpecularMaps[i]);
        }
    }
    removeResource(gStreamer->pDebugDrawVertexBuffer);
    removeResource(gStreamer->pDefaultSpecularTexture);
    removeResource(gStreamer->pDefaultNormalTexture);
    removeResource(gStreamer->pDefaultDiffuseTexture);
    removeStreamer(gStreamer);
}

void getStreamingState(StreamingState* pStreamingState)
{
    pStreamingState->pDefaultDiffuseTexture = gStreamer->pDefaultDiffuseTexture;
    pStreamingState->pDefaultNormalTexture = gStreamer->pDefaultNormalTexture;
    pStreamingState->pDefaultSpecularTexture = gStreamer->pDefaultSpecularTexture;

    pStreamingState->mHeapSize = gStreamer->pTexturesHeapAllocator->mTotalSize;
    pStreamingState->mLiveTexturesCount = gStreamer->mLiveCount * 3;
    pStreamingState->mUsedHeapMemory = gStreamer->pTexturesHeapAllocator->mUsedMemory;
    pStreamingState->mFreeChunksCount = gStreamer->pTexturesHeapAllocator->mFreeChunksCount;

    pStreamingState->mState = gStreamer->mState;
}

void addStreamer(const OnGeometryDataLoadedData* desc, Streamer** ppStreamer)
{
    void*     pVertexPositions = desc->pVertexPositions;
    void*     pIndexData = desc->pIndexData;
    Geometry* geom = desc->geom;
    uint32_t  indexStride = desc->mIndexStride;

    float3*        positions = (float3*)pVertexPositions;
    Streamer*      pStreamer = (Streamer*)tf_calloc(1, sizeof(Streamer));
    StreamingZone* streamingZones = (StreamingZone*)tf_calloc(geom->mDrawArgCount, sizeof(StreamingZone));

    for (uint32_t i = 0; i < geom->mDrawArgCount; i++)
    {
        IndirectDrawIndexArguments* currArgs = geom->pDrawArgs + i;
        vec3                        zoneMin = { FLT_MAX, FLT_MAX, FLT_MAX };
        vec3                        zoneMax = { -FLT_MAX, -FLT_MAX, -FLT_MAX };

        if (indexStride == 4 && positions)
        {
            uint32_t* indices = (uint32_t*)pIndexData;
            indices += currArgs->mStartIndex;

            for (uint32_t j = 0; j < currArgs->mIndexCount; j++)
            {
                // get index from index buffer
                uint32_t vertex_index = indices[j];

                //  get the vertex position
                float3* position = positions + vertex_index;

                for (uint32_t k = 0; k < 3; k++)
                {
                    if ((&position->x)[k] > zoneMax[k])
                    {
                        zoneMax[k] = (&position->x)[k];
                    }
                    if ((&position->x)[k] < zoneMin[k])
                    {
                        zoneMin[k] = (&position->x)[k];
                    }
                }
            }
        }
        streamingZones[i].mMin = zoneMin;
        streamingZones[i].mMax = zoneMax;
        streamingZones[i].mCenter = zoneMin + ((zoneMax - zoneMin) * 0.5f);
        streamingZones[i].mState = StreamStateNotLoaded;
    }

    pStreamer->mZonesCount = desc->geom->mDrawArgCount;
    pStreamer->pZones = streamingZones;
    pStreamer->mUpdateCount = 0;
    initMutex(&pStreamer->mMutex);
    *ppStreamer = pStreamer;
}

void onStreamingGeometryLoaded(const OnGeometryDataLoadedData* geometryData) { addStreamer(geometryData, &gStreamer); }

void removeStreamer(Streamer* pStreamer)
{
    ASSERT(pStreamer);
    exitMutex(&pStreamer->mMutex);
    arrfree(gStreamer->pRemovalQueue);
    tf_free(pStreamer->pZones);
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
            if (currZone->mState == StreamStateNotLoaded)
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
            if (currZone->mState == StreamStateLoaded)
            {
                fFurthestDistance = currDistance;
                furthestBoxIndex = i;
            }
        }
    }
    return furthestBoxIndex;
}

// Pixel coverage data is populated using the pixel converage compute shader
// where each texture id in order in the array contains roughly how many pixels are using it in the TVB
// the highest numbers is the set id covering most pixels
int highestPixelCoverageIndex(const StreamingUpdateDesc* pStreamingLocation)
{
    uint32_t pixelCoverage = 0;
    int      highPixelCoverageIndex = -1;
    for (uint32_t i = 0; i < gStreamer->mZonesCount; i++)
    {
        uint32_t       currCoverage = pStreamingLocation->pPixelCoverageData[i];
        StreamingZone* currZone = gStreamer->pZones + i;

        if (currCoverage > 0)
        {
            if (pixelCoverage <= currCoverage)
            {
                if (currZone->mState == StreamStateNotLoaded)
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

        if (currZone->mState == StreamStateLoaded)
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
    StreamingRequest* pRequest = (StreamingRequest*)loadedTexture->pUserData;

    if (pRequest)
    {
        StreamingZone* requestedZone = gStreamer->pZones + pRequest->mID;
        uint32_t       typeIndex = pRequest->mType;

        HeapChunk heapChunk = {};
        heapAllocatorAlloc(gStreamer->pTexturesHeapAllocator, loadedTexture->mSize, &heapChunk);
        requestedZone->mAllocations[typeIndex].mOffset = heapChunk.mOffset;
        requestedZone->mAllocations[typeIndex].mSize = loadedTexture->mSize;

        pPlacement->pHeap = gStreamer->pTexturesHeap;
        pPlacement->mOffset = heapChunk.mOffset;
    }
    else
    {
        pPlacement->pHeap = NULL;
    }
    releaseMutex(&gStreamer->mMutex);
}

void requestStreamLoad(int closestBoxIndex)
{
    // Check removal queue for box
    bool haveTextures = false;
    acquireMutex(&gStreamer->mMutex);
    for (uint32_t i = 0; i < arrlenu(gStreamer->pRemovalQueue); i++)
    {
        RemovalRequest* pRequest = gStreamer->pRemovalQueue + i;
        if (pRequest->boxIdx == closestBoxIndex)
        {
            gStreamer->ppTextures[closestBoxIndex] = pRequest->pTexture;
            gStreamer->ppNormalMaps[closestBoxIndex] = pRequest->pNormal;
            gStreamer->ppSpecularMaps[closestBoxIndex] = pRequest->pSpecular;
            arrdelswap(gStreamer->pRemovalQueue, i);
            haveTextures = true;
            break;
        }
    }
    releaseMutex(&gStreamer->mMutex);

    if (!haveTextures)
    {
        SyncToken token = {};

        // request loading a material ( 3 textures )
        StreamingRequest textureRequest = {};
        textureRequest.mID = closestBoxIndex;
        textureRequest.mType = DiffuseTexture;
        TextureLoadDesc desc = {};
        desc.pFileName = gStreamer->getTextureFilename(closestBoxIndex, DiffuseTexture);
        desc.ppTexture = &gStreamer->ppTextures[closestBoxIndex];
        // Textures representing color should be stored in SRGB or HDR format
        desc.mCreationFlag = TEXTURE_CREATION_FLAG_SRGB;
        desc.mOnTextureLoaded = OnStreamingTextureLoaded;
        desc.pUserData = &textureRequest;
        addResource(&desc, &token);

        StreamingRequest normalMapRequest = {};
        normalMapRequest.mID = closestBoxIndex;
        normalMapRequest.mType = NormalTexture;
        desc.pFileName = gStreamer->getTextureFilename(closestBoxIndex, NormalTexture);
        desc.ppTexture = &gStreamer->ppNormalMaps[closestBoxIndex];
        desc.pUserData = &normalMapRequest;
        addResource(&desc, &token);

        StreamingRequest specularMapRequest = {};
        specularMapRequest.mID = closestBoxIndex;
        specularMapRequest.mType = SpecularTexture;
        desc.pFileName = gStreamer->getTextureFilename(closestBoxIndex, SpecularTexture);
        desc.ppTexture = &gStreamer->ppSpecularMaps[closestBoxIndex];
        desc.pUserData = &specularMapRequest;
        addResource(&desc, &token);
        waitForToken(&token);
    }

    acquireMutex(&gStreamer->mMutex);
    StreamingZone* requestedZone = gStreamer->pZones + closestBoxIndex;
    requestedZone->mState = StreamStateLoaded;
    gStreamer->mLiveCount++;
    releaseMutex(&gStreamer->mMutex);
}

void requestStreamUnload(int furthestBoxIndex)
{
    acquireMutex(&gStreamer->mMutex);
    StreamingZone* requestedZone = gStreamer->pZones + furthestBoxIndex;

    RemovalRequest request;
    request.delay = gStreamer->mRemovalDelay;
    request.boxIdx = furthestBoxIndex;
    request.pTexture = gStreamer->ppTextures[furthestBoxIndex];
    request.pNormal = gStreamer->ppNormalMaps[furthestBoxIndex];
    request.pSpecular = gStreamer->ppSpecularMaps[furthestBoxIndex];
    arrput(gStreamer->pRemovalQueue, request);

    gStreamer->ppTextures[furthestBoxIndex] = gStreamer->pDefaultDiffuseTexture;
    gStreamer->ppNormalMaps[furthestBoxIndex] = gStreamer->pDefaultNormalTexture;
    gStreamer->ppSpecularMaps[furthestBoxIndex] = gStreamer->pDefaultSpecularTexture;

    requestedZone->mState = StreamStateNotLoaded;
    requestedZone->mLastLoaded = gStreamer->mUpdateCount;
    gStreamer->mLiveCount--;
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
            StreamingZone* zone = gStreamer->pZones + pRequest->boxIdx;
            removeResource(pRequest->pTexture);
            heapAllocatorFree(gStreamer->pTexturesHeapAllocator, zone->mAllocations[0].mOffset, zone->mAllocations[0].mSize);
            removeResource(pRequest->pNormal);
            heapAllocatorFree(gStreamer->pTexturesHeapAllocator, zone->mAllocations[1].mOffset, zone->mAllocations[1].mSize);
            removeResource(pRequest->pSpecular);
            heapAllocatorFree(gStreamer->pTexturesHeapAllocator, zone->mAllocations[2].mOffset, zone->mAllocations[2].mSize);
            arrdelswap(gStreamer->pRemovalQueue, i);
        }
    }
    releaseMutex(&gStreamer->mMutex);
}

void updateStreaming(const StreamingUpdateDesc* pDesc)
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
}
