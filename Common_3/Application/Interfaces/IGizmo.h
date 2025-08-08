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

#ifndef IGIZMO_H
#define IGIZMO_H

#include "../Config.h"
#include "../../Utilities/Interfaces/IMath.h"

// for IGraphics.h
typedef struct Renderer      Renderer;
typedef struct RenderTarget  RenderTarget;
typedef struct PipelineCache PipelineCache;
typedef enum SampleCount     SampleCount;
typedef enum TinyImageFormat TinyImageFormat;

typedef enum GizmoType
{
    GIZMO_TYPE_HANDLES = 0,
    GIZMO_TYPE_BOUND = 1,
    GIZMO_TYPE_RENDERER = 2,
    GIZMO_TYPE_ALL = 3,
} GizmoType;

typedef enum GizmoHandlesState
{
    GIZMO_HANDLES_STATE_NONE = 0,
    GIZMO_HANDLES_STATE_MOVE = 1,
    GIZMO_HANDLES_STATE_ROTATE = 2,
    GIZMO_HANDLES_STATE_SCALE = 3
} GizmoHandlesState;

typedef void (*GizmoCallback)(void* pUserData);
typedef void (*GizmoCallbackF3)(void* pUserData, float3 from, float3 to);
typedef void (*GizmoCallbackQuat)(void* pUserData, quat from, quat to);

typedef struct Gizmo
{
    // Type of the gizmo
    GizmoType type;
    // Inner data
    void*     pGizmo;
    // Style data
    void*     pStyleGizmo;

    void*             pOnSelectUserData;
    GizmoCallback     pOnSelect;
    void*             pOnUnselectUserData;
    GizmoCallback     pOnUnselect;
    void*             pOnPositionChangeUserData;
    GizmoCallbackF3   pOnPositionChange;
    void*             pOnRotationChangeUserData;
    GizmoCallbackQuat pOnRotationChange;
    void*             pOnScaleChangeUserData;
    GizmoCallbackF3   pOnScaleChange;

    float3* pPosition;
    quat*   pRotation;
    float3* pScale;

    uint32_t mTouchPriority;
    uint16_t mRenderOrder;
    uint16_t mRenderOrderOffset;

    bool isActive;
    bool isSelected;
} Gizmo;

typedef struct GizmoSystemDesc
{
    Renderer*      pRenderer;
    PipelineCache* pCache;

    uint32_t mFrameCount;
} GizmoSystemDesc;

typedef struct GizmoSystemLoadDesc
{
    PipelineCache*  pCache;
    uint32_t        mLoadType;     // enum ReloadType
    TinyImageFormat mColorFormat;  // enum TinyImageFormat
    TinyImageFormat mDepthsFormat; // enum TinyImageFormat
    SampleCount     mSampleCount;
    uint32_t        mSampleQuality;
} GizmoSystemLoadDesc;

typedef struct GizmoHandlesStyleDesc
{
    // X axis selected color
    float4 mXAxisSelectedColor;
    // Y axis selected color
    float4 mYAxisSelectedColor;
    // Z axis selected color
    float4 mZAxisSelectedColor;

    // X axis noselected color
    float4 mXAxisNoselectedColor;
    // Y axis noselected color
    float4 mYAxisNoselectedColor;
    // Z axis noselected color
    float4 mZAxisNoselectedColor;

    // Central cube selected color
    float4 mCentralCubeSelectedColor;

    // Central cube noselected color
    float4 mCentralCubeNoselectedColor;
    // Front axis color
    float4 mFrontAxisColor;
    // Outside axis color
    float4 mOutsideAxisColor;

    // Size of central cube for moving and scaling
    float mSizeCenterCube;
    // Radius of conus for moving
    float mRadiusConus;
    // Height of conus for moving
    float mHeightConus;
    // Size of cube for scale (on edges)
    float mSizeEdgeCube;
    // Size of plane for moving and scaling
    float mSizePlaneRect;
    // Offset of plane for moving and scaling (start from 0.0 0.0)
    float mOffsetPlaneRect;
    // Radius of main axis for rotating
    float mRadiusMainAxis;
    // Radius of front axis for rotating (must be a bit more than main axis)
    float mRadiusFrontAxis;
    // Radius of outside axis for rotating (rotate along of camera view)
    float mRadiusOutsideAxis;
    // Thinkness of main axis for rotating
    float mMainAxisThinkness;

    // Gizmo scale
    float mScale;
} GizmoHandlesStyleDesc;

typedef struct GizmoBoundStyleDesc
{
    // Bound noselected color
    float4 mBoundNoselectedColor;
    // Bound selected color
    float4 mBoundColorSelected;

    // Bound point scale
    float mBoundPointScale;
} GizmoBoundStyleDesc;

