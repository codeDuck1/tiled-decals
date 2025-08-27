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

#include "../../Resources/ResourceLoader/Interfaces/IResourceLoader.h"
#include "../../Graphics/Interfaces/IGraphics.h"

#include "../Interfaces/IGizmo.h"

#include "../../Utilities/Math/Algorithms.h"
#include "../../Utilities/ThirdParty/OpenSource/Nothings/stb_ds.h"

#define UNIFORM_BUFFER_ALIGNMENT    256
#define MAX_ELEMENTS_CACHE_RENDERER UINT16_MAX

// common for handles and bound
typedef enum GizmoElementsParams
{
    GIZMO_HANDLES_INSTANCES_COUNT = 17,
    GIZMO_BOUND_INSTANCES_COUNT = 7,
    GIZMO_RENDERER_INSTANCES_COUNT = 1,
    CONUS_EDGES_COUNT = 32,
    CIRCLE_EDGES_COUNT = 32,

    CONUS_VERTICES_COUNT = CONUS_EDGES_COUNT + 2,
    CONUS_INDEXES_COUNT = CONUS_EDGES_COUNT * 3 * 2,
    CYLINDER_VERTICES_COUNT = CIRCLE_EDGES_COUNT * 2,
    CYLINDER_INDEXES_COUNT = CIRCLE_EDGES_COUNT * 2 * 3,
    CUBE_VERTICES_COUNT = 8,
    CUBE_INDEXES_COUNT = 36,
    LINE_CUBE_VERTICES_COUNT = 8,
    LINE_CUBE_INDEXES_COUNT = 24,

    LINE_VERTICES_COUNT = 2,
    CENTERED_RECT_VERTICES_COUNT = 6,
    RECT_VERTICES_COUNT = 6,
    LINE_RECT_VERTICES_COUNT = 5,
    CIRCLE_VERTICES_COUNT = CIRCLE_EDGES_COUNT + 1,
} GizmoElementsParams;

typedef enum GizmoDrawQueue
{
    GIZMO_DRAW_QUEUE_OPAQUE = 0,
    GIZMO_DRAW_QUEUE_TRANSPARENT = 1,
} GizmoDrawQueue;

// common for handles and bound, H - handles, B - bound
typedef enum GizmoInstances
{
    H_LINE_COUNT = 3,
    H_LINE_START = 0,
    H_LINE_Z_IDX = H_LINE_START,
    H_LINE_Y_IDX = H_LINE_START + 1,
    H_LINE_X_IDX = H_LINE_START + 2,

    H_CONUS_COUNT = 3,
    H_CONUS_START = 3,
    H_CONUS_Z_IDX = H_CONUS_START,
    H_CONUS_Y_IDX = H_CONUS_START + 1,
    H_CONUS_X_IDX = H_CONUS_START + 2,

    H_CENTER_BOX_COUNT = 1,
    H_CENTER_BOX_START = 9,
    H_CENTER_BOX_IDX = H_CENTER_BOX_START,

    H_RECT_COUNT = 3,
    H_RECT_START = 6,
    H_RECT_XY_IDX = H_RECT_START,
    H_RECT_XZ_IDX = H_RECT_START + 1,
    H_RECT_YZ_IDX = H_RECT_START + 2,

    H_LINE_RECT_COUNT = H_RECT_COUNT,
    H_LINE_RECT_START = H_RECT_START,
    H_LINE_RECT_XY_IDX = H_RECT_XY_IDX,
    H_LINE_RECT_XZ_IDX = H_RECT_XZ_IDX,
    H_LINE_RECT_YZ_IDX = H_RECT_YZ_IDX,

    H_SCALE_BOX_COUNT = H_CONUS_COUNT,
    H_SCALE_BOX_START = H_CONUS_START,
    H_SCALE_BOX_Z_IDX = H_CONUS_Z_IDX,
    H_SCALE_BOX_Y_IDX = H_CONUS_Y_IDX,
    H_SCALE_BOX_X_IDX = H_CONUS_X_IDX,

    H_CYLINDER_COUNT = H_CONUS_COUNT,
    H_CYLINDER_START = H_CONUS_START,
    H_CYLINDER_Z_IDX = H_CONUS_Z_IDX,
    H_CYLINDER_Y_IDX = H_CONUS_Y_IDX,
    H_CYLINDER_X_IDX = H_CONUS_X_IDX,

    H_CIRCLE_COUNT = 2,
    H_CIRCLE_START = 6,
    H_CIRCLE_FRONT_IDX = H_CIRCLE_START,
    H_CIRCLE_OUTSIDE_IDX = H_CIRCLE_START + 1,

    // Bound
    B_BOX_COUNT = 1,
    B_BOX_START = 0,
    B_BOX_IDX = B_BOX_START,

    B_POINT_COUNT = 6,
    B_POINT_START = 1,
    B_POINT_MIN_X_IDX = B_POINT_START,
    B_POINT_MIN_Y_IDX = B_POINT_START + 1,
    B_POINT_MIN_Z_IDX = B_POINT_START + 2,
    B_POINT_MAX_X_IDX = B_POINT_START + 3,
    B_POINT_MAX_Y_IDX = B_POINT_START + 4,
    B_POINT_MAX_Z_IDX = B_POINT_START + 5,
} GizmoInstances;

typedef enum GizmoAxis
{
    GIZMO_AXIS_NONE = 0,
    GIZMO_AXIS_X = 1,
    GIZMO_AXIS_Y = 2,
    GIZMO_AXIS_Z = 4,
    GIZMO_AXIS_XY = GIZMO_AXIS_X | GIZMO_AXIS_Y,
    GIZMO_AXIS_XZ = GIZMO_AXIS_X | GIZMO_AXIS_Z,
    GIZMO_AXIS_YZ = GIZMO_AXIS_Y | GIZMO_AXIS_Z,
    GIZMO_AXIS_XYZ = GIZMO_AXIS_X | GIZMO_AXIS_Y | GIZMO_AXIS_Z,
    GIZMO_AXIS_GLOBAL = 8,
    GIZMO_AXIS_CAMERA = 16,

} GizmoAxis;

typedef enum GizmoContact
{
    GIZMO_CONTACT_NONE = 0,
    GIZMO_CONTACT_SEGMENT = 1,
    GIZMO_CONTACT_PLANE = 2,
} GizmoContact;

typedef struct GizmoUpdateData
{
    float4x4 mCameraLocalToWorld;
    float4x4 mCameraWorldtoLocal;

    float3 mGizmoPosition;
    float3 mCameraPosition;
    float3 mCameraForward;
    float3 mDirectionToGizmo;      // direction from camera to gizmo
    float3 mLocalDirectionToGizmo; // direction from camera to gizmo in gizmo space

    float3 mGizmoForward;
    float3 mGizmoUp;
    float3 mGizmoRight;
    float3 mRayOrigin;
    float3 mRayDirection;
    float3 mRayEnd;
    float3 mLocalRayOrigin;
    float3 mLocalRayDirection;

    float2 mMousePosition;

    float mCameraFovTangent;
    float mGizmoScale;
} GizmoUpdateData;

typedef struct GizmoContactData
{
    // global space
    float3 mOrigin;
    float3 mDirection;
    float3 mContactPosition;

    float2 mMousePosition;
    float  distanceToContact;
    float  mScaleWithoutDistance;
    float  mScaleWithDistance;

    uint32_t mContactType;
    uint32_t mAxisType;
} GizmoContactData;

typedef struct GizmoVisibility
{
    float mScaleForCamera;
    float mBasicScale;
    float mFovTangent;
    bool  mIsVisible;
} GizmoVisibility;

typedef struct GizmoInstanceData
{
    float4x4 mTRS;
    float4   mColor;
} GizmoInstanceData;

typedef struct GizmoVertexData
{
    union
    {
        struct
        {
            float4 mData;
        };
        struct
        {
            float3   mPos;
            uint32_t mInstanceIndex;
        };
    };

} GizmoVertexData;

typedef struct GizmoRendererCache
{
    GizmoInstanceData* pInstances;
    float4*            pVertexLines;
    float4*            pVertexTriangles;
    uint16_t*          pIndexTriangles;

    int32_t mInstanceActive;

    bool isUsedInstance;
} GizmoRendererCache;

typedef struct GizmoRendererBuffers
{
    Buffer*  pGizmoLocalInstanceBuffer;
    Buffer*  pGizmoVertexLineBuffer;
    Buffer*  pGizmoVertexTriangleBuffer;
    Buffer*  pGizmoIndexTriangleBuffer;
    uint32_t mInstanceCount;
    uint32_t mVertexLineCount;
    uint32_t mVertexTriangleCount;
    uint32_t mIndexTriangleCount;

    bool mIsObsolete;
    bool mRequiresCleaning;
} GizmoRendererBuffers;

typedef struct GizmoInnerData GizmoInnerData;

typedef void (*UpdateDataFunction)(Gizmo* pGizmo, const GizmoUpdateCameraDesc* pCameraDesc, const GizmoUpdateData* pData);
typedef void (*FillDataFunction)(Gizmo* pGizmo, const GizmoUpdateCameraDesc* pCameraDesc);
typedef void (*DrawFunction)(GizmoInnerData* pInnerData, Cmd* pCmd, uint32_t frameIdx, GizmoDrawQueue queue);

struct GizmoInnerData
{
    union
    {
        // handles
        struct
        {
            quat              mStartRotation;
            float3            mScaleOffset;
            float3            mStartScale;
            GizmoHandlesState mState;
            GizmoAxis         mFrontAxis;
        };

        // renderer
        struct
        {
            DescriptorSet*        pDescriptorSetPerDraw;
            GizmoRendererBuffers* pBuffers;
            GizmoRendererCache    mCache;
        } mRenderer;
    };

    GizmoContactData mContact;

    UpdateDataFunction pUpdateData;
    FillDataFunction   pFillData;
    DrawFunction       pDraw;

    Buffer*            pGizmoInstanceBuffer;
    GizmoInstanceData* pWriteInstance;
    uint32_t           mSizeWriteInstance;
    GizmoVisibility    mVisibility;

    bool mHasContact;
};

typedef struct GizmoHandlesMeshes
{
    IndirectDrawArguments      mLine;  // 0 - X, 1 - Y, 2 - Z
    IndirectDrawIndexArguments mConus; // 0 - X, 1 - Y, 2 - Z
    IndirectDrawIndexArguments mCenterBox;
    IndirectDrawArguments      mRect;     // 0 - XY, 1 - XZ, 2 - ZY
    IndirectDrawArguments      mLineRect; // 0 - XY, 1 - XZ, 2 - ZY
    IndirectDrawIndexArguments mScaleBox; // 0 - X, 1 - Y, 2 - Z
    IndirectDrawIndexArguments mCylinder;
    IndirectDrawArguments      mCircle;
} GizmoHandlesMeshes;

typedef struct GizmoBoundMeshes
{
    IndirectDrawIndexArguments mCube;
    IndirectDrawArguments      mPoints;
} GizmoBoundMeshes;

typedef struct GizmoCameraMatrixes
{
    float4x4 mCameraProjection;
    float4x4 mCameraWorldToLocal;
} GizmoCameraMatrixes;

typedef struct GizmoSystem
{
    GizmoHandlesMeshes mGizmoHandlesMeshes;
    GizmoBoundMeshes   mGizmoBoundMeshes;
    Descriptor         mDescPerDraw;

    Renderer*      pRenderer;
    PipelineCache* pCache;
    uint32_t       mFrameCount;

    Shader*   pGizmoShader;
    Shader*   pGizmoFaceShader;
    Shader*   pGizmoLocalInstanceShader;
    Pipeline* pGizmoOpaquePipeline;
    Pipeline* pGizmoFaceOpaquePipeline;
    Pipeline* pGizmoTransparentPipeline;
    Pipeline* pGizmoStripLinesPipeline;
    Pipeline* pGizmoListLinesPipeline;
    Pipeline* pGizmoLocalInstancePipeline;
    Pipeline* pGizmoLocalInstanceLinesPipeline;

    Buffer* pGizmoVertexBuffer;
    Buffer* pGizmoIndexBuffer;

    uint64_t* pGizmoSortingArray;
    Gizmo**   ppGizmoSortedTemp;
    Gizmo**   ppGizmo;
    Gizmo*    pLockedGizmo;

    GizmoCameraMatrixes mMatrixes;
    DescriptorSet*      pDescriptorSetPerFrame;
    Buffer*             pUniformBuffer;

    GizmoInnerData* pGizmoRendererBegun;
} GizmoSystem;

static GizmoSystem* pGizmoSystem = NULL;

static bool gGizmoTransformIsRequired[GIZMO_TYPE_ALL] = { true, true, false };

/****************************************************************************/
// MARK: - Private Static Load Gizmo Resources
/****************************************************************************/

static IndirectDrawIndexArguments generateCube(uint32_t maxVertices, uint32_t maxIndexes, float4* vertices, uint16_t* indexes,
                                               uint32_t* pVerticesCount, uint32_t* pIndexesCount)
{
    ASSERT((maxVertices - *pVerticesCount) >= CUBE_VERTICES_COUNT);
    ASSERT((maxIndexes - *pIndexesCount) >= CUBE_INDEXES_COUNT);

    IndirectDrawIndexArguments result = { CUBE_INDEXES_COUNT, 0, *pIndexesCount, *pVerticesCount, 0 };
    vertices += result.mVertexOffset;
    indexes += result.mStartIndex;

    vertices[0] = f4Make(1, -1, 1, 1);
    vertices[1] = f4Make(1, -1, -1, 1);
    vertices[2] = f4Make(-1, -1, -1, 1);
    vertices[3] = f4Make(-1, -1, 1, 1);
    vertices[4] = f4Make(1, 1, 1, 1);
    vertices[5] = f4Make(1, 1, -1, 1);
    vertices[6] = f4Make(-1, 1, -1, 1);
    vertices[7] = f4Make(-1, 1, 1, 1);

    const uint16_t cubeIndexes[] = { 0, 1, 2, 2, 3, 0, 4, 6, 5, 6, 4, 7, 0, 3, 7, 7, 4, 0,
                                     1, 5, 6, 6, 2, 1, 0, 4, 5, 5, 1, 0, 3, 2, 6, 6, 7, 3 };

    for (uint32_t i = 0; i < CUBE_INDEXES_COUNT; i++)
    {
        indexes[i] = cubeIndexes[i];
    }

    *pVerticesCount += CUBE_VERTICES_COUNT;
    *pIndexesCount += CUBE_INDEXES_COUNT;
    return result;
}

static IndirectDrawIndexArguments generateLineCube(uint32_t maxVertices, uint32_t maxIndexes, float4* vertices, uint16_t* indexes,
                                                   uint32_t* pVerticesCount, uint32_t* pIndexesCount)
{
    ASSERT((maxVertices - *pVerticesCount) >= LINE_CUBE_VERTICES_COUNT);
    ASSERT((maxIndexes - *pIndexesCount) >= LINE_CUBE_INDEXES_COUNT);

    IndirectDrawIndexArguments result = { LINE_CUBE_INDEXES_COUNT, 0, *pIndexesCount, *pVerticesCount, 0 };
    vertices += result.mVertexOffset;
    indexes += result.mStartIndex;

    vertices[0] = f4Make(1, -1, 1, 1);
    vertices[1] = f4Make(1, -1, -1, 1);
    vertices[2] = f4Make(-1, -1, -1, 1);
    vertices[3] = f4Make(-1, -1, 1, 1);
    vertices[4] = f4Make(1, 1, 1, 1);
    vertices[5] = f4Make(1, 1, -1, 1);
    vertices[6] = f4Make(-1, 1, -1, 1);
    vertices[7] = f4Make(-1, 1, 1, 1);

    const uint16_t cubeIndexes[] = {
        0, 1, 1, 2, 2, 3, 3, 0, 4, 5, 5, 6, 6, 7, 7, 4, 0, 4, 1, 5, 2, 6, 3, 7,
    };

    for (uint32_t i = 0; i < LINE_CUBE_INDEXES_COUNT; i++)
    {
        indexes[i] = cubeIndexes[i];
    }

    *pVerticesCount += LINE_CUBE_VERTICES_COUNT;
    *pIndexesCount += LINE_CUBE_INDEXES_COUNT;
    return result;
}

static IndirectDrawIndexArguments generateConus(uint32_t maxVertices, uint32_t maxIndexes, float4* vertices, uint16_t* indexes,
                                                uint32_t* pVerticesCount, uint32_t* pIndexesCount)
{
    ASSERT((maxVertices - *pVerticesCount) >= CONUS_VERTICES_COUNT);
    ASSERT((maxIndexes - *pIndexesCount) >= CONUS_INDEXES_COUNT);

    IndirectDrawIndexArguments result = { CONUS_INDEXES_COUNT, 0, *pIndexesCount, *pVerticesCount, 0 };
    vertices += result.mVertexOffset;
    indexes += result.mStartIndex;

    vertices[0] = f4Make(0, 0, 0, 1); // bottom
    vertices[1] = f4Make(0, 1, 0, 1); // top

    const uint16_t offsetVertex = 2;
    const float    angleStep = 2.0f * PI / CONUS_EDGES_COUNT;
    for (uint16_t i = 0; i < CONUS_EDGES_COUNT; i++)
    {
        float angle = i * angleStep;
        vertices[i + offsetVertex] = f4Make(cosf(angle), 0, sinf(angle), 1);
    }

    uint16_t offsetIndex = 0;
    for (uint16_t i = 0; i < CONUS_EDGES_COUNT; i++)
    {
        uint16_t next = offsetVertex + i + 1;
        if (i == CONUS_EDGES_COUNT - 1)
            next = offsetVertex;

        indexes[offsetIndex] = 0;
        indexes[offsetIndex + 1] = offsetVertex + i;
        indexes[offsetIndex + 2] = next;

        indexes[offsetIndex + 3] = next;
        indexes[offsetIndex + 4] = offsetVertex + i;
        indexes[offsetIndex + 5] = 1;
        offsetIndex += 6;
    }

    *pVerticesCount += CONUS_VERTICES_COUNT;
    *pIndexesCount += CONUS_INDEXES_COUNT;
    return result;
}

static IndirectDrawIndexArguments generateCylinder(uint32_t maxVertices, uint32_t maxIndexes, float4* vertices, uint16_t* indexes,
                                                   uint32_t* pVerticesCount, uint32_t* pIndexesCount)
{
    ASSERT((maxVertices - *pVerticesCount) >= CYLINDER_VERTICES_COUNT);
    ASSERT((maxIndexes - *pIndexesCount) >= CYLINDER_INDEXES_COUNT);

    IndirectDrawIndexArguments result = { CYLINDER_INDEXES_COUNT, 0, *pIndexesCount, *pVerticesCount, 0 };
    vertices += result.mVertexOffset;
    indexes += result.mStartIndex;

    const float angleStep = 2.0f * PI / CIRCLE_EDGES_COUNT;
    for (int i = 0; i < CIRCLE_EDGES_COUNT; i++)
    {
        float  angle = i * angleStep;
        float2 pos = f2Make(cosf(angle), sinf(angle));
        vertices[i * 2] = f4Make(pos.x, -1, pos.y, 1);
        vertices[i * 2 + 1] = f4Make(pos.x, 1, pos.y, 1);
    }

    uint16_t offsetIndex = 0;
    for (uint16_t i = 0; i < CIRCLE_EDGES_COUNT; i++)
    {
        uint16_t nextBottom = (i + 1) * 2;
        uint16_t nextTop = nextBottom + 1;
        if (i == CIRCLE_EDGES_COUNT - 1)
        {
            nextBottom = 0;
            nextTop = 1;
        }

        indexes[offsetIndex] = nextTop;
        indexes[offsetIndex + 1] = i * 2 + 1;
        indexes[offsetIndex + 2] = i * 2;

        indexes[offsetIndex + 3] = nextBottom;
        indexes[offsetIndex + 4] = nextTop;
        indexes[offsetIndex + 5] = i * 2;
        offsetIndex += 6;
    }

    *pVerticesCount += CYLINDER_VERTICES_COUNT;
    *pIndexesCount += CYLINDER_INDEXES_COUNT;

    return result;
}

