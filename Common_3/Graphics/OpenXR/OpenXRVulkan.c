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
#include "OpenXRVulkan.h"
#include "OpenXRGraphics.h"

#include "../../Resources/ResourceLoader/ThirdParty/OpenSource/tinyimageformat/tinyimageformat_apis.h"

XrResult GetVulkanGraphicsRequirementsKHR(XrInstance instance, XrSystemId systemId, XrGraphicsRequirementsVulkanKHR* graphicsRequirements)
{
    PFN_xrGetVulkanGraphicsRequirementsKHR pfnGetVulkanGraphicsRequirementsKHR = NULL;
    xrGetInstanceProcAddr(instance, "xrGetVulkanGraphicsRequirementsKHR", (PFN_xrVoidFunction*)&pfnGetVulkanGraphicsRequirementsKHR);

    pfnGetVulkanGraphicsRequirementsKHR(instance, systemId, graphicsRequirements);

    return XR_SUCCESS;
}

XrResult GetVulkanGraphicsDeviceKHR(XrInstance instance, const XrSystemId systemId, VkInstance vkInstance, VkPhysicalDevice* physicalDevice)
{
    PFN_xrGetVulkanGraphicsDeviceKHR pfnGetVulkanGraphicsDeviceKHR = NULL;
    xrGetInstanceProcAddr(instance, "xrGetVulkanGraphicsDeviceKHR", (PFN_xrVoidFunction*)&pfnGetVulkanGraphicsDeviceKHR);

    return pfnGetVulkanGraphicsDeviceKHR(instance, systemId, vkInstance, physicalDevice);
}

bool OpenXRAddVKInstanceExt(const char** instanceExtensionCache, uint* extensionCount, uint maxExtensionCount, char* pExtensionsBuffer,
                            uint extensionsBufferSize)
{
    PFN_xrGetVulkanInstanceExtensionsKHR pfnGetVulkanInstanceExtensionsKHR = NULL;
    xrGetInstanceProcAddr(pOXR->mInstance, "xrGetVulkanInstanceExtensionsKHR", (PFN_xrVoidFunction*)&pfnGetVulkanInstanceExtensionsKHR);

    pfnGetVulkanInstanceExtensionsKHR(pOXR->mInstance, pOXR->mSystemId, 0, &extensionsBufferSize, NULL);
    pfnGetVulkanInstanceExtensionsKHR(pOXR->mInstance, pOXR->mSystemId, extensionsBufferSize, &extensionsBufferSize, pExtensionsBuffer);

    const char* vrExtensions[32];
    vrExtensions[0] = pExtensionsBuffer;
    int vrExtensionCount = 1;
    for (int i = 0; i < extensionsBufferSize; ++i)
    {
        if (pExtensionsBuffer[i] == ' ')
        {
            vrExtensions[vrExtensionCount] = &pExtensionsBuffer[i + 1];
            pExtensionsBuffer[i] = '\0';
            ++vrExtensionCount;
        }
        else if (pExtensionsBuffer[i] == '\0')
            break;
    }

    for (int i = 0; i < vrExtensionCount; ++i)
    {
        bool alreadyInCache = false;
        for (int j = 0; j < (*extensionCount); ++j)
        {
            if (strcmp(vrExtensions[i], instanceExtensionCache[j]) == 0)
            {
                alreadyInCache = true;
                break;
            }
        }

        if (!alreadyInCache)
        {
            if ((*extensionCount) == maxExtensionCount)
            {
                LOGF(eERROR, "Reached maximum instance extension count");
                ASSERT(false);
                return false;
            }
            instanceExtensionCache[*extensionCount] = vrExtensions[i];
            LOGF(eINFO, "Adding %s Vk Instance Extensions requested by the OpenXR runtime", vrExtensions[i]);
            ++(*extensionCount);
        }
    }

    return true;
}

