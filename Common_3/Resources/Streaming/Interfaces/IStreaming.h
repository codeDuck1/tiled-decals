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

#pragma once

#include "../../../Utilities/Interfaces/IMath.h"

enum StreamingResourceType
{
    DiffuseTexture,
    NormalTexture,
    SpecularTexture,
};

enum StreamingSystemState
{
    StreamingIdle,
    StreamingActive
};

enum StreamingMode
{
    StreamingBoundingBoxes,
    StreamingPixelCoverage
};

typedef struct StreamingState
{
    uint64_t             mHeapSize;
    uint64_t             mUsedHeapMemory;
    uint64_t             mLiveTexturesCount;
    uint64_t             mFreeChunksCount;
    Texture*             pDefaultTexture;
    Texture**            ppOrderedTextures;
    StreamingSystemState mState;
} StreamingState;

typedef const char* (*GetTextureFilenameFn)(uint32_t id, StreamingResourceType type);

typedef struct StreamingDesc
{
    // Number of stream zones i.e number of meshes.
    uint32_t mZonesCount;
    // Total number of texture pointers used for the descriptors
    uint32_t mTotalTextureCount;
    // Number of textures currently loaded
    uint32_t mLiveCount;
    // Maximum number of textures that can be loaded
    uint32_t mLiveCountMax;
    // Number of frames to wait before unloading a texture.
    uint32_t mRemovalDelay;
    // Size of the texture heap
    uint64_t mTexturesHeapSize;

    Renderer* pRenderer;
} StreamingDesc;

typedef struct StreamingUpdateDesc
{
    vec3          mCameraPosition;
    uint32_t      mMaxLiveMaterials;
    StreamingMode mMode;
    uint32_t*     pPixelCoverageData;
    uint32_t      mPinnedMaterialsCount;
    uint32_t*     pPinnedMaterialIDs;
    // more here : camera frustum, multiple streaming spots.. etc..
} StreamingUpdateDesc;

FORGE_RENDERER_API void initStreamingInterface(StreamingDesc* pDesc);
FORGE_RENDERER_API bool updateStreaming(const StreamingUpdateDesc* pStreamingLocation);
FORGE_RENDERER_API void getStreamingState(StreamingState* pStreamingState);
FORGE_RENDERER_API void cmdStreamingDebugDraw(Cmd* cmd);
FORGE_RENDERER_API void exitStreamingInterface();
FORGE_RENDERER_API void onStreamingGeometryLoaded(const Package* pPackage);