static IndirectDrawArguments generateCircle(uint32_t maxVertices, float4* vertices, uint32_t* pVerticesCount)
{
    ASSERT((maxVertices - *pVerticesCount) >= CIRCLE_VERTICES_COUNT);

    IndirectDrawArguments result = { CIRCLE_VERTICES_COUNT, 0, *pVerticesCount, 0 };
    vertices += result.mStartVertex;

    const float angleStep = 2.0f * PI / CIRCLE_EDGES_COUNT;

    for (int i = 0; i <= CIRCLE_EDGES_COUNT; i++)
    {
        float angle = i * angleStep;
        vertices[i] = f4Make(cosf(angle), 0, sinf(angle), 1);
    }
    *pVerticesCount += CIRCLE_VERTICES_COUNT;
    return result;
}

static IndirectDrawArguments generateLine(uint32_t maxVertices, float4* vertices, uint32_t* pVerticesCount)
{
    ASSERT((maxVertices - *pVerticesCount) >= LINE_VERTICES_COUNT);

    IndirectDrawArguments result = { LINE_VERTICES_COUNT, 0, *pVerticesCount, 0 };
    vertices += result.mStartVertex;

    vertices[0] = f4Make(0, 0, 0, 1);
    vertices[1] = f4Make(0, 0, 1, 1);
    *pVerticesCount += LINE_VERTICES_COUNT;
    return result;
}

static IndirectDrawArguments generateCenteredRect(uint32_t maxVertices, float4* vertices, uint32_t* pVerticesCount)
{
    ASSERT((maxVertices - *pVerticesCount) >= CENTERED_RECT_VERTICES_COUNT);

    IndirectDrawArguments result = { CENTERED_RECT_VERTICES_COUNT, 0, *pVerticesCount, 0 };
    vertices += result.mStartVertex;

    vertices[0] = f4Make(-1, -1, 0, 1);
    vertices[1] = f4Make(1, -1, 0, 1);
    vertices[2] = f4Make(1, 1, 0, 1);
    vertices[3] = f4Make(-1, -1, 0, 1);
    vertices[4] = f4Make(1, 1, 0, 1);
    vertices[5] = f4Make(-1, 1, 0, 1);
    *pVerticesCount += CENTERED_RECT_VERTICES_COUNT;
    return result;
}

static IndirectDrawArguments generateRect(uint32_t maxVertices, float4* vertices, uint32_t* pVerticesCount)
{
    ASSERT((maxVertices - *pVerticesCount) >= RECT_VERTICES_COUNT);

    IndirectDrawArguments result = { RECT_VERTICES_COUNT, 0, *pVerticesCount, 0 };
    vertices += result.mStartVertex;

    vertices[0] = f4Make(0, 0, 0, 1);
    vertices[1] = f4Make(0, 1, 0, 1);
    vertices[2] = f4Make(0, 1, 1, 1);
    vertices[3] = f4Make(0, 0, 0, 1);
    vertices[4] = f4Make(0, 1, 1, 1);
    vertices[5] = f4Make(0, 0, 1, 1);
    *pVerticesCount += RECT_VERTICES_COUNT;
    return result;
}

static IndirectDrawArguments generateLineRect(uint32_t maxVertices, float4* vertices, uint32_t* pVerticesCount)
{
    ASSERT((maxVertices - *pVerticesCount) >= LINE_RECT_VERTICES_COUNT);

    IndirectDrawArguments result = { LINE_RECT_VERTICES_COUNT, 0, *pVerticesCount, 0 };
    vertices += result.mStartVertex;

    vertices[0] = f4Make(0, 0, 0, 1);
    vertices[1] = f4Make(0, 1, 0, 1);
    vertices[2] = f4Make(0, 1, 1, 1);
    vertices[3] = f4Make(0, 0, 1, 1);
    vertices[4] = f4Make(0, 0, 0, 1);
    *pVerticesCount += LINE_RECT_VERTICES_COUNT;
    return result;
}

static void addResources()
{
    uint32_t maxVertices =
        (CIRCLE_VERTICES_COUNT + CONUS_VERTICES_COUNT + CUBE_VERTICES_COUNT + CYLINDER_VERTICES_COUNT + LINE_RECT_VERTICES_COUNT +
         LINE_VERTICES_COUNT + RECT_VERTICES_COUNT + LINE_CUBE_VERTICES_COUNT + CENTERED_RECT_VERTICES_COUNT);
    uint32_t maxIndexes = (CONUS_INDEXES_COUNT + CYLINDER_INDEXES_COUNT + CUBE_INDEXES_COUNT + LINE_CUBE_INDEXES_COUNT);

    uint32_t bufferVertexSize = maxVertices * sizeof(float4);
    uint32_t bufferIndexSize = maxIndexes * sizeof(uint16_t);

    float4*   bufferVertexData = (float4*)tf_calloc(1, bufferVertexSize);
    uint16_t* bufferIndexData = (uint16_t*)tf_calloc(1, bufferIndexSize);

    uint32_t offsetVertexBuffer = 0;
    uint32_t offsetIndexBuffer = 0;

    IndirectDrawIndexArguments conus =
        generateConus(maxVertices, maxIndexes, bufferVertexData, bufferIndexData, &offsetVertexBuffer, &offsetIndexBuffer);

    IndirectDrawIndexArguments cube =
        generateCube(maxVertices, maxIndexes, bufferVertexData, bufferIndexData, &offsetVertexBuffer, &offsetIndexBuffer);

    IndirectDrawIndexArguments cylinder =
        generateCylinder(maxVertices, maxIndexes, bufferVertexData, bufferIndexData, &offsetVertexBuffer, &offsetIndexBuffer);

    IndirectDrawArguments rect = generateRect(maxVertices, bufferVertexData, &offsetVertexBuffer);
    IndirectDrawArguments line = generateLine(maxVertices, bufferVertexData, &offsetVertexBuffer);
    IndirectDrawArguments lineRect = generateLineRect(maxVertices, bufferVertexData, &offsetVertexBuffer);
    IndirectDrawArguments lineCircle = generateCircle(maxVertices, bufferVertexData, &offsetVertexBuffer);

    IndirectDrawArguments      centeredRect = generateCenteredRect(maxVertices, bufferVertexData, &offsetVertexBuffer);
    IndirectDrawIndexArguments lineCube =
        generateLineCube(maxVertices, maxIndexes, bufferVertexData, bufferIndexData, &offsetVertexBuffer, &offsetIndexBuffer);

    line.mInstanceCount = H_LINE_COUNT;
    line.mStartInstance = H_LINE_START;
    pGizmoSystem->mGizmoHandlesMeshes.mLine = line;

    conus.mInstanceCount = H_CONUS_COUNT;
    conus.mStartInstance = H_CONUS_START;
    pGizmoSystem->mGizmoHandlesMeshes.mConus = conus;

    cube.mInstanceCount = H_CENTER_BOX_COUNT;
    cube.mStartInstance = H_CENTER_BOX_START;
    pGizmoSystem->mGizmoHandlesMeshes.mCenterBox = cube;

    rect.mInstanceCount = H_RECT_COUNT;
    rect.mStartInstance = H_RECT_START;
    pGizmoSystem->mGizmoHandlesMeshes.mRect = rect;

    lineRect.mInstanceCount = H_LINE_RECT_COUNT;
    lineRect.mStartInstance = H_LINE_RECT_START;
    pGizmoSystem->mGizmoHandlesMeshes.mLineRect = lineRect;

    cube.mInstanceCount = H_SCALE_BOX_COUNT;
    cube.mStartInstance = H_SCALE_BOX_START;
    pGizmoSystem->mGizmoHandlesMeshes.mScaleBox = cube;

    cylinder.mInstanceCount = H_CYLINDER_COUNT;
    cylinder.mStartInstance = H_CYLINDER_START;
    pGizmoSystem->mGizmoHandlesMeshes.mCylinder = cylinder;

    lineCircle.mInstanceCount = H_CIRCLE_COUNT;
    lineCircle.mStartInstance = H_CIRCLE_START;
    pGizmoSystem->mGizmoHandlesMeshes.mCircle = lineCircle;

    lineCube.mInstanceCount = B_BOX_COUNT;
    lineCube.mStartInstance = B_BOX_START;
    pGizmoSystem->mGizmoBoundMeshes.mCube = lineCube;

    centeredRect.mInstanceCount = B_POINT_COUNT;
    centeredRect.mStartInstance = B_POINT_START;
    pGizmoSystem->mGizmoBoundMeshes.mPoints = centeredRect;

    BufferLoadDesc gizmoVbDesc = { 0 };
    gizmoVbDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_VERTEX_BUFFER;
    gizmoVbDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
    gizmoVbDesc.mDesc.mSize = bufferVertexSize;
    gizmoVbDesc.mDesc.pName = "GizmoVertexBuffer";
    gizmoVbDesc.pData = bufferVertexData;
    gizmoVbDesc.ppBuffer = &pGizmoSystem->pGizmoVertexBuffer;
    addResource_Buffer(&gizmoVbDesc, NULL);

    BufferLoadDesc gizmoIbDesc = { 0 };
    gizmoIbDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_INDEX_BUFFER;
    gizmoIbDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_GPU_ONLY;
    gizmoIbDesc.mDesc.mSize = bufferIndexSize;
    gizmoIbDesc.mDesc.pName = "GizmoIndexBuffer";
    gizmoIbDesc.pData = bufferIndexData;
    gizmoIbDesc.ppBuffer = &pGizmoSystem->pGizmoIndexBuffer;
    addResource_Buffer(&gizmoIbDesc, NULL);

    BufferLoadDesc ubDesc = { 0 };
    ubDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    ubDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
    ubDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
    ubDesc.pData = NULL;
    ubDesc.mDesc.pName = "GizmoUniformBuffer";
    ubDesc.mDesc.mSize = UNIFORM_BUFFER_ALIGNMENT * pGizmoSystem->mFrameCount;
    ubDesc.ppBuffer = &pGizmoSystem->pUniformBuffer;
    addResource_Buffer(&ubDesc, NULL);

    DescriptorSetDesc descPerFrame = { 0 };
    descPerFrame.mDescriptorCount = 1;
    descPerFrame.mIndex = 2;
    descPerFrame.mMaxSets = pGizmoSystem->mFrameCount;
    descPerFrame.mNodeIndex = 0;
    Descriptor desc = { 0 };
    desc.mType = DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    desc.mCount = pGizmoSystem->mFrameCount;
    IF_VALIDATE_DESCRIPTOR(desc.mSetIndex = 2);
    desc.mOffset = 0;
    descPerFrame.pDescriptors = &desc;
    addDescriptorSet(pGizmoSystem->pRenderer, &descPerFrame, &pGizmoSystem->pDescriptorSetPerFrame);

    DescriptorDataRange range = { 0 };
    range.mStructStride = sizeof(float4x4);
    range.mSize = sizeof(float4x4);

    DescriptorData param = { 0 };
    param.ppBuffers = &pGizmoSystem->pUniformBuffer;
    param.pRanges = &range;
    for (uint32_t i = 0; i < pGizmoSystem->mFrameCount; i++)
    {
        range.mOffset = UNIFORM_BUFFER_ALIGNMENT * i;
        updateDescriptorSet(pGizmoSystem->pRenderer, i, pGizmoSystem->pDescriptorSetPerFrame, 1, &param);
    }

    waitForAllResourceLoads();

    tf_free(bufferVertexData);
    tf_free(bufferIndexData);
}

static void removeResources()
{
    removeResource_Buffer(pGizmoSystem->pGizmoVertexBuffer);
    removeResource_Buffer(pGizmoSystem->pGizmoIndexBuffer);
    removeDescriptorSet(pGizmoSystem->pRenderer, pGizmoSystem->pDescriptorSetPerFrame);
    removeResource_Buffer(pGizmoSystem->pUniformBuffer);
}

static void addShaders()
{
    ShaderLoadDesc gizmoShader = { 0 };
    gizmoShader.mVert.pFileName = "gizmo.vert";
    gizmoShader.mFrag.pFileName = "gizmo.frag";

    ShaderLoadDesc gizmoFaceShader = { 0 };
    gizmoFaceShader.mVert.pFileName = "gizmoFace.vert";
    gizmoFaceShader.mFrag.pFileName = "gizmo.frag";

    ShaderLoadDesc gizmoLocalInstanceShader = { 0 };
    gizmoLocalInstanceShader.mVert.pFileName = "gizmoLocalInstance.vert";
    gizmoLocalInstanceShader.mFrag.pFileName = "gizmo.frag";

    addShader(pGizmoSystem->pRenderer, &gizmoShader, &pGizmoSystem->pGizmoShader);
    addShader(pGizmoSystem->pRenderer, &gizmoFaceShader, &pGizmoSystem->pGizmoFaceShader);
    addShader(pGizmoSystem->pRenderer, &gizmoLocalInstanceShader, &pGizmoSystem->pGizmoLocalInstanceShader);
}

static void removeShaders()
{
    removeShader(pGizmoSystem->pRenderer, pGizmoSystem->pGizmoShader);
    removeShader(pGizmoSystem->pRenderer, pGizmoSystem->pGizmoFaceShader);
    removeShader(pGizmoSystem->pRenderer, pGizmoSystem->pGizmoLocalInstanceShader);
}

static void addPipelines(const GizmoSystemLoadDesc* pGizmoSystemLoadDesc)
{
    RasterizerStateDesc rasterizerStateDesc;
    memset(&rasterizerStateDesc, 0, sizeof(RasterizerStateDesc));

    DepthStateDesc depthStateDesc = { 0 };
    depthStateDesc.mDepthTest = true;
    depthStateDesc.mDepthWrite = true;
    depthStateDesc.mDepthFunc = CMP_GEQUAL;

    TinyImageFormat mainColorFormat = pGizmoSystemLoadDesc->mColorFormat;

    PipelineDesc desc = { 0 };
    desc.mType = PIPELINE_TYPE_GRAPHICS;
    desc.mGraphicsDesc.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
    desc.mGraphicsDesc.mRenderTargetCount = 1;
    desc.mGraphicsDesc.pDepthState = &depthStateDesc;
    desc.mGraphicsDesc.pColorFormats = &mainColorFormat;
    desc.mGraphicsDesc.mSampleCount = pGizmoSystemLoadDesc->mSampleCount;
    desc.mGraphicsDesc.mSampleQuality = pGizmoSystemLoadDesc->mSampleQuality;
    desc.mGraphicsDesc.mDepthStencilFormat = pGizmoSystemLoadDesc->mDepthsFormat;
    desc.mGraphicsDesc.mVRFoveatedRendering = true;
    desc.mGraphicsDesc.pRasterizerState = &rasterizerStateDesc;

    VertexLayout vertexLayout = { 0 };
    vertexLayout.mBindingCount = 2;
    vertexLayout.mBindings[0].mStride = sizeof(float3);
    vertexLayout.mBindings[0].mRate = VERTEX_BINDING_RATE_VERTEX;
    vertexLayout.mBindings[1].mStride = sizeof(float4x4) + sizeof(float4);
    vertexLayout.mBindings[1].mRate = VERTEX_BINDING_RATE_INSTANCE;
    vertexLayout.mAttribCount = 6;
    vertexLayout.mAttribs[0].mSemantic = SEMANTIC_POSITION;
    vertexLayout.mAttribs[0].mFormat = TinyImageFormat_R32G32B32A32_SFLOAT;
    vertexLayout.mAttribs[0].mBinding = 0;
    vertexLayout.mAttribs[0].mLocation = 0;
    vertexLayout.mAttribs[0].mOffset = 0;

    for (uint32_t i = 1; i < 5; i++)
    {
        vertexLayout.mAttribs[i].mSemantic = (ShaderSemantic)(SEMANTIC_TEXCOORD0 + (i - 1));
        vertexLayout.mAttribs[i].mFormat = TinyImageFormat_R32G32B32A32_SFLOAT;
        vertexLayout.mAttribs[i].mBinding = 1;
        vertexLayout.mAttribs[i].mLocation = i;
        vertexLayout.mAttribs[i].mOffset = sizeof(float4) * (i - 1);
    }
    vertexLayout.mAttribs[5].mSemantic = SEMANTIC_COLOR;
    vertexLayout.mAttribs[5].mFormat = TinyImageFormat_R32G32B32A32_SFLOAT;
    vertexLayout.mAttribs[5].mBinding = 1;
    vertexLayout.mAttribs[5].mLocation = 5;
    vertexLayout.mAttribs[5].mOffset = sizeof(float4) * 4;

    desc.mGraphicsDesc.pVertexLayout = &vertexLayout;

    //
    desc.mGraphicsDesc.pShaderProgram = pGizmoSystem->pGizmoFaceShader;
    addPipeline(pGizmoSystem->pRenderer, &desc, &pGizmoSystem->pGizmoFaceOpaquePipeline);

    //
    desc.mGraphicsDesc.pShaderProgram = pGizmoSystem->pGizmoLocalInstanceShader;
    rasterizerStateDesc.mCullMode = CULL_MODE_BACK;
    addPipeline(pGizmoSystem->pRenderer, &desc, &pGizmoSystem->pGizmoLocalInstancePipeline);

    desc.mGraphicsDesc.mPrimitiveTopo = PRIMITIVE_TOPO_LINE_LIST;
    addPipeline(pGizmoSystem->pRenderer, &desc, &pGizmoSystem->pGizmoLocalInstanceLinesPipeline);

    //
    desc.mGraphicsDesc.pShaderProgram = pGizmoSystem->pGizmoShader;
    desc.mGraphicsDesc.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
    addPipeline(pGizmoSystem->pRenderer, &desc, &pGizmoSystem->pGizmoOpaquePipeline);

    desc.mGraphicsDesc.mPrimitiveTopo = PRIMITIVE_TOPO_LINE_STRIP;
    addPipeline(pGizmoSystem->pRenderer, &desc, &pGizmoSystem->pGizmoStripLinesPipeline);

    desc.mGraphicsDesc.mPrimitiveTopo = PRIMITIVE_TOPO_LINE_LIST;
    addPipeline(pGizmoSystem->pRenderer, &desc, &pGizmoSystem->pGizmoListLinesPipeline);

    BlendStateDesc blend;
    memset(&blend, 0, sizeof(BlendStateDesc));
    blend.mBlendModes[0] = BM_ADD;
    blend.mBlendAlphaModes[0] = BM_ADD;
    blend.mColorWriteMasks[0] = COLOR_MASK_ALL;
    blend.mAlphaToCoverage = false;
    blend.mIndependentBlend = false;
    blend.mSrcFactors[0] = BC_SRC_ALPHA;
    blend.mSrcAlphaFactors[0] = BC_SRC_ALPHA;
    blend.mDstFactors[0] = BC_ONE_MINUS_SRC_ALPHA;
    blend.mDstAlphaFactors[0] = BC_ONE_MINUS_SRC_ALPHA;
    blend.mRenderTargetMask = BLEND_STATE_TARGET_0;

    desc.mGraphicsDesc.pBlendState = &blend;
    desc.mGraphicsDesc.pDepthState = NULL;
    desc.mGraphicsDesc.mPrimitiveTopo = PRIMITIVE_TOPO_TRI_LIST;
    rasterizerStateDesc.mCullMode = CULL_MODE_NONE;
    addPipeline(pGizmoSystem->pRenderer, &desc, &pGizmoSystem->pGizmoTransparentPipeline);
}