bool OpenXRAddVKDeviceExt(const char** deviceExtensionCache, uint* extensionCount, uint maxExtensionCount, char* pExtensionsBuffer,
                          uint extensionsBufferSize)
{
    PFN_xrGetVulkanDeviceExtensionsKHR pfnGetVulkanDeviceExtensionsKHR = NULL;
    xrGetInstanceProcAddr(pOXR->mInstance, "xrGetVulkanDeviceExtensionsKHR", (PFN_xrVoidFunction*)(&pfnGetVulkanDeviceExtensionsKHR));

    extensionsBufferSize = 0;
    pfnGetVulkanDeviceExtensionsKHR(pOXR->mInstance, pOXR->mSystemId, 0, &extensionsBufferSize, NULL);
    if (extensionsBufferSize > 0)
    {
        pfnGetVulkanDeviceExtensionsKHR(pOXR->mInstance, pOXR->mSystemId, extensionsBufferSize, &extensionsBufferSize, pExtensionsBuffer);
    }

    const char* vrExtensions[32];
    vrExtensions[0] = pExtensionsBuffer;
    int vrExtensionCount = 1;
    for (int i = 0; i < extensionsBufferSize; ++i)
    {
        if (pExtensionsBuffer[i] == ' ')
        {
            vrExtensions[vrExtensionCount] = &pExtensionsBuffer[i + 1];
            pExtensionsBuffer[i] = '\0';
            ++vrExtensionCount;
        }
        else if (pExtensionsBuffer[i] == '\0')
            break;
    }

    for (int i = 0; i < vrExtensionCount; ++i)
    {
        bool alreadyInCache = false;
        for (int j = 0; j < (*extensionCount); ++j)
        {
            if (strcmp(vrExtensions[i], deviceExtensionCache[j]) == 0)
            {
                alreadyInCache = true;
                break;
            }
        }

        if (!alreadyInCache)
        {
            if ((*extensionCount) == maxExtensionCount)
            {
                LOGF(eERROR, "Reached maximum device extension count");
                ASSERT(false);
                return false;
            }
            deviceExtensionCache[*extensionCount] = vrExtensions[i];
            LOGF(eINFO, "Adding %s Vk Device Extensions requested by the OpenXR runtime", vrExtensions[i]);
            ++(*extensionCount);
        }
    }

    return true;
}

bool OpenXRPostInitVKRenderer(VkInstance instance, VkDevice device, uint8_t queueFamilyIndex)
{
    // Create the Vulkan device for the adapter associated with the system.
    // Extension function must be loaded by name
    XrGraphicsRequirementsVulkanKHR graphicsRequirements = { .type = XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN_KHR };
    GetVulkanGraphicsRequirementsKHR(pOXR->mInstance, pOXR->mSystemId, &graphicsRequirements);

    VkPhysicalDevice vkPhysicalDevice;
    GetVulkanGraphicsDeviceKHR(pOXR->mInstance, pOXR->mSystemId, instance, &vkPhysicalDevice);

    XrGraphicsBindingVulkanKHR* pGraphicsBinding = &pOXR->pGraphicsBinding->mGraphicsBinding;
    memset(pGraphicsBinding, 0, sizeof(XrGraphicsBindingVulkanKHR));
    pGraphicsBinding->type = XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR;
    pGraphicsBinding->instance = instance;
    pGraphicsBinding->physicalDevice = vkPhysicalDevice;
    pGraphicsBinding->device = device;
    pGraphicsBinding->queueFamilyIndex = queueFamilyIndex;
    pGraphicsBinding->queueIndex = 0;
    pOXR->pGraphicsBinding->mFoveation.pCurrentFDM = NULL;
    pOXR->pGraphicsBinding->mFoveation.mIsEnabled = false;
    return true;
}

