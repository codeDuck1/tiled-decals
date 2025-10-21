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

#define _USE_MATH_DEFINES
#include "../Utilities/Interfaces/ILog.h"
#include "Interfaces/ICamera.h"

#include "../Utilities/Reflection/Serialization.h"

// Include this file as last include in all cpp files allocating memory
#include "../Utilities/Interfaces/IMemory.h"

// Required by reflection system to serialize CameraPreset from and to a file
REFLECT_STRUCT_BEGIN(CameraMotionParameters)
REFLECT_STRUCT_MEMBER(CameraMotionParameters, R_FLOAT(float), maxSpeed)
REFLECT_STRUCT_MEMBER(CameraMotionParameters, R_FLOAT(float), acceleration)
REFLECT_STRUCT_MEMBER(CameraMotionParameters, R_FLOAT(float), braking)
REFLECT_STRUCT_MEMBER(CameraMotionParameters, R_FLOAT(float), movementSpeed)
REFLECT_STRUCT_MEMBER(CameraMotionParameters, R_FLOAT(float), rotationSpeed)
REFLECT_STRUCT_END(CameraMotionParameters)

REFLECT_ENUM_BEGIN(InputBehavior)
REFLECT_ENUM_MEMBER(InputBehavior, INPUT_BEHAVIOR_DIRECT)
REFLECT_ENUM_MEMBER(InputBehavior, INPUT_BEHAVIOR_DISABLED)
REFLECT_ENUM_MEMBER(InputBehavior, INPUT_BEHAVIOR_COUNT)
REFLECT_ENUM_END(InputBehavior)

REFLECT_STRUCT_BEGIN(CameraInputMapping)
REFLECT_STRUCT_MEMBER(CameraInputMapping, R_ENUM(InputBehavior), moveXBehavior)
REFLECT_STRUCT_MEMBER(CameraInputMapping, R_ENUM(InputBehavior), moveYBehavior)
REFLECT_STRUCT_MEMBER(CameraInputMapping, R_ENUM(InputBehavior), moveZBehavior)
REFLECT_STRUCT_MEMBER(CameraInputMapping, R_ENUM(InputBehavior), rotateXBehavior)
REFLECT_STRUCT_MEMBER(CameraInputMapping, R_ENUM(InputBehavior), rotateYBehavior)
REFLECT_STRUCT_END(CameraInputMapping)

REFLECT_ENUM_BEGIN(ExposureType)
REFLECT_ENUM_MEMBER(ExposureType, EXPOSURE_TYPE_NONE)
REFLECT_ENUM_MEMBER(ExposureType, EXPOSURE_TYPE_FIXED)
REFLECT_ENUM_MEMBER(ExposureType, EXPOSURE_TYPE_MANUAL)
REFLECT_ENUM_END(ExposureType)

REFLECT_STRUCT_BEGIN(CameraSettings)
REFLECT_STRUCT_MEMBER(CameraSettings, R_FLOAT(float), ISO)
REFLECT_STRUCT_MEMBER(CameraSettings, R_FLOAT(float), fStop)
REFLECT_STRUCT_MEMBER(CameraSettings, R_FLOAT(float), focalLen)
REFLECT_STRUCT_MEMBER(CameraSettings, R_FLOAT(float), aperture)
REFLECT_STRUCT_MEMBER(CameraSettings, R_FLOAT(float), shutterSpeed)
REFLECT_STRUCT_MEMBER(CameraSettings, R_FLOAT(float), focusDistance)
REFLECT_STRUCT_MEMBER(CameraSettings, R_FLOAT(float), sensorWidth)
REFLECT_STRUCT_MEMBER(CameraSettings, R_FLOAT(float), sensorHeight)
REFLECT_STRUCT_MEMBER(CameraSettings, R_ENUM(ExposureType), exposureType)
REFLECT_STRUCT_END(CameraSettings)

REFLECT_ENUM_BEGIN(PostFXStages)
REFLECT_ENUM_MEMBER(PostFXStages, POST_FX_STAGE_NONE)
REFLECT_ENUM_MEMBER(PostFXStages, POST_FX_STAGE_DOF)
REFLECT_ENUM_MEMBER(PostFXStages, POST_FX_STAGE_LOCAL_GAMMA)
REFLECT_ENUM_MEMBER(PostFXStages, POST_FX_STAGE_COLOR_FILTERS)
REFLECT_ENUM_MEMBER(PostFXStages, POST_FX_STAGE_GRAIN)
REFLECT_ENUM_MEMBER(PostFXStages, POST_FX_STAGE_ALL)
REFLECT_ENUM_END(PostFXStages)

