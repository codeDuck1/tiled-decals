/*
 * Copyright (c) 2017-2023 The Forge Interactive Inc.
 *
 * This is a part of Aura.
 * 
 * This file(code) is licensed under a 
 * Creative Commons Attribution-NonCommercial 4.0 International License 
 *
 *   (https://creativecommons.org/licenses/by-nc/4.0/legalcode) 
 *
 * Based on a work at https://github.com/ConfettiFX/The-Forge.
 * You may not use the material for commercial purposes.
 *
*/

#include "../../../../../Custom-Middleware/Aura/Interfaces/IAuraRenderer.h"
#include "../../../../Common_3/Resources/ResourceLoader/ThirdParty/OpenSource/tinyimageformat/tinyimageformat_query.h"
#include "../../../../Common_3/Graphics/Interfaces/IGraphics.h"
#include "../../../../Common_3/Resources/ResourceLoader/Interfaces/IResourceLoader.h"
#include "../../../../Common_3/Utilities/Interfaces/ILog.h"

extern PlatformParameters gPlatformParameters;

#if defined(ORBIS)
namespace aura
{
extern void cmdCopyResourceOrbis(Cmd* p_cmd, const TextureDesc* pDesc, Texture* pSrc, Buffer* pDst);
}
#endif

namespace aura
{
uint32_t gAsyncBufferPointerCount = 0;
Buffer* gAsyncBufferPointers[128] = {};

void cmdCopyResource(Cmd* p_cmd, const TextureDesc* pDesc, Texture* pSrc, Buffer* pDst)
{
	ASSERT(p_cmd);
	ASSERT(pSrc);
	ASSERT(pDst);

#if defined(DIRECT3D12)
	if (gPlatformParameters.mSelectedRendererApi == RENDERER_API_D3D12)
	{
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout = {};
		D3D12_RESOURCE_DESC                Desc = pSrc->mDx.pResource->GetDesc();
		p_cmd->pRenderer->mDx.pDevice->GetCopyableFootprints(&Desc, 0, 1, 0, &layout, NULL, NULL, NULL);

		D3D12_TEXTURE_COPY_LOCATION Src = {};
		Src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		Src.pResource = pSrc->mDx.pResource;
		Src.SubresourceIndex = 0;

		D3D12_TEXTURE_COPY_LOCATION Dst = {};
		Dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		Dst.pResource = pDst->mDx.pResource;
		Dst.PlacedFootprint = layout;

		p_cmd->mDx.pCmdList->CopyTextureRegion(&Dst, 0, 0, 0, &Src, nullptr);
	}
#endif
#if defined(VULKAN)
	if (gPlatformParameters.mSelectedRendererApi == RENDERER_API_VULKAN)
	{
		VkBufferImageCopy pCopy = {};
		pCopy.bufferOffset = 0;
		pCopy.bufferRowLength = 0;
		pCopy.bufferImageHeight = 0;
		pCopy.imageSubresource.aspectMask = (VkImageAspectFlags)pSrc->mAspectMask;
		pCopy.imageSubresource.mipLevel = 0;
		pCopy.imageSubresource.baseArrayLayer = 0;
		pCopy.imageSubresource.layerCount = 1;
		pCopy.imageOffset.x = 0;
		pCopy.imageOffset.y = 0;
		pCopy.imageOffset.z = 0;
		pCopy.imageExtent.width = pDesc->mWidth;
		pCopy.imageExtent.height = pDesc->mHeight;
		pCopy.imageExtent.depth = pDesc->mDepth;
		vkCmdCopyImageToBuffer(
			p_cmd->mVk.pCmdBuf, pSrc->mVk.pImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, pDst->mVk.pBuffer, 1, &pCopy);
	}
#endif
#if defined(ORBIS)
	cmdCopyResourceOrbis(p_cmd, pDesc, pSrc, pDst);
#endif

	ASSERT(gAsyncBufferPointerCount < TF_ARRAY_COUNT(gAsyncBufferPointers));
	gAsyncBufferPointers[gAsyncBufferPointerCount++] = pDst;
}

void cmdCopyResource(Cmd* p_cmd, Buffer* pSrc, Texture* pDst)
{
#if defined(DIRECT3D12)
	if (gPlatformParameters.mSelectedRendererApi == RENDERER_API_D3D12)
	{
		D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout = {};
		D3D12_RESOURCE_DESC                Desc = pDst->mDx.pResource->GetDesc();
		p_cmd->pRenderer->mDx.pDevice->GetCopyableFootprints(&Desc, 0, 1, 0, &layout, NULL, NULL, NULL);

		D3D12_TEXTURE_COPY_LOCATION Src = {};
		Src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		Src.pResource = pSrc->mDx.pResource;
		Src.PlacedFootprint = layout;

		D3D12_TEXTURE_COPY_LOCATION Dst = {};
		Dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		Dst.pResource = pDst->mDx.pResource;
		Dst.SubresourceIndex = 0;

		p_cmd->mDx.pCmdList->CopyTextureRegion(&Dst, 0, 0, 0, &Src, nullptr);
	}
#endif
}

void mapAsynchronousResources(Renderer* pRenderer)
{
	for (uint32_t i = 0; i < gAsyncBufferPointerCount; ++i)
	{
		Buffer* buffer = gAsyncBufferPointers[i];
		if (buffer->pCpuMappedAddress == nullptr)
		{
			mapBuffer(pRenderer, buffer, NULL);
		}
	}

	gAsyncBufferPointerCount = 0;
}

void removeAsynchronousResources()
{
	gAsyncBufferPointerCount = 0;
}
}    // namespace aura