static void removePipelines()
{
    removePipeline(pGizmoSystem->pRenderer, pGizmoSystem->pGizmoOpaquePipeline);
    removePipeline(pGizmoSystem->pRenderer, pGizmoSystem->pGizmoFaceOpaquePipeline);
    removePipeline(pGizmoSystem->pRenderer, pGizmoSystem->pGizmoListLinesPipeline);
    removePipeline(pGizmoSystem->pRenderer, pGizmoSystem->pGizmoStripLinesPipeline);
    removePipeline(pGizmoSystem->pRenderer, pGizmoSystem->pGizmoTransparentPipeline);

    removePipeline(pGizmoSystem->pRenderer, pGizmoSystem->pGizmoLocalInstancePipeline);
    removePipeline(pGizmoSystem->pRenderer, pGizmoSystem->pGizmoLocalInstanceLinesPipeline);
}

/****************************************************************************/
// MARK: - Private Static Gizmo Common
/****************************************************************************/

static GizmoInnerData* addGizmoInnerData(uint32_t countInstances)
{
    GizmoInnerData* pInnerData = tf_calloc(1, sizeof(GizmoInnerData));
    memset(pInnerData, 0, sizeof(GizmoInnerData));

    pInnerData->mSizeWriteInstance = sizeof(GizmoInstanceData) * countInstances;
    pInnerData->pWriteInstance = (GizmoInstanceData*)tf_calloc(1, sizeof(GizmoInstanceData) * countInstances);

    BufferLoadDesc gizmoInDesc = { 0 };
    gizmoInDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_VERTEX_BUFFER;
    gizmoInDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
    gizmoInDesc.mDesc.pName = "GizmoInstanceBuffer";
    gizmoInDesc.mDesc.mSize = pInnerData->mSizeWriteInstance * pGizmoSystem->mFrameCount;
    gizmoInDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
    gizmoInDesc.pData = NULL;
    gizmoInDesc.ppBuffer = &pInnerData->pGizmoInstanceBuffer;
    addResource_Buffer(&gizmoInDesc, NULL);

    waitForAllResourceLoads();

    return pInnerData;
}

static void sortGizmoByRenderOrder()
{
    size_t len = arrlen(pGizmoSystem->ppGizmo);
    arrsetlen(pGizmoSystem->pGizmoSortingArray, len);
    arrsetlen(pGizmoSystem->ppGizmoSortedTemp, len);

    for (size_t i = 0; i < len; i++)
    {
        uint32_t index = (uint32_t)i;
        uint32_t priority = (pGizmoSystem->ppGizmo[index]->mRenderOrder) << (sizeof(uint16_t) * 8);
        priority = priority | pGizmoSystem->ppGizmo[index]->mRenderOrderOffset;

        uint64_t sortData = ((uint64_t)priority << (sizeof(uint32_t) * 8)) | index;
        pGizmoSystem->pGizmoSortingArray[i] = sortData;
    }

    sortUInt64(pGizmoSystem->pGizmoSortingArray, len);

    for (size_t i = 0; i < len; i++)
    {
        uint64_t sortData = pGizmoSystem->pGizmoSortingArray[i];
        uint32_t index = sortData & UINT32_MAX;
        pGizmoSystem->ppGizmoSortedTemp[i] = pGizmoSystem->ppGizmo[index];
    }

    Gizmo** ppTemp = pGizmoSystem->ppGizmoSortedTemp;
    pGizmoSystem->ppGizmoSortedTemp = pGizmoSystem->ppGizmo;
    pGizmoSystem->ppGizmo = ppTemp;
}

static void setupNewCameraMatrixes(const GizmoUpdateCameraDesc* pCameraDesc)
{
    pGizmoSystem->mMatrixes.mCameraProjection = pCameraDesc->mProjection;
    pGizmoSystem->mMatrixes.mCameraWorldToLocal = pCameraDesc->mCameraWorldtoLocal;
}

static void updateUniformBuffer(uint32_t frameIdx)
{
    BufferUpdateDesc uniformData = { pGizmoSystem->pUniformBuffer, frameIdx * UNIFORM_BUFFER_ALIGNMENT, sizeof(pGizmoSystem->mMatrixes) };
    beginUpdateResource_Buffer(&uniformData);
    memcpy(uniformData.pMappedData, &pGizmoSystem->mMatrixes, sizeof(pGizmoSystem->mMatrixes));
    endUpdateResource_Buffer(&uniformData);
}

static void updateGizmoBuffers(GizmoInnerData* pInnerData, uint32_t frameIdx)
{
    BufferUpdateDesc instances = { pInnerData->pGizmoInstanceBuffer, frameIdx * pInnerData->mSizeWriteInstance,
                                   pInnerData->mSizeWriteInstance };
    beginUpdateResource_Buffer(&instances);
    memcpy(instances.pMappedData, pInnerData->pWriteInstance, pInnerData->mSizeWriteInstance);
    endUpdateResource_Buffer(&instances);
}

static float4x4 makePointInstanceMatrix(float3 point, float scale)
{
    return f4x4InitRows(scale, 0, 0, point.x, 0, scale, 0, point.y, 0, 0, scale, point.z, 0, 0, 0, 1);
}

static void calculateVisibility(Gizmo* pGizmo, const GizmoUpdateCameraDesc* pCameraDesc, float scale)
{
    GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
    float3          localPos = f4GetXYZ(f4x4Mulf4(pCameraDesc->mCameraWorldtoLocal, f4Fromf3(*pGizmo->pPosition, 1)));
    float           distance = fabsf(localPos.z);
    pInnerData->mVisibility.mScaleForCamera = distance * scale * pCameraDesc->mFovTangent;
    pInnerData->mVisibility.mBasicScale = scale;
    pInnerData->mVisibility.mFovTangent = pCameraDesc->mFovTangent;
    pInnerData->mVisibility.mIsVisible = localPos.z > pCameraDesc->mNearPlane;
}

static void calculateCameraUpdateData(const GizmoUpdateCameraDesc* pCameraDesc, float2 mousePosition, GizmoUpdateData* pUpdateData)
{
    pUpdateData->mCameraLocalToWorld = pCameraDesc->mCameraLocalToWorld;
    pUpdateData->mCameraWorldtoLocal = pCameraDesc->mCameraWorldtoLocal;
    pUpdateData->mCameraFovTangent = pCameraDesc->mFovTangent;

    // ray
    float3 rayOrigin = f4GetXYZ(f4x4Mulf4(pCameraDesc->mCameraLocalToWorld, f4Make(0, 0, 0, 1)));

    float3 rayDirection;

    {
        float3 mouseProj = f3Make(mousePosition.x * 2.0f - 1.0f, mousePosition.y * 2.0f - 1.0f, pCameraDesc->mNearPlane);

        float farPlane = pCameraDesc->mFarPlane;

        mouseProj = f3Make(mouseProj.x * farPlane * pCameraDesc->mFovTangent,
                           -mouseProj.y * farPlane * pCameraDesc->mFovTangent * pCameraDesc->mAspectInverse, farPlane);

        float4 viewPos = f4Normalize(f4Fromf3(mouseProj, 0.0f));
        viewPos = f4x4Mulf4(pCameraDesc->mCameraLocalToWorld, viewPos);

        rayDirection = f4GetXYZ(viewPos);
        rayDirection = f3Normalize(rayDirection);
    }

    pUpdateData->mCameraForward = f4GetXYZ(f4x4GetCol(pCameraDesc->mCameraLocalToWorld, 2));
    pUpdateData->mCameraPosition = rayOrigin;
    pUpdateData->mRayOrigin = rayOrigin;
    pUpdateData->mRayDirection = rayDirection;
    pUpdateData->mRayEnd = f3Add(pUpdateData->mRayOrigin, f3MulScalar(pUpdateData->mRayDirection, pCameraDesc->mFarPlane));
    pUpdateData->mMousePosition = mousePosition;
}

static void calculateGizmoUpdateData(Gizmo* pGizmo, GizmoUpdateData* pUpdateData)
{
    float4x4 inverseTRS = f4x4Transpose(f4x4RotationQuat(*pGizmo->pRotation));
    inverseTRS = f4x4Mul(inverseTRS, f4x4Translation(f3MulScalar(*pGizmo->pPosition, -1)));
    float3x3 gizmoRotM = f3x3RotationQuat(*pGizmo->pRotation);

    pUpdateData->mDirectionToGizmo = f3Normalize(f3Sub(*pGizmo->pPosition, pUpdateData->mCameraPosition));
    pUpdateData->mLocalDirectionToGizmo = f3x3Mulf3(f3x3Transpose(gizmoRotM), pUpdateData->mDirectionToGizmo);
    pUpdateData->mLocalRayOrigin = f4GetXYZ(f4x4Mulf4(inverseTRS, f4Fromf3(pUpdateData->mRayOrigin, 1)));
    pUpdateData->mLocalRayDirection = f4GetXYZ(f4x4Mulf4(inverseTRS, f4Fromf3(pUpdateData->mRayDirection, 0)));
    pUpdateData->mGizmoPosition = *pGizmo->pPosition;
    pUpdateData->mGizmoScale = ((GizmoInnerData*)pGizmo->pGizmo)->mVisibility.mScaleForCamera;
    pUpdateData->mGizmoRight = f3x3GetCol(gizmoRotM, 0);
    pUpdateData->mGizmoUp = f3x3GetCol(gizmoRotM, 1);
    pUpdateData->mGizmoForward = f3x3GetCol(gizmoRotM, 2);
}

static void finishContactData(const GizmoUpdateData* pData, GizmoContactData* pContactData)
{
    pContactData->distanceToContact = f3Length(f3Sub(pData->mRayOrigin, pContactData->mContactPosition));
    pContactData->mMousePosition = pData->mMousePosition;
}

static void transformLocalToWorld(const Gizmo* pGizmo, float3 p, float3* pP)
{
    p = f4GetXYZ(f4x4Mulf4(f4x4RotationQuat(*pGizmo->pRotation), f4Fromf3(p, 1)));
    *pP = f3Add(p, *pGizmo->pPosition);
}

static float3 safeClosestPointSegnemntRay(float3 sOrigin, float3 sDir, float3 sEnd, float3 rOrgin, float3 rDir)
{
    float3 dirToOrigin = f3Normalize(f3Sub(rOrgin, sOrigin));
    float3 otherNormal = f3Cross(rDir, dirToOrigin);
    otherNormal = f3Cross(otherNormal, rDir);
    otherNormal = f3Normalize(otherNormal);
    float4 plane = makePlaneAsFloat4(otherNormal, rOrgin);

    float3 planeContact;
    if (!intersectionRayDistPlane(sOrigin, sDir, plane, &planeContact))
    {
        planeContact = projectPointOnPlane(sEnd, plane);
    }

    float d = f3Dot(rDir, f3Sub(planeContact, rOrgin));
    return f3Add(rOrgin, f3MulScalar(rDir, d));
}

static bool moveContact(const GizmoContactData* pStartContact, const GizmoUpdateData* pData, float3* pPoint)
{
    float4x4 inverseTRS = pData->mCameraWorldtoLocal;
    float3   localOriginData = f4GetXYZ(f4x4Mulf4(inverseTRS, f4Fromf3(pStartContact->mOrigin, 1)));
    float3   localContactData = f4GetXYZ(f4x4Mulf4(inverseTRS, f4Fromf3(pStartContact->mContactPosition, 1)));
    float3   localDirectionData = f3Normalize(f4GetXYZ(f4x4Mulf4(inverseTRS, f4Fromf3(pStartContact->mDirection, 0))));

    float3 localRayOrigin = f4GetXYZ(f4x4Mulf4(inverseTRS, f4Fromf3(pData->mRayOrigin, 1)));
    float3 localRayEnd = f4GetXYZ(f4x4Mulf4(inverseTRS, f4Fromf3(pData->mRayEnd, 1)));
    float3 localRayDirection = f3Normalize(f4GetXYZ(f4x4Mulf4(inverseTRS, f4Fromf3(pData->mRayDirection, 0))));

    float3 localNewPoint = f3Make(0, 0, 0);
    float3 localMoveDirection = f3Make(0, 0, 0);
    if (pStartContact->mContactType == GIZMO_CONTACT_SEGMENT)
    {
        localNewPoint = safeClosestPointSegnemntRay(localRayOrigin, localRayDirection, localRayEnd, localOriginData, localDirectionData);
        localMoveDirection = localDirectionData;
    }
    else
    {
        if (fabsf(localDirectionData.z) <= FLT_EPSILON)
            return false;

        float4 testPlane = makePlaneAsFloat4(localDirectionData, localOriginData);
        if (!intersectionRayDistPlane(localRayOrigin, localRayDirection, testPlane, &localNewPoint))
        {
            localNewPoint = projectPointOnPlane(localRayEnd, testPlane);
        }

        localMoveDirection = f3Normalize(f3Sub(localContactData, localOriginData));
    }

    float3 localStartPosition = f3Make(0, 0, 0);

    float cosDir = localMoveDirection.z;
    if (fabsf(cosDir) <= FLT_EPSILON)
    {
        localStartPosition = localNewPoint;
    }
    else
    {
        float t = localNewPoint.z;
        localStartPosition = f3Add(localNewPoint, f3MulScalar(localMoveDirection, (-t / cosDir)));
    }

    float lastScale = pStartContact->mScaleWithoutDistance * pData->mCameraFovTangent *
                      (f3Length(f3Sub(pStartContact->mContactPosition, pStartContact->mOrigin)) / pStartContact->mScaleWithDistance);

    float3 diff = f3Sub(localNewPoint, localStartPosition);
    float  distToNewPoint = f3Length(diff);
    float3 locDirToNewPoint = f3Make(0, 0, 0);
    if (distToNewPoint > FLT_EPSILON)
        locDirToNewPoint = f3Normalize(diff);

    cosDir *= sign(f3Dot(f3Sub(localContactData, localOriginData), localMoveDirection));
    float t = distToNewPoint / (1.0f + cosDir * lastScale);

    float3 locFinalPosition = f3Add(localStartPosition, f3MulScalar(locDirToNewPoint, t));
    *pPoint = f4GetXYZ(f4x4Mulf4(pData->mCameraLocalToWorld, f4Fromf3(locFinalPosition, 1)));
    return true;
}

static void changeGizmoPosition(const Gizmo* pGizmo, float3 pos)
{
    float3 old = *pGizmo->pPosition;
    if (!(old.x == pos.x && old.y == pos.y && old.z == pos.z))
    {
        *pGizmo->pPosition = pos;
        if (pGizmo->pOnPositionChange != NULL)
        {
            pGizmo->pOnPositionChange(pGizmo->pOnPositionChangeUserData, old, pos);
        }
    }
}

static void changeGizmoRotation(const Gizmo* pGizmo, quat rot)
{
    quat old = *pGizmo->pRotation;
    if (!(old.x == rot.x && old.y == rot.y && old.z == rot.z && old.w == rot.w))
    {
        *pGizmo->pRotation = rot;
        if (pGizmo->pOnRotationChange != NULL)
        {
            pGizmo->pOnRotationChange(pGizmo->pOnRotationChangeUserData, old, rot);
        }
    }
}

static void changeGizmoScale(const Gizmo* pGizmo, float3 scale)
{
    float3 old = *pGizmo->pScale;
    if (!(old.x == scale.x && old.y == scale.y && old.z == scale.z))
    {
        *pGizmo->pScale = scale;
        if (pGizmo->pOnScaleChange != NULL)
        {
            pGizmo->pOnScaleChange(pGizmo->pOnScaleChangeUserData, old, scale);
        }
    }
}

static void gizmoReset(Gizmo* pGizmo)
{
    GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
    pInnerData->mHasContact = false;
    pInnerData->mFrontAxis = 0;
    pInnerData->mScaleOffset = f3Make(1, 1, 1);
}

static void drawQueue(Cmd* pCmd, uint32_t frameIdx, GizmoDrawQueue queue, uint32_t start, uint32_t end)
{
    for (size_t i = start; i < end; i++)
    {
        Gizmo* pGizmo = pGizmoSystem->ppGizmo[i];
        if (!gizmoIsActive(pGizmo) || !gizmoIsValid(pGizmo))
        {
            continue;
        }
        GizmoInnerData* innerData = (GizmoInnerData*)pGizmo->pGizmo;
        innerData->pDraw(innerData, pCmd, frameIdx, queue);
    }
}

/****************************************************************************/
// MARK: - Private Static Gizmo Handles
/****************************************************************************/

static void calculateHandlesVisibility(Gizmo* pGizmo, const GizmoUpdateCameraDesc* pCameraDesc)
{
    calculateVisibility(pGizmo, pCameraDesc, ((GizmoHandlesStyleDesc*)pGizmo->pStyleGizmo)->mScale);
}

static GizmoAxis getFrontRotateAxis(const Gizmo* pGizmo, const GizmoUpdateCameraDesc* pCameraDesc)
{
    float3 cameraPos = f4GetXYZ(f4x4Mulf4(pCameraDesc->mCameraLocalToWorld, f4Make(0, 0, 0, 1)));
    float3 gizmoPos = *pGizmo->pPosition;
    float3 dir = f3Normalize(f3Sub(gizmoPos, cameraPos));

    float3x3 rot = f3x3RotationQuat(*pGizmo->pRotation);
    float3   gizmoRight = f3x3Mulf3(rot, f3Make(1, 0, 0));
    float3   gizmoUp = f3x3Mulf3(rot, f3Make(0, 1, 0));
    float3   gizmoForward = f3x3Mulf3(rot, f3Make(0, 0, 1));

    const float activeFrontAngle = 0.90f;
    if (fabsf(f3Dot(dir, gizmoForward)) >= activeFrontAngle)
        return GIZMO_AXIS_Z;
    else if (fabsf(f3Dot(dir, gizmoUp)) >= activeFrontAngle)
        return GIZMO_AXIS_Y;
    else if (fabsf(f3Dot(dir, gizmoRight)) >= activeFrontAngle)
        return GIZMO_AXIS_X;

    return GIZMO_AXIS_NONE;
}