REFLECT_ENUM_BEGIN(PostFXColorSpaces)
REFLECT_ENUM_MEMBER(PostFXColorSpaces, POST_FX_COLOR_SPACE_RGB)
REFLECT_ENUM_MEMBER(PostFXColorSpaces, POST_FX_COLOR_SPACE_YXY)
REFLECT_ENUM_END(PostFXColorSpaces)

REFLECT_STRUCT_BEGIN(float3)
REFLECT_STRUCT_MEMBER(float3, R_FLOAT(float), x)
REFLECT_STRUCT_MEMBER(float3, R_FLOAT(float), y)
REFLECT_STRUCT_MEMBER(float3, R_FLOAT(float), z)
REFLECT_STRUCT_END(float3)

REFLECT_STRUCT_BEGIN(PostFXSettings)
REFLECT_STRUCT_MEMBER(PostFXSettings, R_STRUCT(float3), colorFilters)
REFLECT_STRUCT_MEMBER(PostFXSettings, R_INT(uint32_t), stages)
REFLECT_STRUCT_MEMBER(PostFXSettings, R_ENUM(PostFXColorSpaces), colorSpace)
REFLECT_STRUCT_MEMBER(PostFXSettings, R_FLOAT(float), maxSensorCOC)
REFLECT_STRUCT_MEMBER(PostFXSettings, R_FLOAT(float), colorSaturation)
REFLECT_STRUCT_MEMBER(PostFXSettings, R_FLOAT(float), grainAmount)
REFLECT_STRUCT_END(PostFXSettings)

REFLECT_STRUCT_BEGIN(CameraPreset)
R_HINT_FLAGS(REFLECT_MEMBER_FLAG_STRING)
REFLECT_STRUCT_MEMBER(CameraPreset, R_ARRAY(R_INT(char), 64), name)
REFLECT_STRUCT_MEMBER(CameraPreset, R_STRUCT(CameraMotionParameters), camMotion)
REFLECT_STRUCT_MEMBER(CameraPreset, R_STRUCT(CameraInputMapping), camInputMapping)
REFLECT_STRUCT_MEMBER(CameraPreset, R_STRUCT(CameraSettings), camSettings)
REFLECT_STRUCT_MEMBER(CameraPreset, R_STRUCT(PostFXSettings), postFXSettings)
REFLECT_STRUCT_MEMBER(CameraPreset, R_STRUCT(float3), startPosition)
REFLECT_STRUCT_MEMBER(CameraPreset, R_STRUCT(float3), startLookAt)
REFLECT_STRUCT_END(CameraPreset)

static const float k_scrollSpeed = -5.0f;

class Camera: public ICamera
{
public:
    Camera()
    {
        mProjectionParameters.mZFar = 1000;
        mProjectionParameters.mZNear = 0.1f;
        mProjectionParameters.mFovxRadians = PI / 2.0f;
        mProjectionParameters.mAspectInverse = 1;

        cacheProjection = camMatPerspectiveReverseZ(mProjectionParameters.mFovxRadians, mProjectionParameters.mAspectInverse,
                                                    mProjectionParameters.mZNear, mProjectionParameters.mZFar);
    }

    CameraProjectionParameters getProjectionParameters() const override;
    CameraMatrix               getProjectionMatrix() const override;

    void setProjectionParameters(CameraProjectionParameters parameters) override;

    CameraMatrix               cacheProjection;
    CameraProjectionParameters mProjectionParameters;
};

CameraProjectionParameters Camera::getProjectionParameters() const { return mProjectionParameters; }
CameraMatrix               Camera::getProjectionMatrix() const { return cacheProjection; }

void Camera::setProjectionParameters(CameraProjectionParameters parameters)
{
    mProjectionParameters = parameters;
    cacheProjection = camMatPerspectiveReverseZ(mProjectionParameters.mFovxRadians, mProjectionParameters.mAspectInverse,
                                                mProjectionParameters.mZNear, mProjectionParameters.mZFar);
}

