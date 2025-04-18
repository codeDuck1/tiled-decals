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

#include "../Interfaces/IGraphics.h"
#include "../../OS/OpenXR/OpenXRApi.h"

typedef struct OpenXRGraphicsBindings
{
#if defined(XR_USE_GRAPHICS_API_VULKAN)
    XrGraphicsBindingVulkanKHR mGraphicsBinding;
#endif // XR_USE_GRAPHICS_API_VULKAN

    XrFrameState mCurrentFrameState;

    struct
    {
        bool               mIsEnabled;
        XrFoveationLevelFB mFoveationLevel;
        RenderTarget*      pCurrentFDM;
    } mFoveation;
} OpenXRGraphicsBindings;

typedef struct OpenXRSwapChainDesc
{
    XrSwapchain mSwapchainHandle;
    uint32_t    mWidth;
    uint32_t    mHeight;
} OpenXRSwapChainDesc;

typedef struct OpenXRPresentDesc
{
    OpenXRSwapChainDesc mMainView;
    OpenXRSwapChainDesc m2DLayer;
    SwapChainVRDesc     m2DLayerSettings;
} OpenXRPresentDesc;

void InitOpenXRGraphics();
void ExitOpenXRGraphics();

// Functions to manage XRSwapchains
bool VerifySwapchainFormat(int64_t format);
void CreateOpenXRSwapchain(uint32_t width, uint32_t height, bool multiView, int64_t format, uint32_t sampleCount,
                           SwapChainCreationFlags swapchainFlags, XrSwapchain* outSwapchain, uint32_t* outSwapchainImagesCount);
void DestroyOpenXRSwapchain(const XrSwapchain swapchainHandle);
void GetOpenXRSwapchainImages(const XrSwapchain swapchainHandle, uint32_t swapchainImagesCount,
                              XrSwapchainImageBaseHeader* outSwapchainImages);

bool DidRequestFoveation(SwapChainCreationFlags swapchainFlags);
void SetOpenXRFoveation(XrFoveationLevelFB level, float verticalOffset, XrFoveationDynamicFB dynamic, const XrSwapchain swapchainHandle);

void AcquireOpenXRSwapchainImage(const XrSwapchain swapchainHandle, uint32_t* outSwapchainImageIndex);
void ReleaseOpenXRSwapchainImage(const XrSwapchain swapchainHandle);

void BeginOpenXRDraw();
void EndOpenXRDraw(OpenXRPresentDesc* desc);

#endif // QUEST_VR