static bool getActiveMoveScaleAxis(const Gizmo* pGizmo, const GizmoUpdateData* pData, GizmoContactData* pContactData)
{
    GizmoHandlesStyleDesc* pStyle = (GizmoHandlesStyleDesc*)pGizmo->pStyleGizmo;
    pContactData->mScaleWithoutDistance = pStyle->mScale;
    pContactData->mScaleWithDistance = pData->mGizmoScale;

    // center cube
    {
        float sizeCube = pStyle->mSizeCenterCube * pData->mGizmoScale;
        AABB  aabb;
        aabb.min = f3AlignedMake(-sizeCube, -sizeCube, -sizeCube);
        aabb.max = f3AlignedMake(sizeCube, sizeCube, sizeCube);

        float3 localContact = f3Make(0, 0, 0);
        if (intersectionRayAABB(pData->mLocalRayOrigin, pData->mLocalRayDirection, aabb, &localContact))
        {
            pContactData->mContactType = GIZMO_CONTACT_PLANE;
            pContactData->mOrigin = pData->mGizmoPosition;
            pContactData->mDirection = pData->mCameraForward;
            transformLocalToWorld(pGizmo, localContact, &pContactData->mContactPosition);
            pContactData->mAxisType = GIZMO_AXIS_XYZ;
            return true;
        }
    }

    // axises
    {
        float3 startAxisSegment = pData->mGizmoPosition;
        float3 endAxisSegmentX = f3Add(startAxisSegment, f3MulScalar(pData->mGizmoRight, pData->mGizmoScale));
        float3 endAxisSegmentY = f3Add(startAxisSegment, f3MulScalar(pData->mGizmoUp, pData->mGizmoScale));
        float3 endAxisSegmentZ = f3Add(startAxisSegment, f3MulScalar(pData->mGizmoForward, pData->mGizmoScale));

        float detectAxisDist = pStyle->mSizeEdgeCube * pData->mGizmoScale;
        detectAxisDist *= detectAxisDist; // s quare

        pContactData->mContactType = GIZMO_CONTACT_SEGMENT;

        float  s = 0.0f;
        float  t = 0.0f;
        float3 c1 = f3Make(0, 0, 0);
        float3 c2 = f3Make(0, 0, 0);
        float  distToX =
            closestPointRaySegment(pData->mRayOrigin, pData->mRayDirection, startAxisSegment, endAxisSegmentX, &s, &t, &c1, &c2);
        if (distToX <= detectAxisDist)
        {
            pContactData->mOrigin = pData->mGizmoPosition;
            pContactData->mDirection = pData->mGizmoRight;
            pContactData->mContactPosition = c2;
            pContactData->mAxisType = GIZMO_AXIS_X;
            return true;
        }

        float distToY =
            closestPointRaySegment(pData->mRayOrigin, pData->mRayDirection, startAxisSegment, endAxisSegmentY, &s, &t, &c1, &c2);
        if (distToY <= detectAxisDist)
        {
            pContactData->mOrigin = pData->mGizmoPosition;
            pContactData->mDirection = pData->mGizmoUp;
            pContactData->mContactPosition = c2;
            pContactData->mAxisType = GIZMO_AXIS_Y;
            return true;
        }

        float distToZ =
            closestPointRaySegment(pData->mRayOrigin, pData->mRayDirection, startAxisSegment, endAxisSegmentZ, &s, &t, &c1, &c2);
        if (distToZ <= detectAxisDist)
        {
            pContactData->mOrigin = pData->mGizmoPosition;
            pContactData->mDirection = pData->mGizmoForward;
            pContactData->mContactPosition = c2;
            pContactData->mAxisType = GIZMO_AXIS_Z;
            return true;
        }
    }

    // planes
    {
        float offsetRect = pStyle->mOffsetPlaneRect * pData->mGizmoScale;
        float sizeRect = pStyle->mSizePlaneRect * pData->mGizmoScale;

        int    resIndex = -1;
        float3 directions[3] = { pData->mGizmoRight, pData->mGizmoUp, pData->mGizmoForward };
        float3 contact = f3Make(0, 0, 0);
        for (int i = 0; i < 3; i++)
        {
            float n[3] = { 0, 0, 0 };
            n[i] = 1.0f;
            float offset[3] = { offsetRect, offsetRect, offsetRect };
            offset[i] = 0.0f;

            if (intersectionRayDistPlane(pData->mLocalRayOrigin, pData->mLocalRayDirection, f4Make(n[0], n[1], n[2], 0), &contact))
            {
                float3 rL = f3DivScalar(f3Sub(contact, f3Make(offset[0], offset[1], offset[2])), sizeRect);
                offset[0] = rL.x;
                offset[1] = rL.y;
                offset[2] = rL.z;
                offset[i] = 0.5f;
                rL = f3Make(offset[0], offset[1], offset[2]);
                if (rL.x >= 0.0f && rL.x <= 1.0f && rL.y >= 0.0f && rL.y <= 1.0f && rL.z >= 0.0f && rL.z <= 1.0f)
                {
                    resIndex = i;
                    break;
                }
            }
        }

        if (resIndex != -1)
        {
            pContactData->mContactType = GIZMO_CONTACT_PLANE;
            pContactData->mOrigin = pData->mGizmoPosition;
            pContactData->mDirection = directions[resIndex];
            transformLocalToWorld(pGizmo, contact, &pContactData->mContactPosition);

            if (resIndex == 0)
                pContactData->mAxisType = GIZMO_AXIS_YZ;
            else if (resIndex == 1)
                pContactData->mAxisType = GIZMO_AXIS_XZ;
            else
                pContactData->mAxisType = GIZMO_AXIS_XY;
            return true;
        }
    }
    return false;
}

static bool getActiveRotateAxis(const Gizmo* pGizmo, const GizmoUpdateData* pData, GizmoContactData* pContactData)
{
    GizmoHandlesStyleDesc* pStyle = (GizmoHandlesStyleDesc*)pGizmo->pStyleGizmo;
    GizmoInnerData*        pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
    pContactData->mScaleWithoutDistance = pStyle->mScale;
    pContactData->mScaleWithDistance = pData->mGizmoScale;

    uint32_t axises[3] = { GIZMO_AXIS_X, GIZMO_AXIS_Y, GIZMO_AXIS_Z };

    float3 axisesDirections[3] = { pData->mGizmoRight, pData->mGizmoUp, pData->mGizmoForward };

    float3 startAxisSegment = pData->mGizmoPosition;
    float3 axisesEnd[3] = { f3Add(startAxisSegment, f3MulScalar(axisesDirections[0], pData->mGizmoScale)),
                            f3Add(startAxisSegment, f3MulScalar(axisesDirections[1], pData->mGizmoScale)),
                            f3Add(startAxisSegment, f3MulScalar(axisesDirections[2], pData->mGizmoScale)) };
    float  detectAxisDist = pStyle->mSizeEdgeCube * pData->mGizmoScale;
    detectAxisDist *= detectAxisDist;

    uint32_t frontAxis = pInnerData->mFrontAxis;

    float radiusMainAxis = pStyle->mRadiusMainAxis * pData->mGizmoScale;
    float heightCylinder = pStyle->mMainAxisThinkness * 2 * pData->mGizmoScale;

    // test cylinder axises
    for (int i = 0; i < 3; i++)
    {
        if (frontAxis == axises[i])
            continue;

        float vecAr[3] = { 0, 0, 0 };
        vecAr[i] = 1.0f;
        float3 cylinderDirection = f3Make(vecAr[0], vecAr[1], vecAr[2]);

        float  d = f3Dot(cylinderDirection, pData->mLocalRayOrigin);
        float3 projOrigin = f3Sub(pData->mLocalRayOrigin, f3MulScalar(cylinderDirection, d));

        vecAr[0] = pData->mLocalRayDirection.x;
        vecAr[1] = pData->mLocalRayDirection.y;
        vecAr[2] = pData->mLocalRayDirection.z;
        vecAr[i] = 0.0f;
        float3 projDirection = f3Make(vecAr[0], vecAr[1], vecAr[2]);

        projDirection = f3Normalize(projDirection);

        float t = f3Dot(projDirection, f3MulScalar(projOrigin, -1));

        if (t < 0.0f)
            continue;

        float h = f3Length(f3Add(f3MulScalar(projDirection, t), projOrigin));

        if (h > radiusMainAxis)
            continue;

        float f = sqrtf(radiusMainAxis * radiusMainAxis - h * h);
        float c = f3Dot(projDirection, pData->mLocalRayDirection);

        float3 nearPoint = f3Add(pData->mLocalRayOrigin, f3MulScalar(pData->mLocalRayDirection, ((t - f) / c)));
        vecAr[0] = nearPoint.x;
        vecAr[1] = nearPoint.y;
        vecAr[2] = nearPoint.z;

        float3 globalContact = { 0 };
        int    planeContact = intersectionRayDistPlane(pData->mRayOrigin, pData->mRayDirection,
                                                    makePlaneAsFloat4(axisesDirections[i], pData->mGizmoPosition), &globalContact);

        bool approvedContact = false;
        if (fabsf(vecAr[i]) <= heightCylinder)
        {
            approvedContact = true;
        }

        if (planeContact && f3Dot(f3Sub(globalContact, pData->mGizmoPosition), f3Sub(pData->mRayOrigin, pData->mGizmoPosition)) > 0.0f)
        {
            float distToContant = f3Length(f3Sub(pData->mGizmoPosition, globalContact));
            float diff = radiusMainAxis - distToContant;
            if (diff <= heightCylinder * 2 && diff >= 0)
            {
                approvedContact = true;
            }
        }

        if (approvedContact)
        {
            pContactData->mContactType = GIZMO_CONTACT_PLANE;
            pContactData->mOrigin = pData->mGizmoPosition;
            pContactData->mDirection = axisesDirections[i];
            pContactData->mAxisType = axises[i];
            pContactData->mContactPosition = globalContact;
            return true;
        }
    }

    // test line axises
    for (int i = 0; i < 3; i++)
    {
        float  s = 0.0f;
        float  t = 0.0f;
        float3 c1 = f3Make(0, 0, 0);
        float3 c2 = f3Make(0, 0, 0);
        float  distToAxis =
            closestPointRaySegment(pData->mRayOrigin, pData->mRayDirection, startAxisSegment, axisesEnd[i], &s, &t, &c1, &c2);
        if (distToAxis <= detectAxisDist)
        {
            pContactData->mContactType = GIZMO_CONTACT_SEGMENT;
            pContactData->mOrigin = pData->mGizmoPosition;
            pContactData->mDirection = axisesDirections[i];
            pContactData->mContactPosition = c2;
            pContactData->mAxisType = axises[i];
            return true;
        }
    }

    // test front axises;
    float3 dirToCenter = f3Sub(pData->mGizmoPosition, pData->mRayOrigin);
    float  distToCenter = f3Length(dirToCenter);
    dirToCenter = f3DivScalar(dirToCenter, distToCenter);

    float  distToCenterProj = 0.0f;
    float3 pointContactWithFrontPlane;
    {
        float c = f3Dot(dirToCenter, pData->mRayDirection);
        float f = distToCenter / c;
        distToCenterProj = sqrtf(f * f - distToCenter * distToCenter);
        intersectionRayDistPlane(pData->mRayOrigin, pData->mRayDirection, makePlaneAsFloat4(dirToCenter, pData->mGizmoPosition),
                                 &pointContactWithFrontPlane);
    }

    pContactData->mContactType = GIZMO_CONTACT_PLANE;
    pContactData->mOrigin = pData->mGizmoPosition;

    if (distToCenterProj <= pStyle->mRadiusOutsideAxis * pData->mGizmoScale)
    {
        if (frontAxis != GIZMO_AXIS_NONE)
        {
            const float contactDist = 0.04f;
            if (fabsf(distToCenterProj - pStyle->mRadiusFrontAxis * pData->mGizmoScale) <= contactDist * pData->mGizmoScale)
            {
                for (int i = 0; i < 3; i++)
                {
                    if (frontAxis != axises[i])
                        continue;

                    pContactData->mAxisType = axises[i];
                    pContactData->mDirection = axisesDirections[i];
                    intersectionRayDistPlane(pData->mRayOrigin, pData->mRayDirection,
                                             makePlaneAsFloat4(axisesDirections[i], pData->mGizmoPosition),
                                             &pContactData->mContactPosition);
                    break;
                }

                return true;
            }
        }

        pContactData->mDirection = dirToCenter;
        pContactData->mContactPosition = pointContactWithFrontPlane;

        if (distToCenterProj <= pStyle->mRadiusFrontAxis * pData->mGizmoScale)
        {
            pContactData->mAxisType = GIZMO_AXIS_GLOBAL;
            return true;
        }

        pContactData->mAxisType = GIZMO_AXIS_CAMERA;
        return true;
    }

    return false;
}

static void moveGizmoHandles(Gizmo* pGizmo, const GizmoUpdateData* pData)
{
    GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
    float3          newPoint;
    if (moveContact(&pInnerData->mContact, pData, &newPoint))
    {
        changeGizmoPosition(pGizmo, newPoint);
    }
}

static void scaleGizmoHandles(Gizmo* pGizmo, const GizmoUpdateData* pData)
{
    GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;

    float3 scaleOffset = pInnerData->mScaleOffset;
    if (pInnerData->mContact.mContactType == GIZMO_CONTACT_SEGMENT)
    {
        float3 contactPoint = safeClosestPointSegnemntRay(pData->mRayOrigin, pData->mRayDirection, pData->mRayEnd,
                                                          pInnerData->mContact.mOrigin, pInnerData->mContact.mDirection);

        float segmentScale;
        if (f3Dot(f3Sub(contactPoint, pInnerData->mContact.mOrigin), pInnerData->mContact.mDirection) < 0.0f)
            segmentScale = 0;
        else
            segmentScale = f3Length(f3Sub(contactPoint, pInnerData->mContact.mOrigin)) / pInnerData->mContact.mScaleWithDistance;

        float fisrtScale =
            f3Length(f3Sub(pInnerData->mContact.mContactPosition, pInnerData->mContact.mOrigin)) / pInnerData->mContact.mScaleWithDistance;

        if (pInnerData->mContact.mAxisType == GIZMO_AXIS_X)
            scaleOffset.x = segmentScale / fisrtScale;
        else if (pInnerData->mContact.mAxisType == GIZMO_AXIS_Y)
            scaleOffset.y = segmentScale / fisrtScale;
        else if (pInnerData->mContact.mAxisType == GIZMO_AXIS_Z)
            scaleOffset.z = segmentScale / fisrtScale;
    }
    else
    {
        if (fabsf(f3Dot(pInnerData->mContact.mDirection, pData->mRayDirection)) <= FLT_EPSILON)
            return;

        float4 testPlane = makePlaneAsFloat4(pInnerData->mContact.mDirection, pInnerData->mContact.mOrigin);
        float3 contactPoint;
        if (!intersectionRayDistPlane(pData->mRayOrigin, pData->mRayDirection, testPlane, &contactPoint))
        {
            contactPoint = projectPointOnPlane(pData->mRayEnd, testPlane);
        }

        bool planes = true;
        if (pInnerData->mContact.mAxisType == GIZMO_AXIS_XYZ)
            planes = false;

        if (planes)
        {
            float4x4 inverseTRS = f4x4Transpose(f4x4RotationQuat(*pGizmo->pRotation));
            inverseTRS = f4x4Mul(inverseTRS, f4x4Translation(f3MulScalar(*pGizmo->pPosition, -1)));
            float3 localContactPoint = f4GetXYZ(f4x4Mulf4(inverseTRS, f4Fromf3(contactPoint, 1)));
            float3 localFirstContact = f4GetXYZ(f4x4Mulf4(inverseTRS, f4Fromf3(pInnerData->mContact.mContactPosition, 1)));

            float3 mask;
            if (pInnerData->mContact.mAxisType == GIZMO_AXIS_XY)
                mask = f3Make(1.0f, 1.0f, 0.0f);
            else if (pInnerData->mContact.mAxisType == GIZMO_AXIS_XZ)
                mask = f3Make(1.0f, 0.0f, 1.0f);
            else
                mask = f3Make(0.0f, 1.0f, 1.0f);

            localContactPoint.x = fmaxf(0.0f, localContactPoint.x);
            localContactPoint.y = fmaxf(0.0f, localContactPoint.y);
            localContactPoint.z = fmaxf(0.0f, localContactPoint.z);

            if (mask.x != 0.0f)
                localContactPoint.x = localContactPoint.x / fabsf(localFirstContact.x);
            if (mask.y != 0.0f)
                localContactPoint.y = localContactPoint.y / fabsf(localFirstContact.y);
            if (mask.z != 0.0f)
                localContactPoint.z = localContactPoint.z / fabsf(localFirstContact.z);

            localContactPoint = f3DivScalar(localContactPoint, f3Length(f3Make(1.0f, 1.0f, 0.0f)));

            float3 inverseMask = f3Sub(f3Make(1.0f, 1.0f, 1.0f), mask);
            scaleOffset = f3Add(inverseMask, f3MulScalar(mask, f3Length(localContactPoint)));
        }
        else
        {
            float4x4 inverseTRS = pData->mCameraWorldtoLocal;
            float3   localContactPoint = f4GetXYZ(f4x4Mulf4(inverseTRS, f4Fromf3(contactPoint, 1)));
            float3   localFirstContact = f4GetXYZ(f4x4Mulf4(inverseTRS, f4Fromf3(pInnerData->mContact.mContactPosition, 1)));

            float2 dir = f2Make(localContactPoint.x - localFirstContact.x, localContactPoint.y - localFirstContact.y);
            float2 axisScale = f2Normalize(f2Make(1.0f, 1.0f));

            float scale = 1.0f + f2Dot(dir, axisScale) / pInnerData->mContact.mScaleWithDistance * pData->mCameraFovTangent;
            scale = fmaxf(0.0f, scale);

            scaleOffset = f3Make(scale, scale, scale);
        }
    }
    pInnerData->mScaleOffset = scaleOffset;
    changeGizmoScale(pGizmo, f3MulPerElem(pInnerData->mStartScale, scaleOffset));
}

