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
    uint64_t mHeapSize;
    uint64_t mUsedHeapMemory;
    uint64_t mLiveTexturesCount;
    uint64_t mFreeChunksCount;
    Texture* pDefaultDiffuseTexture;
    Texture* pDefaultNormalTexture;
    Texture* pDefaultSpecularTexture;

    StreamingSystemState mState;
} StreamingState;

typedef const char* (*GetTextureFilenameFn)(uint32_t id, StreamingResourceType type);

typedef struct StreamingDesc
{
    uint32_t mZonesCount;
    uint32_t mLiveCount;
    uint32_t mLiveCountMax;
    uint32_t mRemovalDelay;
    uint64_t mTexturesHeapSize;

    Texture** ppTextures;
    Texture** ppNormalMaps;
    Texture** ppSpecularMaps;

    Renderer* pRenderer;

    GetTextureFilenameFn getTextureFilename;

} StreamingDesc;

typedef struct StreamingUpdateDesc
{
    vec3          mCameraPosition;
    uint32_t      mMaxLiveMaterials;
    StreamingMode mMode;
    uint32_t*     pPixelCoverageData;
    // more here : camera frustum, multiple streaming spots.. etc..
} StreamingUpdateDesc;

FORGE_RENDERER_API void initStreamingInterface(StreamingDesc* pDesc);
FORGE_RENDERER_API void updateStreaming(const StreamingUpdateDesc* pStreamingLocation);
FORGE_RENDERER_API void getStreamingState(StreamingState* pStreamingState);
FORGE_RENDERER_API void cmdStreamingDebugDraw(Cmd* cmd);
FORGE_RENDERER_API void exitStreamingInterface();
FORGE_RENDERER_API void onStreamingGeometryLoaded(const OnGeometryDataLoadedData* geometryData);