class FpsCamera: public Camera
{
public:
    FpsCamera():
        viewRotation{ 0 }, viewPosition{ 0 }, currentVelocity{ 0 }, acceleration{ 100.0f }, deceleration{ 100.0f }, maxSpeed{ 100.0f },
        movementSpeed{ 1.0f }, rotationSpeed{ 1.0f }
    {
    }
    void setMotionParameters(const CameraMotionParameters&) override;

    CameraMatrix getViewMatrix() const override;
    CameraMatrix getInverseViewMatrix() const override;
    vec3         getViewPosition() const override;
    vec2         getRotationXY() const override { return viewRotation; }

    void moveTo(const vec3& location) override;
    void lookAt(const vec3& lookAt) override;
    void setViewRotationXY(const vec2& v) override { viewRotation = v; }

    void resetView() override
    {
        moveTo(startPosition);
        lookAt(startLookAt);
    }
    void onMove(const float2& vec) override
    {
        dx = vec[0];
        dz = vec[1];
    }
    void onMoveY(float y) override { dy = y; }
    void onRotate(const float2& vec) override
    {
        drx = -vec[1];
        dry = vec[0];
    }
    void onZoom(const float2& vec) override { zoom = vec[1]; }

    void update(float deltaTime) override;

    vec3 startPosition;
    vec3 startLookAt;

    vec2 viewRotation;
    vec3 viewPosition;
    vec3 currentVelocity;

    float acceleration;
    float deceleration;
    float maxSpeed;
    float movementSpeed;
    float rotationSpeed;

    float drx = 0.0f;
    float dry = 0.0f;
    float dx = 0.0f;
    float dy = 0.0f;
    float dz = 0.0f;
    float zoom = 0.0f;
};

ICamera* initFpsCamera(const vec3& startPosition, const vec3& startLookAt)
{
    FpsCamera* cc = tf_placement_new<FpsCamera>(tf_calloc(1, sizeof(FpsCamera)));
    cc->moveTo(startPosition);
    cc->lookAt(startLookAt);

    cc->startPosition = startPosition;
    cc->startLookAt = startLookAt;

    return cc;
}

// TODO: Move to common file
void exitCamera(ICamera* pCamera)
{
    pCamera->~ICamera();
    tf_free(pCamera);
}

void FpsCamera::setMotionParameters(const CameraMotionParameters& cmp)
{
    acceleration = cmp.acceleration;
    deceleration = cmp.braking;
    maxSpeed = cmp.maxSpeed;
    movementSpeed = cmp.movementSpeed;
    rotationSpeed = cmp.rotationSpeed;
}

void FpsCamera::update(float deltaTime)
{
    // when frame time is too small (01 in releaseVK) the float comparison with zero is imprecise.
    // It returns when it shouldn't causing stutters
    // We should use doubles for frame time instead of just do this for now.
    deltaTime = max(deltaTime, 0.000001f);

    vec3 moveVec = { dx, dy, dz };

    viewRotation += vec2(drx, dry) * rotationSpeed * deltaTime;

    // divide by length to normalize if necessary
    float lenS = lengthSqr(moveVec);
    // one reason the check with > 1.0 instead of 0.0 is to avoid
    // normalizing when joystick is not fully down.
    if (lenS > 1.0f)
        moveVec /= sqrtf(lenS);

    vec3 accelVec = vec4(moveVec).getXYZ();
    // divide by length to normalize if necessary
    // this determines the directional of acceleration, should be normalized.
    lenS = lengthSqr(accelVec);
    if (lenS > 1.0f)
        accelVec /= sqrtf(lenS);

    // the acceleration vector should still be unit length.
    // assert(fabs(1.0f - lengthSqr(accelVec)) < 0.001f);
    float currentInAccelDir = dot(accelVec, currentVelocity);
    if (currentInAccelDir < 0)
        currentInAccelDir = 0;

    vec3  braking = (accelVec * currentInAccelDir) - currentVelocity;
    float brakingLen = length(braking);
    if (brakingLen > (deceleration * deltaTime))
    {
        braking *= deceleration / brakingLen;
    }
    else
    {
        braking /= deltaTime;
    }

    accelVec = (accelVec * acceleration) + braking;
    vec3  newVelocity = currentVelocity + (accelVec * deltaTime);
    float nvLen = lengthSqr(newVelocity);
    if (nvLen > (maxSpeed * maxSpeed))
    {
        nvLen = sqrtf(nvLen);
        newVelocity *= (maxSpeed / nvLen);
    }

    // create rotation matrix
    mat4 vrRotation = mat4::identity();

#if defined(QUEST_VR)
    f4x4SetUpperf3x3(vrRotation, inverse(f3x3Identity()));
    viewRotation.x = (0.0f); // No rotation around the x axis when using vr
#endif
    mat4 rot = mat4::rotationYX(viewRotation.y, viewRotation.x) * vrRotation;

    moveVec = (rot * vec4(currentVelocity + newVelocity * .5f, 0.0f) * deltaTime).getXYZ();
    viewPosition += moveVec * movementSpeed;
    currentVelocity = newVelocity;

    if (zoom)
    {
        mat4        m{ mat4::rotationYX(viewRotation.y, viewRotation.x) };
        const vec3& v{ m.v[2].getXYZ() };
        viewPosition -= v * (zoom * k_scrollSpeed);
    }

    drx = 0.0f;
    dry = 0.0f;
    dx = 0.0f;
    dy = 0.0f;
    dz = 0.0f;
}

