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

#include "../../Application/Config.h"

#include "../../OS/Interfaces/IOperatingSystem.h"

#include "../../Utilities/Interfaces/IMath.h"

struct CameraMotionParameters
{
    float maxSpeed = 160.0f;
    float acceleration = 600.0f; // only used with binary inputs such as keypresses
    float braking = 200.0f;      // also acceleration but orthogonal to the acceleration vector
    float movementSpeed = 1.0f;  // customize move speed
    float rotationSpeed = 1.0f;  // customize rotation speed
};

typedef struct CameraProjectionParameters
{
    float mZNear;
    float mZFar;
    float mFovxRadians;
    float mAspectInverse;
} CameraProjectionParameters;

enum InputBehavior
{
    INPUT_BEHAVIOR_DIRECT,   // direct 1:1 mapping
    INPUT_BEHAVIOR_DISABLED, // ignore input
    INPUT_BEHAVIOR_COUNT
};

struct CameraInputMapping
{
    InputBehavior moveXBehavior = INPUT_BEHAVIOR_DIRECT;
    InputBehavior moveYBehavior = INPUT_BEHAVIOR_DIRECT;
    InputBehavior moveZBehavior = INPUT_BEHAVIOR_DIRECT;

    InputBehavior rotateXBehavior = INPUT_BEHAVIOR_DIRECT;
    InputBehavior rotateYBehavior = INPUT_BEHAVIOR_DIRECT;
};

enum ExposureType
{
    EXPOSURE_TYPE_NONE,
    EXPOSURE_TYPE_FIXED,
    EXPOSURE_TYPE_MANUAL,
};

struct CameraSettings
{
    float ISO = 160.0f;
    float fStop = 11.0f;
    // in millimeters
    float focalLen = 21.0f;
    float aperture = 53.0f;
    // in seconds
    float shutterSpeed = 250.0f;
    // in meters
    float focusDistance = 4.0f;
    float sensorWidth = 36.0f;
    float sensorHeight = 24.0f;

    ExposureType exposureType = EXPOSURE_TYPE_NONE;
};

enum PostFXStages
{
    POST_FX_STAGE_NONE = 0,
    POST_FX_STAGE_DOF = 1 << 0,
    POST_FX_STAGE_LOCAL_GAMMA = 1 << 1,
    POST_FX_STAGE_COLOR_FILTERS = 1 << 2,
    POST_FX_STAGE_GRAIN = 1 << 3,
    POST_FX_STAGE_ALL = 0x7FFFFFFF
};
MAKE_ENUM_FLAG(uint32_t, PostFXStages);

enum PostFXColorSpaces
{
    POST_FX_COLOR_SPACE_RGB,
    POST_FX_COLOR_SPACE_YXY,
};

struct PostFXSettings
{
    float3            colorFilters = { 1.0f, 1.0f, 1.0f };
    PostFXStages      stages = POST_FX_STAGE_NONE;
    PostFXColorSpaces colorSpace = POST_FX_COLOR_SPACE_RGB;
    float             maxSensorCOC = 0.2f;
    float             colorSaturation = 1.0f;
    float             grainAmount = 0.01f;
};

struct CameraPreset
{
    CameraMotionParameters camMotion;
    CameraInputMapping     camInputMapping;
    CameraSettings         camSettings;
    PostFXSettings         postFXSettings;
    float3                 startPosition;
    float3                 startLookAt;

    char name[64];
};

class ICamera
{
public:
    virtual ~ICamera() {}
    virtual void setMotionParameters(const CameraMotionParameters&) = 0;
    virtual void update(float deltaTime) = 0;

    // there are also implicit dependencies on the keyboard state.

    virtual CameraProjectionParameters getProjectionParameters() const = 0;
    virtual CameraMatrix               getProjectionMatrix() const = 0;
    /// from world to local
    virtual CameraMatrix               getViewMatrix() const = 0;
    /// from local to world
    virtual CameraMatrix               getInverseViewMatrix() const = 0;
    virtual vec3                       getViewPosition() const = 0;
    virtual vec2                       getRotationXY() const = 0;
    virtual void                       setProjectionParameters(CameraProjectionParameters parameters) = 0;
    virtual void                       moveTo(const vec3& location) = 0;
    virtual void                       lookAt(const vec3& lookAt) = 0;
    virtual void                       setViewRotationXY(const vec2& v) = 0;
    virtual void                       resetView() = 0;

    virtual void onMove(const float2& vec) = 0;
    virtual void onMoveY(float y) = 0;
    virtual void onRotate(const float2& vec) = 0;
    virtual void onZoom(const float2& vec) = 0;

    // used for classes which wish to change state depending on the CameraPreset structure.
    // defaults to setting motionParameters if setCameraPreset is not implemented
    virtual void         setCameraPreset(const CameraPreset& preset) { setMotionParameters(preset.camMotion); }
    virtual CameraPreset getCameraPreset() const
    {
        CameraPreset preset = {};
        return preset;
    }
    virtual bool supportsCameraPresets() const { return false; }
};

/// \c initGuiCamera assumes that the camera is not rotated around the look direction;
/// in its matrix, \c Z points at \c startLookAt and \c X is horizontal.
FORGE_API ICamera* initGuiCamera(const vec3& startPosition, const vec3& startLookAt);

/// \c initFpsCamera does basic FPS-style god mode navigation; tf_free-look is constrained
/// to about +/- 88 degrees and WASD translates in the camera's local XZ plane.
FORGE_API ICamera* initFpsCamera(const vec3& startPosition, const vec3& startLookAt);

/// \c initDynamicCamera creates a configurable camera controller based on given a CameraPreset,
/// which can be set dynamically with setCameraPreset.
FORGE_API ICamera* initDynamicCamera(const CameraPreset& camPreset);

/// \c deserializes a CameraPreset from a given file. See Common_3/Utilities/Reflection/Serialization.h
/// for more info on the required format of this file.
/// returns whether the operation was successful
FORGE_API bool deserializeCameraPreset(const char* pFileName, CameraPreset* outCamPreset);

/// \c serializes the given CameraPreset to the desired file path.
/// returns whether the operation was successful
FORGE_API bool serializeCameraPreset(const char* pFileName, CameraPreset& camPreset);

FORGE_API bool loadCameraPath(const char* pFileName, uint32_t& outNumCameraPoints, float3** pOutCameraPoints);

FORGE_API void exitCamera(ICamera* pCamera);