static void rotateGizmoHandles(Gizmo* pGizmo, const GizmoUpdateData* pData)
{
    GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;

    float2 mouseDelta = f2Sub(pData->mMousePosition, pInnerData->mContact.mMousePosition);

    if (pInnerData->mContact.mContactType == GIZMO_CONTACT_SEGMENT)
    {
        float rot = mouseDelta.x * PI * 2;

        Quat rotQ = quatMul(quatRotationRadians(-rot, pInnerData->mContact.mDirection), pInnerData->mStartRotation);
        changeGizmoRotation(pGizmo, quatNormalize(rotQ));
    }
    else if (pInnerData->mContact.mContactType == GIZMO_CONTACT_PLANE)
    {
        float3 dirToGizmo = f3Normalize(f3Sub(pInnerData->mContact.mOrigin, pData->mCameraPosition));
        if (pInnerData->mContact.mAxisType == GIZMO_AXIS_GLOBAL)
        {
            float2 delta = f2Sub(pData->mMousePosition, pInnerData->mContact.mMousePosition);
            if (fabsf(delta.x) <= FLT_EPSILON && fabsf(delta.y) <= FLT_EPSILON)
                return;

            delta.y = delta.y * -1;

            float3 dirRotate = f3Normalize(f3Make(delta.x, delta.y, 0.0f));
            float3 dir = f4GetXYZ(f4x4Mulf4(pData->mCameraLocalToWorld, f4Fromf3(dirRotate, 0)));

            float3 axisRotate = f3Normalize(f3Cross(dir, dirToGizmo));
            Quat   rotQ = quatMul(quatRotationRadians(f2Length(delta) * PI * 2, axisRotate), pInnerData->mStartRotation);
            changeGizmoRotation(pGizmo, quatNormalize(rotQ));
        }
        else
        {
            const float angleLimit = 0.15f; // cos limit rotate angle for planes

            if (fabsf(f3Dot(pInnerData->mContact.mDirection, dirToGizmo)) <= angleLimit)
            {
                float3 up = f3Cross(dirToGizmo, pInnerData->mContact.mDirection);
                float3 localUp = f4GetXYZ(f4x4Mulf4(pData->mCameraWorldtoLocal, f4Fromf3(up, 0)));

                localUp.z = 0;
                localUp = f3Normalize(localUp);

                float t = f2Dot(mouseDelta, f2Make(localUp.x, localUp.y)) * PI * 2;
                Quat  rotQ = quatMul(quatRotationRadians(-t, pInnerData->mContact.mDirection), pInnerData->mStartRotation);
                changeGizmoRotation(pGizmo, quatNormalize(rotQ));
            }
            else
            {
                float3 newContact;
                float4 planeToRotation = makePlaneAsFloat4(pInnerData->mContact.mDirection, pInnerData->mContact.mOrigin);
                if (!intersectionRayDistPlane(pData->mRayOrigin, pData->mRayDirection, planeToRotation, &newContact))
                {
                    newContact = projectPointOnPlane(pData->mRayEnd, planeToRotation);
                }

                float3 dirMainContact = f3Normalize(f3Sub(pInnerData->mContact.mContactPosition, pInnerData->mContact.mOrigin));
                float3 dirNewContact = f3Normalize(f3Sub(newContact, pInnerData->mContact.mOrigin));
                float3 otherSide = f3Cross(pInnerData->mContact.mDirection, dirMainContact);

                float angle = 0.0f;
                if (1.0f - fabsf(f3Dot(dirMainContact, dirNewContact)) > FLT_EPSILON)
                    angle = acosf(f3Dot(dirMainContact, dirNewContact));

                if (f3Dot(otherSide, dirNewContact) < 0.0f)
                    angle *= -1;

                Quat rotQ = quatMul(quatRotationRadians(angle, pInnerData->mContact.mDirection), pInnerData->mStartRotation);
                changeGizmoRotation(pGizmo, quatNormalize(rotQ));

                pInnerData->mContact.mContactPosition = newContact;
                pInnerData->mStartRotation = rotQ;
            }
        }
    }
}

static void fillMatrixesMoveScaleData(Gizmo* pGizmo)
{
    GizmoHandlesStyleDesc* pStyle = (GizmoHandlesStyleDesc*)pGizmo->pStyleGizmo;
    GizmoInnerData*        pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
    GizmoInstanceData*     pWrite = pInnerData->pWriteInstance;

    float    scale = pInnerData->mVisibility.mScaleForCamera;
    float4x4 gizmoTRS = f4x4Mul(f4x4Translation(*pGizmo->pPosition), f4x4RotationQuat(*pGizmo->pRotation));
    float4x4 scaleM = f4x4Scale(f3Make(scale, scale, scale));
    float4x4 directionY = f4x4RotationX(-PI / 2);
    float4x4 directionX = f4x4RotationY(PI / 2);

    float4x4 gizmoM = f4x4Mul(gizmoTRS, scaleM);
    float4x4 gizmoMY = f4x4Mul(gizmoM, directionY);
    float4x4 gizmoMX = f4x4Mul(gizmoM, directionX);

    float4x4 scaleLine;
    if (pInnerData->mState == GIZMO_HANDLES_STATE_MOVE)
    {
        float distToConus = 1 - pStyle->mHeightConus;
        scaleLine = f4x4Scale(f3Make(0, 0, distToConus));
        pWrite[H_LINE_Z_IDX].mTRS = f4x4Mul(gizmoM, scaleLine);
        pWrite[H_LINE_Y_IDX].mTRS = f4x4Mul(gizmoMY, scaleLine);
        pWrite[H_LINE_X_IDX].mTRS = f4x4Mul(gizmoMX, scaleLine);
    }
    else
    {
        float3 offsetScale = pInnerData->mScaleOffset;
        float  sizeEdgeCube = pStyle->mSizeEdgeCube;
        scaleLine = f4x4Scale(f3Make(0, 0, offsetScale.z - sizeEdgeCube));
        pWrite[H_LINE_Z_IDX].mTRS = f4x4Mul(gizmoM, scaleLine);
        scaleLine = f4x4Scale(f3Make(0, 0, offsetScale.y - sizeEdgeCube));
        pWrite[H_LINE_Y_IDX].mTRS = f4x4Mul(gizmoMY, scaleLine);
        scaleLine = f4x4Scale(f3Make(0, 0, offsetScale.x - sizeEdgeCube));
        pWrite[H_LINE_X_IDX].mTRS = f4x4Mul(gizmoMX, scaleLine);
    }

    // conuses
    if (pInnerData->mState == GIZMO_HANDLES_STATE_MOVE)
    {
        float    radiusConus = pStyle->mRadiusConus;
        float    heightConus = pStyle->mHeightConus;
        float4x4 scaleAndOffsetConus = f4x4Mul(f4x4RotationX(PI / 2), f4x4Translation(f3Make(0, 1 - heightConus, 0)));
        scaleAndOffsetConus = f4x4Mul(scaleAndOffsetConus, f4x4Scale(f3Make(radiusConus, heightConus, radiusConus)));

        pWrite[H_CONUS_Z_IDX].mTRS = f4x4Mul(gizmoM, scaleAndOffsetConus);
        pWrite[H_CONUS_Y_IDX].mTRS = f4x4Mul(gizmoMY, scaleAndOffsetConus);
        pWrite[H_CONUS_X_IDX].mTRS = f4x4Mul(gizmoMX, scaleAndOffsetConus);
    }
    else
    {
        float  sizeCube = pStyle->mSizeEdgeCube;
        float3 offsetScale = pInnerData->mScaleOffset;

        float4x4 scaleCube = f4x4Scale(f3Make(sizeCube, sizeCube, sizeCube));

        pWrite[H_SCALE_BOX_Z_IDX].mTRS = f4x4Mul(f4x4Mul(gizmoM, f4x4Translation(f3Make(0, 0, offsetScale.z))), scaleCube);
        pWrite[H_SCALE_BOX_Y_IDX].mTRS = f4x4Mul(f4x4Mul(gizmoMY, f4x4Translation(f3Make(0, 0, offsetScale.y))), scaleCube);
        pWrite[H_SCALE_BOX_X_IDX].mTRS = f4x4Mul(f4x4Mul(gizmoMX, f4x4Translation(f3Make(0, 0, offsetScale.x))), scaleCube);
    }

    // plane rects
    float    rectSize = pStyle->mSizePlaneRect;
    float    rectOffset = pStyle->mOffsetPlaneRect;
    float4x4 offsetAndScale = f4x4Mul(f4x4Translation(f3Make(0, rectOffset, rectOffset)), f4x4Scale(f3Make(0, rectSize, rectSize)));
    pWrite[H_RECT_XY_IDX].mTRS = f4x4Mul(gizmoMX, offsetAndScale);
    pWrite[H_RECT_XZ_IDX].mTRS = f4x4Mul(f4x4Mul(gizmoM, f4x4RotationZ(-PI / 2)), offsetAndScale);
    pWrite[H_RECT_YZ_IDX].mTRS = f4x4Mul(gizmoM, offsetAndScale);

    // white cube
    float sizeCube = pStyle->mSizeCenterCube;
    pWrite[H_CENTER_BOX_IDX].mTRS = f4x4Mul(gizmoM, f4x4Scale(f3Make(sizeCube, sizeCube, sizeCube)));
}