CameraMatrix FpsCamera::getViewMatrix() const
{
    CameraMatrix result;
    mat4         r = mat4::rotationXY(-viewRotation.x, -viewRotation.y);

#if !defined(QUEST_VR)
    result.mMatrices[MONO_CAMERA_VIEW_INDEX] = r;
    vec4 t = r * vec4(-viewPosition, 1.0f);
    result.mMatrices[MONO_CAMERA_VIEW_INDEX].setTranslation(t.getXYZ());
#else
    GetOpenXRViewMatrix(LEFT_EYE_VIEW_INDEX, &result.mMatrices[LEFT_EYE_VIEW_INDEX]);
    GetOpenXRViewMatrix(RIGHT_EYE_VIEW_INDEX, &result.mMatrices[RIGHT_EYE_VIEW_INDEX]);
    result.mMatrices[LEFT_EYE_VIEW_INDEX] = result.mMatrices[LEFT_EYE_VIEW_INDEX] * r;
    result.mMatrices[RIGHT_EYE_VIEW_INDEX] = result.mMatrices[RIGHT_EYE_VIEW_INDEX] * r;
    vec4 tLeft = result.mMatrices[LEFT_EYE_VIEW_INDEX] * vec4(-viewPosition, 1.0f);
    vec4 tRight = result.mMatrices[RIGHT_EYE_VIEW_INDEX] * vec4(-viewPosition, 1.0f);
    result.mMatrices[LEFT_EYE_VIEW_INDEX].setTranslation(tLeft.getXYZ());
    result.mMatrices[RIGHT_EYE_VIEW_INDEX].setTranslation(tRight.getXYZ());
#endif // QUEST_VR

    return result;
}

CameraMatrix FpsCamera::getInverseViewMatrix() const
{
    CameraMatrix result;

#if !defined(QUEST_VR)
    result.mMatrices[MONO_CAMERA_VIEW_INDEX] = transpose(mat4::rotationXY(-viewRotation.x, -viewRotation.y));
    result.mMatrices[MONO_CAMERA_VIEW_INDEX].setTranslation(viewPosition);
#else
    GetOpenXRViewMatrix(LEFT_EYE_VIEW_INDEX, &result.mMatrices[LEFT_EYE_VIEW_INDEX]);
    GetOpenXRViewMatrix(RIGHT_EYE_VIEW_INDEX, &result.mMatrices[RIGHT_EYE_VIEW_INDEX]);
    mat4 m = transpose(mat4::rotationXY(-viewRotation.x, -viewRotation.y));
    m.setTranslation(viewPosition);
    result.mMatrices[LEFT_EYE_VIEW_INDEX] = result.mMatrices[LEFT_EYE_VIEW_INDEX] * m;
    result.mMatrices[RIGHT_EYE_VIEW_INDEX] = result.mMatrices[RIGHT_EYE_VIEW_INDEX] * m;
#endif // QUEST_VR

    return result;
}