typedef struct GizmoRendererStyleDesc
{
    // Default TRS matrix
    float4x4 mDefaultMatrix;
    // Default color
    float4   mDefaultColor;
} GizmoRendererStyleDesc;

typedef struct GizmoUpdateCameraDesc
{
    // Matrix from local to world
    float4x4 mCameraLocalToWorld;
    // Matrix from world to local
    float4x4 mCameraWorldtoLocal;
    // Matrix projection
    float4x4 mProjection;
    // Near plane
    float    mNearPlane;
    // Far plane
    float    mFarPlane;

    // Height / Width
    float mAspectInverse;
    // tan(fov / 2)
    float mFovTangent;
} GizmoUpdateCameraDesc;

typedef struct GizmoRenderTarget
{
    RenderTarget* pColorTarget;
    RenderTarget* pDepthTarget;

    float mX;
    float mY;
    float mWidth;
    float mHeight;
    float mMinDepth;
    float mMaxDepth;
} GizmoRenderTarget;

#if defined(__cplusplus)
extern "C"
{
#endif
    // Init gizmo system resources
    FORGE_API void initGizmoSystem(const GizmoSystemDesc* pGizmoSystemDesc);

    // Release gizmo system resources
    FORGE_API void exitGizmoSystem();

    // Load shaders and pipelines
    FORGE_API void loadGizmoSystem(const GizmoSystemLoadDesc* pGizmoSystemLoadDesc);

    // Unload shaders and pipelines
    FORGE_API void unloadGizmoSystem(uint32_t unloadType);

    ///  Put default parameters for gizmo handles to GizmoHandlesStyleDesc
    FORGE_API void gizmoGetHandlesDefaultStyleDesc(GizmoHandlesStyleDesc* pGizmoHandlesStyleDesc);

    ///  Put default parameters for gizmo bound to GizmoBoundStyleDesc
    FORGE_API void gizmoGetBoundDefaultStyleDesc(GizmoBoundStyleDesc* pGizmoBoundStyleDesc);

    ///  Put default parameters for gizmo renderer to GizmoBoundStyleDesc
    FORGE_API void gizmoGetRendererDefaultStyleDesc(GizmoRendererStyleDesc* pGizmoRendererStyleDesc);

    // Add new gizmo
    FORGE_API Gizmo* addGizmo(GizmoType type, const void* pGizmoStyleDesc);

    // Remove gizmo
    FORGE_API void removeGizmo(Gizmo* pGizmo);

    // Update gizmo by mouse position at screen, mousePosition - [0, 1]. Return true if it's possible to lock gizmo
    FORGE_API bool gizmoUpdate(const GizmoUpdateCameraDesc* pCameraDesc, float2* pMousePosition);

    // Update gizmo just by camera position without selecting
    FORGE_API void gizmoUpdateBackground(const GizmoUpdateCameraDesc* pCameraDesc);

    // Try to lock gizmo control
    FORGE_API bool gizmoSelect();

    // Unlock gizmo control
    FORGE_API void gizmoUnselect();

    // Draw gizmo at the screen
    FORGE_API void gizmoDrawOrderRange(Cmd* pCmd, GizmoRenderTarget* renderTarget, uint32_t frameIdx, uint16_t startRenderOrder,
                                       uint16_t endRenderOrder);
    // Draw gizmo at the screen
    FORGE_API void gizmoDraw(Cmd* pCmd, GizmoRenderTarget* renderTarget, uint32_t frameIdx);

    // Get locked gizmo
    FORGE_API Gizmo* gizmoGetLocked();

    // Get gizmo touch prioirty
    FORGE_API uint32_t gizmoGetTouchPriority(Gizmo* pGizmo);

    // Set gizmo touch prioirty
    FORGE_API void gizmoSetTouchPriority(Gizmo* pGizmo, uint32_t priority);

    // Get gizmo render order
    FORGE_API uint32_t gizmoGetRenderOrder(Gizmo* pGizmo);

    // Get gizmo render order offset
    FORGE_API uint16_t gizmoGetRenderOrderOffset(Gizmo* pGizmo);

    // Set gizmo render prioirty
    FORGE_API void gizmoSetRenderPriority(Gizmo* pGizmo, uint16_t order, uint16_t offset);

    // Change gizmo state
    FORGE_API void gizmoSetHandlesState(Gizmo* pGizmo, GizmoHandlesState state);

    // Get gizmo state
    FORGE_API GizmoHandlesState gizmoGetHandlesState(const Gizmo* pGizmo);

    // Check gizmo locked
    FORGE_API void gizmoSetActive(Gizmo* pGizmo, bool active);

    // Check gizmo active
    FORGE_API bool gizmoIsActive(const Gizmo* pGizmo);

    // Check gizmo valid
    FORGE_API bool gizmoIsValid(const Gizmo* pGizmo);

    // Set onSelect callback function
    FORGE_API void gizmoSetOnSelectCallback(Gizmo* pGizmo, void* pUserData, GizmoCallback callback);

    // Set onUnselect callback function
    FORGE_API void gizmoSetOnUnselectCallback(Gizmo* pGizmo, void* pUserData, GizmoCallback callback);

    // Set onPositionChange callback function
    FORGE_API void gizmoSetOnPositionChangeCallback(Gizmo* pGizmo, void* pUserData, GizmoCallbackF3 callback);

    // Set onRotationChange callback function
    FORGE_API void gizmoSetOnRotationChangeCallback(Gizmo* pGizmo, void* pUserData, GizmoCallbackQuat callback);

    // Set onScaleChange callback function
    FORGE_API void gizmoSetOnScaleChangeCallback(Gizmo* pGizmo, void* pUserData, GizmoCallbackF3 callback);

    // Set position, rotation and scale pointers for gizmo
    FORGE_API void gizmoSetTransform(Gizmo* pGizmo, float3* pPosition, quat* pRotation, float3* pScale);

    // Start editing gizmo renderer
    FORGE_API void gizmoRendererBegin(Gizmo* pGizmo);

    // Set matrix
    FORGE_API void gizmoRendererSetMatrix(float4x4* matrix);

    // Set color
    FORGE_API void gizmoRendererSetColor(float4* color);

    // Set default matrix and color
    FORGE_API void gizmoRendererSetDefaultMatrixAndColor();

    // Add line
    FORGE_API void gizmoRendererAddLine(float3* start, float3* end);

    // Add wire rect
    FORGE_API void gizmoRendererAddWireRect(float3* center, float2* extend);

    // Add wire cube
    FORGE_API void gizmoRendererAddWireCube(float3* center, float3* extend);

    // Add rect
    FORGE_API void gizmoRendererAddRect(float3* center, float2* extend);

    // Add cube
    FORGE_API void gizmoRendererAddCube(float3* center, float3* extend);

    // End editing gizmo renderer
    FORGE_API void gizmoRendererEnd();

    // Force update buffers for frames
    FORGE_API void gizmoRendererForceUpdate(Gizmo* pGizmo);

    // Clear only gizmo redenrer cache
    FORGE_API void gizmoRendererClearCache(Gizmo* pGizmo);

    // Clear gizmo redenrer data and memory
    FORGE_API void gizmoRendererClear(Gizmo* pGizmo);

#if defined(__cplusplus)
}
#endif

