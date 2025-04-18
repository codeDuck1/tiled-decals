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

#if defined(QUEST_VR)
#include "OpenXRGraphics.h"

void InitOpenXRGraphics() { pOXR->pGraphicsBinding = tf_calloc(1, sizeof(OpenXRGraphicsBindings)); }

void ExitOpenXRGraphics()
{
    if (pOXR->pGraphicsBinding != NULL)
    {
        tf_free(pOXR->pGraphicsBinding);
    }
}

bool VerifySwapchainFormat(int64_t format)
{
    uint32_t swapchainFormatCount;
    VERIFY_OXR_CMD(xrEnumerateSwapchainFormats(pOXR->mSession, 0, &swapchainFormatCount, NULL));
    int64_t* swapchainFormats = (int64_t*)tf_malloc(swapchainFormatCount * sizeof(int64_t));
    VERIFY_OXR_CMD(xrEnumerateSwapchainFormats(pOXR->mSession, swapchainFormatCount, &swapchainFormatCount, swapchainFormats));
    bool verified = false;
    for (uint32_t formatIndex = 0; formatIndex < swapchainFormatCount; formatIndex++)
    {
        if (format == swapchainFormats[formatIndex])
        {
            verified = true;
            break;
        }
    }
    tf_free(swapchainFormats);

    return verified;
}

bool DidRequestFoveation(SwapChainCreationFlags swapchainFlags)
{
    return (bool)(swapchainFlags & SWAP_CHAIN_CREATION_FLAG_ENABLE_FOVEATED_RENDERING_VR);
}

void CreateOpenXRSwapchain(uint32_t width, uint32_t height, bool multiView, int64_t format, uint32_t sampleCount,
                           SwapChainCreationFlags swapchainFlags, XrSwapchain* outSwapchain, uint32_t* outSwapchainImagesCount)
{
    ASSERT(pOXR->mViewCount == MAX_OPENXR_VIEWS);

    LOGF(eINFO, "Creating OpenXR Swapchains with dimensions %d X %d and SampleCount %d", width, height, sampleCount);

    XrSwapchainCreateInfo swapchainCreateInfo = { .type = XR_TYPE_SWAPCHAIN_CREATE_INFO };
    swapchainCreateInfo.arraySize = multiView ? pOXR->mViewCount : 1;
    swapchainCreateInfo.format = format;
    swapchainCreateInfo.width = width;
    swapchainCreateInfo.height = height;
    swapchainCreateInfo.mipCount = 1;
    swapchainCreateInfo.faceCount = 1;
    swapchainCreateInfo.sampleCount =
        sampleCount == 0 ? pOXR->mViewConfigViews[LEFT_EYE_VIEW].recommendedSwapchainSampleCount : sampleCount;
    swapchainCreateInfo.usageFlags = XR_SWAPCHAIN_USAGE_SAMPLED_BIT | XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;

    XrSwapchainCreateInfoFoveationFB swapchainFoveationCreateInfo = { XR_TYPE_SWAPCHAIN_CREATE_INFO_FOVEATION_FB };
    if (DidRequestFoveation(swapchainFlags))
    {
        swapchainFoveationCreateInfo.flags = XR_SWAPCHAIN_CREATE_FOVEATION_FRAGMENT_DENSITY_MAP_BIT_FB;
        swapchainCreateInfo.next = &swapchainFoveationCreateInfo;
    }

    VERIFY_OXR_CMD(xrCreateSwapchain(pOXR->mSession, &swapchainCreateInfo, outSwapchain));

    VERIFY_OXR_CMD(xrEnumerateSwapchainImages(*outSwapchain, 0, outSwapchainImagesCount, NULL));
}

void DestroyOpenXRSwapchain(const XrSwapchain swapchainHandle)
{
    ASSERT(swapchainHandle != XR_NULL_HANDLE);
    VERIFY_OXR_CMD(xrDestroySwapchain(swapchainHandle));
}

void GetOpenXRSwapchainImages(const XrSwapchain swapchainHandle, uint32_t swapchainImagesCount,
                              XrSwapchainImageBaseHeader* outSwapchainImages)
{
    ASSERT(swapchainHandle != XR_NULL_HANDLE);

    VERIFY_OXR_CMD(xrEnumerateSwapchainImages(swapchainHandle, swapchainImagesCount, &swapchainImagesCount, outSwapchainImages));
}