void OpenXRAddVKSwapchain(Renderer* pRenderer, const SwapChainDesc* pDesc, bool multiView, SwapChain** ppSwapChain)
{
    VkFormat vkFormat = (VkFormat)TinyImageFormat_ToVkFormat(pDesc->mColorFormat);
    ASSERTMSG(VerifySwapchainFormat(vkFormat), "Requested swapchain format is not a supported OpenXR swapchain format");

    bool foveationEnabled = DidRequestFoveation(pDesc->mFlags);
    pOXR->pGraphicsBinding->mFoveation.mIsEnabled |= foveationEnabled;

    XrSwapchain swapchain;
    uint32_t    imageCount;
    CreateOpenXRSwapchain(pDesc->mWidth, pDesc->mHeight, multiView, vkFormat, VK_SAMPLE_COUNT_1_BIT, pDesc->mFlags, &swapchain,
                          &imageCount);
    ASSERT(imageCount >= pDesc->mImageCount);

    SwapChain* pSwapChain = (SwapChain*)tf_calloc(1, sizeof(SwapChain) + 2 * imageCount * sizeof(RenderTarget*) +
                                                         imageCount * sizeof(XrSwapchainImageVulkanKHR) +
                                                         imageCount * sizeof(XrSwapchainImageFoveationVulkanFB) + sizeof(SwapChainDesc));
    ASSERT(pSwapChain);

    RenderTarget**                     ppRenderTargets = (RenderTarget**)(pSwapChain + 1);
    RenderTarget**                     ppFragmentDensityMapRTs = ppRenderTargets + imageCount;
    XrSwapchainImageVulkanKHR*         pSwapchainImages = (XrSwapchainImageVulkanKHR*)(ppFragmentDensityMapRTs + imageCount);
    XrSwapchainImageFoveationVulkanFB* pFoveationImages = (XrSwapchainImageFoveationVulkanFB*)(pSwapchainImages + imageCount);
    SwapChainDesc*                     pSwapchainDesc = (SwapChainDesc*)(pFoveationImages + imageCount);

    pSwapChain->ppRenderTargets = ppRenderTargets;
    pSwapChain->mVR.ppFoveationFragmentDensityMaps = ppFragmentDensityMapRTs;
    pSwapChain->mVR.pSwapchainImages = (XrSwapchainImageBaseHeader*)pSwapchainImages;
    pSwapChain->mVk.pDesc = pSwapchainDesc;

    pSwapChain->mVR.pSwapchain = swapchain;

    if (foveationEnabled)
    {
        XrFoveationDynamicFB dynamicFoveationLevel = (pDesc->mVR.mFoveationLevel == FOVEATION_LEVEL_DYNAMIC)
                                                         ? XR_FOVEATION_DYNAMIC_LEVEL_ENABLED_FB
                                                         : XR_FOVEATION_DYNAMIC_DISABLED_FB;
        XrFoveationLevelFB   foveationLevel;

        switch (pDesc->mFlags)
        {
        case FOVEATION_LEVEL_LOW:
            foveationLevel = XR_FOVEATION_LEVEL_LOW_FB;
            break;
        case FOVEATION_LEVEL_MEDIUM:
            foveationLevel = XR_FOVEATION_LEVEL_MEDIUM_FB;
            break;
        case FOVEATION_LEVEL_HIGH:
        default:
            foveationLevel = XR_FOVEATION_LEVEL_HIGH_FB;
            break;
        }

        SetOpenXRFoveation(foveationLevel, 0, dynamicFoveationLevel, pSwapChain->mVR.pSwapchain);
    }

    for (uint32_t imageIndex = 0; imageIndex < imageCount; imageIndex++)
    {
        XrSwapchainImageVulkanKHR* pSwapchainImage = pSwapchainImages + imageIndex;
        pSwapchainImage->type = XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR;
        pSwapchainImage->image = VK_NULL_HANDLE;

        if (foveationEnabled)
        {
            XrSwapchainImageFoveationVulkanFB* pFoveationImage = pFoveationImages + imageIndex;
            pFoveationImage->type = XR_TYPE_SWAPCHAIN_IMAGE_FOVEATION_VULKAN_FB;
            pFoveationImage->next = NULL;

            pSwapchainImage->next = pFoveationImage;
        }
    }
    GetOpenXRSwapchainImages(pSwapChain->mVR.pSwapchain, imageCount, pSwapChain->mVR.pSwapchainImages);

    RenderTargetDesc rtDesc = {};
    rtDesc.mWidth = pDesc->mWidth;
    rtDesc.mHeight = pDesc->mHeight;
    rtDesc.mDepth = 1;
    rtDesc.mArraySize = 1; // TODO: Support non multiview rendering
    rtDesc.mFormat = pDesc->mColorFormat;
    rtDesc.mClearValue = pDesc->mColorClearValue;
    rtDesc.mSampleCount = SAMPLE_COUNT_1;
    rtDesc.mSampleQuality = 0;
    rtDesc.mStartState = RESOURCE_STATE_PRESENT;
    if (multiView)
    {
        rtDesc.mFlags |= TEXTURE_CREATION_FLAG_VR_MULTIVIEW;
    }
    if (foveationEnabled)
    {
        rtDesc.mFlags |= TEXTURE_CREATION_FLAG_VR_FOVEATED_RENDERING;
    }

    RenderTargetDesc fragmentDensityMapDesc = {};
    fragmentDensityMapDesc.mDepth = 1;
    fragmentDensityMapDesc.mArraySize = 1;
    fragmentDensityMapDesc.mFormat = TinyImageFormat_R8G8_UNORM;
    fragmentDensityMapDesc.mSampleCount = SAMPLE_COUNT_1;
    fragmentDensityMapDesc.mSampleQuality = 0;
    fragmentDensityMapDesc.mStartState = RESOURCE_STATE_SHADING_RATE_SOURCE;
    fragmentDensityMapDesc.mFlags = TEXTURE_CREATION_FLAG_VR_MULTIVIEW;

    for (uint32_t rtIndex = 0; rtIndex < imageCount; rtIndex++)
    {
        XrSwapchainImageVulkanKHR* pSwapchainImage = &((XrSwapchainImageVulkanKHR*)pSwapChain->mVR.pSwapchainImages)[rtIndex];
        rtDesc.pNativeHandle = (void*)pSwapchainImage->image;
        addRenderTarget(pRenderer, &rtDesc, &pSwapChain->ppRenderTargets[rtIndex]);

        if (foveationEnabled)
        {
            XrSwapchainImageFoveationVulkanFB* pFoveationImage = (XrSwapchainImageFoveationVulkanFB*)pSwapchainImage->next;
            fragmentDensityMapDesc.mWidth = pFoveationImage->width;
            fragmentDensityMapDesc.mHeight = pFoveationImage->height;
            fragmentDensityMapDesc.pNativeHandle = (void*)pFoveationImage->image;
            addRenderTarget(pRenderer, &fragmentDensityMapDesc, &pSwapChain->mVR.ppFoveationFragmentDensityMaps[rtIndex]);
        }
    }

    *pSwapChain->mVk.pDesc = *pDesc;
    pSwapChain->mEnableVsync = pDesc->mEnableVsync;
    pSwapChain->mImageCount = imageCount;
    pSwapChain->mVk.pSurface = NULL;
    pSwapChain->mVk.mPresentQueueFamilyIndex = 0;
    pSwapChain->mVk.pPresentQueue = NULL;
    pSwapChain->mVk.pSwapChain = NULL;
    pSwapChain->mFormat = pDesc->mColorFormat;

    *ppSwapChain = pSwapChain;
}