vec3 FpsCamera::getViewPosition() const { return viewPosition; }

void FpsCamera::moveTo(const vec3& location)
{
    viewPosition = location;
    currentVelocity = vec3(0);
}

void FpsCamera::lookAt(const vec3& lookAt)
{
    vec3 lookDir = normalize(lookAt - viewPosition);

    float y = lookDir.y;
    viewRotation.x = (-asinf(y));

    float x = lookDir.x;
    float z = lookDir.z;
    float n = sqrtf((x * x) + (z * z));
    if (n > 0.01f)
    {
        // don't change the Y rotation if we're too close to vertical
        x /= n;
        z /= n;
        viewRotation.y = (atan2f(x, z));
    }
}

class GuiCamera: public Camera
{
public:
    GuiCamera(): viewRotation{ 0 }, viewPosition{ 0 }, velocity{ 0 }, maxSpeed{ 1.0f } {}
    void setMotionParameters(const CameraMotionParameters& cmp) override { maxSpeed = cmp.maxSpeed; }

    void update(float deltaTime) override
    {
        viewPosition += velocity * deltaTime;
        velocity = vec3{ 0 };
    }

    CameraMatrix getViewMatrix() const override
    {
        CameraMatrix result;
#if !defined(QUEST_VR)
        result.mMatrices[MONO_CAMERA_VIEW_INDEX] = mat4::rotationXY(-viewRotation.x, -viewRotation.y);
        vec4 t = result.mMatrices[MONO_CAMERA_VIEW_INDEX] * vec4(-viewPosition, 1.0f);
        result.mMatrices[MONO_CAMERA_VIEW_INDEX].setTranslation(t.getXYZ());
#else
        result.mMatrices[LEFT_EYE_VIEW_INDEX] = mat4::rotationXY(-viewRotation.x, -viewRotation.y);
        vec4 t = result.mMatrices[LEFT_EYE_VIEW_INDEX] * vec4(-viewPosition, 1.0f);
        result.mMatrices[LEFT_EYE_VIEW_INDEX].setTranslation(t.getXYZ());
        result.mMatrices[RIGHT_EYE_VIEW_INDEX] = result.mMatrices[LEFT_EYE_VIEW_INDEX];
#endif // QUEST_VR
        return result;
    }

    CameraMatrix getInverseViewMatrix() const override
    {
        CameraMatrix result;
#if !defined(QUEST_VR)
        result.mMatrices[MONO_CAMERA_VIEW_INDEX] = transpose(mat4::rotationXY(-viewRotation.x, -viewRotation.y));
        result.mMatrices[MONO_CAMERA_VIEW_INDEX].setTranslation(viewPosition);
#else
        result.mMatrices[LEFT_EYE_VIEW_INDEX] = transpose(mat4::rotationXY(-viewRotation.x, -viewRotation.y));
        result.mMatrices[LEFT_EYE_VIEW_INDEX].setTranslation(viewPosition);
        result.mMatrices[RIGHT_EYE_VIEW_INDEX] = result.mMatrices[LEFT_EYE_VIEW_INDEX];
#endif // QUEST_VR

        return result;
    }

    vec3 getViewPosition() const override { return viewPosition; }

    void moveTo(const vec3& location) override { viewPosition = location; }

    void lookAt(const vec3& lookAt) override
    {
        vec3 lookDir = normalize(lookAt - viewPosition);

        float y = lookDir.y;
        viewRotation.x = (-asinf(y));

        float x = lookDir.x;
        float z = lookDir.z;
        float n = sqrtf((x * x) + (z * z));
        if (n > 0.01f)
        {
            // don't change the Y rotation if we're too close to vertical
            x /= n;
            z /= n;
            viewRotation.y = (atan2f(x, z));
        }
    }

    void setViewRotationXY(const vec2& v) override { viewRotation = v; }

    vec2 getRotationXY() const override { return viewRotation; }

    void resetView() override
    {
        moveTo(startPosition);
        lookAt(startLookAt);
    }
    void onMove(const float2& vec) override { UNREF_PARAM(vec); }
    void onMoveY(float y) override { UNREF_PARAM(y); }
    void onRotate(const float2& vec) override { UNREF_PARAM(vec); }
    void onZoom(const float2& vec) override { UNREF_PARAM(vec); }