static void fillMatrixesRotateData(Gizmo* pGizmo, const GizmoUpdateCameraDesc* pCameraDesc)
{
    GizmoHandlesStyleDesc* pStyle = (GizmoHandlesStyleDesc*)pGizmo->pStyleGizmo;
    GizmoInnerData*        pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
    GizmoInstanceData*     pWrite = pInnerData->pWriteInstance;

    float3 pos = *pGizmo->pPosition;
    quat   rot = *pGizmo->pRotation;

    float    scale = pInnerData->mVisibility.mScaleForCamera;
    float4x4 gizmoTRS = f4x4Mul(f4x4Translation(pos), f4x4RotationQuat(rot));
    float3   gizmoPos = pos;
    float4x4 scaleM = f4x4Scale(f3Make(scale, scale, scale));

    float4x4 directionY = f4x4RotationX(-PI / 2);
    float4x4 directionX = f4x4RotationY(PI / 2);

    float4x4 gizmoM = f4x4Mul(gizmoTRS, scaleM);
    float4x4 gizmoMY = f4x4Mul(gizmoM, directionY);
    float4x4 gizmoMX = f4x4Mul(gizmoM, directionX);

    float    radiusMainAxis = pStyle->mRadiusMainAxis;
    float4x4 scaleLine = f4x4Scale(f3Make(0, 0, radiusMainAxis));
    float4x4 scaleCylinders = f4x4Scale(f3Make(radiusMainAxis, pStyle->mMainAxisThinkness, radiusMainAxis));
    pWrite[H_LINE_Z_IDX].mTRS = f4x4Mul(gizmoM, scaleLine);
    pWrite[H_LINE_Y_IDX].mTRS = f4x4Mul(gizmoMY, scaleLine);
    pWrite[H_LINE_X_IDX].mTRS = f4x4Mul(gizmoMX, scaleLine);

    pWrite[H_CONUS_Z_IDX].mTRS = f4x4Mul(gizmoMY, scaleCylinders);
    pWrite[H_CONUS_Y_IDX].mTRS = f4x4Mul(gizmoM, scaleCylinders);
    pWrite[H_CONUS_X_IDX].mTRS = f4x4Mul(f4x4Mul(gizmoM, f4x4RotationZ(PI / 2)), scaleCylinders);

    float4x4 f4x4Zero = f4x4InitRows(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    if (pInnerData->mFrontAxis == GIZMO_AXIS_Z)
        pWrite[H_CONUS_Z_IDX].mTRS = f4x4Zero;
    if (pInnerData->mFrontAxis == GIZMO_AXIS_Y)
        pWrite[H_CONUS_Y_IDX].mTRS = f4x4Zero;
    if (pInnerData->mFrontAxis == GIZMO_AXIS_X)
        pWrite[H_CONUS_X_IDX].mTRS = f4x4Zero;

    float3 dirToGizmo = f3Sub(gizmoPos, f4GetXYZ(f4x4Mulf4(pCameraDesc->mCameraLocalToWorld, f4Make(0, 0, 0, 1))));
    dirToGizmo = f3Normalize(dirToGizmo);
    float3 up;
    if (fabsf(f3Dot(dirToGizmo, f3Make(0, 1, 0))) < 0.1f)
        up = f3Make(1, 0, 0);
    else
        up = f3Make(0, 1, 0);

    float3 right = f3Cross(dirToGizmo, up);
    right = f3Normalize(right);
    up = f3Cross(right, dirToGizmo);
    up = f3Normalize(up);

    float3x3 rot3x3 = f3x3Identity();
    f3x3SetCol(&rot3x3, right, 0);
    f3x3SetCol(&rot3x3, dirToGizmo, 1);
    f3x3SetCol(&rot3x3, up, 2);
    float4x4 rotM = f4x4Identity();
    rotM = f4x4SetUpperf3x3(rotM, rot3x3);
    float4x4 circleM = f4x4Mul(f4x4Mul(f4x4Translation(gizmoPos), rotM), scaleM);

    float radiusFrontAxis = pStyle->mRadiusFrontAxis;
    float radiusOutsideCircle = pStyle->mRadiusOutsideAxis;

    pWrite[H_CIRCLE_FRONT_IDX].mTRS = f4x4Mul(circleM, f4x4Scale(f3Make(radiusFrontAxis, 0, radiusFrontAxis)));
    pWrite[H_CIRCLE_OUTSIDE_IDX].mTRS = f4x4Mul(circleM, f4x4Scale(f3Make(radiusOutsideCircle, 0, radiusOutsideCircle)));
}

static void fillColorData(Gizmo* pGizmo)
{
    GizmoHandlesStyleDesc* pStyle = (GizmoHandlesStyleDesc*)pGizmo->pStyleGizmo;
    GizmoInnerData*        pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
    GizmoInstanceData*     pWrite = pInnerData->pWriteInstance;

    uint32_t axisType = pInnerData->mHasContact ? pInnerData->mContact.mAxisType : 0;

    if ((axisType & GIZMO_AXIS_Z) != 0)
    {
        pWrite[H_LINE_Z_IDX].mColor = pStyle->mZAxisSelectedColor;
        pWrite[H_CONUS_Z_IDX].mColor = pStyle->mZAxisSelectedColor;
    }
    else
    {
        pWrite[H_LINE_Z_IDX].mColor = pStyle->mZAxisNoselectedColor;
        pWrite[H_CONUS_Z_IDX].mColor = pStyle->mZAxisNoselectedColor;
    }

    if ((axisType & GIZMO_AXIS_Y) != 0)
    {
        pWrite[H_LINE_Y_IDX].mColor = pStyle->mYAxisSelectedColor;
        pWrite[H_CONUS_Y_IDX].mColor = pStyle->mYAxisSelectedColor;
    }
    else
    {
        pWrite[H_LINE_Y_IDX].mColor = pStyle->mYAxisNoselectedColor;
        pWrite[H_CONUS_Y_IDX].mColor = pStyle->mYAxisNoselectedColor;
    }

    if ((axisType & GIZMO_AXIS_X) != 0)
    {
        pWrite[H_LINE_X_IDX].mColor = pStyle->mXAxisSelectedColor;
        pWrite[H_CONUS_X_IDX].mColor = pStyle->mXAxisSelectedColor;
    }
    else
    {
        pWrite[H_LINE_X_IDX].mColor = pStyle->mXAxisNoselectedColor;
        pWrite[H_CONUS_X_IDX].mColor = pStyle->mXAxisNoselectedColor;
    }

    if (axisType == GIZMO_AXIS_XY)
    {
        pWrite[H_RECT_XY_IDX].mColor = pStyle->mZAxisSelectedColor;
    }
    else
    {
        pWrite[H_RECT_XY_IDX].mColor = pStyle->mZAxisNoselectedColor;
    }

    if (axisType == GIZMO_AXIS_YZ)
    {
        pWrite[H_RECT_YZ_IDX].mColor = pStyle->mXAxisSelectedColor;
    }
    else
    {
        pWrite[H_RECT_YZ_IDX].mColor = pStyle->mXAxisNoselectedColor;
    }

    if (axisType == GIZMO_AXIS_XZ)
    {
        pWrite[H_RECT_XZ_IDX].mColor = pStyle->mYAxisSelectedColor;
    }
    else
    {
        pWrite[H_RECT_XZ_IDX].mColor = pStyle->mYAxisNoselectedColor;
    }

    const float alphaTransparent = 0.5f;

    for (uint32_t i = 0; i < H_RECT_COUNT; i++)
        pWrite[i + H_RECT_START].mColor.w = alphaTransparent;

    if (axisType == GIZMO_AXIS_XYZ)
    {
        pWrite[H_CENTER_BOX_START].mColor = pStyle->mCentralCubeSelectedColor;
    }
    else
    {
        pWrite[H_CENTER_BOX_START].mColor = pStyle->mCentralCubeNoselectedColor;
    }

    if (pInnerData->mState == GIZMO_HANDLES_STATE_ROTATE)
    {
        pWrite[H_CIRCLE_FRONT_IDX].mColor = pStyle->mFrontAxisColor;

        if (pInnerData->mFrontAxis == GIZMO_AXIS_Z)
            pWrite[H_CIRCLE_FRONT_IDX].mColor = pWrite[H_LINE_Z_IDX].mColor;
        else if (pInnerData->mFrontAxis == GIZMO_AXIS_Y)
            pWrite[H_CIRCLE_FRONT_IDX].mColor = pWrite[H_LINE_Y_IDX].mColor;
        else if (pInnerData->mFrontAxis == GIZMO_AXIS_X)
            pWrite[H_CIRCLE_FRONT_IDX].mColor = pWrite[H_LINE_X_IDX].mColor;

        pWrite[H_CIRCLE_OUTSIDE_IDX].mColor = pStyle->mOutsideAxisColor;
    }
}

static void fillHandlesData(Gizmo* pGizmo, const GizmoUpdateCameraDesc* pCameraDesc)
{
    GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
    fillColorData(pGizmo);
    if (pInnerData->mState == GIZMO_HANDLES_STATE_ROTATE)
    {
        fillMatrixesRotateData(pGizmo, pCameraDesc);
    }
    else
    {
        fillMatrixesMoveScaleData(pGizmo);
    }
}

static void updateHandles(Gizmo* pGizmo, const GizmoUpdateCameraDesc* pCameraDesc, const GizmoUpdateData* pData)
{
    GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;

    calculateHandlesVisibility(pGizmo, pCameraDesc);
    if (pInnerData->mState == GIZMO_HANDLES_STATE_ROTATE)
    {
        pInnerData->mFrontAxis = getFrontRotateAxis(pGizmo, pCameraDesc);
    }

    if (pData != NULL)
    {
        if (pGizmoSystem->pLockedGizmo == pGizmo)
        {
            if (pInnerData->mState == GIZMO_HANDLES_STATE_MOVE)
            {
                moveGizmoHandles(pGizmo, pData);
                calculateHandlesVisibility(pGizmo, pCameraDesc); // -- position has been changed
            }
            else if (pInnerData->mState == GIZMO_HANDLES_STATE_SCALE)
            {
                scaleGizmoHandles(pGizmo, pData);
            }
            else if (pInnerData->mState == GIZMO_HANDLES_STATE_ROTATE)
            {
                rotateGizmoHandles(pGizmo, pData);
            }
        }
        else
        {
            pInnerData->mHasContact = false;

            if (pInnerData->mState != GIZMO_HANDLES_STATE_NONE)
            {
                GizmoContactData newContact = { 0 };
                if (pInnerData->mState == GIZMO_HANDLES_STATE_ROTATE)
                {
                    pInnerData->mHasContact = getActiveRotateAxis(pGizmo, pData, &newContact);
                }
                else
                {
                    pInnerData->mHasContact = getActiveMoveScaleAxis(pGizmo, pData, &newContact);
                }

                if (pInnerData->mHasContact)
                {
                    finishContactData(pData, &newContact);
                    pInnerData->mContact = newContact;
                    pInnerData->mScaleOffset = f3Make(1, 1, 1);
                    pInnerData->mStartScale = *pGizmo->pScale;
                    pInnerData->mStartRotation = *pGizmo->pRotation;
                }
            }
        }
    }
}

static void drawHandles(GizmoInnerData* pInnerData, Cmd* pCmd, uint32_t frameIdx, GizmoDrawQueue queue)
{
    Buffer*  vertexBuffers[2] = { pGizmoSystem->pGizmoVertexBuffer, pInnerData->pGizmoInstanceBuffer };
    uint32_t strides[2] = { sizeof(float4), sizeof(GizmoInstanceData) };
    uint64_t offsets[2] = { 0, frameIdx * pInnerData->mSizeWriteInstance };

    if (queue == GIZMO_DRAW_QUEUE_OPAQUE)
    {
        if (pInnerData->mState == GIZMO_HANDLES_STATE_MOVE || pInnerData->mState == GIZMO_HANDLES_STATE_SCALE)
        {
            cmdBindPipeline(pCmd, pGizmoSystem->pGizmoStripLinesPipeline);
            cmdBindVertexBuffer(pCmd, 2, vertexBuffers, strides, offsets);

            IndirectDrawArguments line = pGizmoSystem->mGizmoHandlesMeshes.mLine;
            IndirectDrawArguments lineRect = pGizmoSystem->mGizmoHandlesMeshes.mLineRect;
            cmdDrawInstanced(pCmd, line.mVertexCount, line.mStartVertex, line.mInstanceCount, line.mStartInstance);
            cmdDrawInstanced(pCmd, lineRect.mVertexCount, lineRect.mStartVertex, lineRect.mInstanceCount, lineRect.mStartInstance);

            cmdBindPipeline(pCmd, pGizmoSystem->pGizmoOpaquePipeline);
            cmdBindVertexBuffer(pCmd, 2, vertexBuffers, strides, offsets);
            cmdBindIndexBuffer(pCmd, pGizmoSystem->pGizmoIndexBuffer, INDEX_TYPE_UINT16, 0);
            if (pInnerData->mState == GIZMO_HANDLES_STATE_MOVE)
            {
                IndirectDrawIndexArguments conus = pGizmoSystem->mGizmoHandlesMeshes.mConus;
                cmdDrawIndexedInstanced(pCmd, conus.mIndexCount, conus.mStartIndex, conus.mInstanceCount, conus.mVertexOffset,
                                        conus.mStartInstance);
            }
            else
            {
                IndirectDrawIndexArguments scaleBox = pGizmoSystem->mGizmoHandlesMeshes.mScaleBox;
                cmdDrawIndexedInstanced(pCmd, scaleBox.mIndexCount, scaleBox.mStartIndex, scaleBox.mInstanceCount, scaleBox.mVertexOffset,
                                        scaleBox.mStartInstance);
            }

            IndirectDrawIndexArguments centerBox = pGizmoSystem->mGizmoHandlesMeshes.mCenterBox;
            cmdDrawIndexedInstanced(pCmd, centerBox.mIndexCount, centerBox.mStartIndex, centerBox.mInstanceCount, centerBox.mVertexOffset,
                                    centerBox.mStartInstance);
        }
        else if (pInnerData->mState == GIZMO_HANDLES_STATE_ROTATE)
        {
            cmdBindPipeline(pCmd, pGizmoSystem->pGizmoStripLinesPipeline);
            cmdBindVertexBuffer(pCmd, 2, vertexBuffers, strides, offsets);
            IndirectDrawArguments line = pGizmoSystem->mGizmoHandlesMeshes.mLine;
            cmdDrawInstanced(pCmd, line.mVertexCount, line.mStartVertex, line.mInstanceCount, line.mStartInstance);
            IndirectDrawArguments circle = pGizmoSystem->mGizmoHandlesMeshes.mCircle;
            cmdDrawInstanced(pCmd, circle.mVertexCount, circle.mStartVertex, circle.mInstanceCount, circle.mStartInstance);

            cmdBindPipeline(pCmd, pGizmoSystem->pGizmoOpaquePipeline);
            cmdBindVertexBuffer(pCmd, 2, vertexBuffers, strides, offsets);
            cmdBindIndexBuffer(pCmd, pGizmoSystem->pGizmoIndexBuffer, INDEX_TYPE_UINT16, 0);
            IndirectDrawIndexArguments cylinder = pGizmoSystem->mGizmoHandlesMeshes.mCylinder;
            cmdDrawIndexedInstanced(pCmd, cylinder.mIndexCount, cylinder.mStartIndex, cylinder.mInstanceCount, cylinder.mVertexOffset,
                                    cylinder.mStartInstance);
        }
    }
    else
    {
        if (pInnerData->mState == GIZMO_HANDLES_STATE_MOVE || pInnerData->mState == GIZMO_HANDLES_STATE_SCALE)
        {
            cmdBindPipeline(pCmd, pGizmoSystem->pGizmoTransparentPipeline);
            cmdBindVertexBuffer(pCmd, 2, vertexBuffers, strides, NULL);
            IndirectDrawArguments rect = pGizmoSystem->mGizmoHandlesMeshes.mRect;
            cmdDrawInstanced(pCmd, rect.mVertexCount, rect.mStartVertex, rect.mInstanceCount, rect.mStartInstance);
        }
    }
}

/****************************************************************************/
// MARK: - Private Static Gizmo Bound
/****************************************************************************/

static void calculateBoundVisibility(Gizmo* pGizmo, const GizmoUpdateCameraDesc* pCameraDesc)
{
    calculateVisibility(pGizmo, pCameraDesc, ((GizmoBoundStyleDesc*)pGizmo->pStyleGizmo)->mBoundPointScale);
}

static bool getActiveBound(const Gizmo* pGizmo, const GizmoUpdateData* pData, GizmoContactData* pContactData)
{
    GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;

    float3 extend = *pGizmo->pScale;
    float3 pos = *pGizmo->pPosition;
    float3 directions[3] = { pData->mGizmoRight, pData->mGizmoUp, pData->mGizmoForward };
    float  pointScale = ((GizmoBoundStyleDesc*)pGizmo->pStyleGizmo)->mBoundPointScale * 2;

    for (int32_t i = 0; i < 6; i++)
    {
        float3 direction = directions[i % 3];
        if (i < 3)
        {
            direction = f3MulScalar(direction, -1);
        }

        float3 point = f3Add(pos, f3MulScalar(direction, (&extend.x)[i % 3]));
        float3 diff = f3Sub(point, pData->mRayOrigin);
        float  projT = f3Dot(diff, pData->mRayDirection);
        float3 projection = f3Add(pData->mRayOrigin, f3MulScalar(pData->mRayDirection, projT));
        float  dist = f3LengthSqr(f3Sub(point, projection));
        float  pointSize = pointScale * pInnerData->mVisibility.mFovTangent * f3Length(diff);

        if (pointSize * pointSize >= dist)
        {
            float3 segmentStart = f3Add(f3MulScalar(direction, -pointSize * 2), point);
            float3 segmentEnd = f3Add(f3MulScalar(direction, pointSize * 2), point);

            float  s = 0.0f;
            float  t = 0.0f;
            float3 c1 = f3Make(0, 0, 0);
            float3 c2 = f3Make(0, 0, 0);
            closestPointRaySegment(pData->mRayOrigin, pData->mRayDirection, segmentStart, segmentEnd, &s, &t, &c1, &c2);

            pContactData->mContactType = GIZMO_CONTACT_SEGMENT;
            pContactData->mAxisType = i;
            pContactData->mOrigin = point;
            pContactData->mDirection = direction;
            pContactData->mMousePosition = pData->mMousePosition;
            pContactData->mScaleWithDistance = pointSize;
            pContactData->mScaleWithoutDistance = pointScale;
            pContactData->mContactPosition = c2;
            return true;
        }
    }

    return false;
}

static void extendGizmoBound(Gizmo* pGizmo, const GizmoUpdateData* pData)
{
    GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;

    float3 directions[3] = { pData->mGizmoRight, pData->mGizmoUp, pData->mGizmoForward };

    uint32_t boundSide = pInnerData->mContact.mAxisType;
    float3   newPoint;
    if (moveContact(&pInnerData->mContact, pData, &newPoint))
    {
        float3 extend = *pGizmo->pScale;
        float3 pos = *pGizmo->pPosition;

        uint32_t indexDirection = boundSide;
        float3   point;
        if (indexDirection < 3)
        {
            point = f3Add(pos, f3MulScalar(directions[indexDirection], -(&extend.x)[indexDirection]));
        }
        else
        {
            indexDirection -= 3;
            point = f3Add(pos, f3MulScalar(directions[indexDirection], (&extend.x)[indexDirection]));
        }

        float  extends[6] = { -extend.x, -extend.y, -extend.z, extend.x, extend.y, extend.z };
        float3 diff = f3Sub(newPoint, pos);
        float  signD = sign(f3Dot(diff, pInnerData->mContact.mDirection));
        float  length = f3Length(diff);

        if (boundSide >= 3)
        {
            extends[boundSide] = length * signD;
            extends[boundSide] = fmaxf(extends[boundSide - 3], extends[boundSide]);
        }
        else
        {
            extends[boundSide] = -length * signD;
            extends[boundSide] = fminf(extends[boundSide + 3], extends[boundSide]);
        }

        float3 min = f3Make(extends[0], extends[1], extends[2]);
        float3 max = f3Make(extends[3], extends[4], extends[5]);

        float3 newExtend = f3DivScalar(f3Sub(max, min), 2);
        float3 offset = f3DivScalar(f3Add(max, min), 2);

        float3 globalOffset = quatRotateVector(*pGizmo->pRotation, offset);
        changeGizmoPosition(pGizmo, f3Add(pos, globalOffset));
        changeGizmoScale(pGizmo, newExtend);
    }
}

static void fillBoundData(Gizmo* pGizmo, const GizmoUpdateCameraDesc* pCameraDesc)
{
    GizmoBoundStyleDesc* pStyle = (GizmoBoundStyleDesc*)pGizmo->pStyleGizmo;
    GizmoInnerData*      pInnerData = (GizmoInnerData*)pGizmo->pGizmo;

    GizmoInstanceData* pWrite = pInnerData->pWriteInstance;
    float3             pos = *pGizmo->pPosition;
    quat               rot = *pGizmo->pRotation;
    float3             extend = *pGizmo->pScale;

    pWrite[B_BOX_IDX].mTRS = f4x4Mul(f4x4Translation(pos), f4x4Mul(f4x4RotationQuat(rot), f4x4Scale(extend)));
    pWrite[B_BOX_IDX].mColor = pStyle->mBoundNoselectedColor;

    float pointScale = pStyle->mBoundPointScale * pCameraDesc->mFovTangent;

    float3 points[6] = {
        f3Make(-extend.x, 0, 0), f3Make(0, -extend.y, 0), f3Make(0, 0, -extend.z),
        f3Make(extend.x, 0, 0),  f3Make(0, extend.y, 0),  f3Make(0, 0, extend.z),
    };

    for (uint32_t i = B_POINT_MIN_X_IDX; i <= B_POINT_MAX_Z_IDX; i++)
    {
        uint32_t indexPoint = i - B_POINT_MIN_X_IDX;

        pWrite[i].mTRS = makePointInstanceMatrix(f3Add(quatRotateVector(rot, points[indexPoint]), pos), pointScale);
        if (pInnerData->mHasContact && pInnerData->mContact.mAxisType == indexPoint)
        {
            pWrite[i].mColor = pStyle->mBoundColorSelected;
        }
        else
        {
            pWrite[i].mColor = pStyle->mBoundNoselectedColor;
        }
    }
}

static void updateBound(Gizmo* pGizmo, const GizmoUpdateCameraDesc* pCameraDesc, const GizmoUpdateData* pData)
{
    GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;

    calculateBoundVisibility(pGizmo, pCameraDesc);

    if (pData != NULL)
    {
        if (pGizmoSystem->pLockedGizmo == pGizmo)
        {
            extendGizmoBound(pGizmo, pData);
            calculateBoundVisibility(pGizmo, pCameraDesc); // -- position has been changed
        }
        else
        {
            GizmoContactData newContact = { 0 };
            pInnerData->mHasContact = getActiveBound(pGizmo, pData, &newContact);

            if (pInnerData->mHasContact)
            {
                finishContactData(pData, &newContact);
                pInnerData->mContact = newContact;
            }
        }
    }
}

static void drawBound(GizmoInnerData* pInnerData, Cmd* pCmd, uint32_t frameIdx, GizmoDrawQueue queue)
{
    if (queue != GIZMO_DRAW_QUEUE_OPAQUE)
        return;

    Buffer*  vertexBuffers[2] = { pGizmoSystem->pGizmoVertexBuffer, pInnerData->pGizmoInstanceBuffer };
    uint32_t strides[2] = { sizeof(float4), sizeof(GizmoInstanceData) };
    uint64_t offsets[2] = { 0, frameIdx * pInnerData->mSizeWriteInstance };

    IndirectDrawIndexArguments lineCube = pGizmoSystem->mGizmoBoundMeshes.mCube;
    IndirectDrawArguments      point = pGizmoSystem->mGizmoBoundMeshes.mPoints;

    cmdBindPipeline(pCmd, pGizmoSystem->pGizmoListLinesPipeline);
    cmdBindVertexBuffer(pCmd, 2, vertexBuffers, strides, offsets);
    cmdBindIndexBuffer(pCmd, pGizmoSystem->pGizmoIndexBuffer, INDEX_TYPE_UINT16, 0);
    cmdDrawIndexedInstanced(pCmd, lineCube.mIndexCount, lineCube.mStartIndex, lineCube.mInstanceCount, lineCube.mVertexOffset,
                            lineCube.mStartInstance);

    cmdBindPipeline(pCmd, pGizmoSystem->pGizmoFaceOpaquePipeline);
    cmdBindVertexBuffer(pCmd, 2, vertexBuffers, strides, offsets);
    cmdDrawInstanced(pCmd, point.mVertexCount, point.mStartVertex, point.mInstanceCount, point.mStartInstance);
}

/****************************************************************************/
// MARK: - Private Static Gizmo Renderer
/****************************************************************************/

static void addInnerDataGizmoRenderer(GizmoInnerData* pInnerData)
{
    DescriptorSetDesc descPerFrame = { 0 };
    descPerFrame.mDescriptorCount = 1;
    descPerFrame.mIndex = 0;
    descPerFrame.mMaxSets = pGizmoSystem->mFrameCount;
    descPerFrame.mNodeIndex = 0;
    descPerFrame.pDescriptors = &pGizmoSystem->mDescPerDraw;
    addDescriptorSet(pGizmoSystem->pRenderer, &descPerFrame, &pInnerData->mRenderer.pDescriptorSetPerDraw);

    pInnerData->mRenderer.pBuffers = tf_calloc(pGizmoSystem->mFrameCount, sizeof(GizmoRendererBuffers));
    memset(pInnerData->mRenderer.pBuffers, 0, pGizmoSystem->mFrameCount * sizeof(GizmoRendererBuffers));
}

static void removeGizmoRendererBuffers(GizmoRendererBuffers* pBuffers)
{
    if (pBuffers->pGizmoLocalInstanceBuffer)
    {
        removeResource_Buffer(pBuffers->pGizmoLocalInstanceBuffer);
        pBuffers->pGizmoLocalInstanceBuffer = NULL;
    }

    if (pBuffers->pGizmoVertexLineBuffer)
    {
        removeResource_Buffer(pBuffers->pGizmoVertexLineBuffer);
        pBuffers->pGizmoVertexLineBuffer = NULL;
    }

    if (pBuffers->pGizmoVertexTriangleBuffer)
    {
        removeResource_Buffer(pBuffers->pGizmoVertexTriangleBuffer);
        pBuffers->pGizmoVertexTriangleBuffer = NULL;
    }

    if (pBuffers->pGizmoIndexTriangleBuffer)
    {
        removeResource_Buffer(pBuffers->pGizmoIndexTriangleBuffer);
        pBuffers->pGizmoIndexTriangleBuffer = NULL;
    }

    pBuffers->mInstanceCount = 0;
    pBuffers->mVertexLineCount = 0;
    pBuffers->mVertexTriangleCount = 0;
    pBuffers->mIndexTriangleCount = 0;
}

static void removeGizmoRendererCache(GizmoInnerData* pInnerData)
{
    GizmoRendererCache* cache = &pInnerData->mRenderer.mCache;

    arrfree(cache->pInstances);
    arrfree(cache->pVertexLines);
    arrfree(cache->pVertexTriangles);
    arrfree(cache->pIndexTriangles);
}

static void removeInnerDataGizmoRenderer(GizmoInnerData* pInnerData)
{
    for (uint32_t i = 0; i < pGizmoSystem->mFrameCount; i++)
    {
        removeGizmoRendererBuffers(pInnerData->mRenderer.pBuffers + i);
    }

    tf_free(pInnerData->mRenderer.pBuffers);
    removeGizmoRendererCache(pInnerData);

    removeDescriptorSet(pGizmoSystem->pRenderer, pInnerData->mRenderer.pDescriptorSetPerDraw);
}

static void fillRendererData(Gizmo* pGizmo, const GizmoUpdateCameraDesc* pCameraDesc)
{
    UNREF_PARAM(pCameraDesc);

    GizmoInnerData*    pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
    GizmoInstanceData* pWrite = pInnerData->pWriteInstance;

    if (pGizmo->pPosition != NULL && pGizmo->pRotation != NULL && pGizmo->pScale != NULL)
    {
        float3 pos = *pGizmo->pPosition;
        quat   rot = *pGizmo->pRotation;
        float3 scale = *pGizmo->pScale;

        pWrite[0].mTRS = f4x4Mul(f4x4Translation(pos), f4x4Mul(f4x4RotationQuat(rot), f4x4Scale(scale)));
    }
    else
    {
        pWrite[0].mTRS = f4x4Identity();
    }

    pWrite[0].mColor = f4Make(1, 1, 1, 1);
}

static void updateGizmoRendererBuffers(GizmoInnerData* pInnerData, uint32_t frameIdx)
{
    GizmoRendererBuffers* buffers = pInnerData->mRenderer.pBuffers + frameIdx;
    GizmoRendererCache*   cache = &pInnerData->mRenderer.mCache;

    if (buffers->mRequiresCleaning)
    {
        removeGizmoRendererBuffers(buffers);
        buffers->mRequiresCleaning = false;
    }

    if (buffers->mIsObsolete && arrlen(cache->pInstances))
    {
        BufferLoadDesc bufferDesc = { 0 };
        bufferDesc.mDesc.mMemoryUsage = RESOURCE_MEMORY_USAGE_CPU_TO_GPU;
        bufferDesc.mDesc.mFlags = BUFFER_CREATION_FLAG_PERSISTENT_MAP_BIT;
        bufferDesc.pData = NULL;

        bool updatedBuffer = false;

        uint32_t sizeForInstances = (uint32_t)maxu(1, arrlen(cache->pInstances)) * sizeof(GizmoInstanceData);
        if (!buffers->pGizmoLocalInstanceBuffer || sizeForInstances > buffers->pGizmoLocalInstanceBuffer->mSize)
        {
            if (buffers->pGizmoLocalInstanceBuffer)
            {
                removeResource_Buffer(buffers->pGizmoLocalInstanceBuffer);
            }

            bufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_BUFFER;
            bufferDesc.mDesc.mSize = sizeForInstances;
            bufferDesc.mDesc.mFormat = TinyImageFormat_R32G32B32A32_SFLOAT;
            bufferDesc.mDesc.mElementCount = sizeForInstances / sizeof(float4);
            bufferDesc.mDesc.pName = "GizmoLocalInstanceBuffer";
            bufferDesc.ppBuffer = &buffers->pGizmoLocalInstanceBuffer;
            bufferDesc.pData = cache->pInstances;
            addResource_Buffer(&bufferDesc, NULL);

            updatedBuffer = true;
        }
        else
        {
            BufferUpdateDesc instanceBuffer = { buffers->pGizmoLocalInstanceBuffer, 0, sizeForInstances };
            beginUpdateResource_Buffer(&instanceBuffer);
            memcpy(instanceBuffer.pMappedData, cache->pInstances, sizeForInstances);
            endUpdateResource_Buffer(&instanceBuffer);
        }

        uint32_t sizeForVertexLine = (uint32_t)maxu(1, arrlen(cache->pVertexLines)) * sizeof(float4);
        if (!buffers->pGizmoVertexLineBuffer || sizeForVertexLine > buffers->pGizmoVertexLineBuffer->mSize)
        {
            if (buffers->pGizmoVertexLineBuffer)
            {
                removeResource_Buffer(buffers->pGizmoVertexLineBuffer);
            }

            bufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_VERTEX_BUFFER;
            bufferDesc.mDesc.mSize = sizeForVertexLine;
            bufferDesc.mDesc.pName = "GizmoRendererVertexLineBuffer";
            bufferDesc.ppBuffer = &buffers->pGizmoVertexLineBuffer;
            bufferDesc.pData = cache->pVertexLines;
            addResource_Buffer(&bufferDesc, NULL);

            updatedBuffer = true;
        }
        else if (cache->pVertexLines)
        {
            BufferUpdateDesc vertexLineBuffer = { buffers->pGizmoVertexLineBuffer, 0, sizeForVertexLine };
            beginUpdateResource_Buffer(&vertexLineBuffer);
            memcpy(vertexLineBuffer.pMappedData, cache->pVertexLines, sizeForVertexLine);
            endUpdateResource_Buffer(&vertexLineBuffer);
        }

        uint32_t sizeForVertexTriangle = (uint32_t)maxu(1, arrlen(cache->pVertexTriangles)) * sizeof(float4);
        if (!buffers->pGizmoVertexTriangleBuffer || sizeForVertexTriangle > buffers->pGizmoVertexTriangleBuffer->mSize)
        {
            if (buffers->pGizmoVertexTriangleBuffer)
            {
                removeResource_Buffer(buffers->pGizmoVertexTriangleBuffer);
            }

            bufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_VERTEX_BUFFER;
            bufferDesc.mDesc.mSize = sizeForVertexTriangle;
            bufferDesc.mDesc.pName = "GizmoRendererVertexTriangleBuffer";
            bufferDesc.ppBuffer = &buffers->pGizmoVertexTriangleBuffer;
            bufferDesc.pData = cache->pVertexTriangles;
            addResource_Buffer(&bufferDesc, NULL);

            updatedBuffer = true;
        }
        else if (cache->pVertexTriangles)
        {
            BufferUpdateDesc vertexTriangleBuffer = { buffers->pGizmoVertexTriangleBuffer, 0, sizeForVertexTriangle };
            beginUpdateResource_Buffer(&vertexTriangleBuffer);
            memcpy(vertexTriangleBuffer.pMappedData, cache->pVertexTriangles, sizeForVertexTriangle);
            endUpdateResource_Buffer(&vertexTriangleBuffer);
        }

        uint32_t sizeForIndexTriangle = (uint32_t)maxu(1, arrlen(cache->pIndexTriangles)) * sizeof(uint16_t);
        if (!buffers->pGizmoIndexTriangleBuffer || sizeForIndexTriangle > buffers->pGizmoIndexTriangleBuffer->mSize)
        {
            if (buffers->pGizmoIndexTriangleBuffer)
            {
                removeResource_Buffer(buffers->pGizmoIndexTriangleBuffer);
            }

            bufferDesc.mDesc.mDescriptors = DESCRIPTOR_TYPE_INDEX_BUFFER;
            bufferDesc.mDesc.mSize = sizeForIndexTriangle;
            bufferDesc.mDesc.pName = "GizmoRendererIndexTriangleBuffer";
            bufferDesc.ppBuffer = &buffers->pGizmoIndexTriangleBuffer;
            bufferDesc.pData = cache->pIndexTriangles;
            addResource_Buffer(&bufferDesc, NULL);

            updatedBuffer = true;
        }
        else if (cache->pIndexTriangles)
        {
            BufferUpdateDesc indexTriangleBuffer = { buffers->pGizmoIndexTriangleBuffer, 0, sizeForIndexTriangle };
            beginUpdateResource_Buffer(&indexTriangleBuffer);
            memcpy(indexTriangleBuffer.pMappedData, cache->pIndexTriangles, sizeForIndexTriangle);
            endUpdateResource_Buffer(&indexTriangleBuffer);
        }

        if (updatedBuffer)
        {
            waitForAllResourceLoads();
        }

        DescriptorData uParams = { 0 };
        uParams.mIndex = 0;
        uParams.ppBuffers = &buffers->pGizmoLocalInstanceBuffer;
        updateDescriptorSet(pGizmoSystem->pRenderer, frameIdx, pInnerData->mRenderer.pDescriptorSetPerDraw, 1, &uParams);

        buffers->mInstanceCount = (uint32_t)arrlen(cache->pInstances);
        buffers->mVertexLineCount = (uint32_t)arrlen(cache->pVertexLines);
        buffers->mVertexTriangleCount = (uint32_t)arrlen(cache->pVertexTriangles);
        buffers->mIndexTriangleCount = (uint32_t)arrlen(cache->pIndexTriangles);

        buffers->mIsObsolete = false;
    }
}

static void updateRenderer(Gizmo* pGizmo, const GizmoUpdateCameraDesc* pCameraDesc, const GizmoUpdateData* pData)
{
    UNREF_PARAM(pData);

    GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
    pInnerData->mHasContact = false;
    pInnerData->mVisibility.mBasicScale = 1;
    pInnerData->mVisibility.mScaleForCamera = 1;
    pInnerData->mVisibility.mIsVisible = true;
    pInnerData->mVisibility.mFovTangent = pCameraDesc->mFovTangent;
}

static void gizmoRendererUpdateInstance(GizmoRendererCache* pCache)
{
    int32_t instanceActive = pCache->mInstanceActive;
    bool    makeNewInstance = pCache->isUsedInstance || instanceActive == -1;
    if (makeNewInstance)
    {
        uint32_t          instanceIdx = (uint32_t)arrlen(pCache->pInstances);
        GizmoInstanceData newInstance = { 0 };
        arrpush(pCache->pInstances, newInstance);

        if (instanceActive != -1)
        {
            pCache->pInstances[instanceIdx] = pCache->pInstances[instanceActive];
        }

        pCache->mInstanceActive = instanceIdx;
    }
}

static void drawRenderer(GizmoInnerData* pInnerData, Cmd* pCmd, uint32_t frameIdx, GizmoDrawQueue queue)
{
    if (queue != GIZMO_DRAW_QUEUE_OPAQUE)
        return;

    updateGizmoRendererBuffers(pInnerData, frameIdx);

    GizmoRendererBuffers* buffers = pInnerData->mRenderer.pBuffers + frameIdx;

    if (!buffers->mInstanceCount)
        return;

    uint32_t strides[2] = { sizeof(float4), sizeof(GizmoInstanceData) };
    uint64_t offsets[2] = { 0, frameIdx * pInnerData->mSizeWriteInstance };

    cmdBindDescriptorSet(pCmd, frameIdx, pInnerData->mRenderer.pDescriptorSetPerDraw);
    if (buffers->mVertexLineCount)
    {
        Buffer* vertexBuffers[2] = { buffers->pGizmoVertexLineBuffer, pInnerData->pGizmoInstanceBuffer };

        cmdBindPipeline(pCmd, pGizmoSystem->pGizmoLocalInstanceLinesPipeline);
        cmdBindVertexBuffer(pCmd, 2, vertexBuffers, strides, offsets);
        cmdDraw(pCmd, buffers->mVertexLineCount, 0);
    }

    if (buffers->mIndexTriangleCount)
    {
        Buffer* vertexBuffers[2] = { buffers->pGizmoVertexTriangleBuffer, pInnerData->pGizmoInstanceBuffer };

        cmdBindPipeline(pCmd, pGizmoSystem->pGizmoLocalInstancePipeline);
        cmdBindVertexBuffer(pCmd, 2, vertexBuffers, strides, offsets);
        cmdBindIndexBuffer(pCmd, buffers->pGizmoIndexTriangleBuffer, INDEX_TYPE_UINT16, 0);
        cmdDrawIndexed(pCmd, buffers->mIndexTriangleCount, 0, 0);
    }
}

static void drawRange(Cmd* pCmd, GizmoRenderTarget* pRenderTarget, uint32_t frameIdx, uint32_t start, uint32_t end)
{
    if (end == start)
        return;

    BindRenderTargetsDesc bindRenderTargets = { 0 };
    bindRenderTargets.mRenderTargetCount = 1;
    bindRenderTargets.mRenderTargets[0].pRenderTarget = pRenderTarget->pColorTarget;
    bindRenderTargets.mRenderTargets[0].mLoadAction = LOAD_ACTION_LOAD;
    bindRenderTargets.mDepthStencil.pDepthStencil = pRenderTarget->pDepthTarget;
    bindRenderTargets.mDepthStencil.mLoadAction = LOAD_ACTION_CLEAR;

    cmdBindRenderTargets(pCmd, &bindRenderTargets);
    cmdSetViewport(pCmd, pRenderTarget->mX, pRenderTarget->mY, pRenderTarget->mWidth, pRenderTarget->mHeight, pRenderTarget->mMinDepth,
                   pRenderTarget->mMaxDepth);
    cmdSetScissor(pCmd, (uint32_t)pRenderTarget->mX, (uint32_t)pRenderTarget->mY, (uint32_t)pRenderTarget->mWidth,
                  (uint32_t)pRenderTarget->mHeight);

    updateUniformBuffer(frameIdx);

    cmdBindDescriptorSet(pCmd, frameIdx, pGizmoSystem->pDescriptorSetPerFrame);

    // start order
    uint32_t prevRenderOrder = pGizmoSystem->ppGizmo[start]->mRenderOrder;
    uint32_t indexStartPrevPriority = start;
    for (uint32_t i = start; i < end; i++)
    {
        Gizmo*          pGizmo = pGizmoSystem->ppGizmo[i];
        GizmoInnerData* innerData = (GizmoInnerData*)pGizmo->pGizmo;
        updateGizmoBuffers(innerData, frameIdx);

        bool isEnd = i == end - 1;
        if (i != start && pGizmo->mRenderOrder != prevRenderOrder)
        {
            uint32_t localStart = indexStartPrevPriority;
            uint32_t localEnd = i;
            indexStartPrevPriority = i;

            drawQueue(pCmd, frameIdx, GIZMO_DRAW_QUEUE_OPAQUE, localStart, localEnd);
            drawQueue(pCmd, frameIdx, GIZMO_DRAW_QUEUE_TRANSPARENT, localStart, localEnd);

            // clear depth buffer
            cmdBindRenderTargets(pCmd, &bindRenderTargets);
        }

        if (isEnd)
        {
            uint32_t localStart = indexStartPrevPriority;
            uint32_t localEnd = end;
            drawQueue(pCmd, frameIdx, GIZMO_DRAW_QUEUE_OPAQUE, localStart, localEnd);
            drawQueue(pCmd, frameIdx, GIZMO_DRAW_QUEUE_TRANSPARENT, localStart, localEnd);
        }

        prevRenderOrder = pGizmo->mRenderOrder;
    }
}

/****************************************************************************/
// MARK: - Public function realization
/****************************************************************************/

void initGizmoSystem(const GizmoSystemDesc* pGizmoSystemDesc)
{
    pGizmoSystem = (GizmoSystem*)tf_calloc(1, sizeof(GizmoSystem));
    memset(pGizmoSystem, 0, sizeof(GizmoSystem));
    pGizmoSystem->mFrameCount = pGizmoSystemDesc->mFrameCount;
    pGizmoSystem->pRenderer = pGizmoSystemDesc->pRenderer;
    pGizmoSystem->pCache = pGizmoSystemDesc->pCache;
    pGizmoSystem->ppGizmo = NULL;

    pGizmoSystem->mDescPerDraw.mType = DESCRIPTOR_TYPE_BUFFER;
    pGizmoSystem->mDescPerDraw.mCount = pGizmoSystemDesc->mFrameCount;

    addResources();
}

void exitGizmoSystem()
{
    removeResources();
    arrfree(pGizmoSystem->pGizmoSortingArray);
    arrfree(pGizmoSystem->ppGizmoSortedTemp);
    arrfree(pGizmoSystem->ppGizmo);
    tf_free(pGizmoSystem);
}

void loadGizmoSystem(const GizmoSystemLoadDesc* pGizmoSystemLoadDesc)
{
    if (pGizmoSystemLoadDesc->mLoadType & (RELOAD_TYPE_SHADER))
    {
        addShaders();
    }

    if (pGizmoSystemLoadDesc->mLoadType & (RELOAD_TYPE_SHADER | RELOAD_TYPE_RENDERTARGET))
    {
        addPipelines(pGizmoSystemLoadDesc);
    }
}

void unloadGizmoSystem(uint32_t unloadType)
{
    if (unloadType & RELOAD_TYPE_SHADER)
    {
        removeShaders();
    }

    if (unloadType & (RELOAD_TYPE_SHADER | RELOAD_TYPE_RENDERTARGET))
    {
        removePipelines();
    }
}

void gizmoGetHandlesDefaultStyleDesc(GizmoHandlesStyleDesc* pGizmoHandlesStyleDesc)
{
    pGizmoHandlesStyleDesc->mSizeCenterCube = 0.05f;
    pGizmoHandlesStyleDesc->mRadiusConus = 0.035f;
    pGizmoHandlesStyleDesc->mHeightConus = 0.17f;
    pGizmoHandlesStyleDesc->mSizePlaneRect = 0.25f;
    pGizmoHandlesStyleDesc->mOffsetPlaneRect = 0.5f - pGizmoHandlesStyleDesc->mSizePlaneRect / 2.0f;
    pGizmoHandlesStyleDesc->mSizeEdgeCube = pGizmoHandlesStyleDesc->mRadiusConus;
    pGizmoHandlesStyleDesc->mRadiusMainAxis = 0.8f;
    pGizmoHandlesStyleDesc->mRadiusFrontAxis = 0.82f;
    pGizmoHandlesStyleDesc->mRadiusOutsideAxis = 1.0f;
    pGizmoHandlesStyleDesc->mMainAxisThinkness = 0.02f;

    const float selectedValue = 0.61f;
    const float noselectedValue = 0.45f;
    float4      whiteSelected = f4Make(selectedValue, selectedValue, selectedValue, 1);
    float4      whiteNoselected = f4Make(noselectedValue, noselectedValue, noselectedValue, 1);

    pGizmoHandlesStyleDesc->mXAxisSelectedColor = whiteSelected;
    pGizmoHandlesStyleDesc->mXAxisNoselectedColor = f4Make(0.79f, 0.054f, 0.054f, 1);
    pGizmoHandlesStyleDesc->mYAxisSelectedColor = whiteSelected;
    pGizmoHandlesStyleDesc->mYAxisNoselectedColor = f4Make(0.022f, 0.79f, 0.193f, 1);
    pGizmoHandlesStyleDesc->mZAxisSelectedColor = whiteSelected;
    pGizmoHandlesStyleDesc->mZAxisNoselectedColor = f4Make(0.022f, 0.25f, 0.79f, 1);

    pGizmoHandlesStyleDesc->mCentralCubeSelectedColor = whiteSelected;
    pGizmoHandlesStyleDesc->mCentralCubeNoselectedColor = whiteNoselected;

    pGizmoHandlesStyleDesc->mFrontAxisColor = f4Make(0.2f, 0.2f, 0.2f, 1);
    pGizmoHandlesStyleDesc->mOutsideAxisColor = f4Make(0.45f, 0.45f, 0.45f, 1);

    pGizmoHandlesStyleDesc->mScale = 0.2f;
}

void gizmoGetBoundDefaultStyleDesc(GizmoBoundStyleDesc* pGizmoBoundStyleDesc)
{
    pGizmoBoundStyleDesc->mBoundNoselectedColor = f4Make(0.022f, 0.79f, 0.193f, 1);
    pGizmoBoundStyleDesc->mBoundColorSelected = f4Make(0.61f, 0.61f, 0.61f, 1);

    pGizmoBoundStyleDesc->mBoundPointScale = 0.004f;
}

void gizmoGetRendererDefaultStyleDesc(GizmoRendererStyleDesc* pGizmoRendererStyleDesc)
{
    pGizmoRendererStyleDesc->mDefaultMatrix = f4x4Identity();
    pGizmoRendererStyleDesc->mDefaultColor = f4Make(1, 1, 1, 1);
}

Gizmo* addGizmo(GizmoType type, const void* pGizmoStyleDesc)
{
    uint32_t styleSize[] = { sizeof(GizmoHandlesStyleDesc), sizeof(GizmoBoundStyleDesc), sizeof(GizmoRendererStyleDesc), 0 };
    uint32_t instancesCount[] = { GIZMO_HANDLES_INSTANCES_COUNT, GIZMO_BOUND_INSTANCES_COUNT, GIZMO_RENDERER_INSTANCES_COUNT, 0 };

    ASSERT(pGizmoSystem);
    Gizmo* pGizmo = tf_calloc(1, sizeof(Gizmo));
    memset(pGizmo, 0, sizeof(Gizmo));
    pGizmo->type = type;
    pGizmo->isActive = true;
    pGizmo->pStyleGizmo = tf_calloc(1, styleSize[type]);
    memcpy(pGizmo->pStyleGizmo, pGizmoStyleDesc, styleSize[type]);
    GizmoInnerData* pInnerData = addGizmoInnerData(instancesCount[type]);
    pGizmo->pGizmo = pInnerData;

    if (pGizmo->type == GIZMO_TYPE_HANDLES)
    {
        pInnerData->pUpdateData = updateHandles;
        pInnerData->pFillData = fillHandlesData;
        pInnerData->pDraw = drawHandles;
    }
    else if (pGizmo->type == GIZMO_TYPE_BOUND)
    {
        pInnerData->pUpdateData = updateBound;
        pInnerData->pFillData = fillBoundData;
        pInnerData->pDraw = drawBound;
    }
    else
    {
        addInnerDataGizmoRenderer(pInnerData);

        pInnerData->pUpdateData = updateRenderer;
        pInnerData->pFillData = fillRendererData;
        pInnerData->pDraw = drawRenderer;
    }

    arrins(pGizmoSystem->ppGizmo, 0, pGizmo);
    return pGizmo;
}

void removeGizmo(Gizmo* pGizmo)
{
    if (pGizmoSystem->pLockedGizmo == pGizmo)
    {
        pGizmoSystem->pLockedGizmo = NULL;
    }

    tf_free(pGizmo->pStyleGizmo);

    GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;

    removeResource_Buffer(pInnerData->pGizmoInstanceBuffer);
    if (pGizmo->type == GIZMO_TYPE_RENDERER)
    {
        removeInnerDataGizmoRenderer(pInnerData);
    }

    tf_free(pInnerData->pWriteInstance);
    tf_free(pInnerData);

    uint32_t i;
    for (i = 0; i < arrlen(pGizmoSystem->ppGizmo); i++)
    {
        if (pGizmoSystem->ppGizmo[i] == pGizmo)
        {
            break;
        }
    }

    if (i != arrlen(pGizmoSystem->ppGizmo))
    {
        arrdel(pGizmoSystem->ppGizmo, i);
    }

    tf_free(pGizmo);
}

bool gizmoUpdate(const GizmoUpdateCameraDesc* pCameraDesc, float2* pMousePosition)
{
    setupNewCameraMatrixes(pCameraDesc);

    GizmoUpdateData updateData = { 0 };
    calculateCameraUpdateData(pCameraDesc, *pMousePosition, &updateData);

    int32_t gizmoCount = (int32_t)arrlen(pGizmoSystem->ppGizmo);
    int32_t maxPriority = INT32_MIN;
    int32_t minDistContactIdx = -1;
    float   minDist = FLT_MAX;

    for (int32_t i = 0; i < gizmoCount; i++)
    {
        Gizmo*          pGizmo = pGizmoSystem->ppGizmo[i];
        GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
        if (!gizmoIsActive(pGizmo) || !gizmoIsValid(pGizmo))
        {
            continue;
        }

        if (gGizmoTransformIsRequired[pGizmo->type])
            calculateGizmoUpdateData(pGizmo, &updateData);

        pInnerData->pUpdateData(pGizmo, pCameraDesc, &updateData);

        int32_t priority = (int32_t)pGizmo->mTouchPriority;
        if (pInnerData->mHasContact)
        {
            bool change = false;
            if (priority > maxPriority)
            {
                change = true;
            }
            else if (priority == maxPriority && minDist > pInnerData->mContact.distanceToContact)
            {
                change = true;
            }

            if (change)
            {
                maxPriority = priority;
                minDistContactIdx = i;
                minDist = pInnerData->mContact.distanceToContact;
            }
        }
    }

    for (int32_t i = 0; i < gizmoCount; i++)
    {
        Gizmo* pGizmo = pGizmoSystem->ppGizmo[i];
        if (pGizmoSystem->pLockedGizmo == pGizmo)
        {
            continue;
        }
        else if (i == minDistContactIdx && pGizmoSystem->pLockedGizmo == NULL)
        {
            continue;
        }

        GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
        pInnerData->mHasContact = false;
    }

    for (int32_t i = 0; i < gizmoCount; i++)
    {
        Gizmo* pGizmo = pGizmoSystem->ppGizmo[i];
        if (!gizmoIsActive(pGizmo) || !gizmoIsValid(pGizmo))
        {
            continue;
        }
        GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;

        pInnerData->pFillData(pGizmo, pCameraDesc);
    }

    // make available only nearest contact
    if (pGizmoSystem->pLockedGizmo == NULL)
    {
        return minDistContactIdx != -1;
    }
    else
    {
        return false;
    }
}

void gizmoUpdateBackground(const GizmoUpdateCameraDesc* pCameraDesc)
{
    setupNewCameraMatrixes(pCameraDesc);

    size_t gizmoCount = arrlen(pGizmoSystem->ppGizmo);
    for (size_t i = 0; i < gizmoCount; i++)
    {
        Gizmo* pGizmo = pGizmoSystem->ppGizmo[i];
        if (!gizmoIsActive(pGizmo) || !gizmoIsValid(pGizmo))
        {
            continue;
        }

        gizmoReset(pGizmo);

        GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
        pInnerData->pUpdateData(pGizmo, pCameraDesc, NULL);
        pInnerData->pFillData(pGizmo, pCameraDesc);
    }
}

bool gizmoSelect()
{
    if (pGizmoSystem->pLockedGizmo != NULL)
        return false;

    size_t countGizmos = arrlen(pGizmoSystem->ppGizmo);
    for (size_t i = 0; i < countGizmos; i++)
    {
        Gizmo* pGizmo = pGizmoSystem->ppGizmo[i];
        if (gizmoIsValid(pGizmo) && gizmoIsActive(pGizmo))
        {
            GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
            if (pInnerData->mHasContact)
            {
                pGizmo->isSelected = true;
                pGizmoSystem->pLockedGizmo = pGizmo;
                if (pGizmo->pOnSelect)
                {
                    pGizmo->pOnSelect(pGizmo->pOnSelectUserData);
                }
                return true;
            }
        }
    }

    return false;
}

void gizmoUnselect()
{
    if (pGizmoSystem->pLockedGizmo)
    {
        Gizmo* pGizmo = pGizmoSystem->pLockedGizmo;
        gizmoReset(pGizmo);
        pGizmo->isSelected = false;
        if (pGizmo->pOnUnselect)
        {
            pGizmo->pOnUnselect(pGizmo->pOnUnselectUserData);
        }
        pGizmoSystem->pLockedGizmo = NULL;
    }
}

void gizmoDrawOrderRange(Cmd* pCmd, GizmoRenderTarget* pRenderTarget, uint32_t frameIdx, uint16_t startRenderOrder, uint16_t endRenderOrder)
{
    ASSERT(endRenderOrder >= startRenderOrder);

    uint32_t len = (uint32_t)arrlen(pGizmoSystem->ppGizmo);
    uint32_t start = len;
    uint32_t end = len;

    for (uint32_t i = 0; i < len; i++)
    {
        uint16_t order = pGizmoSystem->ppGizmo[i]->mRenderOrder;
        if (start > i && order >= startRenderOrder)
        {
            start = i;
        }

        if (order > endRenderOrder)
        {
            end = i;
            break;
        }
    }

    if (end > 0 && end > start)
    {
        drawRange(pCmd, pRenderTarget, frameIdx, start, end);
    }
}

void gizmoDraw(Cmd* pCmd, GizmoRenderTarget* pRenderTarget, uint32_t frameIdx)
{
    drawRange(pCmd, pRenderTarget, frameIdx, 0, (uint32_t)arrlen(pGizmoSystem->ppGizmo));
}

Gizmo* gizmoGetLocked() { return pGizmoSystem->pLockedGizmo; }

uint32_t gizmoGetTouchPriority(Gizmo* pGizmo) { return pGizmo->mTouchPriority; }

void gizmoSetTouchPriority(Gizmo* pGizmo, uint32_t priority) { pGizmo->mTouchPriority = priority; }

uint32_t gizmoGetRenderOrder(Gizmo* pGizmo) { return pGizmo->mRenderOrder; }

uint16_t gizmoGetRenderOrderOffset(Gizmo* pGizmo) { return pGizmo->mRenderOrderOffset; }

void gizmoSetRenderPriority(Gizmo* pGizmo, uint16_t order, uint16_t offset)
{
    pGizmo->mRenderOrder = order;
    pGizmo->mRenderOrderOffset = offset;
    sortGizmoByRenderOrder();
}

bool gizmoIsLocked() { return pGizmoSystem->pLockedGizmo != NULL; }

void gizmoSetHandlesState(Gizmo* pGizmo, GizmoHandlesState state)
{
    gizmoReset(pGizmo);
    ((GizmoInnerData*)pGizmo->pGizmo)->mState = state;
}

GizmoHandlesState gizmoGetHandlesState(const Gizmo* pGizmo) { return ((GizmoInnerData*)pGizmo->pGizmo)->mState; }

void gizmoSetActive(Gizmo* pGizmo, bool active)
{
    pGizmo->isActive = active;
    if (!active && pGizmoSystem->pLockedGizmo == pGizmo)
    {
        pGizmoSystem->pLockedGizmo = NULL;
    }
}

bool gizmoIsActive(const Gizmo* pGizmo) { return pGizmo->isActive; }

bool gizmoIsValid(const Gizmo* pGizmo)
{
    return !gGizmoTransformIsRequired[pGizmo->type] || (pGizmo->pPosition != NULL && pGizmo->pScale && pGizmo->pRotation);
}

void gizmoSetOnSelectCallback(Gizmo* pGizmo, void* pUserData, GizmoCallback callback)
{
    pGizmo->pOnSelect = callback;
    pGizmo->pOnSelectUserData = pUserData;
}

void gizmoSetOnUnselectCallback(Gizmo* pGizmo, void* pUserData, GizmoCallback callback)
{
    pGizmo->pOnUnselect = callback;
    pGizmo->pOnUnselectUserData = pUserData;
}

void gizmoSetOnPositionChangeCallback(Gizmo* pGizmo, void* pUserData, GizmoCallbackF3 callback)
{
    pGizmo->pOnPositionChange = callback;
    pGizmo->pOnPositionChangeUserData = pUserData;
}

void gizmoSetOnRotationChangeCallback(Gizmo* pGizmo, void* pUserData, GizmoCallbackQuat callback)
{
    pGizmo->pOnRotationChange = callback;
    pGizmo->pOnRotationChangeUserData = pUserData;
}

void gizmoSetOnScaleChangeCallback(Gizmo* pGizmo, void* pUserData, GizmoCallbackF3 callback)
{
    pGizmo->pOnScaleChange = callback;
    pGizmo->pOnScaleChangeUserData = pUserData;
}

void gizmoSetTransform(Gizmo* pGizmo, float3* pPosition, quat* pRotation, float3* pScale)
{
    pGizmo->pPosition = pPosition;
    pGizmo->pRotation = pRotation;
    pGizmo->pScale = pScale;
}

void gizmoRendererBegin(Gizmo* pGizmo)
{
    ASSERT(!pGizmoSystem->pGizmoRendererBegun);

    pGizmoSystem->pGizmoRendererBegun = (GizmoInnerData*)pGizmo->pGizmo;
    GizmoRendererCache* cache = &pGizmoSystem->pGizmoRendererBegun->mRenderer.mCache;

    cache->mInstanceActive = -1;
    arrsetlen(cache->pInstances, 0);
    arrsetlen(cache->pVertexLines, 0);
    arrsetlen(cache->pVertexTriangles, 0);
    arrsetlen(cache->pIndexTriangles, 0);

    GizmoRendererStyleDesc* styleDesc = (GizmoRendererStyleDesc*)pGizmo->pStyleGizmo;
    gizmoRendererSetMatrix(&styleDesc->mDefaultMatrix);
    gizmoRendererSetColor(&styleDesc->mDefaultColor);

    // to keep instance 0 intact.
    cache->isUsedInstance = true;
}

void gizmoRendererSetMatrix(float4x4* matrix)
{
    ASSERT(pGizmoSystem->pGizmoRendererBegun);
    GizmoRendererCache* cache = &pGizmoSystem->pGizmoRendererBegun->mRenderer.mCache;
    gizmoRendererUpdateInstance(cache);
    int32_t instanceActive = cache->mInstanceActive;
    cache->pInstances[instanceActive].mTRS = *matrix;
}

void gizmoRendererSetColor(float4* color)
{
    ASSERT(pGizmoSystem->pGizmoRendererBegun);
    GizmoRendererCache* cache = &pGizmoSystem->pGizmoRendererBegun->mRenderer.mCache;
    gizmoRendererUpdateInstance(cache);
    int32_t instanceActive = cache->mInstanceActive;
    cache->pInstances[instanceActive].mColor = *color;
}

void gizmoRendererSetDefaultMatrixAndColor()
{
    ASSERT(pGizmoSystem->pGizmoRendererBegun);
    GizmoRendererCache* cache = &pGizmoSystem->pGizmoRendererBegun->mRenderer.mCache;
    cache->mInstanceActive = 0;
    cache->isUsedInstance = true;
}

void gizmoRendererAddLine(float3* start, float3* end)
{
    ASSERT(pGizmoSystem->pGizmoRendererBegun);
    GizmoRendererCache* cache = &pGizmoSystem->pGizmoRendererBegun->mRenderer.mCache;

    int32_t instanceActive = cache->mInstanceActive;
    ASSERT(instanceActive != -1);

    GizmoVertexData vertex[2];
    vertex[0].mPos = *start;
    vertex[1].mPos = *end;
    for (uint32_t i = 0; i < 2; i++)
    {
        vertex[i].mInstanceIndex = (uint32_t)instanceActive;
        arrpush(cache->pVertexLines, vertex[i].mData);
    }

    cache->isUsedInstance = true;
}

void gizmoRendererAddWireRect(float3* center, float2* extend)
{
    ASSERT(pGizmoSystem->pGizmoRendererBegun);
    GizmoRendererCache* cache = &pGizmoSystem->pGizmoRendererBegun->mRenderer.mCache;

    int32_t instanceActive = cache->mInstanceActive;
    ASSERT(instanceActive != -1);

    GizmoVertexData vertex[8];
    float3          min = f3Sub(*center, f3Make(extend->x, 0, extend->y));
    float3          max = f3Add(*center, f3Make(extend->x, 0, extend->y));
    vertex[0].mPos = f3Make(min.x, min.y, min.z);
    vertex[1].mPos = f3Make(min.x, min.y, max.z);
    vertex[2].mPos = f3Make(min.x, min.y, max.z);
    vertex[3].mPos = f3Make(max.x, min.y, max.z);
    vertex[4].mPos = f3Make(max.x, min.y, max.z);
    vertex[5].mPos = f3Make(max.x, min.y, min.z);
    vertex[6].mPos = f3Make(max.x, min.y, min.z);
    vertex[7].mPos = f3Make(min.x, min.y, min.z);

    for (uint32_t i = 0; i < 8; i++)
    {
        vertex[i].mInstanceIndex = (uint32_t)instanceActive;
        arrpush(cache->pVertexLines, vertex[i].mData);
    }

    cache->isUsedInstance = true;
}

void gizmoRendererAddWireCube(float3* center, float3* extend)
{
    ASSERT(pGizmoSystem->pGizmoRendererBegun);
    GizmoRendererCache* cache = &pGizmoSystem->pGizmoRendererBegun->mRenderer.mCache;

    int32_t instanceActive = cache->mInstanceActive;
    ASSERT(instanceActive != -1);

    float3 vertices[8];
    float3 min = f3Sub(*center, *extend);
    float3 max = f3Add(*center, *extend);
    vertices[0] = f3Make(max.x, min.y, max.z);
    vertices[1] = f3Make(max.x, min.y, min.z);
    vertices[2] = f3Make(min.x, min.y, min.z);
    vertices[3] = f3Make(min.x, min.y, max.z);
    vertices[4] = f3Make(max.x, max.y, max.z);
    vertices[5] = f3Make(max.x, max.y, min.z);
    vertices[6] = f3Make(min.x, max.y, min.z);
    vertices[7] = f3Make(min.x, max.y, max.z);

    const uint16_t cubeIndexes[] = {
        0, 1, 1, 2, 2, 3, 3, 0, 4, 5, 5, 6, 6, 7, 7, 4, 0, 4, 1, 5, 2, 6, 3, 7,
    };

    GizmoVertexData vertex;
    vertex.mInstanceIndex = (uint32_t)instanceActive;

    for (uint32_t i = 0; i < 24; i++)
    {
        vertex.mPos = vertices[cubeIndexes[i]];
        arrpush(cache->pVertexLines, vertex.mData);
    }

    cache->isUsedInstance = true;
}

void gizmoRendererAddRect(float3* center, float2* extend)
{
    ASSERT(pGizmoSystem->pGizmoRendererBegun);
    GizmoRendererCache* cache = &pGizmoSystem->pGizmoRendererBegun->mRenderer.mCache;

    int32_t instanceActive = cache->mInstanceActive;
    ASSERT(instanceActive != -1);

    GizmoVertexData vertex[4];
    float3          min = f3Sub(*center, f3Make(extend->x, 0, extend->y));
    float3          max = f3Add(*center, f3Make(extend->x, 0, extend->y));
    vertex[0].mInstanceIndex = vertex[1].mInstanceIndex = vertex[2].mInstanceIndex = vertex[3].mInstanceIndex = (uint32_t)instanceActive;
    vertex[0].mPos = f3Make(min.x, min.y, min.z);
    vertex[1].mPos = f3Make(min.x, min.y, max.z);
    vertex[2].mPos = f3Make(max.x, min.y, max.z);
    vertex[3].mPos = f3Make(max.x, min.y, min.z);

    uint16_t vertexIdx = (uint16_t)arrlen(cache->pVertexTriangles);
    arrsetlen(cache->pVertexTriangles, vertexIdx + 4);
    memcpy(cache->pVertexTriangles + vertexIdx, vertex, sizeof(vertex));

    uint16_t index[] = { vertexIdx + 2, vertexIdx + 1, vertexIdx, vertexIdx + 3, vertexIdx + 2, vertexIdx };

    uint32_t indexIdx = (uint32_t)arrlen(cache->pIndexTriangles);
    arrsetlen(cache->pIndexTriangles, indexIdx + 6);
    memcpy(cache->pIndexTriangles + indexIdx, index, sizeof(index));

    cache->isUsedInstance = true;
}

void gizmoRendererAddCube(float3* center, float3* extend)
{
    ASSERT(pGizmoSystem->pGizmoRendererBegun);
    GizmoRendererCache* cache = &pGizmoSystem->pGizmoRendererBegun->mRenderer.mCache;

    int32_t instanceActive = cache->mInstanceActive;
    ASSERT(instanceActive != -1);

    GizmoVertexData vertices[8];
    float3          min = f3Sub(*center, *extend);
    float3          max = f3Add(*center, *extend);
    vertices[0].mPos = f3Make(max.x, min.y, max.z);
    vertices[1].mPos = f3Make(max.x, min.y, min.z);
    vertices[2].mPos = f3Make(min.x, min.y, min.z);
    vertices[3].mPos = f3Make(min.x, min.y, max.z);
    vertices[4].mPos = f3Make(max.x, max.y, max.z);
    vertices[5].mPos = f3Make(max.x, max.y, min.z);
    vertices[6].mPos = f3Make(min.x, max.y, min.z);
    vertices[7].mPos = f3Make(min.x, max.y, max.z);

    for (uint32_t i = 0; i < 8; i++)
    {
        vertices[i].mInstanceIndex = (uint32_t)instanceActive;
    }
    uint32_t vertexIdx = (uint32_t)arrlen(cache->pVertexTriangles);
    arrsetlen(cache->pVertexTriangles, vertexIdx + 8);
    memcpy(cache->pVertexTriangles + vertexIdx, vertices, sizeof(vertices));

    uint16_t cubeIndexes[] = { 0, 1, 2, 2, 3, 0, 4, 6, 5, 6, 4, 7, 0, 3, 7, 7, 4, 0, 1, 5, 6, 6, 2, 1, 0, 4, 5, 5, 1, 0, 3, 2, 6, 6, 7, 3 };

    for (uint32_t i = 0; i < 36; i++)
    {
        cubeIndexes[i] += (uint16_t)vertexIdx;
    }

    uint32_t indexIdx = (uint32_t)arrlen(cache->pIndexTriangles);
    arrsetlen(cache->pIndexTriangles, indexIdx + 36);
    memcpy(cache->pIndexTriangles + indexIdx, cubeIndexes, sizeof(cubeIndexes));

    cache->isUsedInstance = true;
}

void gizmoRendererEnd()
{
    ASSERT(pGizmoSystem->pGizmoRendererBegun);
    for (uint32_t i = 0; i < pGizmoSystem->mFrameCount; i++)
    {
        pGizmoSystem->pGizmoRendererBegun->mRenderer.pBuffers[i].mIsObsolete = true;
    }
    pGizmoSystem->pGizmoRendererBegun = NULL;
}

void gizmoRendererForceUpdate(Gizmo* pGizmo)
{
    GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
    for (uint32_t i = 0; i < pGizmoSystem->mFrameCount; i++)
    {
        updateGizmoRendererBuffers(pInnerData, i);
    }
}

void gizmoRendererClearCache(Gizmo* pGizmo)
{
    GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;
    removeGizmoRendererCache(pInnerData);
}

void gizmoRendererClear(Gizmo* pGizmo)
{
    GizmoInnerData* pInnerData = (GizmoInnerData*)pGizmo->pGizmo;

    removeGizmoRendererCache(pInnerData);
    for (uint32_t i = 0; i < pGizmoSystem->mFrameCount; i++)
    {
        pInnerData->mRenderer.pBuffers[i].mRequiresCleaning = true;
    }
}