void OpenXRRemoveVKSwapchain(Renderer* pRenderer, SwapChain* pSwapChain)
{
    for (uint32_t i = 0; i < pSwapChain->mImageCount; ++i)
    {
        removeRenderTarget(pRenderer, pSwapChain->ppRenderTargets[i]);
    }

    pOXR->pGraphicsBinding->mFoveation.mIsEnabled = false;
    pOXR->pGraphicsBinding->mFoveation.pCurrentFDM = NULL;
    for (uint32_t i = 0; i < pSwapChain->mImageCount; ++i)
    {
        RenderTarget* pFDM = pSwapChain->mVR.ppFoveationFragmentDensityMaps[i];
        if (pFDM != NULL)
        {
            removeRenderTarget(pRenderer, pFDM);
        }
    }

    DestroyOpenXRSwapchain(pSwapChain->mVR.pSwapchain);

    if (pSwapChain)
        tf_free(pSwapChain);
}

void OpenXRBeginDraw() { BeginOpenXRDraw(); }

void OpenXRAcquireNextVKImage(SwapChain* pSwapChain, uint32_t* pImageIndex, bool shouldUpdateFoveation)
{
    AcquireOpenXRSwapchainImage(pSwapChain->mVR.pSwapchain, pImageIndex);
    if (shouldUpdateFoveation)
    {
        pOXR->pGraphicsBinding->mFoveation.pCurrentFDM = pSwapChain->mVR.ppFoveationFragmentDensityMaps[*pImageIndex];
    }
}

bool OpenXRIsFoveationEnabled() { return pOXR->pGraphicsBinding->mFoveation.mIsEnabled; }

RenderTarget* OpenXRGetFoveationFDM() { return pOXR->pGraphicsBinding->mFoveation.pCurrentFDM; }

void OpenXRVKQueuePresent(const QueuePresentDesc* pQueuePresentDesc)
{
    SwapChain* pSwapchain = pQueuePresentDesc->pSwapChain;
    SwapChain* p2DLayerSwapChain = pSwapchain->mVR.m2DLayer.pSwapchain;

    OpenXRPresentDesc presentDesc;
    presentDesc.mMainView.mSwapchainHandle = pSwapchain->mVR.pSwapchain;
    presentDesc.mMainView.mWidth = pSwapchain->mVk.pDesc->mWidth;
    presentDesc.mMainView.mHeight = pSwapchain->mVk.pDesc->mHeight;
    presentDesc.m2DLayer.mSwapchainHandle = XR_NULL_HANDLE;

    ReleaseOpenXRSwapchainImage(pSwapchain->mVR.pSwapchain);
    if (p2DLayerSwapChain != NULL)
    {
        ReleaseOpenXRSwapchainImage(p2DLayerSwapChain->mVR.pSwapchain);

        presentDesc.m2DLayer.mWidth = p2DLayerSwapChain->mVk.pDesc->mWidth;
        presentDesc.m2DLayer.mHeight = p2DLayerSwapChain->mVk.pDesc->mHeight;
        presentDesc.m2DLayer.mSwapchainHandle = p2DLayerSwapChain->mVR.pSwapchain;
        presentDesc.m2DLayerSettings = p2DLayerSwapChain->mVR.m2DLayer.mDesc;
    }

    EndOpenXRDraw(&presentDesc);
}

#endif // QUEST_VR