    // We put viewRotation at first becuase viewPosition is 16 bytes aligned. We have vtable pointer 8 bytes + vec2(8 bytes). This avoids
    // unnecessary padding.
    vec2  viewRotation;
    vec3  viewPosition;
    vec3  velocity;
    float maxSpeed;
    vec3  startPosition;
    vec3  startLookAt;
};

ICamera* initGuiCamera(const vec3& startPosition, const vec3& startLookAt)
{
    GuiCamera* cc = tf_placement_new<GuiCamera>(tf_calloc(1, sizeof(GuiCamera)));
    cc->moveTo(startPosition);
    cc->lookAt(startLookAt);
    cc->startPosition = startPosition;
    cc->startLookAt = startLookAt;
    return cc;
}

void exitGuiCamera(ICamera* pCamera)
{
    pCamera->~ICamera();
    tf_free(pCamera);
}

class DynamicCamera: public Camera
{
public:
    void setMotionParameters(const CameraMotionParameters& cmp) override { camPreset.camMotion = cmp; }

    CameraMatrix getViewMatrix() const override;
    CameraMatrix getInverseViewMatrix() const override;
    vec3         getViewPosition() const override { return viewPosition; };
    vec2         getRotationXY() const override { return viewRotation; }

    void moveTo(const vec3& location) override;
    void lookAt(const vec3& lookAt) override;
    void setViewRotationXY(const vec2& v) override { viewRotation = v; }

    float processInput(float axis, InputBehavior behavior);

    void resetView() override
    {
        moveTo(camPreset.startPosition);
        lookAt(camPreset.startLookAt);
    }

    void onMove(const float2& vec) override
    {
        float processedX = processInput(vec[0], camPreset.camInputMapping.moveXBehavior);
        float processedZ = processInput(vec[1], camPreset.camInputMapping.moveZBehavior);

        dx = processedX;
        dz = processedZ;
    }

    void onMoveY(float y) override
    {
        float processedY = processInput(y, camPreset.camInputMapping.moveYBehavior);
        dy = processedY;
    }

    void onRotate(const float2& vec) override
    {
        float processedRX = processInput(vec[0], camPreset.camInputMapping.rotateXBehavior);
        float processedRY = processInput(vec[1], camPreset.camInputMapping.rotateYBehavior);

        drx = -processedRY;
        dry = processedRX;
    }

    void onZoom(const float2& vec) override { UNREF_PARAM(vec); }

    void update(float deltaTime) override;

    void setCameraPreset(const CameraPreset& preset) override { camPreset = preset; };

    CameraPreset getCameraPreset() const override { return camPreset; }

    bool supportsCameraPresets() const override { return true; }

    CameraPreset camPreset = {};

    vec2 viewRotation = { 0, 0 };
    vec3 viewPosition = { 0, 0, 0 };
    vec3 currentVelocity = { 0, 0, 0 };

    float dx = 0.0f;
    float dy = 0.0f;
    float dz = 0.0f;

    float drx = 0.0f;
    float dry = 0.0f;
};

ICamera* initDynamicCamera(const CameraPreset& camPreset)
{
    DynamicCamera* cc = tf_placement_new<DynamicCamera>(tf_calloc(1, sizeof(DynamicCamera)));
    cc->moveTo(camPreset.startPosition);
    cc->lookAt(camPreset.startLookAt);

    cc->camPreset = camPreset;

    return cc;
}