void AcquireOpenXRSwapchainImage(const XrSwapchain swapchainHandle, uint32_t* outSwapchainImageIndex)
{
    XrSwapchainImageAcquireInfo acquireInfo = { .type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
    VERIFY_OXR_CMD(xrAcquireSwapchainImage(swapchainHandle, &acquireInfo, outSwapchainImageIndex));

    XrSwapchainImageWaitInfo waitInfo = { .type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
    waitInfo.timeout = XR_INFINITE_DURATION;
    VERIFY_OXR_CMD(xrWaitSwapchainImage(swapchainHandle, &waitInfo));
}

void ReleaseOpenXRSwapchainImage(const XrSwapchain swapchainHandle)
{
    XrSwapchainImageReleaseInfo releaseInfo = { .type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
    VERIFY_OXR_CMD(xrReleaseSwapchainImage(swapchainHandle, &releaseInfo));
}

void SetOpenXRFoveation(XrFoveationLevelFB level, float verticalOffset, XrFoveationDynamicFB dynamic, const XrSwapchain swapchainHandle)
{
    PFN_xrCreateFoveationProfileFB pfnCreateFoveationProfileFB;
    VERIFY_OXR_CMD(
        xrGetInstanceProcAddr(pOXR->mInstance, "xrCreateFoveationProfileFB", (PFN_xrVoidFunction*)(&pfnCreateFoveationProfileFB)));

    PFN_xrDestroyFoveationProfileFB pfnDestroyFoveationProfileFB;
    VERIFY_OXR_CMD(
        xrGetInstanceProcAddr(pOXR->mInstance, "xrDestroyFoveationProfileFB", (PFN_xrVoidFunction*)(&pfnDestroyFoveationProfileFB)));

    PFN_xrUpdateSwapchainFB pfnUpdateSwapchainFB;
    VERIFY_OXR_CMD(xrGetInstanceProcAddr(pOXR->mInstance, "xrUpdateSwapchainFB", (PFN_xrVoidFunction*)(&pfnUpdateSwapchainFB)));

    XrFoveationLevelProfileCreateInfoFB levelProfileCreateInfo = { .type = XR_TYPE_FOVEATION_LEVEL_PROFILE_CREATE_INFO_FB };
    levelProfileCreateInfo.level = level;
    levelProfileCreateInfo.verticalOffset = verticalOffset;
    levelProfileCreateInfo.dynamic = dynamic;

    XrFoveationProfileCreateInfoFB profileCreateInfo = { .type = XR_TYPE_FOVEATION_PROFILE_CREATE_INFO_FB };
    profileCreateInfo.next = &levelProfileCreateInfo;

    XrFoveationProfileFB foveationProfile;

    pfnCreateFoveationProfileFB(pOXR->mSession, &profileCreateInfo, &foveationProfile);

    XrSwapchainStateFoveationFB foveationUpdateState = { .type = XR_TYPE_SWAPCHAIN_STATE_FOVEATION_FB };
    foveationUpdateState.profile = foveationProfile;

    pfnUpdateSwapchainFB(swapchainHandle, (XrSwapchainStateBaseHeaderFB*)(&foveationUpdateState));

    pfnDestroyFoveationProfileFB(foveationProfile);
}

void BeginOpenXRDraw()
{
    ASSERT(pOXR->mSession != XR_NULL_HANDLE);

    XrFrameWaitInfo frameWaitInfo = { .type = XR_TYPE_FRAME_WAIT_INFO };
    memset(&pOXR->pGraphicsBinding->mCurrentFrameState, 0, sizeof(XrFrameState));
    pOXR->pGraphicsBinding->mCurrentFrameState.type = XR_TYPE_FRAME_STATE;
    VERIFY_OXR_CMD(xrWaitFrame(pOXR->mSession, &frameWaitInfo, &pOXR->pGraphicsBinding->mCurrentFrameState));

    XrFrameBeginInfo frameBeginInfo = { .type = XR_TYPE_FRAME_BEGIN_INFO };
    VERIFY_OXR_CMD(xrBeginFrame(pOXR->mSession, &frameBeginInfo));

    XrViewState viewState;
    viewState.type = XR_TYPE_VIEW_STATE;
    uint32_t viewCapacityInput = (uint32_t)TF_ARRAY_COUNT(pOXR->mViews);
    uint32_t viewCountOutput;

    XrViewLocateInfo viewLocateInfo = { .type = XR_TYPE_VIEW_LOCATE_INFO };
    viewLocateInfo.viewConfigurationType = pOXR->mViewConfig.viewConfigurationType;
    viewLocateInfo.displayTime = pOXR->pGraphicsBinding->mCurrentFrameState.predictedDisplayTime;
    viewLocateInfo.space = pOXR->mLocalSpace;

    VERIFY_OXR_CMD(xrLocateViews(pOXR->mSession, &viewLocateInfo, &viewState, viewCapacityInput, &viewCountOutput, pOXR->mViews));
    ASSERTMSG(viewCountOutput == pOXR->mViewCount, "Mismatch in Viewcount from xrLocateViews");

    XrView mViewSpaceViews[MAX_OPENXR_VIEWS];
    mViewSpaceViews[0].type = XR_TYPE_VIEW;
    mViewSpaceViews[1].type = XR_TYPE_VIEW;

    viewLocateInfo.space = pOXR->mViewSpace;
    VERIFY_OXR_CMD(xrLocateViews(pOXR->mSession, &viewLocateInfo, &viewState, viewCapacityInput, &viewCountOutput, mViewSpaceViews));
}

void EndOpenXRDraw(OpenXRPresentDesc* desc)
{
    ASSERT(pOXR->mSession != XR_NULL_HANDLE);

    XrCompositionLayerProjectionView    projectionLayerViews[MAX_OPENXR_VIEWS] = { [LEFT_EYE_VIEW] = { 0 }, [RIGHT_EYE_VIEW] = { 0 } };
    const XrCompositionLayerBaseHeader* layerPtrs[MAX_OPENXR_LAYERS] = { 0 };
    uint32_t                            layerCount = 0;

    for (uint32_t layerViewIndex = 0; layerViewIndex < pOXR->mViewCount; layerViewIndex++)
    {
        projectionLayerViews[layerViewIndex].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
        projectionLayerViews[layerViewIndex].pose = pOXR->mViews[layerViewIndex].pose;
        projectionLayerViews[layerViewIndex].fov = pOXR->mViews[layerViewIndex].fov;
        projectionLayerViews[layerViewIndex].subImage.swapchain = desc->mMainView.mSwapchainHandle;
        projectionLayerViews[layerViewIndex].subImage.imageRect.offset.x = 0;
        projectionLayerViews[layerViewIndex].subImage.imageRect.offset.y = 0;
        projectionLayerViews[layerViewIndex].subImage.imageRect.extent.width = desc->mMainView.mWidth;
        projectionLayerViews[layerViewIndex].subImage.imageRect.extent.height = desc->mMainView.mHeight;
        projectionLayerViews[layerViewIndex].subImage.imageArrayIndex = layerViewIndex;
    }

    XrCompositionLayerProjection layer = { .type = XR_TYPE_COMPOSITION_LAYER_PROJECTION };
    layer.space = pOXR->mLocalSpace;
    layer.layerFlags = 0;
    layer.viewCount = pOXR->mViewCount;
    layer.views = projectionLayerViews;
    layerPtrs[layerCount] = (XrCompositionLayerBaseHeader*)&layer;
    ++layerCount;

    XrCompositionLayerQuad quadLayer = { .type = XR_TYPE_COMPOSITION_LAYER_QUAD };
    if (desc->m2DLayer.mSwapchainHandle != XR_NULL_HANDLE)
    {
        quadLayer.next = NULL;
        quadLayer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        quadLayer.space = pOXR->mViewSpace;
        quadLayer.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        quadLayer.subImage.swapchain = desc->m2DLayer.mSwapchainHandle;
        quadLayer.subImage.imageRect.offset.x = 0;
        quadLayer.subImage.imageRect.offset.y = 0;
        quadLayer.subImage.imageRect.extent.width = desc->m2DLayer.mWidth;
        quadLayer.subImage.imageRect.extent.height = desc->m2DLayer.mHeight;

        XrPosef pose;
        XrPosef_CreateIdentity(&pose);
        pose.position.x = desc->m2DLayerSettings.m2DLayerOffset.x;
        pose.position.y = desc->m2DLayerSettings.m2DLayerOffset.y;
        pose.position.z = desc->m2DLayerSettings.m2DLayerOffset.z;
        pose.orientation.x = desc->m2DLayerSettings.m2DLayerRotQuat.x;
        pose.orientation.y = desc->m2DLayerSettings.m2DLayerRotQuat.y;
        pose.orientation.z = desc->m2DLayerSettings.m2DLayerRotQuat.z;
        pose.orientation.w = desc->m2DLayerSettings.m2DLayerRotQuat.w;
        quadLayer.pose = pose;

        float effectiveScale = desc->m2DLayerSettings.m2DLayerScale;
        effectiveScale = effectiveScale <= 0.0f ? 1.0f : effectiveScale;
        float aspectRatio = (float)desc->m2DLayer.mHeight / (float)desc->m2DLayer.mWidth;
        quadLayer.size.width = effectiveScale;
        quadLayer.size.height = effectiveScale * aspectRatio;

        layerPtrs[layerCount] = (XrCompositionLayerBaseHeader*)&quadLayer;
        ++layerCount;
    }

    ASSERT(pOXR->pGraphicsBinding->mCurrentFrameState.type == XR_TYPE_FRAME_STATE);
    XrFrameEndInfo frameEndInfo = { .type = XR_TYPE_FRAME_END_INFO };
    frameEndInfo.displayTime = pOXR->pGraphicsBinding->mCurrentFrameState.predictedDisplayTime;
    frameEndInfo.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE; // TODO: Add support for additional blend modes?
    frameEndInfo.layerCount = layerCount;
    frameEndInfo.layers = layerPtrs;
    VERIFY_OXR_CMD(xrEndFrame(pOXR->mSession, &frameEndInfo));
}

#endif // QUEST_VR