// to do: after make the ICameraController C compatible!
#if defined(__cplusplus)
#include "ICameraController.h"

static void getCameraUpdateDesc(const ICameraController* pCameraController, GizmoUpdateCameraDesc* pCameraDesc)
{
    CameraProjectionParameters projection = pCameraController->getProjectionParameters();

    pCameraDesc->mAspectInverse = projection.mAspectInverse;
    pCameraDesc->mFovTangent = tanf(projection.mFovxRadians / 2.0f);
    pCameraDesc->mNearPlane = projection.mZNear;
    pCameraDesc->mFarPlane = projection.mZFar;
    pCameraDesc->mCameraWorldtoLocal = pCameraController->getViewMatrix().mCamera;
    pCameraDesc->mCameraLocalToWorld = pCameraController->getInverseViewMatrix().mCamera;
    pCameraDesc->mProjection = pCameraController->getProjectionMatrix().mCamera;
}

//  The same like main updateGizmo, but take CameraUpdateDesc from ICameraController
FORGE_API inline bool gizmoUpdateFromCameraController(const ICameraController* pCameraDesc, float2* mousePosition)
{
    GizmoUpdateCameraDesc cameraDesc;
    getCameraUpdateDesc(pCameraDesc, &cameraDesc);
    return gizmoUpdate(&cameraDesc, mousePosition);
}

//  The same like main updateGizmoBackground, but take CameraUpdateDesc from ICameraController
FORGE_API inline void gizmoUpdateBackgroundFromCameraController(const ICameraController* pCameraDesc)
{
    GizmoUpdateCameraDesc cameraDesc;
    getCameraUpdateDesc(pCameraDesc, &cameraDesc);
    gizmoUpdateBackground(&cameraDesc);
}
#endif

#endif