CameraMatrix DynamicCamera::getViewMatrix() const
{
    CameraMatrix result;
    mat4         r = mat4::rotationXY(-viewRotation.x, -viewRotation.y);

#if !defined(QUEST_VR)
    result.mMatrices[MONO_CAMERA_VIEW_INDEX] = r;
    vec4 t = r * vec4(-viewPosition, 1.0f);
    result.mMatrices[MONO_CAMERA_VIEW_INDEX].setTranslation(t.getXYZ());
#else
    GetOpenXRViewMatrix(LEFT_EYE_VIEW_INDEX, &result.mMatrices[LEFT_EYE_VIEW_INDEX]);
    GetOpenXRViewMatrix(RIGHT_EYE_VIEW_INDEX, &result.mMatrices[RIGHT_EYE_VIEW_INDEX]);
    result.mMatrices[LEFT_EYE_VIEW_INDEX] = result.mMatrices[LEFT_EYE_VIEW_INDEX] * r;
    result.mMatrices[RIGHT_EYE_VIEW_INDEX] = result.mMatrices[RIGHT_EYE_VIEW_INDEX] * r;
    vec4 tLeft = result.mMatrices[LEFT_EYE_VIEW_INDEX] * vec4(-viewPosition, 1.0f);
    vec4 tRight = result.mMatrices[RIGHT_EYE_VIEW_INDEX] * vec4(-viewPosition, 1.0f);
    result.mMatrices[LEFT_EYE_VIEW_INDEX].setTranslation(tLeft.getXYZ());
    result.mMatrices[RIGHT_EYE_VIEW_INDEX].setTranslation(tRight.getXYZ());
#endif // QUEST_VR

    return result;
}

CameraMatrix DynamicCamera::getInverseViewMatrix() const
{
    CameraMatrix result;

#if !defined(QUEST_VR)
    result.mMatrices[MONO_CAMERA_VIEW_INDEX] = transpose(mat4::rotationXY(-viewRotation.x, -viewRotation.y));
    result.mMatrices[MONO_CAMERA_VIEW_INDEX].setTranslation(viewPosition);
#else
    GetOpenXRViewMatrix(LEFT_EYE_VIEW_INDEX, &result.mMatrices[LEFT_EYE_VIEW_INDEX]);
    GetOpenXRViewMatrix(RIGHT_EYE_VIEW_INDEX, &result.mMatrices[RIGHT_EYE_VIEW_INDEX]);
    mat4 m = transpose(mat4::rotationXY(-viewRotation.x, -viewRotation.y));
    m.setTranslation(viewPosition);
    result.mMatrices[LEFT_EYE_VIEW_INDEX] = result.mMatrices[LEFT_EYE_VIEW_INDEX] * m;
    result.mMatrices[RIGHT_EYE_VIEW_INDEX] = result.mMatrices[RIGHT_EYE_VIEW_INDEX] * m;
#endif // QUEST_VR

    return result;
}

void DynamicCamera::lookAt(const vec3& lookAt)
{
    vec3 lookDir = normalize(lookAt - viewPosition);

    float y = lookDir.y;
    viewRotation.x = (-asinf(y));

    float x = lookDir.x;
    float z = lookDir.z;
    float n = sqrtf((x * x) + (z * z));
    if (n > 0.01f)
    {
        x /= n;
        z /= n;
        viewRotation.y = (atan2f(x, z));
    }
}

float DynamicCamera::processInput(float input, InputBehavior behavior)
{
    switch (behavior)
    {
    case INPUT_BEHAVIOR_DISABLED:
        return 0.0f;
    default:
        return input;
    }
}

void DynamicCamera::moveTo(const vec3& location)
{
    viewPosition = location;
    currentVelocity = vec3(0);
}

