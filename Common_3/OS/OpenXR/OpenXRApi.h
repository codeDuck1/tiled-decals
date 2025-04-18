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

#if defined(QUEST_VR)
#include "../../OS/Interfaces/IOperatingSystem.h"
#include "../../Graphics/Interfaces/IGraphics.h"

#include <openxr/openxr_platform.h>
#include <meta_openxr_preview/openxr_oculus_helpers.h>
#include <android_native_app_glue.h>

#define MAX_OPENXR_LAYERS 16
#define MAX_OPENXR_VIEWS  2
#define LEFT_EYE_VIEW     0
#define RIGHT_EYE_VIEW    1

#define LOG_OXR_ERRORS

#define ENGINE_NAME "The-Forge"

typedef struct OpenXRApp
{
    XrInstance     mInstance;
    XrSession      mSession;
    XrSystemId     mSystemId;
    XrSessionState mSessionState;
    bool           mSessionStarted;

    XrViewConfigurationProperties mViewConfig;
    XrViewConfigurationView       mViewConfigViews[MAX_OPENXR_VIEWS];
    XrView                        mViews[MAX_OPENXR_VIEWS];
    uint32_t                      mViewCount;

    XrSpace mViewSpace;
    XrSpace mLocalSpace;

#if defined(XR_USE_PLATFORM_ANDROID)
    ANativeActivity* mAndroidActivity;
#endif // XR_USE_PLATFORM_ANDROID

    struct OpenXRGraphicsBindings* pGraphicsBinding;
    struct OpenXRInputBindings*    pInputBindings;
} OpenXRApp;

#ifdef __cplusplus
extern "C"
{
#endif

    extern OpenXRApp* pOXR;

    bool InitOpenXRLoader(struct android_app* pAndroidApp);
    void ExitOpenXRLoader();

    // Initialize OpenXR
    bool CreateOpenXRInstance(const char* appName);
    void InitOpenXRSystem();
    void InitOpenXRSession();

    // Functions to handle device/application settings
    void QueryOpenXRRefreshRates(float* outSupportedRefreshRates, uint32_t* outRefreshRatesCount, uint32_t* currentRefreshRateIndex);
    bool RequestOpenXRRefreshRate(float refreshRate);
    void GetOpenXRRecommendedResolution(RectDesc* rect);

    void PollOpenXREvent(bool* exitRequired);

    XrResult VerifyOXRResult(XrResult res, const char* func, const char* cmd, bool assertOnErr);

#ifdef __cplusplus
}
#endif

#define VERIFY_OXR_CMD(func)          VerifyOXRResult(func, __FUNCTION__, #func, true)

#define CHECK_OXR_RESULT(res, cmdStr) VerifyOXRResult(res, __FUNCTION__, cmdStr, false) == XR_SUCCESS

#endif // QUEST_VR