void DynamicCamera::update(float deltaTime)
{
    const CameraMotionParameters& camMotion = camPreset.camMotion;

    // when frame time is too small (01 in releaseVK) the float comparison with zero is imprecise.
    // It returns when it shouldn't causing stutters
    // We should use doubles for frame time instead of just do this for now.
    deltaTime = max(deltaTime, 0.000001f);

    vec3 moveVec = { dx, dy, dz };

    viewRotation += vec2(drx, dry) * camMotion.rotationSpeed * deltaTime;

    // divide by length to normalize if necessary
    float lenS = lengthSqr(moveVec);
    // one reason the check with > 1.0 instead of 0.0 is to avoid
    // normalizing when joystick is not fully down.
    if (lenS > 1.0f)
        moveVec /= sqrtf(lenS);

    vec3 accelVec = vec4(moveVec).getXYZ();
    // divide by length to normalize if necessary
    // this determines the directional of acceleration, should be normalized.
    lenS = lengthSqr(accelVec);
    if (lenS > 1.0f)
        accelVec /= sqrtf(lenS);

    // the acceleration vector should still be unit length.
    // assert(fabs(1.0f - lengthSqr(accelVec)) < 0.001f);
    float currentInAccelDir = dot(accelVec, currentVelocity);
    if (currentInAccelDir < 0)
        currentInAccelDir = 0;

    vec3  braking = (accelVec * currentInAccelDir) - currentVelocity;
    float brakingLen = length(braking);
    if (brakingLen > (camMotion.braking * deltaTime))
    {
        braking *= camMotion.braking / brakingLen;
    }
    else
    {
        braking /= deltaTime;
    }

    accelVec = (accelVec * camMotion.acceleration) + braking;
    vec3  newVelocity = currentVelocity + (accelVec * deltaTime);
    float nvLen = lengthSqr(newVelocity);
    if (nvLen > (camMotion.maxSpeed * camMotion.maxSpeed))
    {
        nvLen = sqrtf(nvLen);
        newVelocity *= (camMotion.maxSpeed / nvLen);
    }

    // create rotation matrix
    mat4 vrRotation = mat4::identity();

#if defined(QUEST_VR)
    f4x4SetUpperf3x3(vrRotation, inverse(f3x3Identity()));
    viewRotation.x = (0.0f); // No rotation around the x axis when using vr
#endif
    mat4 rot = mat4::rotationYX(viewRotation.y, viewRotation.x) * vrRotation;

    moveVec = (rot * vec4(currentVelocity + newVelocity * .5f, 0.0f) * deltaTime).getXYZ();
    viewPosition += moveVec * camMotion.movementSpeed;
    currentVelocity = newVelocity;

    drx = 0.0f;
    dry = 0.0f;
    dx = 0.0f;
    dy = 0.0f;
    dz = 0.0f;
}

bool deserializeCameraPreset(const char* pFileName, CameraPreset* outCamPreset)
{
    return deserializeStructFromFile(RD_OTHER_FILES, pFileName, GET_TYPE_INFO(CameraPreset), outCamPreset);
}

bool serializeCameraPreset(const char* pFileName, CameraPreset& camPreset)
{
    return serializeStructToFile(RD_OTHER_FILES, pFileName, GET_TYPE_INFO(CameraPreset), &camPreset);
}

bool loadCameraPath(const char* pFileName, uint32_t& outNumCameraPoints, float3** pOutCameraPoints)
{
    FileStream fh = {};
    if (!fsOpenStreamFromPath(RD_OTHER_FILES, pFileName, FM_READ, &fh))
    {
        LOGF(LogLevel::eERROR, "Failed to open the camera path file. Function %s failed with error: %s", FS_ERR_CTX.func,
             getFSErrCodeString(FS_ERR_CTX.code));
        return false;
    }

    // Read whole file..
    ssize_t fhSize = fsGetStreamFileSize(&fh);
    char*   pBuffer = (char*)tf_malloc(sizeof(char) * fhSize);
    fsReadFromStream(&fh, pBuffer, sizeof(char) * fhSize);
    fsCloseStream(&fh);

    // Skip first line that contains a comment..
    char* cBuffer = strchr(pBuffer, '\n');
    if (cBuffer)
        cBuffer += 1;
    // Find number of points and skip the line..
    outNumCameraPoints = cBuffer ? atoi(cBuffer) : 0;
    if (outNumCameraPoints == 0)
        return false;

    float3* pCameraPoints = (float3*)tf_malloc(sizeof(float3) * outNumCameraPoints);

    cBuffer = strchr(cBuffer, '\n');
    if (cBuffer)
        cBuffer += 1;

    // Parse num 'pCameraPathPoints' lines in file..
    for (uint32_t i = 0; i < outNumCameraPoints; ++i)
    {
        // Parse the position at index i: Each line has 3 floats...
        for (uint32_t j = 0; j < 3; ++j)
        {
            if (cBuffer)
            {
                pCameraPoints[i][j] = (float)atof(cBuffer);
                cBuffer = strchr(cBuffer, ',');
                if (cBuffer)
                    cBuffer += 1;
            }
        }
        // skip line (newline character)..
        if (!cBuffer || (pBuffer - cBuffer) + 1 == fhSize)
        {
            LOGF(eERROR, "Failed to parse cameraPath.txt.");
            break;
        }
        cBuffer += 1;
    }

    tf_free(pBuffer);

    *pOutCameraPoints = pCameraPoints;
    return true;
}
